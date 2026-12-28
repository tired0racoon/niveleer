// Purchased fasteners as bodies: screws, nuts, washers and heat-set inserts.
//
// Seated on a picked face: a screw head rests on the face with the shank going
// into the part (a countersunk head lies flush); nuts and washers rest on the
// face; an insert is sunk flush into it. Without a face the part stands on
// the XY plane.
//
// part_screw params: size (M2..M12), head (socket | button | countersunk |
//   hex), length (under the head; overall for countersunk), thread (flag:
//   cosmetic thread grooves, off by default), face, position, rotation,
//   points, flip
// part_nut params: size, style (hex | thin | nyloc), face, position, ...
// part_washer params: size, face, position, ...
// part_insert params: size (M2..M5), face, position, ...
// SPDX-License-Identifier: MIT
#include "parts_internal.h"

#include "describe.h"
#include "support.h"

#include <BRepPrimAPI_MakeSphere.hxx>
#include <gp_Ax1.hxx>

#include <algorithm>
#include <cmath>

namespace modeler::generators::parts {

using namespace support;
using features::FeatureContext;
using features::FeatureError;

namespace {

const ScrewSize& screwSizeIn(const ParamReader& p, const std::string& fallback = "M3") {
    const std::string size = p.size("size", fallback, "part_screw");
    const ScrewSize* s = findScrew(size);
    if (!s) throw FeatureError("Unknown size '" + size + "': use M2 to M12");
    return *s;
}

std::vector<std::string> sizeNames() {
    std::vector<std::string> v;
    for (const auto& s : screwTable()) v.push_back(s.name);
    return v;
}

// ----- Shapes -----

std::vector<gp_Pnt2d> hexagon(double acrossFlats, double rotDeg = 0) {
    std::vector<gp_Pnt2d> pts;
    const double r = acrossFlats / std::sqrt(3.0);
    for (int i = 0; i < 6; ++i) {
        const double a = (rotDeg + 60.0 * i) * kPi / 180.0;
        pts.emplace_back(r * std::cos(a), r * std::sin(a));
    }
    return pts;
}

// Hex prism from z0 to z1 with the corners chamfered at 30 degrees on the top
// (and the bottom when `both`), like a nut or a hex head.
TopoDS_Shape chamferedHex(double s, double z0, double z1, bool both) {
    const TopoDS_Shape prism = prismZ(polygonFace(hexagon(s), z0), z1 - z0);
    const double rc = s / std::sqrt(3.0) * 1.02, rt = 0.95 * s / 2, drop = (rc - rt) * std::tan(kPi / 6);
    std::vector<gp_Pnt2d> rz{{0, z0}};
    if (both) rz.insert(rz.end(), {{rt, z0}, {rc, z0 + drop}});
    else rz.push_back({rc, z0});
    rz.insert(rz.end(), {{rc, z1 - drop}, {rt, z1}, {0, z1}});
    return common(prism, revolveZ(rz), "Hex");
}

// The shank profile from the tip (z = -length) up to ztop on radius r, as
// (r, z) points starting on the axis; cosmetic V grooves when `thread`.
std::vector<gp_Pnt2d> shankProfile(double r, double length, double ztop, bool thread, double pitch) {
    const double c = std::min(0.1 * 2 * r, 0.4 * length);  // tip chamfer
    std::vector<gp_Pnt2d> pts{{0, -length}, {r - c, -length}, {r, -length + c}};
    if (thread) {
        const double depth = 0.54 * pitch;
        double z = -length + c + pitch / 2;
        bool root = true;
        while (z < ztop - pitch) {
            pts.emplace_back(root ? r - depth : r, z);
            root = !root;
            z += pitch / 2;
        }
    }
    pts.emplace_back(r, ztop);
    return pts;
}

TopoDS_Shape socket(double key, double depth, double ztop) {
    return prismZ(polygonFace(hexagon(key, 30), ztop - depth), depth + 1);
}

TopoDS_Shape screwShape(const ScrewSize& s, const std::string& head, double length, bool thread) {
    const double r = s.d / 2;
    if (head == "socket") {
        const double R = s.socketHead / 2, k = s.socketHeadH, ch = 0.08 * k;
        auto rz = shankProfile(r, length, 0, thread, s.pitch);
        rz.insert(rz.end(), {{R, 0}, {R, k - ch}, {R - ch, k}, {0, k}});
        return unified(cut(revolveZ(rz), {socket(s.socketKey, s.socketDepth, k)}, "Screw socket"));
    }
    if (head == "button") {
        // A dome through the head rim with a flat top around the socket.
        const double a = s.buttonHead / 2, k = s.buttonHeadH, rf = 1.3 * s.buttonKey / std::sqrt(3.0);
        const double z0 = (rf * rf + k * k - a * a) / (2 * k), R = std::sqrt(a * a + z0 * z0);
        const TopoDS_Shape sphere = BRepPrimAPI_MakeSphere(gp_Pnt(0, 0, z0), R).Shape();
        const TopoDS_Shape cap = common(sphere, cylinder(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), a, k), "Button head");
        auto rz = shankProfile(r, length, 0, thread, s.pitch);
        rz.push_back({0, 0});
        const TopoDS_Shape body = fuse({revolveZ(rz), cap}, "Screw");
        return unified(cut(body, {socket(s.buttonKey, 0.6 * k, k)}, "Screw socket"));
    }
    if (head == "countersunk") {
        const double a = s.csinkHead / 2, hc = a - r;  // 90 degree head
        auto rz = shankProfile(r, length, -hc, thread, s.pitch);
        rz.insert(rz.end(), {{a, 0}, {0, 0}});
        return unified(cut(revolveZ(rz), {socket(s.csinkKey, std::min(0.6 * s.csinkKey, 0.8 * hc), 0)}, "Screw socket"));
    }
    // Hex head.
    auto rz = shankProfile(r, length, 0, thread, s.pitch);
    rz.push_back({0, 0});
    return unified(fuse({revolveZ(rz), chamferedHex(s.hexAcross, 0, s.hexHeadH, false)}, "Screw"));
}

struct ScrewSpec {
    const ScrewSize* size = nullptr;
    std::string head;
    double length = 0;
};

ScrewSpec resolveScrew(const ParamReader& p) {
    ScrewSpec spec;
    spec.size = &screwSizeIn(p);
    spec.head = p.choice("head", "socket", {"socket", "button", "countersunk", "hex"}, "Head");
    spec.length = p.length("length", 10, 1, 300, "Length");
    const ScrewSize& s = *spec.size;
    if (spec.head == "button" && s.buttonHead <= 0)
        throw FeatureError("Button head screws are made from M3 to M12: choose a larger size or another head");
    if (spec.head == "countersunk" && s.csinkHead <= 0)
        throw FeatureError("Countersunk socket screws are made from M3 to M12: choose a larger size or another head");
    if (spec.head == "countersunk" && spec.length < (s.csinkHead - s.d) / 2 + 1)
        throw FeatureError("The screw (" + num(spec.length) + " mm) is shorter than its countersunk head: make it at least " +
                           num(std::ceil((s.csinkHead - s.d) / 2 + 1)) + " mm long");
    return spec;
}

// ----- Features -----

class ScrewFeature final : public features::FeatureType {
public:
    std::string type() const override { return "part_screw"; }
    std::string displayName() const override { return "Screw"; }
    void execute(FeatureContext& ctx) const override {
        const ParamReader p = readerOf(ctx);
        const ScrewSpec spec = resolveScrew(p);
        const auto standard = screwLengths(spec.size->name, spec.head);
        if (std::none_of(standard.begin(), standard.end(), [&](double l) { return std::abs(l - spec.length) < 1e-6; })) {
            std::string list;
            for (double l : standard) list += (list.empty() ? "" : ", ") + num(l);
            ctx.warn(num(spec.length) + " mm is not a stock length for this screw (stock: " + list + " mm)");
        }
        const TopoDS_Shape shape = screwShape(*spec.size, spec.head, spec.length, p.flag("thread", false));
        const HoleSeat* hole = p.hole ? &*p.hole : nullptr;
        const double seat = hole && spec.head != "countersunk" ? hole->stepDepth : 0;
        placeParts(ctx, {{"", describeScrew(p).name, shape}}, false, "screw", hole, seat);
    }
};

class NutFeature final : public features::FeatureType {
public:
    std::string type() const override { return "part_nut"; }
    std::string displayName() const override { return "Nut"; }
    void execute(FeatureContext& ctx) const override {
        const ParamReader p = readerOf(ctx);
        const ScrewSize& s = screwSizeIn(p);
        const std::string style = p.choice("style", "hex", {"hex", "thin", "nyloc"}, "Nut type");
        const double r = s.d / 2;
        TopoDS_Shape shape;
        if (style == "nyloc") {
            if (s.nylocH <= 0) throw FeatureError("Nylon-insert lock nuts are made from M3 to M12: choose a larger size");
            const double h = s.nylocH, hx = 0.72 * h, cr = 0.45 * s.hexAcross, ch = 0.35 * (h - hx);
            const TopoDS_Shape collar = revolveZ({{0, hx - 0.01}, {cr, hx - 0.01}, {cr, h - ch}, {cr - ch, h}, {0, h}});
            shape = fuse({chamferedHex(s.hexAcross, 0, hx, true), collar}, "Nut");
            shape = cut(shape, {cylinder(gp_Pnt(0, 0, -1), gp_Dir(0, 0, 1), r, h + 2)}, "Nut bore");
        } else {
            const double m = style == "thin" ? s.thinNutH : s.nutH;
            shape = cut(chamferedHex(s.hexAcross, 0, m, true), {cylinder(gp_Pnt(0, 0, -1), gp_Dir(0, 0, 1), r, m + 2)},
                        "Nut bore");
        }
        placeParts(ctx, {{"", describeNut(p).name, unified(shape)}}, false, "nut", p.hole ? &*p.hole : nullptr,
                   p.hole ? p.hole->stepDepth : 0);
    }
};

class WasherFeature final : public features::FeatureType {
public:
    std::string type() const override { return "part_washer"; }
    std::string displayName() const override { return "Washer"; }
    void execute(FeatureContext& ctx) const override {
        const ParamReader p = readerOf(ctx);
        const ScrewSize& s = screwSizeIn(p);
        const double ri = s.washerInner / 2, ro = s.washerOuter / 2, h = s.washerT;
        const TopoDS_Shape shape = revolveZ({{ri, 0}, {ro, 0}, {ro, h}, {ri, h}});
        placeParts(ctx, {{"", describeWasher(p).name, shape}}, false, "washer", p.hole ? &*p.hole : nullptr,
                   p.hole ? p.hole->stepDepth : 0);
    }
};

const InsertSize& insertSizeIn(const ParamReader& p) {
    const std::string size = p.size("size", "M3", "part_insert");
    for (const auto& s : insertTable())
        if (s.name == size) return s;
    throw FeatureError("Unknown insert size '" + size + "': use M2 to M5");
}

class InsertFeature final : public features::FeatureType {
public:
    std::string type() const override { return "part_insert"; }
    std::string displayName() const override { return "Heat-Set Insert"; }
    void execute(FeatureContext& ctx) const override {
        const ParamReader p = readerOf(ctx);
        const InsertSize& s = insertSizeIn(p);
        const double L = s.length, ro = s.outer / 2, rb = s.bore / 2;
        const double pilot = ro - 0.35, groove = ro - 0.4, top = ro - 0.15;
        const TopoDS_Shape body = revolveZ({{rb, -L},
                                            {pilot, -L},
                                            {pilot, -0.85 * L},
                                            {ro, -0.85 * L},
                                            {ro, -0.56 * L},
                                            {groove, -0.53 * L},
                                            {groove, -0.47 * L},
                                            {ro, -0.44 * L},
                                            {ro, -0.06 * L},
                                            {top, 0},
                                            {rb, 0}});
        // Straight knurl ribs along the bands.
        std::vector<TopoDS_Shape> ribs;
        const int n = 10;
        for (int i = 0; i < n; ++i) {
            gp_Trsf t;
            t.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), 2 * kPi * i / n);
            ribs.push_back(moved(box(ro - 0.22, -0.18, -0.85 * L - 0.1, ro + 1, 0.18, 0.1), t));
        }
        placeParts(ctx, {{"", describeInsert(p).name, cut(body, ribs, "Insert knurl")}}, false, "insert",
                   p.hole ? &*p.hole : nullptr);
    }
};

}  // namespace

// ----- Descriptions -----

PartInfo describeScrew(const ParamReader& p) {
    const ScrewSpec spec = resolveScrew(p);
    const std::string size = spec.size->name + kTimes + num(spec.length);
    if (spec.head == "socket") return {size + " socket head cap screw", "ISO 4762", size};
    if (spec.head == "button") return {size + " button head screw", "ISO 7380", size};
    if (spec.head == "countersunk") return {size + " countersunk screw", "ISO 10642", size};
    return {size + " hex head screw", "ISO 4017", size};
}

PartInfo describeNut(const ParamReader& p) {
    const ScrewSize& s = screwSizeIn(p);
    const std::string style = p.choice("style", "hex", {"hex", "thin", "nyloc"}, "Nut type");
    if (style == "thin") return {s.name + " thin hex nut", "ISO 4035", s.name};
    if (style == "nyloc") return {s.name + " nylon-insert lock nut", "ISO 10511", s.name};
    return {s.name + " hex nut", "ISO 4032", s.name};
}

PartInfo describeWasher(const ParamReader& p) {
    const ScrewSize& s = screwSizeIn(p);
    return {s.name + " plain washer", "ISO 7089", s.name};
}

PartInfo describeInsert(const ParamReader& p) {
    const InsertSize& s = insertSizeIn(p);
    const std::string size = s.name + kTimes + num(s.length);
    return {size + " heat-set insert", "", size};
}

std::unique_ptr<features::FeatureType> makeScrewFeature() { return std::make_unique<ScrewFeature>(); }
std::unique_ptr<features::FeatureType> makeNutFeature() { return std::make_unique<NutFeature>(); }
std::unique_ptr<features::FeatureType> makeWasherFeature() { return std::make_unique<WasherFeature>(); }
std::unique_ptr<features::FeatureType> makeInsertFeature() { return std::make_unique<InsertFeature>(); }

// ----- Commands -----

namespace {

using namespace describe;

std::vector<CommandInput> commonInputs(const std::string& what) {
    std::vector<CommandInput> in = placement(true);
    in[0].tooltip = "A flat face to put the " + what + " on, or the round wall of a hole to drop it into.";
    in.insert(in.begin() + 1, pick("hole", "Hole edge", InputKind::Edge, true,
                                   "A round edge of a hole: the " + what + " goes into that hole."));
    in.push_back(pick("points", "More copies", InputKind::Point, true, "Further places for the same " + what + "."));
    in.back().multiple = true;
    in.push_back(flag("flip", "Turn over", false, "Turns the " + what + " over on the face."));
    return in;
}

CommandInput sizeChoice(const std::string& def, const std::vector<std::string>& names, const std::string& tooltip) {
    std::vector<InputChoice> c{{"auto", "Match the hole"}};
    for (const auto& n : names) c.push_back({n, n});
    return choice("size", "Size", def, c, tooltip);
}

}  // namespace

features::CommandDescriptor screwCommand() {
    features::CommandDescriptor d;
    d.id = "parts.screw";
    d.name = "Screw";
    d.description = "A metric screw as a solid body. Pick a hole: the screw goes in, sized to the hole, its head on the counterbore floor. Or pick a flat face: the head rests on it.";
    d.group = "Parts";
    d.featureType = "part_screw";
    d.icon = icon(
        R"(<path class="round" d="M24.5 29V56A7.5 3 0 0 0 39.5 56V29Z"/>)"
        R"(<path class="line" d="M25 38L39 34" stroke-width="2"/>)"
        R"(<path class="line" d="M25 46L39 42" stroke-width="2"/>)"
        R"(<path class="line" d="M25 54L39 50" stroke-width="2"/>)"
        R"(<path class="accent-round" d="M16 12V25A16 7 0 0 0 48 25V12Z"/>)"
        R"(<ellipse class="accent-top" cx="32" cy="12" rx="16" ry="7"/>)"
        R"(<path class="hole" d="M25 12L28.5 15L35.5 15L39 12L35.5 9L28.5 9Z"/>)");
    d.inputs = commonInputs("screw");
    d.inputs.push_back(sizeChoice("auto", sizeNames(), "Metric thread size."));
    d.inputs.push_back(choice("head", "Head", "socket",
                              {{"socket", "Socket head cap (ISO 4762)"},
                               {"button", "Button head (ISO 7380)"},
                               {"countersunk", "Countersunk (ISO 10642)"},
                               {"hex", "Hex head (ISO 4017)"}},
                              "Head shape."));
    d.inputs.push_back(length("length", "Length", 10, 1, 300,
                              "Length under the head (overall for a countersunk screw). Stock lengths: 6, 8, 10, 12, 16, 20 mm..."));
    d.inputs.push_back(flag("thread", "Show thread", false, "Grooves that show the thread; off keeps the body light."));
    d.arrows = {arrow("length", "origin", "-normal")};
    return d;
}

features::CommandDescriptor nutCommand() {
    features::CommandDescriptor d;
    d.id = "parts.nut";
    d.name = "Nut";
    d.description = "A metric hex nut as a solid body. Pick the hole of a nut trap to drop it in, or a flat face to rest it on.";
    d.group = "Parts";
    d.featureType = "part_nut";
    d.icon = icon(
        R"(<path class="left" d="M4 23L18 37L18 53L4 39Z"/>)"
        R"(<path class="left" d="M18 37L46 37L46 53L18 53Z"/>)"
        R"(<path class="right" d="M46 37L60 23L60 39L46 53Z"/>)"
        R"(<path class="top" d="M4 23L18 37L46 37L60 23L46 9L18 9Z"/>)"
        R"(<ellipse class="accent-left" cx="32" cy="23" rx="13" ry="6.5"/>)"
        R"(<path class="hole" d="M20.5 25.5A13 6.5 0 0 0 43.5 25.5A14 7 0 0 0 20.5 25.5Z"/>)");
    d.inputs = commonInputs("nut");
    d.inputs.push_back(sizeChoice("auto", sizeNames(), "Metric thread size."));
    d.inputs.push_back(choice("style", "Type", "hex",
                              {{"hex", "Hex nut (ISO 4032)"},
                               {"thin", "Thin nut (ISO 4035)"},
                               {"nyloc", "Nylon-insert lock nut (ISO 10511)"}},
                              "Nut type."));
    return d;
}

features::CommandDescriptor washerCommand() {
    features::CommandDescriptor d;
    d.id = "parts.washer";
    d.name = "Washer";
    d.description = "A plain washer (ISO 7089) as a solid body. Pick a hole to put it under the screw head, or a flat face.";
    d.group = "Parts";
    d.featureType = "part_washer";
    d.icon = icon(
        R"(<path class="right" d="M4 30V37A28 15 0 0 0 60 37V30Z"/>)"
        R"(<ellipse class="top" cx="32" cy="30" rx="28" ry="15"/>)"
        R"(<ellipse class="accent-left" cx="32" cy="30" rx="13" ry="7"/>)"
        R"(<path class="hole" d="M20.5 33A12.5 6 0 0 0 43.5 33A14 7 0 0 0 20.5 33Z"/>)");
    d.inputs = commonInputs("washer");
    d.inputs.push_back(sizeChoice("auto", sizeNames(), "Metric screw size the washer is for."));
    return d;
}

features::CommandDescriptor insertCommand() {
    features::CommandDescriptor d;
    d.id = "parts.insert";
    d.name = "Heat-Set Insert";
    d.description = "A brass heat-set insert as a solid body. Pick an insert hole: the insert goes in flush, sized to the hole.";
    d.group = "Parts";
    d.featureType = "part_insert";
    d.icon = icon(
        R"(<path class="round" d="M15 13V52A17 7 0 0 0 49 52V13Z"/>)"
        R"(<ellipse class="top" cx="32" cy="13" rx="17" ry="7"/>)"
        R"(<path class="accent-round" d="M15 22A17 7 0 0 0 49 22V31A17 7 0 0 1 15 31Z"/>)"
        R"(<path class="line" d="M21 27.3L21 36.3" stroke-width="1.6"/>)"
        R"(<path class="line" d="M28 28.8L28 37.8" stroke-width="1.6"/>)"
        R"(<path class="line" d="M36 28.8L36 37.8" stroke-width="1.6"/>)"
        R"(<path class="line" d="M43 27.3L43 36.3" stroke-width="1.6"/>)"
        R"(<path class="accent-round" d="M15 40A17 7 0 0 0 49 40V49A17 7 0 0 1 15 49Z"/>)"
        R"(<path class="line" d="M21 45.3L21 54.3" stroke-width="1.6"/>)"
        R"(<path class="line" d="M28 46.8L28 55.8" stroke-width="1.6"/>)"
        R"(<path class="line" d="M36 46.8L36 55.8" stroke-width="1.6"/>)"
        R"(<path class="line" d="M43 45.3L43 54.3" stroke-width="1.6"/>)"
        R"(<ellipse class="hole" cx="32" cy="13" rx="8" ry="3.3"/>)");
    d.inputs = commonInputs("insert");
    std::vector<std::string> names;
    for (const auto& s : insertTable()) names.push_back(s.name);
    d.inputs.push_back(sizeChoice("auto", names, "Thread size of the insert."));
    return d;
}

}  // namespace modeler::generators::parts
