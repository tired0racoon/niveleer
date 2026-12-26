// Multi-body edge/face features, extrude up to an object, construction axes,
// points and planes across curves.
// SPDX-License-Identifier: MIT
#include "modeler/features/model.h"
#include "modeler/sketch/sketch.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace modeler;
using Catch::Approx;
using core::Json;
using features::FeatureHealth;

namespace {

Json box(double x, double y, double z, double w, double d, double h) {
    auto s = [](double v) { return std::to_string(v); };
    return {{"width", s(w)}, {"depth", s(d)}, {"height", s(h)}, {"corner", Json::array({s(x), s(y), s(z)})}};
}

double volumeOf(const features::Model& m, const std::string& id) {
    const kernel::Body* b = m.body(id);
    REQUIRE(b);
    return kernel::massProperties(*b).volume;
}

// Square sketch on XY centred at (cx, cy).
Json squareSketch(double cx, double cy, double half) {
    sketch::Sketch s;
    auto p1 = s.addPoint(cx - half, cy - half), p2 = s.addPoint(cx + half, cy - half),
         p3 = s.addPoint(cx + half, cy + half), p4 = s.addPoint(cx - half, cy + half);
    s.addLine(p1, p2);
    s.addLine(p2, p3);
    s.addLine(p3, p4);
    s.addLine(p4, p1);
    return s.toJson();
}

std::string onlyProfile(const features::Model& m, const std::string& sketchId) {
    const auto* s = m.sketch(sketchId);
    REQUIRE(s);
    REQUIRE(s->shapes.profiles.size() == 1);
    return sketchId + "|" + s->shapes.profiles[0].key;
}

}  // namespace

TEST_CASE("Fillet, chamfer and shell act on several bodies at once", "[features][multi]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    const std::string a = doc.addFeature("box", box(0, 0, 0, 10, 10, 10));
    const std::string b = doc.addFeature("box", box(20, 0, 0, 10, 10, 10));
    features::Model m(doc, reg);
    m.recompute();
    const std::string edge = "f1:xmax|f1:zmax";  // the box faces are named after the feature
    const std::string ea = a + ":xmax|" + a + ":zmax", eb = b + ":xmax|" + b + ":zmax";
    (void)edge;
    const std::string f = doc.addFeature("fillet", {{"edges", Json::array({a + "|" + ea, b + "|" + eb})}, {"radius", "2"}});
    m.recompute();
    REQUIRE(m.status(f).health == FeatureHealth::Ok);
    const double cut = (4 - 3.14159265358979 * 4 / 4) * 10;  // r^2 (1 - pi/4) * length
    CHECK(volumeOf(m, a) == Approx(1000 - cut).epsilon(1e-4));
    CHECK(volumeOf(m, b) == Approx(1000 - cut).epsilon(1e-4));

    // Old documents: bare edge names with the body in params.body.
    doc.removeFeature(f);
    const std::string c = doc.addFeature("chamfer", {{"body", a}, {"edges", Json::array({ea})}, {"distance", "1"}});
    m.recompute();
    REQUIRE(m.status(c).health == FeatureHealth::Ok);
    CHECK(volumeOf(m, a) == Approx(1000 - 0.5 * 10).epsilon(1e-6));
    CHECK(volumeOf(m, b) == Approx(1000));

    const std::string sh = doc.addFeature(
        "shell", {{"faces", Json::array({a + "|" + a + ":zmax", b + "|" + b + ":zmax"})}, {"thickness", "1"}});
    m.recompute();
    REQUIRE(m.status(sh).health == FeatureHealth::Ok);
    CHECK(volumeOf(m, b) == Approx(1000 - 8 * 8 * 9).epsilon(1e-4));
}

TEST_CASE("Extrude up to a face or a body", "[features][extrude]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    const std::string target = doc.addFeature("box", box(-20, -20, 30, 40, 40, 5));
    const std::string sk = doc.addFeature("sketch", {{"plane", "XY"}, {"sketch", squareSketch(0, 0, 5)}});
    features::Model m(doc, reg);
    m.recompute();
    const std::string prof = onlyProfile(m, sk);

    const std::string e1 = doc.addFeature("extrude", {{"profiles", Json::array({prof})},
                                                     {"extent", "to"},
                                                     {"toObject", target + "|" + target + ":zmin"},
                                                     {"distance", "1"},
                                                     {"operation", "new"}});
    m.recompute();
    REQUIRE(m.status(e1).health == FeatureHealth::Ok);
    CHECK(volumeOf(m, e1) == Approx(10 * 10 * 30).epsilon(1e-6));

    // A body as the target: up to its first face in the way.
    doc.setFeatureParams(e1, {{"profiles", Json::array({prof})},
                              {"extent", "to"},
                              {"toObject", target},
                              {"distance", "1"},
                              {"operation", "join"}});
    m.recompute();
    REQUIRE(m.status(e1).health == FeatureHealth::Ok);
    REQUIRE(m.bodies().size() == 1);
    CHECK(volumeOf(m, target) == Approx(40 * 40 * 5 + 10 * 10 * 30).epsilon(1e-6));

    // A face beside the profile: its plane still stops the extrusion.
    doc.setFeatureParams(e1, {{"profiles", Json::array({prof})},
                              {"extent", "to"},
                              {"toObject", target + "|" + target + ":zmax"},
                              {"distance", "1"},
                              {"operation", "new"}});
    m.recompute();
    REQUIRE(m.status(e1).health == FeatureHealth::Ok);
    CHECK(volumeOf(m, e1) == Approx(10 * 10 * 35).epsilon(1e-6));
}

TEST_CASE("Construction axes, points and planes across curves", "[features][construction]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    const std::string cyl = doc.addFeature(
        "cylinder", {{"radius", "5"}, {"height", "10"}, {"center", Json::array({"30", "0", "0"})}, {"axis", Json::array({"0", "0", "1"})}});
    features::Model m(doc, reg);
    m.recompute();
    const kernel::Body* cb = m.body(cyl);
    REQUIRE(cb);
    std::string side;
    for (const auto& n : kernel::faceNames(*cb))
        if (!kernel::planeOfFace(*cb, n)) side = n;
    REQUIRE(!side.empty());

    // Axis of the round face, used by a circular pattern.
    const std::string ax = doc.addFeature("construction_axis", {{"ref", cyl + "|" + side}});
    const std::string zAxis = doc.addFeature("construction_axis", {{"ref", "XZ"}, {"ref2", "YZ"}});
    const std::string boxId = doc.addFeature("box", box(40, -2, 0, 4, 4, 4));
    const std::string pat = doc.addFeature(
        "pattern_circ", {{"bodies", Json::array({boxId})}, {"axis", ax}, {"count", "4"}, {"angle", "360 deg"}});
    m.recompute();
    REQUIRE(m.status(ax).health == FeatureHealth::Ok);
    REQUIRE(m.status(zAxis).health == FeatureHealth::Ok);
    REQUIRE(m.status(pat).health == FeatureHealth::Ok);
    REQUIRE(m.axes().size() == 2);
    CHECK(m.axes()[0].origin.x == Approx(30));
    CHECK(std::abs(m.axes()[0].direction.z) == Approx(1));
    CHECK(std::abs(m.axes()[1].direction.z) == Approx(1));
    CHECK(std::abs(m.axes()[1].origin.x) < 1e-9);
    CHECK(m.bodies().size() == 5);  // cylinder + 4 boxes

    // Point at the centre of the top circle; a hole drilled there.
    std::string topEdge;
    for (const auto& e : kernel::edgeNames(*m.body(cyl)))
        if (auto p = kernel::pointOfShape(kernel::findByName(*m.body(cyl), e)); p && p->z > 9.9) topEdge = e;
    REQUIRE(!topEdge.empty());
    const std::string pt = doc.addFeature("construction_point", {{"ref", cyl + "|" + topEdge}});
    const std::string hole = doc.addFeature("hole", {{"centerRef", pt},
                                                     {"center", Json::array({"0", "0", "0"})},
                                                     {"direction", Json::array({"0", "0", "-1"})},
                                                     {"diameter", "2"},
                                                     {"depth", "4"},
                                                     {"operation", "cut"}});
    m.recompute();
    REQUIRE(m.status(pt).health == FeatureHealth::Ok);
    REQUIRE(m.status(hole).health == FeatureHealth::Ok);
    CHECK(m.points().at(0).position.x == Approx(30));
    CHECK(m.points().at(0).position.z == Approx(10));
    CHECK(volumeOf(m, cyl) == Approx(3.14159265358979 * (25 * 10 - 1 * 4)).epsilon(1e-4));

    // A plane across a sketch line, halfway along it.
    sketch::Sketch s;
    s.addLine(s.addPoint(0, 0), s.addPoint(0, 20));
    const std::string sk = doc.addFeature("sketch", {{"plane", "XY"}, {"sketch", s.toJson()}});
    const std::string pl = doc.addFeature("construction_plane", {{"plane", sk + "|l1"}, {"position", "0.5"}, {"offset", "0"}});
    m.recompute();
    REQUIRE(m.status(pl).health == FeatureHealth::Ok);
    const auto& frame = m.planes().at(0).frame;
    CHECK(frame.origin.y == Approx(10));
    CHECK(std::abs(frame.normal.y) == Approx(1));
}

TEST_CASE("a plane on a round face lies across its axis, through the middle of the face", "[construction]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    const std::string cyl = doc.addFeature(
        "cylinder", {{"radius", "10"}, {"height", "30"}, {"center", Json::array({"0", "0", "0"})}, {"axis", Json::array({"0", "0", "1"})}});
    features::Model m(doc, reg);
    m.recompute();
    std::string side;
    for (const auto& n : kernel::faceNames(*m.body(cyl)))
        if (!kernel::planeOfFace(*m.body(cyl), n)) side = n;
    REQUIRE(!side.empty());
    const std::string pl = doc.addFeature("construction_plane", {{"plane", cyl + "|" + side}, {"offset", "5"}});
    m.recompute();
    REQUIRE(m.status(pl).health == FeatureHealth::Ok);
    const auto& f = m.planes().at(0).frame;
    CHECK(f.normal.z == Approx(1));
    CHECK(f.origin.z == Approx(20));  // the middle (15) plus the offset
    CHECK(f.origin.x == Approx(0).margin(1e-9));
}
