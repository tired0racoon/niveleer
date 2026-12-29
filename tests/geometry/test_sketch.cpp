// Sketch solver, profiles and the sketch-based / body-modifying features.
// SPDX-License-Identifier: MIT
#include "modeler/features/model.h"
#include <TopExp_Explorer.hxx>
#include <TopoDS_Shape.hxx>
#include "modeler/sketch/sketch.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <numbers>

using namespace modeler;
using Catch::Approx;
using core::Json;
using features::FeatureHealth;

namespace {

constexpr double pi = std::numbers::pi;

sketch::Constraint K(std::string type, std::vector<std::string> refs, std::string value = {}) {
    sketch::Constraint k;
    k.type = std::move(type);
    k.refs = std::move(refs);
    k.value = std::move(value);
    return k;
}

void evalPlain(sketch::Sketch& s) {
    sketch::evaluateDimensions(s, [](const sketch::Constraint& k, std::string&) -> std::optional<double> {
        const double v = std::stod(k.value);
        return k.type == "angle" ? v * pi / 180 : v;
    });
}

// A rough rectangle with corners joined; returns the line ids.
std::vector<std::string> roughRectangle(sketch::Sketch& s, double w, double h) {
    auto p1 = s.addPoint(0.3, -0.2), p2 = s.addPoint(w + 0.5, 0.4), p3 = s.addPoint(w - 0.3, h + 0.6),
         p4 = s.addPoint(-0.4, h - 0.3);
    std::vector<std::string> l{s.addLine(p1, p2), s.addLine(p2, p3), s.addLine(p3, p4), s.addLine(p4, p1)};
    return l;
}

double totalVolume(const features::Model& m) {
    double v = 0;
    for (const auto& b : m.bodies()) v += kernel::massProperties(b).volume;
    return v;
}

// Document with a rectangle w x h on a plane, fully constrained at the origin.
Json rectangleSketch(double w, double h, double x0 = 0, double y0 = 0) {
    sketch::Sketch s;
    auto l = roughRectangle(s, w, h);
    s.addConstraint(K("horizontal", {l[0]}));
    s.addConstraint(K("vertical", {l[1]}));
    s.addConstraint(K("horizontal", {l[2]}));
    s.addConstraint(K("vertical", {l[3]}));
    s.addConstraint(K("length", {l[0]}, std::to_string(w)));
    s.addConstraint(K("length", {l[1]}, std::to_string(h)));
    sketch::Constraint fix = K("fix", {s.curve(l[0])->a});
    fix.x = x0, fix.y = y0;
    s.addConstraint(fix);
    return s.toJson();
}

}  // namespace

TEST_CASE("Solver closes a rectangle and counts degrees of freedom", "[sketch]") {
    sketch::Sketch s;
    auto l = roughRectangle(s, 40, 20);
    // Corners as separate points joined by coincident constraints.
    auto res0 = sketch::solve(s);
    CHECK(res0.converged);
    CHECK(res0.degreesOfFreedom == 8);  // four free points

    s.addConstraint(K("horizontal", {l[0]}));
    s.addConstraint(K("vertical", {l[1]}));
    s.addConstraint(K("horizontal", {l[2]}));
    s.addConstraint(K("vertical", {l[3]}));
    auto res1 = sketch::solve(s);
    CHECK(res1.converged);
    CHECK(res1.degreesOfFreedom == 4);  // position (2) + width + height

    s.addConstraint(K("length", {l[0]}, "40"));
    s.addConstraint(K("length", {l[1]}, "20"));
    sketch::Constraint fix = K("fix", {s.curve(l[0])->a});
    s.addConstraint(fix);
    evalPlain(s);
    auto res2 = sketch::solve(s);
    REQUIRE(res2.converged);
    CHECK(res2.degreesOfFreedom == 0);
    CHECK(res2.freeItems.empty());
    const auto* a = s.point(s.curve(l[0])->a);
    const auto* c = s.point(s.curve(l[1])->b);
    CHECK(std::abs(c->x - a->x) == Approx(40).margin(1e-6));
    CHECK(std::abs(c->y - a->y) == Approx(20).margin(1e-6));
}

TEST_CASE("Solver handles circles, tangency, angles and symmetry", "[sketch]") {
    sketch::Sketch s;
    auto o = s.addPoint(0, 0);
    auto c = s.addCircle(o, 8);
    auto p = s.addPoint(-20, 11), q = s.addPoint(20, 9);
    auto l = s.addLine(p, q);
    sketch::Constraint fix = K("fix", {o});
    s.addConstraint(fix);
    s.addConstraint(K("diameter", {c}, "30"));
    s.addConstraint(K("tangent", {l, c}));
    s.addConstraint(K("horizontal", {l}));
    evalPlain(s);
    auto r = sketch::solve(s);
    REQUIRE(r.converged);
    CHECK(s.curve(c)->r == Approx(15).margin(1e-6));
    CHECK(s.point(p)->y == Approx(15).margin(1e-6));  // tangent on top, where it started

    // Angle between two lines.
    sketch::Sketch t;
    auto a0 = t.addPoint(0, 0), a1 = t.addPoint(10, 0.5), b1 = t.addPoint(6, 7);
    auto la = t.addLine(a0, a1), lb = t.addLine(a0, b1);
    t.addConstraint(K("horizontal", {la}));
    t.addConstraint(K("angle", {la, lb}, "30"));
    evalPlain(t);
    REQUIRE(sketch::solve(t).converged);
    const double ang = std::atan2(t.point(b1)->y - t.point(a0)->y, t.point(b1)->x - t.point(a0)->x);
    CHECK(ang == Approx(pi / 6).margin(1e-6));

    // Symmetric points about a vertical line.
    sketch::Sketch u;
    auto m0 = u.addPoint(0, -5), m1 = u.addPoint(0.3, 5);
    auto axis = u.addLine(m0, m1);
    auto s1 = u.addPoint(-7, 2), s2 = u.addPoint(6, 3);
    u.addConstraint(K("vertical", {axis}));
    u.addConstraint(K("symmetric", {s1, s2, axis}));
    REQUIRE(sketch::solve(u).converged);
    CHECK(u.point(s1)->y == Approx(u.point(s2)->y).margin(1e-6));
    CHECK((u.point(s1)->x + u.point(s2)->x) / 2 == Approx(u.point(m0)->x).margin(1e-6));
}

TEST_CASE("Conflicting constraints are reported", "[sketch]") {
    sketch::Sketch s;
    auto a = s.addPoint(0, 0), b = s.addPoint(10, 0);
    auto l = s.addLine(a, b);
    s.addConstraint(K("length", {l}, "10"));
    s.addConstraint(K("hdistance", {a, b}, "20"));
    s.addConstraint(K("horizontal", {l}));
    evalPlain(s);
    auto r = sketch::solve(s);
    CHECK_FALSE(r.converged);
    CHECK_FALSE(r.failing.empty());
}

TEST_CASE("Profiles: nested circle makes a ring and a disk", "[sketch]") {
    sketch::Sketch s;
    roughRectangle(s, 40, 20);
    auto o = s.addPoint(20, 10);
    s.addCircle(o, 5);
    auto shapes = sketch::buildShapes(s, kernel::Frame{});
    REQUIRE(shapes.profiles.size() == 2);
    double areas = 0;
    bool ring = false;
    for (const auto& p : shapes.profiles) {
        kernel::Body b;
        b.shape = p.face;
        b.faceNames = {"x"};
        areas += kernel::massProperties(b).area;
        if (p.key.find("c1") != std::string::npos && p.key.find("l1") != std::string::npos) ring = true;
    }
    CHECK(ring);
    // Rough rectangle area (not exactly 800) is the sum of both regions.
    CHECK(areas > 700);

    // Sketch JSON round trip keeps ids and continues numbering.
    sketch::Sketch back = sketch::Sketch::fromJson(s.toJson());
    CHECK(back.toJson() == s.toJson());
    CHECK(back.addPoint(0, 0) == "p6");
}

TEST_CASE("Sketch + extrude + revolve + shell build parametric solids", "[features][sketch]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    doc.setParameter({"w", "40 mm", core::ValueKind::Length, ""});
    Json sk = rectangleSketch(40, 20);
    sk["constraints"][4]["value"] = "w";  // width driven by a parameter
    const std::string s1 = doc.addFeature("sketch", {{"plane", "XY"}, {"sketch", sk}});
    features::Model m(doc, reg);
    m.recompute();
    REQUIRE(m.status(s1).health == FeatureHealth::Ok);
    REQUIRE(m.sketches().size() == 1);
    REQUIRE(m.sketches()[0].shapes.profiles.size() == 1);
    CHECK(m.sketches()[0].solve.degreesOfFreedom == 0);
    const std::string key = m.sketches()[0].shapes.profiles[0].key;
    CHECK(key == "l1,l2,l3,l4");

    const std::string e1 = doc.addFeature("extrude", {{"profiles", Json::array({s1 + "|" + key})},
                                                     {"distance", "10 mm"},
                                                     {"operation", "new"}});
    m.recompute();
    REQUIRE(m.status(e1).health == FeatureHealth::Ok);
    REQUIRE(m.bodies().size() == 1);
    CHECK(kernel::massProperties(m.bodies()[0]).volume == Approx(40 * 20 * 10).epsilon(1e-6));
    // Faces are named after the sketch curves.
    const auto& names = m.bodies()[0].faceNames;
    CHECK(std::count(names.begin(), names.end(), e1 + ":side[l1]") == 1);
    CHECK(std::count(names.begin(), names.end(), e1 + ":end") == 1);

    // The parameter drives the sketch and the solid.
    doc.setParameter({"w", "50 mm", core::ValueKind::Length, ""});
    m.recompute();
    CHECK(kernel::massProperties(m.bodies()[0]).volume == Approx(50 * 20 * 10).epsilon(1e-6));

    // Shell with the top open, 2 mm walls.
    const std::string sh = doc.addFeature("shell", {{"body", e1}, {"faces", Json::array({e1 + ":end"})}, {"thickness", "2"}});
    m.recompute();
    REQUIRE(m.status(sh).health == FeatureHealth::Ok);
    CHECK(kernel::massProperties(m.bodies()[0]).volume == Approx(50 * 20 * 10 - 46 * 16 * 8).epsilon(1e-4));
    CHECK(kernel::isValid(m.bodies()[0]));

    // Sketch on the open top face? The rim is a face now; sketch on the bottom instead.
    const std::string s2 =
        doc.addFeature("sketch", {{"plane", e1 + "|" + e1 + ":start"}, {"sketch", rectangleSketch(4, 4, -2, -2)}});
    m.recompute();
    REQUIRE(m.status(s2).health == FeatureHealth::Ok);
    // Bottom face normal points down (-Z).
    CHECK(m.sketch(s2)->frame.normal.z == Approx(-1));
    const std::string key2 = m.sketch(s2)->shapes.profiles.at(0).key;
    // Cut 1 mm into the 2 mm floor (direction into the body: negative distance).
    const std::string c1 = doc.addFeature("extrude", {{"profiles", Json::array({s2 + "|" + key2})},
                                                     {"distance", "-1"},
                                                     {"operation", "cut"}});
    m.recompute();
    REQUIRE(m.status(c1).health == FeatureHealth::Ok);
    CHECK(kernel::massProperties(m.bodies()[0]).volume == Approx(50 * 20 * 10 - 46 * 16 * 8 - 16).epsilon(1e-4));
}

TEST_CASE("Revolve, sweep and loft", "[features][sketch]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    // Rectangle 10 x 20 at x = 20..30 on the XZ plane, revolved around Z.
    const std::string s1 = doc.addFeature("sketch", {{"plane", "XZ"}, {"sketch", rectangleSketch(10, 20, 20, 0)}});
    features::Model m(doc, reg);
    m.recompute();
    const std::string key = m.sketch(s1)->shapes.profiles.at(0).key;
    const std::string r1 = doc.addFeature("revolve", {{"profiles", Json::array({s1 + "|" + key})}, {"axis", "Z"}});
    m.recompute();
    REQUIRE(m.status(r1).health == FeatureHealth::Ok);
    CHECK(kernel::massProperties(m.bodies()[0]).volume == Approx(pi * (30 * 30 - 20 * 20) * 20).epsilon(1e-6));

    // Half turn.
    doc.setFeatureParams(r1, {{"profiles", Json::array({s1 + "|" + key})}, {"axis", "Z"}, {"angle", "180 deg"}});
    m.recompute();
    CHECK(kernel::massProperties(m.bodies()[0]).volume == Approx(pi * (30 * 30 - 20 * 20) * 10).epsilon(1e-6));

    // Sweep a circle R2 along a straight path of 50 mm.
    core::Document d2;
    sketch::Sketch circle;
    auto o = circle.addPoint(0, 0);
    auto c = circle.addCircle(o, 2);
    (void)c;
    const std::string sc = d2.addFeature("sketch", {{"plane", "XY"}, {"sketch", circle.toJson()}});
    sketch::Sketch path;
    auto a = path.addPoint(0, 0), b = path.addPoint(0, 50);
    auto pl = path.addLine(a, b);
    const std::string sp = d2.addFeature("sketch", {{"plane", "XZ"}, {"sketch", path.toJson()}});
    features::Model m2(d2, reg);
    m2.recompute();
    const std::string ck = m2.sketch(sc)->shapes.profiles.at(0).key;
    const std::string sw =
        d2.addFeature("sweep", {{"profiles", Json::array({sc + "|" + ck})}, {"path", Json::array({sp + "|" + pl})}});
    m2.recompute();
    REQUIRE(m2.status(sw).health == FeatureHealth::Ok);
    CHECK(kernel::massProperties(m2.bodies()[0]).volume == Approx(pi * 4 * 50).epsilon(1e-4));

    // Loft from a circle R10 at z=0 to a circle R5 at z=20: a cone frustum.
    core::Document d3;
    sketch::Sketch big, small;
    big.addCircle(big.addPoint(0, 0), 10);
    small.addCircle(small.addPoint(0, 0), 5);
    const std::string sb = d3.addFeature("sketch", {{"plane", "XY"}, {"sketch", big.toJson()}});
    const std::string ss = d3.addFeature("sketch", {{"plane", "XY"}, {"offset", "20"}, {"sketch", small.toJson()}});
    features::Model m3(d3, reg);
    m3.recompute();
    const std::string lf = d3.addFeature(
        "loft", {{"profiles", Json::array({sb + "|" + m3.sketch(sb)->shapes.profiles.at(0).key,
                                           ss + "|" + m3.sketch(ss)->shapes.profiles.at(0).key})}});
    m3.recompute();
    REQUIRE(m3.status(lf).health == FeatureHealth::Ok);
    CHECK(kernel::massProperties(m3.bodies()[0]).volume == Approx(pi * 20 / 3 * (100 + 50 + 25)).epsilon(1e-3));
}

TEST_CASE("Move, mirror, patterns, hole, draft, split face, cone, torus", "[features]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    const std::string box = doc.addFeature("box", {{"width", "10"}, {"depth", "10"}, {"height", "10"}});
    features::Model m(doc, reg);

    const std::string mv = doc.addFeature("move", {{"bodies", Json::array({box})},
                                                  {"translate", Json::array({"5", "0", "0"})},
                                                  {"angle", "90 deg"},
                                                  {"axis", Json::array({"0", "0", "1"})},
                                                  {"pivot", Json::array({"0", "0", "0"})}});
    m.recompute();
    REQUIRE(m.status(mv).health == FeatureHealth::Ok);
    auto [lo, hi] = kernel::boundingBox(m.bodies()[0]);
    CHECK(lo.x == Approx(-5).margin(1e-6));  // rotated to x in [-10, 0], then moved +5
    CHECK(hi.x == Approx(5).margin(1e-6));

    const std::string mi = doc.addFeature("mirror", {{"bodies", Json::array({box})}, {"plane", "YZ"}});
    m.recompute();
    REQUIRE(m.status(mi).health == FeatureHealth::Ok);
    CHECK(m.bodies().size() == 2);

    const std::string rp = doc.addFeature("pattern_rect", {{"bodies", Json::array({box})},
                                                          {"direction", Json::array({"0", "1", "0"})},
                                                          {"count", "3"},
                                                          {"spacing", "20"}});
    m.recompute();
    REQUIRE(m.status(rp).health == FeatureHealth::Ok);
    CHECK(m.bodies().size() == 4);

    const std::string cp = doc.addFeature("pattern_circ", {{"bodies", Json::array({box})},
                                                          {"axis", "Z"},
                                                          {"count", "4"},
                                                          {"join", true}});
    m.recompute();
    REQUIRE(m.status(cp).health == FeatureHealth::Ok);

    // Hole: 4 mm through a 10 mm plate.
    core::Document d2;
    const std::string plate = d2.addFeature("box", {{"width", "20"}, {"depth", "20"}, {"height", "10"}});
    const std::string hole = d2.addFeature("hole", {{"center", Json::array({"10", "10", "10"})},
                                                   {"direction", Json::array({"0", "0", "-1"})},
                                                   {"diameter", "4"},
                                                   {"depth", "12"},
                                                   {"holeType", "counterbore"},
                                                   {"cbDiameter", "8"},
                                                   {"cbDepth", "3"},
                                                   {"operation", "cut"}});
    features::Model m2(d2, reg);
    m2.recompute();
    REQUIRE(m2.status(hole).health == FeatureHealth::Ok);
    CHECK(kernel::massProperties(m2.bodies()[0]).volume ==
          Approx(20 * 20 * 10 - pi * 4 * 7 - pi * 16 * 3).epsilon(1e-6));

    // Draft the side faces by 5 degrees around the bottom.
    const std::string dr = d2.addFeature("draft", {{"body", plate},
                                                  {"faces", Json::array({plate + ":xmin", plate + ":xmax"})},
                                                  {"pull", Json::array({"0", "0", "1"})},
                                                  {"neutral", Json::array({"0", "0", "0"})},
                                                  {"angle", "5 deg"}});
    m2.recompute();
    REQUIRE(m2.status(dr).health == FeatureHealth::Ok);
    CHECK(kernel::isValid(m2.bodies()[0]));
    {
        const auto [lo, hi] = kernel::boundingBox(m2.bodies()[0]);
        // A positive angle tilts the faces inwards above the neutral plane.
        CHECK(hi.x <= 20 + 1e-6);
        CHECK(lo.x >= -1e-6);
    }

    // Split the top face in two.
    const std::string sf = d2.addFeature("split_face", {{"body", plate},
                                                       {"faces", Json::array({plate + ":ymin"})},
                                                       {"plane", "YZ"},
                                                       {"offset", "5"}});
    m2.recompute();
    REQUIRE(m2.status(sf).health == FeatureHealth::Ok);
    const auto before = kernel::topology(*m2.stateBefore(sf)->find(plate)).faces;
    CHECK(kernel::topology(m2.bodies()[0]).faces == before + 1);

    core::Document d3;
    d3.addFeature("cone", {{"radius", "10"}, {"topRadius", "5"}, {"height", "20"}});
    d3.addFeature("torus", {{"center", Json::array({"50", "0", "0"})}, {"radius", "10"}, {"tubeRadius", "2"}});
    features::Model m3(d3, reg);
    m3.recompute();
    CHECK_FALSE(m3.hasErrors());
    CHECK(totalVolume(m3) == Approx(pi * 20 / 3 * (100 + 50 + 25) + 2 * pi * pi * 10 * 4).epsilon(1e-6));
}

TEST_CASE("A moved body takes its sketch along, without copying geometry", "[features][move]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    features::Model m(doc, reg);
    const std::string s = doc.addFeature("sketch", {{"plane", "XY"}, {"sketch", rectangleSketch(20, 10)}});
    m.recompute();
    const std::string key = s + "|" + m.sketch(s)->shapes.profiles.at(0).key;
    doc.addFeature("extrude", {{"profiles", Json::array({key})}, {"distance", "5"}, {"operation", "new"}});
    m.recompute();
    const TopoDS_Shape before = m.bodies().at(0).shape;
    // A quarter turn about Z, then 100 along X and 7 up.
    Json p = {{"bodies", Json::array({m.bodies().at(0).id})}, {"translate", Json::array({"100", "0", "7"})}, {"angle", "90 deg"},
              {"axis", Json::array({"0", "0", "1"})}, {"pivot", Json::array({"0", "0", "0"})}};
    const std::string mv = doc.addFeature("move", p);
    m.recompute();
    REQUIRE(m.status(mv).health == FeatureHealth::Ok);
    CHECK(m.bodies().at(0).shape.IsPartner(before));
    CHECK(m.sketch(s)->frame.origin.x == Approx(0).margin(1e-9));  // not asked for: stays

    p["sketches"] = Json::array({s, "gone"});  // a sketch deleted since is no error
    doc.setFeatureParams(mv, p);
    const std::string up = doc.addFeature("extrude", {{"profiles", Json::array({key})}, {"distance", "-3"}, {"operation", "new"}});
    m.recompute();
    REQUIRE(m.status(mv).health == FeatureHealth::Ok);
    REQUIRE(m.status(up).health == FeatureHealth::Ok);
    const auto& f = m.sketch(s)->frame;
    CHECK(f.origin.x == Approx(100));
    CHECK(f.origin.z == Approx(7));
    CHECK(f.xDir.y == Approx(1));
    // The body made from the moved sketch hangs under the moved body.
    auto [a0, a1] = kernel::boundingBox(m.bodies().at(0));
    auto [b0, b1] = kernel::boundingBox(m.bodies().at(1));
    CHECK(b0.x == Approx(a0.x).margin(1e-5));
    CHECK(b1.y == Approx(a1.y).margin(1e-5));
    CHECK(b1.z == Approx(7).margin(1e-5));
    CHECK(kernel::massProperties(m.bodies().at(1)).volume == Approx(600));
}

TEST_CASE("Construction plane and body names", "[features]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    const std::string pl = doc.addFeature("construction_plane", {{"plane", "XY"}, {"offset", "15"}});
    const std::string sk = doc.addFeature("sketch", {{"plane", pl}, {"sketch", rectangleSketch(10, 10)}});
    features::Model m(doc, reg);
    m.recompute();
    REQUIRE(m.status(sk).health == FeatureHealth::Ok);
    CHECK(m.sketch(sk)->frame.origin.z == Approx(15));
    const std::string ex = doc.addFeature(
        "extrude", {{"profiles", Json::array({sk + "|" + m.sketch(sk)->shapes.profiles.at(0).key})}, {"distance", "5"}});
    m.recompute();
    REQUIRE(m.bodies().size() == 1);
    CHECK(kernel::boundingBox(m.bodies()[0]).first.z == Approx(15).margin(1e-6));
    doc.setBodyName(ex, "Lid");
    m.recompute();
    CHECK(m.bodies()[0].name == "Lid");
    core::Document back = core::Document::fromJson(doc.toJson());
    CHECK(back.bodyNames().at(ex) == "Lid");
}

TEST_CASE("Import feature adopts foreign geometry", "[features]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    kernel::Body box = kernel::makeBox("x", {0, 0, 0}, 10, 10, 10);
    doc.addFeature("import", {{"name", "part"}, {"brep", kernel::toBrep(box.shape)}});
    features::Model m(doc, reg);
    m.recompute();
    REQUIRE(m.bodies().size() == 1);
    CHECK(m.bodies()[0].faceNames.size() == 6);
    CHECK(m.bodies()[0].name == "part");
    CHECK(kernel::massProperties(m.bodies()[0]).volume == Approx(1000));
}

namespace {
// Profile key of the only profile of a sketch feature.
std::string onlyProfile(features::Model& m, const std::string& sketchId) {
    const auto* s = m.sketch(sketchId);
    REQUIRE(s);
    REQUIRE(s->shapes.profiles.size() == 1);
    return sketchId + "|" + s->shapes.profiles[0].key;
}
// The planar face of a body whose normal points along `n` and centre is furthest along it.
std::string extremeFace(const kernel::Body& b, const gp_Dir& n) {
    std::string best;
    double bestD = -1e18;
    for (const auto& name : kernel::faceNames(b)) {
        auto f = kernel::planeOfFace(b, name);
        if (!f) continue;
        const gp_Dir fn(f->normal.x, f->normal.y, f->normal.z);
        if (fn.Dot(n) < 0.999) continue;
        const double d = gp_Vec(f->origin.x, f->origin.y, f->origin.z).Dot(gp_Vec(n));
        if (d > bestD) bestD = d, best = name;
    }
    return best;
}
}  // namespace

TEST_CASE("Teapot from sketches: revolve, loft, sweep, shell", "[features][teapot]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    features::Model m(doc, reg);
    auto ok = [&](const std::string& id) {
        m.recompute();
        INFO(id << ": " << m.status(id).message);
        REQUIRE(m.status(id).health != FeatureHealth::Error);
    };

    // Pot: half profile on the front plane (x = X, y = Z), axis edge on Z.
    sketch::Sketch pot;
    auto p0 = pot.addPoint(0, 0), p1 = pot.addPoint(30, 0), q1 = pot.addPoint(47, 18), q2 = pot.addPoint(50, 35),
         q3 = pot.addPoint(45, 62), p2 = pot.addPoint(31, 80), p3 = pot.addPoint(0, 80);
    pot.addLine(p0, p1);
    pot.addSpline({p1, q1, q2, q3, p2});
    pot.addLine(p2, p3);
    pot.addLine(p3, p0);
    const std::string sPot = doc.addFeature("sketch", {{"plane", "XZ"}, {"sketch", pot.toJson()}});
    ok(sPot);
    const std::string rev = doc.addFeature("revolve", {{"profiles", Json::array({onlyProfile(m, sPot)})}, {"axis", "Z"}});
    ok(rev);
    REQUIRE(m.bodies().size() == 1);
    const double vPot = kernel::massProperties(m.bodies()[0]).volume;
    INFO("pot volume " << vPot);
    CHECK(vPot > 400000);

    // Shell: open the top.
    const kernel::Body& solidPot = m.bodies()[0];
    const std::string top = extremeFace(solidPot, gp_Dir(0, 0, 1));
    REQUIRE_FALSE(top.empty());
    const std::string shell = doc.addFeature("shell", {{"body", solidPot.id}, {"faces", Json::array({top})}, {"thickness", "2.5 mm"}});
    ok(shell);
    const double vShell = kernel::massProperties(m.bodies()[0]).volume;
    INFO("shelled volume " << vShell);
    CHECK(vShell < vPot * 0.3);

    // Each section: two concentric circles; the ring lofts the outside, the disc the bore.
    std::vector<std::string> rings, discs;
    auto section = [&](double offset, double cy, double r, double ri) {
        sketch::Sketch s;
        const auto c = s.addPoint(0, cy);
        const auto outer = s.addCircle(c, r);
        const auto inner = s.addCircle(c, ri);
        const std::string id = doc.addFeature("sketch", {{"plane", "YZ"}, {"offset", std::to_string(offset) + " mm"}, {"sketch", s.toJson()}});
        ok(id);
        const auto& profiles = m.sketch(id)->shapes.profiles;
        REQUIRE(profiles.size() == 2);
        for (const auto& p : profiles) (p.key == inner ? discs : rings).push_back(id + "|" + p.key);
        (void)outer;
    };
    section(38, 24, 10, 7.5);
    section(60, 40, 6.5, 4.3);
    section(76, 62, 4.5, 2.6);
    REQUIRE(rings.size() == 3);
    REQUIRE(discs.size() == 3);
    const std::string c1 = rings[0], c2 = rings[1], c3 = rings[2];
    const std::string spout = doc.addFeature("loft", {{"profiles", Json::array({c1, c2, c3})}, {"operation", "join"}});
    ok(spout);
    REQUIRE(m.bodies().size() == 1);

    // Bore: a thinner loft from inside the pot to past the tip, cutting.
    const std::string bore = doc.addFeature("loft", {{"profiles", Json::array({discs[0], discs[1], discs[2]})}, {"operation", "cut"}});
    ok(bore);
    REQUIRE(m.bodies().size() == 1);
    {
        // The tip is a ring: the bore comes out at the end.
        const kernel::Body& b = m.bodies()[0];
        const TopoDS_Shape tipFace = kernel::findByName(b, extremeFace(b, gp_Dir(1, 0, 0)));
        REQUIRE_FALSE(tipFace.IsNull());
        int wires = 0;
        for (TopExp_Explorer ex(tipFace, TopAbs_WIRE); ex.More(); ex.Next()) ++wires;
        CHECK(wires == 2);
    }

    // Handle: a circle swept along an arc on the front plane; ends inside the wall.
    sketch::Sketch path;
    auto ha = path.addPoint(-43.75, 62), hb = path.addPoint(-45.75, 18), hc = path.addPoint(-43.75, 40);
    (void)hc;
    // Arc from top to bottom on the outside (CCW around a centre at x ~ -44).
    const std::string arcC = path.addPoint(-44.7, 40);
    path.addArc(arcC, ha, hb);
    const std::string sPath = doc.addFeature("sketch", {{"plane", "XZ"}, {"sketch", path.toJson()}});
    ok(sPath);
    sketch::Sketch prof;
    prof.addCircle(prof.addPoint(0, 62), 5);
    const std::string sProf = doc.addFeature("sketch", {{"plane", "YZ"}, {"offset", "-43.75 mm"}, {"sketch", prof.toJson()}});
    ok(sProf);
    const std::string handle = doc.addFeature("sweep", {{"profiles", Json::array({onlyProfile(m, sProf)})},
                                                        {"path", Json::array({sPath + "|" + m.sketch(sPath)->sketch.curves.back().id})},
                                                        {"operation", "join"}});
    ok(handle);
    REQUIRE(m.bodies().size() == 1);

    // Lid: separate body, revolved, with a plug that sits in the opening.
    sketch::Sketch lid;
    std::vector<std::pair<double, double>> pts = {{0, 75}, {25, 75}, {25, 80.5}, {33, 80.5}, {33, 83}, {8, 86.5}, {8, 92}, {0, 93}};
    std::vector<std::string> ids;
    for (auto [x, y] : pts) ids.push_back(lid.addPoint(x, y));
    for (std::size_t i = 0; i < ids.size(); ++i) lid.addLine(ids[i], ids[(i + 1) % ids.size()]);
    const std::string sLid = doc.addFeature("sketch", {{"plane", "XZ"}, {"sketch", lid.toJson()}});
    ok(sLid);
    const std::string rLid = doc.addFeature("revolve", {{"profiles", Json::array({onlyProfile(m, sLid)})}, {"axis", "Z"}, {"operation", "new"}});
    ok(rLid);
    REQUIRE(m.bodies().size() == 2);
    for (const auto& b : m.bodies()) {
        INFO(b.id << " solids " << kernel::topology(b).solids << " volume " << kernel::massProperties(b).volume);
        CHECK(kernel::topology(b).solids == 1);
        CHECK(kernel::massProperties(b).volume > 1000);
    }
    // The lid does not touch the pot (0.5 mm gap above the rim, 1 mm around the plug).
    CHECK(kernel::distance(m.bodies()[0], m.bodies()[1]) > 0.4);
}

TEST_CASE("Aligned sketch frames follow the world axes", "[sketch][frame]") {
    auto check = [](const kernel::Frame& f, kernel::Vec3 x, kernel::Vec3 y) {
        CHECK(f.xDir.x == Approx(x.x).margin(1e-9));
        CHECK(f.xDir.y == Approx(x.y).margin(1e-9));
        CHECK(f.xDir.z == Approx(x.z).margin(1e-9));
        CHECK(f.yDir.x == Approx(y.x).margin(1e-9));
        CHECK(f.yDir.y == Approx(y.y).margin(1e-9));
        CHECK(f.yDir.z == Approx(y.z).margin(1e-9));
    };
    // A floor whose own x axis runs diagonally.
    kernel::Frame floor;
    const double s = std::sqrt(0.5);
    floor.xDir = {s, s, 0};
    floor.yDir = {-s, s, 0};
    floor.origin = {3, 4, 5};
    const kernel::Frame a = kernel::alignedFrame(floor);
    check(a, {1, 0, 0}, {0, 1, 0});
    CHECK(a.origin.z == Approx(5));
    // A wall facing +Y (seen from behind the model): up is world Z.
    kernel::Frame wall;
    wall.normal = {0, 1, 0};
    wall.xDir = {0, 0, 1};
    wall.yDir = {1, 0, 0};
    check(kernel::alignedFrame(wall), {-1, 0, 0}, {0, 0, 1});
    // The standard planes stay as they are.
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    features::Model m(doc, reg);
    for (const char* p : {"XY", "XZ", "YZ"}) {
        const kernel::Frame f = features::resolvePlane(p, m.current());
        check(kernel::alignedFrame(f), f.xDir, f.yDir);
    }
}

TEST_CASE("A sketch on a turned face: aligned axes, old sketches unchanged", "[sketch][frame]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    const std::string box = doc.addFeature("box", {{"width", "10"}, {"depth", "10"}, {"height", "10"}});
    doc.addFeature("move", {{"bodies", Json::array({box})},
                            {"translate", Json::array({"0", "0", "0"})},
                            {"angle", "30 deg"},
                            {"axis", Json::array({"0", "0", "1"})},
                            {"pivot", Json::array({"0", "0", "0"})}});
    features::Model m(doc, reg);
    m.recompute();
    const std::string top = extremeFace(m.bodies()[0], gp_Dir(0, 0, 1));
    REQUIRE(!top.empty());
    const std::string plane = m.bodies()[0].id + "|" + top;
    const kernel::Frame raw = features::resolvePlane(plane, m.current());
    const std::string oldSk = doc.addFeature("sketch", {{"plane", plane}, {"sketch", Json::object()}});
    const std::string newSk = doc.addFeature("sketch", {{"plane", plane}, {"sketch", Json::object()}, {"aligned", true}});
    m.recompute();
    REQUIRE(m.sketch(oldSk));
    REQUIRE(m.sketch(newSk));
    // Without the flag the frame is the face's own, as in files saved before.
    CHECK(m.sketch(oldSk)->frame.xDir.x == Approx(raw.xDir.x).margin(1e-9));
    CHECK(m.sketch(oldSk)->frame.xDir.y == Approx(raw.xDir.y).margin(1e-9));
    const kernel::Frame& f = m.sketch(newSk)->frame;
    CHECK(f.xDir.x == Approx(1).margin(1e-9));
    CHECK(f.yDir.y == Approx(1).margin(1e-9));
    CHECK(f.origin.z == Approx(10).margin(1e-9));
}

TEST_CASE("Sketch fillet rounds a corner and keeps the outline's size", "[sketch][fillet]") {
    sketch::Sketch s;
    auto p1 = s.addPoint(0, 0), p2 = s.addPoint(20, 0), p3 = s.addPoint(20, 20), p4 = s.addPoint(0, 20);
    auto l1 = s.addLine(p1, p2), l2 = s.addLine(p2, p3), l3 = s.addLine(p3, p4), l4 = s.addLine(p4, p1);
    s.addConstraint(K("horizontal", {l1}));
    s.addConstraint(K("vertical", {l2}));
    s.addConstraint(K("horizontal", {l3}));
    s.addConstraint(K("vertical", {l4}));
    s.addConstraint(K("fix", {p1}));
    s.constraints.back().x = 0, s.constraints.back().y = 0;
    s.addConstraint(K("length", {l1}, "20"));
    s.addConstraint(K("length", {l2}, "20"));

    std::string err;
    CHECK(sketch::filletCorner(s, p2, 25, "25", &err).empty());  // longer than the sides
    CHECK(!err.empty());
    const std::string arc = sketch::filletCorner(s, p3, 5, "5", &err);
    INFO(err);
    REQUIRE(!arc.empty());
    // Second corner sharing a side with the first.
    const std::string arc2 = sketch::filletCorner(s, p2, 3, "3", &err);
    REQUIRE(!arc2.empty());
    evalPlain(s);
    const auto res = sketch::solve(s);
    REQUIRE(res.converged);
    // The corner stays where it was, so the square keeps its 20 mm.
    CHECK(s.point(p3)->x == Approx(20).margin(1e-6));
    CHECK(s.point(p3)->y == Approx(20).margin(1e-6));
    const sketch::Curve* a = s.curve(arc);
    CHECK(s.radiusOf(*a) == Approx(5).margin(1e-6));
    CHECK(s.point(a->c)->x == Approx(15).margin(1e-6));
    CHECK(s.point(a->c)->y == Approx(15).margin(1e-6));
    // One closed region: four shortened sides and two arcs.
    const auto shapes = sketch::buildShapes(s, kernel::Frame{});
    REQUIRE(shapes.profiles.size() == 1);
    const double area = 400 - (25 - pi * 25 / 4) - (9 - pi * 9 / 4);
    CHECK(kernel::measure(shapes.profiles[0].face).area == Approx(area).epsilon(1e-6));
}

TEST_CASE("Two lines make a corner: shared end, gap or crossing", "[sketch][fillet]") {
    SECTION("lines that do not reach each other are lengthened") {
        sketch::Sketch s;
        auto h = s.addLine(s.addPoint(0, 0), s.addPoint(8, 0));
        auto v = s.addLine(s.addPoint(10, 2), s.addPoint(10, 12));
        std::string err;
        const std::string c = sketch::cornerOfLines(s, h, v, 4, 0, 10, 8, &err);
        INFO(err);
        REQUIRE(!c.empty());
        CHECK(s.point(c)->x == Approx(10));
        CHECK(s.point(c)->y == Approx(0));
        CHECK(!sketch::filletCorner(s, c, 2, "2", &err).empty());
        CHECK(s.points.size() == 6);  // two far ends, the corner, two tangent points and the centre
    }
    SECTION("crossing lines keep the clicked sides") {
        sketch::Sketch s;
        auto h = s.addLine(s.addPoint(-10, 0), s.addPoint(10, 0));
        auto v = s.addLine(s.addPoint(0, -10), s.addPoint(0, 10));
        const std::string c = sketch::cornerOfLines(s, h, v, 5, 0, 0, 5);
        REQUIRE(!c.empty());
        const auto* lh = s.curve(h);
        const auto* lv = s.curve(v);
        CHECK(std::max(s.point(lh->a)->x, s.point(lh->b)->x) == Approx(10));
        CHECK(std::min(s.point(lh->a)->x, s.point(lh->b)->x) == Approx(0));
        CHECK(std::min(s.point(lv->a)->y, s.point(lv->b)->y) == Approx(0));
    }
    SECTION("parallel lines have no corner") {
        sketch::Sketch s;
        auto a = s.addLine(s.addPoint(0, 0), s.addPoint(10, 0));
        auto b = s.addLine(s.addPoint(0, 5), s.addPoint(10, 5));
        std::string err;
        CHECK(sketch::cornerOfLines(s, a, b, 5, 0, 5, 5, &err).empty());
        CHECK(!err.empty());
    }
}

TEST_CASE("A circle drawn on a face leaves a hole when the face is extruded", "[sketch][profiles]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    doc.addFeature("box", {{"width", "20"}, {"depth", "20"}, {"height", "10"}});
    features::Model m(doc, reg);
    m.recompute();
    const std::string top = extremeFace(m.bodies()[0], gp_Dir(0, 0, 1));
    REQUIRE(!top.empty());
    const std::string plane = m.bodies()[0].id + "|" + top;
    const kernel::Frame f = kernel::alignedFrame(features::resolvePlane(plane, m.current()));
    auto [lo, hi] = kernel::boundingBox(m.bodies()[0]);
    auto [cx, cy] = sketch::toSketch(f, {(lo.x + hi.x) / 2, (lo.y + hi.y) / 2, hi.z});
    sketch::Sketch s;
    const std::string circle = s.addCircle(s.addPoint(cx, cy), 3);
    const std::string sk = doc.addFeature("sketch", {{"plane", plane}, {"sketch", s.toJson()}, {"aligned", true}});
    m.recompute();
    REQUIRE(m.sketch(sk));
    std::vector<std::string> keys;
    for (const auto& p : m.sketch(sk)->shapes.profiles) keys.push_back(p.key);
    INFO("profiles: " << keys.size());
    REQUIRE(keys.size() == 2);
    CHECK(keys[0] == circle);                // the disk, as before
    CHECK(keys[1] == "face:" + circle);      // the face around it
    const std::string ex = doc.addFeature("extrude", {{"profiles", Json::array({sk + "|face:" + circle})},
                                                     {"distance", "5"},
                                                     {"operation", "join"}});
    m.recompute();
    REQUIRE(m.status(ex).health == FeatureHealth::Ok);
    REQUIRE(m.bodies().size() == 1);
    CHECK(kernel::massProperties(m.bodies()[0]).volume == Approx(20 * 20 * 10 + (400 - pi * 9) * 5).epsilon(1e-6));
    CHECK(kernel::isValid(m.bodies()[0]));

    // A circle off the face does not cut it: no extra profile.
    sketch::Sketch far;
    far.addCircle(far.addPoint(cx + 100, cy), 3);
    const std::string sk2 = doc.addFeature("sketch", {{"plane", plane}, {"sketch", far.toJson()}, {"aligned", true}});
    m.recompute();
    REQUIRE(m.sketch(sk2));
    CHECK(m.sketch(sk2)->shapes.profiles.size() == 1);
}

TEST_CASE("An ear drawn from a face's edge out is closed by that edge", "[sketch][profiles]") {
    // On the top of a 20 x 20 x 10 box: two lines from one top corner out to
    // a point 10 mm beside the box and back to the next corner. With the edge
    // of the face between the corners they close a triangle of 100 mm².
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    doc.addFeature("box", {{"width", "20"}, {"depth", "20"}, {"height", "10"}});
    features::Model m(doc, reg);
    m.recompute();
    const std::string top = extremeFace(m.bodies()[0], gp_Dir(0, 0, 1));
    REQUIRE(!top.empty());
    const std::string plane = m.bodies()[0].id + "|" + top;
    const kernel::Frame f = kernel::alignedFrame(features::resolvePlane(plane, m.current()));
    auto at = [&](double x, double y) { return sketch::toSketch(f, {x, y, 10}); };
    sketch::Sketch s;
    auto [ax, ay] = at(20, 0);
    auto [bx, by] = at(30, 10);
    auto [cx, cy] = at(20, 20);
    const std::string a = s.addPoint(ax, ay), b = s.addPoint(bx, by), c = s.addPoint(cx, cy);
    const std::string l1 = s.addLine(a, b), l2 = s.addLine(b, c);
    const std::string sk = doc.addFeature("sketch", {{"plane", plane}, {"sketch", s.toJson()}, {"aligned", true}});
    m.recompute();
    REQUIRE(m.sketch(sk));
    std::string ear;
    for (const auto& p : m.sketch(sk)->shapes.profiles)
        if (p.key.rfind("edge:", 0) == 0) ear = p.key;
    INFO("profiles: " << m.sketch(sk)->shapes.profiles.size());
    REQUIRE(ear == "edge:" + std::min(l1, l2) + "," + std::max(l1, l2));
    // Down along the side of the box: the ear joins it as a wedge.
    const std::string ex = doc.addFeature("extrude", {{"profiles", Json::array({sk + "|" + ear})},
                                                     {"distance", "-10"},
                                                     {"operation", "join"}});
    m.recompute();
    REQUIRE(m.status(ex).health == FeatureHealth::Ok);
    REQUIRE(m.bodies().size() == 1);
    CHECK(kernel::massProperties(m.bodies()[0]).volume == Approx(20 * 20 * 10 + 100 * 10).epsilon(1e-6));
    CHECK(kernel::isValid(m.bodies()[0]));
}
