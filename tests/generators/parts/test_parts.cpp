// Purchased parts: every size builds a valid solid, sizes follow the tables,
// seating on a face, copies, and the bill-of-materials description.
// SPDX-License-Identifier: MIT
#include "modeler/generators/parts.h"
#include "modeler/generators/shapes.h"

#include "../joints/test_helpers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <numbers>
#include <set>

using namespace modeler;
using Catch::Approx;
using core::Json;
using gentest::boxParams;
namespace parts = generators::parts;

namespace {

constexpr double pi = std::numbers::pi;
const std::string kX = "\xC3\x97";

features::FeatureRegistry registry() {
    auto reg = features::FeatureRegistry::withBuiltins();
    parts::registerPartFeatures(reg);
    return reg;
}

struct Box3 {
    double dx, dy, dz;
    kernel::Vec3 lo, hi;
};

Box3 bounds(const kernel::Body& b) {
    const auto [lo, hi] = kernel::boundingBox(b);
    return {hi.x - lo.x, hi.y - lo.y, hi.z - lo.z, lo, hi};
}

// Builds one feature in an empty document and checks it made valid solids.
struct Built {
    features::FeatureRegistry reg = registry();
    core::Document doc;
    std::unique_ptr<features::Model> model;
    std::string id;

    Built(const std::string& type, const Json& params) {
        id = doc.addFeature(type, params);
        model = std::make_unique<features::Model>(doc, reg);
        gentest::requireOk(*model, id);
    }
    const kernel::Body& body(const std::string& suffix = "") const { return gentest::body(*model, id + suffix); }
};

void requireSolid(const kernel::Body& b) {
    INFO("body " << b.id << " (" << b.name << ")");
    CHECK(kernel::isValid(b));
    CHECK(kernel::massProperties(b).volume > 0);
}

}  // namespace

TEST_CASE("Every screw, nut, washer and insert size builds a valid solid", "[parts][fasteners]") {
    for (const auto& s : parts::screwTable()) {
        for (const char* head : {"socket", "button", "countersunk", "hex"}) {
            const auto lengths = parts::screwLengths(s.name, head);
            if (std::string(head) == "button" && s.buttonHead <= 0) continue;
            if (std::string(head) == "countersunk" && s.csinkHead <= 0) continue;
            REQUIRE_FALSE(lengths.empty());
            const double L = lengths[lengths.size() / 2];
            INFO(s.name << " " << head << " x " << L);
            Built b("part_screw", {{"size", s.name}, {"head", head}, {"length", std::to_string(L) + " mm"}});
            requireSolid(b.body());
            const Box3 bb = bounds(b.body());
            const double headH = std::string(head) == "socket" ? s.socketHeadH
                               : std::string(head) == "button" ? s.buttonHeadH
                               : std::string(head) == "hex"    ? s.hexHeadH
                                                               : 0;
            CHECK(bb.dz == Approx(L + headH).margin(1e-4));
            CHECK(bb.lo.z == Approx(0).margin(1e-6));  // standing on the XY plane
        }
        for (const char* style : {"hex", "thin", "nyloc"}) {
            if (std::string(style) == "nyloc" && s.nylocH <= 0) continue;
            INFO(s.name << " nut " << style);
            Built b("part_nut", {{"size", s.name}, {"style", style}});
            requireSolid(b.body());
            const double h = std::string(style) == "hex" ? s.nutH : std::string(style) == "thin" ? s.thinNutH : s.nylocH;
            CHECK(bounds(b.body()).dz == Approx(h).margin(1e-4));
        }
        Built w("part_washer", {{"size", s.name}});
        requireSolid(w.body());
        const double ro = s.washerOuter / 2, ri = s.washerInner / 2;
        CHECK(kernel::massProperties(w.body()).volume == Approx(pi * (ro * ro - ri * ri) * s.washerT).epsilon(1e-6));
    }
    for (const auto& s : parts::insertTable()) {
        Built b("part_insert", {{"size", s.name}});
        requireSolid(b.body());
        const Box3 bb = bounds(b.body());
        CHECK(bb.dz == Approx(s.length).margin(1e-4));
        CHECK(bb.dx == Approx(s.outer).margin(0.05));
    }
}

TEST_CASE("Socket head screw matches ISO 4762 and seats on a face", "[parts][screw]") {
    const auto reg = registry();
    core::Document doc;
    const std::string plate = doc.addFeature("box", boxParams(-20, -20, 0, 40, 40, 10));
    const std::string f = doc.addFeature("part_screw", {{"face", plate + "|" + plate + ":zmax"},
                                                        {"size", "M3"}, {"length", "10 mm"}});
    features::Model m(doc, reg);
    gentest::requireOk(m, f);
    const auto& screw = gentest::body(m, f);
    CHECK(screw.name == "M3" + kX + "10 socket head cap screw");
    const Box3 bb = bounds(screw);
    CHECK(bb.dx == Approx(5.5).margin(1e-3));
    CHECK(bb.lo.z == Approx(0).margin(1e-4));   // the 10 mm shank fills the 10 mm plate
    CHECK(bb.hi.z == Approx(13).margin(1e-4));  // head height 3
    // Volume: shank + head minus the hex socket and the small chamfers.
    const double hexArea = std::sqrt(3.0) / 2 * 2.5 * 2.5;
    const double v = pi * 1.5 * 1.5 * 10 + pi * 2.75 * 2.75 * 3 - hexArea * 1.3;
    CHECK(kernel::massProperties(screw).volume == Approx(v).epsilon(0.02));
    // A stock length gives no warning; an odd one does.
    CHECK(m.status(f).health == features::FeatureHealth::Ok);
    doc.setFeatureParams(f, {{"face", plate + "|" + plate + ":zmax"}, {"size", "M3"}, {"length", "11 mm"}});
    gentest::requireOk(m, f);
    CHECK(m.status(f).health == features::FeatureHealth::Warning);
}

TEST_CASE("Countersunk head lies flush and short screws are refused", "[parts][screw]") {
    Built b("part_screw", {{"size", "M4"}, {"head", "countersunk"}, {"length", "12 mm"}});
    const Box3 bb = bounds(b.body());
    CHECK(bb.dz == Approx(12).margin(1e-4));
    CHECK(bb.dx == Approx(8.96).margin(1e-3));
    auto reg = registry();
    core::Document doc;
    const std::string bad = doc.addFeature("part_screw", {{"size", "M2"}, {"head", "button"}});
    const std::string shortOne = doc.addFeature("part_screw", {{"size", "M8"}, {"head", "countersunk"}, {"length", "3 mm"}});
    features::Model m(doc, reg);
    gentest::requireError(m, bad);
    gentest::requireError(m, shortOne);
}

TEST_CASE("Bearings follow the shared bearing table", "[parts][bearing]") {
    for (const auto& t : generators::bearingTable()) {
        if (t.name.rfind("LM", 0) == 0) continue;
        INFO(t.name);
        Built b("part_bearing", {{"bearing", t.name}});
        requireSolid(b.body());
        const Box3 bb = bounds(b.body());
        CHECK(bb.dz == Approx(t.width).margin(1e-4));
        CHECK(bb.dx == Approx(t.flangeDiameter > 0 ? t.flangeDiameter : t.outer).margin(1e-3));
    }
    // Sunk into the face, like the bearing pocket made at the same point.
    const auto reg = registry();
    core::Document doc;
    const std::string plate = doc.addFeature("box", boxParams(-20, -20, 0, 40, 40, 10));
    const std::string f = doc.addFeature("part_bearing", {{"face", plate + "|" + plate + ":zmax"}, {"bearing", "608"}});
    features::Model m(doc, reg);
    gentest::requireOk(m, f);
    const Box3 bb = bounds(gentest::body(m, f));
    CHECK(bb.lo.z == Approx(3).margin(1e-4));
    CHECK(bb.hi.z == Approx(10).margin(1e-4));

    REQUIRE(parts::linearBearingTable().size() >= 3);
    for (const auto& s : parts::linearBearingTable()) {
        Built lb("part_linear_bearing", {{"size", s.name}});
        requireSolid(lb.body());
        const Box3 l = bounds(lb.body());
        CHECK(l.dz == Approx(s.length).margin(1e-4));
        CHECK(l.dx == Approx(s.outer).margin(1e-3));
    }
}

TEST_CASE("T-slot profiles: sections, length and orientation", "[parts][profile]") {
    for (const auto& s : parts::profileTable()) {
        INFO(s.name);
        Built b("part_profile", {{"size", s.name}, {"length", "100 mm"}});
        requireSolid(b.body());
        CHECK(kernel::separateSolids(b.body(), "x").size() == 1);
        const Box3 bb = bounds(b.body());
        CHECK(bb.dx == Approx(100).margin(1e-4));
        CHECK(bb.dy == Approx(s.height).margin(1e-4));
        CHECK(bb.dz == Approx(s.width).margin(1e-4));
        // Slots and the bore take a fair share of the section, not all of it.
        const double fill = kernel::massProperties(b.body()).volume / (s.width * s.height * 100);
        CHECK(fill > 0.4);
        CHECK(fill < 0.85);
    }
    Built up("part_profile", {{"size", "20x20"}, {"length", "250 mm"}, {"orientation", "up"}});
    CHECK(bounds(up.body()).dz == Approx(250).margin(1e-4));
}

TEST_CASE("Stepper motors: frame, hole pattern and shaft", "[parts][motor]") {
    for (const auto& s : parts::stepperTable()) {
        INFO(s.name);
        Built b("part_stepper", {{"frame", s.name}});
        requireSolid(b.body());
        const Box3 bb = bounds(b.body());
        CHECK(bb.dx == Approx(s.frame).margin(1e-3));
        // Standing on its body with the shaft up.
        CHECK(bb.dz == Approx(s.defaultLength + s.shaftLength).margin(1e-3));
        CHECK(bb.lo.z == Approx(0).margin(1e-6));
    }
    Built longer("part_stepper", {{"frame", "42"}, {"bodyLength", "60 mm"}, {"shaftLength", "30 mm"}});
    CHECK(bounds(longer.body()).dz == Approx(90).margin(1e-3));
}

TEST_CASE("Linear rail with its carriage", "[parts][rail]") {
    for (const auto& s : parts::railTable()) {
        INFO(s.name);
        Built b("part_rail", {{"size", s.name}, {"length", "200 mm"}, {"carriageOffset", "30 mm"}});
        const auto& rail = b.body();
        const auto& carriage = b.body(".carriage");
        requireSolid(rail);
        requireSolid(carriage);
        const Box3 r = bounds(rail), c = bounds(carriage);
        CHECK(r.dx == Approx(200).margin(1e-4));
        CHECK(r.dy == Approx(s.width).margin(1e-4));
        CHECK(r.dz == Approx(s.height).margin(1e-4));
        CHECK(c.hi.z == Approx(s.totalHeight).margin(1e-4));
        CHECK(c.dx == Approx(s.carriageLength).margin(1e-4));
        CHECK((c.lo.x + c.hi.x) / 2 == Approx(30).margin(1e-4));
        CHECK_FALSE(kernel::interferes(rail, carriage));
    }
    auto reg = registry();
    core::Document doc;
    const std::string off = doc.addFeature("part_rail", {{"length", "60 mm"}, {"carriageOffset", "40 mm"}});
    features::Model m(doc, reg);
    gentest::requireError(m, off);
}

TEST_CASE("Copies at more points are separate bodies with the same name", "[parts][copies]") {
    Built b("part_nut", {{"size", "M4"},
                         {"points", Json::array({Json::array({20, 0, 0}), Json::array({40, 0, 0})})}});
    CHECK(b.model->bodies().size() == 3);
    CHECK(b.body(".2").name == "M4 hex nut");
    CHECK(b.body(".3").name == "M4 hex nut");
    CHECK(bounds(b.body(".3")).lo.x > 30);
}

TEST_CASE("describe() gives the bill-of-materials line", "[parts][bom]") {
    auto screw = parts::describe("part_screw", {{"size", "M3"}, {"length", "10 mm"}});
    REQUIRE(screw);
    CHECK(screw->name == "M3" + kX + "10 socket head cap screw");
    CHECK(screw->standard == "ISO 4762");
    CHECK(screw->size == "M3" + kX + "10");
    CHECK(screw->quantity == 1);

    auto nuts = parts::describe("part_nut", {{"size", "M5"}, {"style", "nyloc"},
                                             {"points", Json::array({Json::array({1, 2, 3}), Json::array({4, 5, 6})})}});
    REQUIRE(nuts);
    CHECK(nuts->standard == "ISO 10511");
    CHECK(nuts->quantity == 3);

    auto profile = parts::describe("part_profile", {{"size", "20x40"}, {"length", 500}});
    REQUIRE(profile);
    CHECK(profile->size == "20" + kX + "40" + kX + "500");

    auto bearing = parts::describe("part_bearing", Json::object());
    REQUIRE(bearing);
    CHECK(bearing->size == "608");
    CHECK(bearing->standard == "ISO 15");

    CHECK(parts::describe("part_washer", {{"size", "M8"}})->standard == "ISO 7089");
    CHECK(parts::describe("part_stepper", {{"frame", "56"}})->size == "56" + kX + "56");
    CHECK(parts::describe("part_rail", {{"size", "9"}, {"length", "400 mm"}})->size == "9" + kX + "400");
    CHECK(parts::describe("part_insert", Json::object())->name.find("heat-set insert") != std::string::npos);
    CHECK(parts::describe("part_linear_bearing", Json::object())->name.find("8 mm shaft") != std::string::npos);
    // Expressions that need document parameters fall back to the default.
    CHECK(parts::describe("part_screw", {{"length", "L + 2"}})->size == "M3" + kX + "10");

    CHECK_FALSE(parts::describe("box", Json::object()));
    CHECK_FALSE(parts::describe("part_screw", {{"size", "M99"}}));
    CHECK(parts::isPartType("part_rail"));
    CHECK_FALSE(parts::isPartType("bearing_pocket"));
}

TEST_CASE("Every part type has a command and the body name matches describe()", "[parts][commands]") {
    const auto reg = registry();
    std::set<std::string> described;
    for (const auto& c : parts::partCommands()) {
        INFO(c.id);
        CHECK(reg.find(c.featureType));
        CHECK(parts::isPartType(c.featureType));
        CHECK(c.group == "Parts");
        CHECK_FALSE(c.icon.empty());
        described.insert(c.featureType);
        // The descriptor defaults build a part whose name is the BOM name.
        Json params = Json::object();
        for (const auto& in : c.inputs)
            if (!in.defaultValue.is_null()) params[in.key] = in.defaultValue;
        Built b(c.featureType, params);
        CHECK(b.body().name == parts::describe(c.featureType, params)->name);
    }
    features::FeatureRegistry only;
    parts::registerPartFeatures(only);
    for (const auto& t : only.types()) {
        INFO(t);
        CHECK(described.count(t));
        CHECK(parts::isPartType(t));
    }
}

// ----- Dropping parts into holes -----

#include "modeler/generators/fasteners.h"
#include "modeler/generators/shapes.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <TopoDS.hxx>

namespace {

features::FeatureRegistry holeRegistry() {
    auto reg = registry();
    generators::registerFastenerFeatures(reg);
    generators::registerShapeFeatures(reg);
    return reg;
}

// "<body>|<face>" of the round wall of the body nearest `radius`.
std::string wallRef(const kernel::Body& b, double radius) {
    std::string best;
    double err = 1e9;
    for (const auto& n : kernel::faceNames(b)) {
        const TopoDS_Shape s = kernel::findByName(b, n);
        if (s.IsNull() || s.ShapeType() != TopAbs_FACE) continue;
        BRepAdaptor_Surface surf(TopoDS::Face(s));
        if (surf.GetType() != GeomAbs_Cylinder) continue;
        const double e = std::abs(surf.Cylinder().Radius() - radius);
        if (e < err) err = e, best = b.id + "|" + n;
    }
    return best;
}

// "<body>|<edge>" of a round edge of the body nearest `radius` at height z.
std::string circleRef(const kernel::Body& b, double radius, double z) {
    for (const auto& n : kernel::edgeNames(b)) {
        const TopoDS_Shape s = kernel::findByName(b, n);
        if (s.IsNull() || s.ShapeType() != TopAbs_EDGE) continue;
        BRepAdaptor_Curve c(TopoDS::Edge(s));
        if (c.GetType() == GeomAbs_Circle && std::abs(c.Circle().Radius() - radius) < 0.3 &&
            std::abs(c.Circle().Location().Z() - z) < 1e-4)
            return b.id + "|" + n;
    }
    return {};
}

struct Plate {
    features::FeatureRegistry reg = holeRegistry();
    core::Document doc;
    std::unique_ptr<features::Model> model;
    std::string plate;

    // A 30 x 30 x 10 plate with the hole feature at the centre of its top.
    Plate(const std::string& holeType, Json holeParams) {
        plate = doc.addFeature("box", boxParams(0, 0, 0, 30, 30, 10));
        holeParams["face"] = plate + "|" + plate + ":zmax";
        const std::string h = doc.addFeature(holeType, holeParams);
        model = std::make_unique<features::Model>(doc, reg);
        gentest::requireOk(*model, h);
    }
    const kernel::Body& body() const { return gentest::body(*model, plate); }
    Box3 add(const std::string& type, const Json& params, std::string* name = nullptr) {
        const std::string f = doc.addFeature(type, params);
        gentest::requireOk(*model, f);
        if (name) *name = gentest::body(*model, f).name;
        requireSolid(gentest::body(*model, f));
        return bounds(gentest::body(*model, f));
    }
};

}  // namespace

TEST_CASE("A screw picked into a counterbored hole sits on the counterbore floor, sized to the hole", "[parts][holes]") {
    Plate p("bolt_hole", {{"size", "M4"}, {"head", "counterbore"}});
    std::string name;
    const Box3 bb = p.add("part_screw", {{"face", wallRef(p.body(), 2.0)}, {"length", "12 mm"}}, &name);
    CHECK(name == "M4" + kX + "12 socket head cap screw");
    const auto m4 = parts::findScrew("M4");
    const double cbDepth = 4 + 0.2;  // ISO 4762 head height + clearance (the bolt hole default)
    CHECK(bb.hi.z == Approx(10 - cbDepth + m4->socketHeadH).margin(1e-3));
    CHECK(bb.lo.z == Approx(10 - cbDepth - 12).margin(1e-3));
    CHECK((bb.lo.x + bb.hi.x) / 2 == Approx(15).margin(1e-3));
    CHECK((bb.lo.y + bb.hi.y) / 2 == Approx(15).margin(1e-3));
    CHECK_FALSE(kernel::interferes(p.body(), gentest::body(*p.model, p.doc.features().back().id)));

    // The round edge of the counterbore at the top face works the same.
    const std::string edge = circleRef(p.body(), 3.7, 10);
    REQUIRE_FALSE(edge.empty());
    const Box3 byEdge = p.add("part_screw", {{"hole", edge}, {"length", "12 mm"}});
    CHECK(byEdge.hi.z == Approx(bb.hi.z).margin(1e-3));

    // A countersunk screw in a countersunk hole lies flush.
    Plate q("bolt_hole", {{"size", "M4"}, {"head", "countersink"}});
    const Box3 cs = q.add("part_screw", {{"face", wallRef(q.body(), 2.0)}, {"head", "countersunk"}, {"length", "12 mm"}});
    CHECK(cs.hi.z == Approx(10).margin(1e-3));
}

TEST_CASE("An insert goes flush into an insert hole, a nut into its trap, a bearing into its pocket", "[parts][holes]") {
    Plate ins("insert_hole", {{"size", "M3"}});
    std::string name;
    const Box3 i = ins.add("part_insert", {{"face", wallRef(ins.body(), 2.0)}}, &name);
    CHECK(name.find("M3") == 0);
    CHECK(i.hi.z == Approx(10).margin(1e-3));
    CHECK(i.dz == Approx(5.7).margin(1e-3));

    Plate trap("nut_trap", {{"size", "M3"}});
    const Box3 n = trap.add("part_nut", {{"face", wallRef(trap.body(), 1.7)}}, &name);
    CHECK(name == "M3 hex nut");
    const double floor = 10 - (2.4 + 2 * 0.2);
    CHECK(n.lo.z == Approx(floor).margin(1e-3));
    CHECK(n.hi.z == Approx(floor + 2.4).margin(1e-3));

    Plate pocket("bearing_pocket", {{"bearing", "608"}});
    const Box3 b = pocket.add("part_bearing", {{"face", wallRef(pocket.body(), 11)}}, &name);
    CHECK(name.find("608") == 0);
    CHECK(b.lo.z == Approx(3).margin(1e-3));
    CHECK(b.hi.z == Approx(10).margin(1e-3));
    CHECK(b.dx == Approx(22).margin(1e-3));

    // Parts that only stand on faces refuse a hole; describe() and prefill follow the hole.
    const std::string bad = pocket.doc.addFeature("part_profile", {{"face", wallRef(pocket.body(), 11)}});
    gentest::requireError(*pocket.model, bad);
    const Json params = {{"face", wallRef(trap.body(), 1.7)}};
    CHECK(parts::describe("part_washer", params, trap.model->current())->size == "M3");
    const Json filled = parts::prefill("part_nut", {{"face", wallRef(trap.body(), 1.7)}, {"size", "auto"}}, trap.model->current());
    CHECK(filled["size"] == "M3");
    CHECK(filled["position"][2].get<double>() == Approx(floor).margin(1e-3));
    CHECK(parts::prefill("part_nut", {{"size", "M5"}}, trap.model->current())["size"] == "M5");
}

TEST_CASE("Timing pulleys and corner brackets", "[parts][pulley][bracket]") {
    Built p20("part_pulley", {{"teeth", "20"}, {"bore", "8"}});
    requireSolid(p20.body());
    CHECK(bounds(p20.body()).dz == Approx(16).margin(1e-4));
    CHECK(bounds(p20.body()).dx == Approx(16).margin(1e-3));
    Built p16("part_pulley", {{"teeth", "16"}});
    requireSolid(p16.body());
    CHECK(parts::describe("part_pulley", {{"teeth", "16"}})->size == "16T" + kX + "5");
    auto reg = registry();
    core::Document doc;
    const std::string bad = doc.addFeature("part_pulley", {{"teeth", "16"}, {"bore", "8"}});
    features::Model m(doc, reg);
    gentest::requireError(m, bad);

    for (const char* s : {"20", "30", "40"}) {
        Built b("part_corner_bracket", {{"size", s}});
        requireSolid(b.body());
        const double L = std::stod(s);
        const Box3 bb = bounds(b.body());
        CHECK(bb.dx == Approx(L).margin(1e-4));
        CHECK(bb.dy == Approx(L).margin(1e-4));
        CHECK(bb.dz == Approx(L).margin(1e-4));
        CHECK(kernel::separateSolids(b.body(), "x").size() == 1);
    }
    CHECK(parts::describe("part_corner_bracket", Json::object())->name == "Corner bracket for 20 mm T-slot profile");
}
