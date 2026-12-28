// Purchased motion parts as bodies: ball and linear bearings, T-slot
// aluminium extrusions, stepper motors and miniature linear rails. The
// shapes are simplified (rings, shells, own nominal cross-sections) so the
// bodies stay light; outer sizes, bores, hole patterns and shafts are true.
//
// part_bearing params: bearing (a name of the shared bearing table, without
//   the linear ones), face, position, rotation, points, flip. Sunk into the
//   face like a bearing_pocket made at the same point.
// part_linear_bearing params: size (shaft diameter "8", "10", "12"), ...
// part_profile params: size (20x20 | 20x40 | 30x30 | 40x40), length,
//   orientation (along: lying along the face x axis | up: standing), ...
// part_stepper params: frame (42 | 56), bodyLength, shaftLength (optional,
//   the stock length when empty), ... The flange rests on the face, the body
//   stands out and the shaft goes into the face (through a pilot hole).
// part_rail params: size (9 | 12 | 15), length, carriageOffset (from the
//   rail centre), ... The rail lies on the face along its x axis.
// SPDX-License-Identifier: MIT
#include "parts_internal.h"

#include "describe.h"
#include "modeler/generators/shapes.h"
#include "support.h"

#include <gp_Ax1.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace modeler::generators::parts {

using namespace support;
using features::FeatureContext;
using features::FeatureError;

namespace {

// ----- Ball bearings -----

bool isLinear(const BearingSize& b) { return b.name.rfind("LM", 0) == 0; }

const BearingSize& ballBearingIn(const ParamReader& p) {
    const std::string name = p.size("bearing", "608", "part_bearing");
    const BearingSize* b = findBearing(name);
    if (!b || isLinear(*b)) throw FeatureError("Unknown ball bearing '" + name + "'");
    return *b;
}

TopoDS_Shape ballBearingShape(const BearingSize& b) {
    const double ri = b.bore / 2, ro = b.outer / 2, w = b.width;
    const double t = (ro - ri) * 0.28, rec = std::min(0.3, 0.06 * w), ch = std::min({0.3, 0.3 * t, 0.1 * w});
    std::vector<gp_Pnt2d> rz = {{ri + ch, 0}, {ri + t, 0}, {ri + t, rec}, {ro - t, rec}, {ro - t, 0},
                                {ro - ch, 0}, {ro, ch},   {ro, w - ch},  {ro - ch, w}, {ro - t, w},
                                {ro - t, w - rec}, {ri + t, w - rec}, {ri + t, w}, {ri + ch, w}, {ri, w - ch},
                                {ri, ch}};
    for (auto& p : rz) p.SetY(p.Y() - w);  // sunk: the top face on the face
    TopoDS_Shape shape = revolveZ(rz);
    if (b.flangeDiameter > 0)
        shape = fuse({shape, revolveZ({{ro - t, -b.flangeWidth}, {b.flangeDiameter / 2, -b.flangeWidth},
                                       {b.flangeDiameter / 2, 0}, {ro - t, 0}})},
                     "Bearing flange");
    return unified(shape);
}

class BearingFeature final : public features::FeatureType {
public:
    std::string type() const override { return "part_bearing"; }
    std::string displayName() const override { return "Ball Bearing"; }
    void execute(FeatureContext& ctx) const override {
        const ParamReader p = readerOf(ctx);
        placeParts(ctx, {{"", describeBearing(p).name, ballBearingShape(ballBearingIn(p))}}, false, "bearing",
                   p.hole ? &*p.hole : nullptr);
    }
};

// ----- Linear bearings -----

const LinearBearingSize& linearIn(const ParamReader& p) {
    const std::string name = p.size("size", "8", "part_linear_bearing");
    for (const auto& s : linearBearingTable())
        if (s.name == name) return s;
    throw FeatureError("Unknown linear bearing '" + name + "'");
}

class LinearBearingFeature final : public features::FeatureType {
public:
    std::string type() const override { return "part_linear_bearing"; }
    std::string displayName() const override { return "Linear Bearing"; }
    void execute(FeatureContext& ctx) const override {
        const ParamReader p = readerOf(ctx);
        const LinearBearingSize& s = linearIn(p);
        const double ri = s.bore / 2, ro = s.outer / 2, L = s.length, ch = 0.4, gw = 1.1, gd = 0.35;
        const double g0 = (L - 0.75 * L) / 2;  // retaining ring grooves
        const TopoDS_Shape shape = revolveZ({{ri, 0},
                                             {ro - ch, 0},
                                             {ro, ch},
                                             {ro, g0},
                                             {ro - gd, g0},
                                             {ro - gd, g0 + gw},
                                             {ro, g0 + gw},
                                             {ro, L - g0 - gw},
                                             {ro - gd, L - g0 - gw},
                                             {ro - gd, L - g0},
                                             {ro, L - g0},
                                             {ro, L - ch},
                                             {ro - ch, L},
                                             {ri, L}});
        gp_Trsf down;
        down.SetTranslation(gp_Vec(0, 0, -L));
        placeParts(ctx, {{"", describeLinearBearing(p).name, moved(shape, down)}}, false, "bearing",
                   p.hole ? &*p.hole : nullptr);
    }
};

// ----- T-slot profiles -----

const ProfileSize& profileIn(const ParamReader& p) {
    const std::string name = p.text("size", "20x20");
    for (const auto& s : profileTable())
        if (s.name == name) return s;
    throw FeatureError("Unknown profile '" + name + "'");
}

struct SlotShape {
    double lip, chamber, straight;  // lip thickness, chamber width, straight part of the chamber
};

SlotShape slotOf(const ProfileSize& s) {
    const double cell = std::min(s.width, s.height);
    if (cell >= 40) return {4.3, 20, 2.0};
    if (cell >= 30) return {2.2, 16.5, 2.6};
    return {1.8, 11, 1.9};
}

// The T slot of the cell side facing +x, as a prism from z0 to z1, turned by
// `deg` about the cell centre (cx, cy).
TopoDS_Shape slotTool(const ProfileSize& s, double half, double cx, double cy, double deg, double z0, double z1) {
    const SlotShape t = slotOf(s);
    const double wo = s.slot / 2, wc = t.chamber / 2, d1 = t.lip, d2 = d1 + t.straight, d3 = d2 + (wc - wo);
    const double x = half + 0.5;
    std::vector<gp_Pnt2d> pts = {{x, -wo},       {half - d1, -wo}, {half - d1, -wc}, {half - d2, -wc},
                                 {half - d3, -wo}, {half - d3, wo}, {half - d2, wc},  {half - d1, wc},
                                 {half - d1, wo}, {x, wo}};
    const double a = deg * kPi / 180;
    for (auto& p : pts) {
        const double px = p.X(), py = p.Y();
        p.SetCoord(cx + px * std::cos(a) - py * std::sin(a), cy + px * std::sin(a) + py * std::cos(a));
    }
    return prismZ(polygonFace(pts, z0), z1 - z0);
}

class ProfileFeature final : public features::FeatureType {
public:
    std::string type() const override { return "part_profile"; }
    std::string displayName() const override { return "T-Slot Profile"; }
    void execute(FeatureContext& ctx) const override {
        const ParamReader p = readerOf(ctx);
        requireFlatPlacement(p);
        const ProfileSize& s = profileIn(p);
        const double L = p.length("length", 300, 1, 6000, "Length");
        const std::string orientation = p.choice("orientation", "along", {"along", "up"}, "Orientation");
        const double cell = std::min(s.width, s.height), half = cell / 2;
        const int cells = static_cast<int>(std::round(std::max(s.width, s.height) / cell));
        const double r = cell >= 30 ? 2.0 : 1.5;
        const TopoDS_Shape block = prismZ(faceOf(roundedRectWire(s.width, s.height, r, 0)), L);
        std::vector<TopoDS_Shape> tools;
        for (int i = 0; i < cells; ++i) {
            const double cy = (i - (cells - 1) / 2.0) * cell;
            tools.push_back(slotTool(s, half, 0, cy, 0, -1, L + 1));
            tools.push_back(slotTool(s, half, 0, cy, 180, -1, L + 1));
            if (i == cells - 1) tools.push_back(slotTool(s, half, 0, cy, 90, -1, L + 1));
            if (i == 0) tools.push_back(slotTool(s, half, 0, cy, -90, -1, L + 1));
            tools.push_back(cylinder(gp_Pnt(0, cy, -1), gp_Dir(0, 0, 1), s.centreBore / 2, L + 2));
        }
        TopoDS_Shape shape = unified(cut(block, tools, "Profile"));
        if (orientation == "along") {
            gp_Trsf turn, shift;
            turn.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0)), kPi / 2);  // z -> x
            shift.SetTranslation(gp_Vec(-L / 2, 0, s.width / 2));
            shape = moved(shape, shift * turn);
        }
        placeParts(ctx, {{"", describeProfile(p).name, shape}}, false, "profile");
    }
};

// ----- Stepper motors -----

const StepperSize& stepperIn(const ParamReader& p) {
    const std::string name = p.text("frame", "42");
    for (const auto& s : stepperTable())
        if (s.name == name) return s;
    throw FeatureError("Unknown motor frame '" + name + "': use 42 or 56");
}

TopoDS_Shape octagonPrism(double side, double chamfer, double z0, double z1) {
    const double h = side / 2, c = chamfer;
    return prismZ(polygonFace({{h - c, -h}, {h, -h + c}, {h, h - c}, {h - c, h}, {-h + c, h}, {-h, h - c}, {-h, -h + c},
                               {-h + c, -h}},
                              z0),
                  z1 - z0);
}

class StepperFeature final : public features::FeatureType {
public:
    std::string type() const override { return "part_stepper"; }
    std::string displayName() const override { return "Stepper Motor"; }
    void execute(FeatureContext& ctx) const override {
        const ParamReader p = readerOf(ctx);
        requireFlatPlacement(p);
        const StepperSize& s = stepperIn(p);
        const double Lb = p.length("bodyLength", s.defaultLength, 15, 200, "Body length");
        const double sl = p.length("shaftLength", s.shaftLength, 3, 100, "Shaft length");
        const double F = s.frame, c = s.name == "42" ? 5.0 : 3.5, cap = std::min(0.2 * F, (Lb - 2) / 2);
        std::vector<TopoDS_Shape> parts;
        if (Lb > 2 * cap + 2) {
            parts.push_back(octagonPrism(F, c, 0, cap));
            parts.push_back(octagonPrism(F - 0.4, 0.4 * c, cap, Lb - cap));
            parts.push_back(octagonPrism(F, c, Lb - cap, Lb));
        } else {
            parts.push_back(octagonPrism(F, c, 0, Lb));
        }
        parts.push_back(cylinder(gp_Pnt(0, 0, -s.pilotHeight), gp_Dir(0, 0, 1), s.pilot / 2, s.pilotHeight + 0.01));
        const double rs = s.shaft / 2;
        parts.push_back(cylinder(gp_Pnt(0, 0, -sl), gp_Dir(0, 0, 1), rs, sl + 0.5));
        // Cable connector on the back cap.
        parts.push_back(box(-8, F / 2 - 0.5, std::max(Lb - cap, Lb / 2) + 1, 8, F / 2 + 4, Lb - 1));
        TopoDS_Shape shape = fuse(parts, "Motor");
        std::vector<TopoDS_Shape> tools;
        const double hs = s.holeSpacing / 2, depth = s.name == "42" ? 4.5 : 5.0;
        for (double x : {-hs, hs})
            for (double y : {-hs, hs})
                tools.push_back(cylinder(gp_Pnt(x, y, -0.01), gp_Dir(0, 0, 1), s.holeDiameter / 2, depth));
        // The flat on the shaft, from the tip.
        const double flat = std::min(0.75 * sl, sl - s.pilotHeight - 1);
        if (flat > 1) tools.push_back(box(rs - 0.5, -rs - 1, -sl - 1, rs + 1, rs + 1, -sl + flat));
        shape = unified(cut(shape, tools, "Motor"));
        placeParts(ctx, {{"", describeStepper(p).name, shape}}, true, "motor");
    }
};

// ----- Miniature linear rails -----

const RailSize& railIn(const ParamReader& p) {
    const std::string name = p.text("size", "12");
    for (const auto& s : railTable())
        if (s.name == name) return s;
    throw FeatureError("Unknown rail size '" + name + "': use 9, 12 or 15");
}

class RailFeature final : public features::FeatureType {
public:
    std::string type() const override { return "part_rail"; }
    std::string displayName() const override { return "Linear Rail"; }
    void execute(FeatureContext& ctx) const override {
        const ParamReader p = readerOf(ctx);
        requireFlatPlacement(p);
        const RailSize& s = railIn(p);
        const double L = p.length("length", 300, 10, 4000, "Rail length");
        const double off = p.length("carriageOffset", 0, -4000, 4000, "Carriage position");
        const double w = s.width / 2, h = s.height, H = s.totalHeight, H1 = 0.23 * H, cl = s.carriageLength;
        if (L < cl) throw FeatureError("The rail (" + num(L) + " mm) is shorter than its carriage (" + num(cl) + " mm)");
        if (std::abs(off) > (L - cl) / 2 + 1e-6)
            throw FeatureError("The carriage runs off the rail: keep its position within ±" + num((L - cl) / 2) + " mm");

        // Rail with ball grooves on both sides and counterbored holes.
        std::vector<TopoDS_Shape> tools;
        for (double side : {-1.0, 1.0})
            tools.push_back(box(-L / 2 - 1, side > 0 ? w - 0.6 : -w - 1, 0.55 * h, L / 2 + 1, side > 0 ? w + 1 : -w + 0.6,
                                0.75 * h));
        const double end = s.cbDiameter / 2 + 1;
        const int n = L - 2 * end >= 0 ? static_cast<int>(std::floor((L - 2 * end) / s.pitch)) + 1 : 0;
        for (int i = 0; i < n; ++i) {
            const double x = -(n - 1) * s.pitch / 2 + i * s.pitch;
            tools.push_back(cylinder(gp_Pnt(x, 0, -1), gp_Dir(0, 0, 1), s.holeDiameter / 2, h + 2));
            tools.push_back(cylinder(gp_Pnt(x, 0, h - s.cbDepth), gp_Dir(0, 0, 1), s.cbDiameter / 2, s.cbDepth + 1));
        }
        const TopoDS_Shape rail = unified(cut(box(-L / 2, -w, 0, L / 2, w, h), tools, "Rail"));

        // Carriage: steel block, plastic end caps, a channel over the rail and four holes.
        const double cw = s.carriageWidth / 2, block = 0.76 * cl / 2;
        TopoDS_Shape carriage = fuse({box(off - block, -cw, H1, off + block, cw, H),
                                      box(off - cl / 2, -cw + 0.5, H1 + 0.3, off + cl / 2, cw - 0.5, H - 0.4)},
                                     "Carriage");
        std::vector<TopoDS_Shape> cuts{box(off - cl / 2 - 1, -w - 0.3, H1 - 1, off + cl / 2 + 1, w + 0.3, h + 0.3)};
        const double hd = 0.6 * (H - H1);
        for (double x : {-s.carriageHoleAlong / 2, s.carriageHoleAlong / 2})
            for (double y : {-s.carriageHoleAcross / 2, s.carriageHoleAcross / 2})
                cuts.push_back(cylinder(gp_Pnt(off + x, y, H - hd), gp_Dir(0, 0, 1), s.carriageHoleDiameter / 2, hd + 1));
        carriage = unified(cut(carriage, cuts, "Carriage"));
        char name[96];
        std::snprintf(name, sizeof name, "Carriage for %s mm rail", s.name.c_str());
        placeParts(ctx, {{"", describeRail(p).name, rail}, {".carriage", name, carriage}}, false, "rail");
    }
};

}  // namespace

// ----- Descriptions -----

PartInfo describeBearing(const ParamReader& p) {
    const BearingSize& b = ballBearingIn(p);
    const bool digits = std::all_of(b.name.begin(), b.name.end(), [](char c) { return c >= '0' && c <= '9'; });
    const std::string dims = num(b.bore) + kTimes + num(b.outer) + kTimes + num(b.width);
    return {b.name + (b.flangeDiameter > 0 ? " flanged" : "") + " ball bearing (" + dims + ")", digits ? "ISO 15" : "",
            b.name};
}

PartInfo describeLinearBearing(const ParamReader& p) {
    const LinearBearingSize& s = linearIn(p);
    const std::string dims = num(s.bore) + kTimes + num(s.outer) + kTimes + num(s.length);
    return {"Linear ball bearing for " + s.name + " mm shaft (" + dims + ")", "", dims};
}

PartInfo describeProfile(const ParamReader& p) {
    const ProfileSize& s = profileIn(p);
    const double L = p.length("length", 300, 1, 6000, "Length");
    const std::string section = num(s.width) + kTimes + num(s.height);
    return {"T-slot profile " + section + ", slot " + num(std::round(s.slot)) + ", " + num(L) + " mm", "",
            section + kTimes + num(L)};
}

PartInfo describeStepper(const ParamReader& p) {
    const StepperSize& s = stepperIn(p);
    const double Lb = p.length("bodyLength", s.defaultLength, 15, 200, "Body length");
    return {"Stepper motor, " + s.name + " mm frame, " + num(Lb) + " mm body", "", s.name + kTimes + num(Lb)};
}

PartInfo describeRail(const ParamReader& p) {
    const RailSize& s = railIn(p);
    const double L = p.length("length", 300, 10, 4000, "Rail length");
    return {"Miniature linear rail " + s.name + " mm, " + num(L) + " mm, with carriage", "", s.name + kTimes + num(L)};
}

std::unique_ptr<features::FeatureType> makeBearingFeature() { return std::make_unique<BearingFeature>(); }
std::unique_ptr<features::FeatureType> makeLinearBearingFeature() { return std::make_unique<LinearBearingFeature>(); }
std::unique_ptr<features::FeatureType> makeProfileFeature() { return std::make_unique<ProfileFeature>(); }
std::unique_ptr<features::FeatureType> makeStepperFeature() { return std::make_unique<StepperFeature>(); }
std::unique_ptr<features::FeatureType> makeRailFeature() { return std::make_unique<RailFeature>(); }

// ----- Commands -----

namespace {

using namespace describe;

std::vector<CommandInput> commonInputs(const std::string& what, bool intoHoles = false) {
    std::vector<CommandInput> in = placement(true);
    if (intoHoles) {
        in[0].tooltip = "A flat face to put the " + what + " on, or the round wall of a pocket to drop it into.";
        in.insert(in.begin() + 1, pick("hole", "Hole edge", InputKind::Edge, true,
                                       "A round edge of a pocket: the " + what + " goes into it."));
    }
    in.push_back(pick("points", "More copies", InputKind::Point, true, "Further places for the same " + what + "."));
    in.back().multiple = true;
    in.push_back(flag("flip", "Turn over", false, "Turns the " + what + " over on the face."));
    return in;
}

}  // namespace

features::CommandDescriptor bearingCommand() {
    features::CommandDescriptor d;
    d.id = "parts.bearing";
    d.name = "Ball Bearing";
    d.description = "A deep-groove ball bearing as a solid body. Pick a bearing pocket: the bearing goes in, sized to it. Or pick a flat face to sink it into.";
    d.group = "Parts";
    d.featureType = "part_bearing";
    d.icon = icon(
        R"(<circle class="left" cx="32" cy="32" r="28"/>)"
        R"(<circle class="paper" cx="32" cy="32" r="20"/>)"
        R"(<circle class="accent-left" cx="46.5" cy="38" r="4.6" stroke-width="1.8"/>)"
        R"(<circle class="accent-left" cx="38" cy="46.5" r="4.6" stroke-width="1.8"/>)"
        R"(<circle class="accent-left" cx="26" cy="46.5" r="4.6" stroke-width="1.8"/>)"
        R"(<circle class="accent-left" cx="17.5" cy="38" r="4.6" stroke-width="1.8"/>)"
        R"(<circle class="accent-left" cx="17.5" cy="26" r="4.6" stroke-width="1.8"/>)"
        R"(<circle class="accent-left" cx="26" cy="17.5" r="4.6" stroke-width="1.8"/>)"
        R"(<circle class="accent-left" cx="38" cy="17.5" r="4.6" stroke-width="1.8"/>)"
        R"(<circle class="accent-left" cx="46.5" cy="26" r="4.6" stroke-width="1.8"/>)"
        R"(<circle class="top" cx="32" cy="32" r="10.5"/>)"
        R"(<circle class="hole" cx="32" cy="32" r="5.5"/>)");
    d.inputs = commonInputs("bearing", true);
    std::vector<InputChoice> sizes{{"auto", "Match the pocket"}};
    for (const auto& b : bearingTable()) {
        if (isLinear(b)) continue;
        char label[96];
        std::snprintf(label, sizeof label, "%s (%gx%gx%g)", b.name.c_str(), b.bore, b.outer, b.width);
        sizes.push_back({b.name, label});
    }
    d.inputs.push_back(choice("bearing", "Bearing", "auto", sizes, "Bearing size: bore x outer diameter x width."));
    return d;
}

features::CommandDescriptor linearBearingCommand() {
    features::CommandDescriptor d;
    d.id = "parts.linear_bearing";
    d.name = "Linear Bearing";
    d.description = "A linear ball bearing (a sleeve that slides on a round shaft) as a solid body. Pick a pocket to drop it in, or a flat face.";
    d.group = "Parts";
    d.featureType = "part_linear_bearing";
    d.icon = icon(
        R"(<rect class="accent-left" x="2" y="26" width="20" height="12" rx="2"/>)"
        R"(<path class="left" d="M18 11H46V53H18A8 21 0 0 1 18 11Z"/>)"
        R"(<path class="right" d="M18 41H46V53H18A8 21 0 0 1 11.5 41Z"/>)"
        R"(<ellipse class="top" cx="46" cy="32" rx="8" ry="21"/>)"
        R"(<ellipse class="accent-right" cx="46" cy="32" rx="3.5" ry="6"/>)"
        R"(<rect class="accent-left" x="46" y="26" width="16" height="12" rx="2"/>)");
    d.inputs = commonInputs("bearing", true);
    std::vector<InputChoice> sizes{{"auto", "Match the pocket"}};
    for (const auto& s : linearBearingTable()) {
        char label[96];
        std::snprintf(label, sizeof label, "%s mm shaft (%gx%gx%g)", s.name.c_str(), s.bore, s.outer, s.length);
        sizes.push_back({s.name, label});
    }
    d.inputs.push_back(choice("size", "Size", "auto", sizes, "Shaft diameter: bore x outer diameter x length."));
    return d;
}

features::CommandDescriptor profileCommand() {
    features::CommandDescriptor d;
    d.id = "parts.profile";
    d.name = "T-Slot Profile";
    d.description = "An aluminium T-slot extrusion as a solid body: lying along the picked face or standing on it. "
                    "Drag the arrow to set its length.";
    d.group = "Parts";
    d.featureType = "part_profile";
    d.icon = icon(
        R"(<path class="top" d="M5 19L19 5L59 5L45 19Z"/>)"
        R"(<path class="right" d="M45 19L59 5L59 45L45 59Z"/>)"
        R"(<rect class="left" x="5" y="19" width="40" height="40"/>)"
        R"(<path class="accent-left" d="M20 19H30V25H34V30H16V25H20ZM20 59H30V53H34V48H16V53H20ZM5 34H11V30H16V48H11V44H5ZM45 34H39V30H34V48H39V44H45Z"/>)"
        R"(<circle class="hole" cx="25" cy="39" r="4"/>)");
    d.inputs = commonInputs("profile");
    d.inputs.push_back(choice("size", "Section", "20x20",
                              {{"20x20", "20 x 20, slot 6"}, {"20x40", "20 x 40, slot 6"}, {"30x30", "30 x 30, slot 8"},
                               {"40x40", "40 x 40, slot 8"}},
                              "Cross-section and slot width."));
    d.inputs.push_back(length("length", "Length", 300, 1, 6000, "Cut length of the profile."));
    d.inputs.push_back(choice("orientation", "Orientation", "along",
                              {{"along", "Lying on the face"}, {"up", "Standing on the face"}}, "How the profile lies."));
    d.arrows = {arrow("length", "origin", "x")};
    return d;
}

features::CommandDescriptor stepperCommand() {
    features::CommandDescriptor d;
    d.id = "parts.stepper";
    d.name = "Stepper Motor";
    d.description = "A stepper motor as a solid body. Pick the face it is bolted to: the flange rests on it and the "
                    "shaft goes through.";
    d.group = "Parts";
    d.featureType = "part_stepper";
    d.icon = icon(
        R"(<path class="top" d="M6 27L32 40L58 27L32 14Z"/>)"
        R"(<path class="left" d="M6 27L32 40L32 60L6 47Z"/>)"
        R"(<path class="right" d="M32 40L58 27L58 47L32 60Z"/>)"
        R"(<ellipse class="left" cx="32" cy="27" rx="13" ry="6.5"/>)"
        R"(<path class="accent-round" d="M27.5 6V27A4.5 2 0 0 0 36.5 27V6Z"/>)"
        R"(<ellipse class="accent-top" cx="32" cy="6" rx="4.5" ry="2"/>)"
        R"(<ellipse class="hole" cx="13" cy="27" rx="1.5" ry="1" stroke-width="1.5"/>)"
        R"(<ellipse class="hole" cx="51" cy="27" rx="1.5" ry="1" stroke-width="1.5"/>)");
    d.inputs = commonInputs("motor");
    d.inputs.push_back(choice("frame", "Frame size", "42", {{"42", "42 mm frame"}, {"56", "56 mm frame"}},
                              "Square frame size; sets the hole pattern, pilot and shaft."));
    d.inputs.push_back(length("bodyLength", "Body length", 40, 15, 200, "Length of the motor body without the shaft."));
    CommandInput shaft = length("shaftLength", "Shaft length", 24, 3, 100, "Shaft length from the flange; the stock length when empty.");
    shaft.defaultValue = nullptr;
    shaft.optional = true;
    d.inputs.push_back(shaft);
    d.arrows = {arrow("bodyLength", "origin", "normal")};
    return d;
}

features::CommandDescriptor railCommand() {
    features::CommandDescriptor d;
    d.id = "parts.rail";
    d.name = "Linear Rail";
    d.description = "A miniature linear guide rail with its carriage, lying on the picked face along its x axis.";
    d.group = "Parts";
    d.featureType = "part_rail";
    d.icon = icon(
        R"(<path class="top" d="M8 43.5L18 48.5L62 26.5L52 21.5Z"/>)"
        R"(<path class="left" d="M8 43.5L18 48.5L18 54.5L8 49.5Z"/>)"
        R"(<path class="right" d="M18 48.5L62 26.5L62 32.5L18 54.5Z"/>)"
        R"(<path class="accent-top" d="M14 21.5L34 31.5L56 20.5L36 10.5Z"/>)"
        R"(<path class="accent-left" d="M14 21.5L34 31.5L34 46.5L14 36.5Z"/>)"
        R"(<path class="accent-right" d="M34 31.5L56 20.5L56 35.5L34 46.5Z"/>)");
    d.inputs = commonInputs("rail");
    d.inputs.push_back(choice("size", "Rail width", "12", {{"9", "9 mm"}, {"12", "12 mm"}, {"15", "15 mm"}},
                              "Rail width; sets the carriage and the hole pitch."));
    d.inputs.push_back(length("length", "Rail length", 300, 10, 4000, "Cut length of the rail."));
    d.inputs.push_back(length("carriageOffset", "Carriage position", 0, -2000, 2000,
                              "Where the carriage sits, from the middle of the rail."));
    d.arrows = {arrow("length", "origin", "x"), arrow("carriageOffset", "origin", "x")};
    return d;
}

}  // namespace modeler::generators::parts
