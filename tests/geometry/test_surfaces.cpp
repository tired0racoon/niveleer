// Surface features and meshes.
// SPDX-License-Identifier: MIT
#include "modeler/features/model.h"
#include "modeler/sketch/sketch.h"

#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>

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

struct Fixture {
    features::FeatureRegistry reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    features::Model m{doc, reg};

    std::string add(const std::string& type, const Json& params) {
        const auto id = doc.addFeature(type, params);
        m.recompute();
        INFO(type << ": " << m.status(id).message);
        REQUIRE(m.status(id).health == FeatureHealth::Ok);
        return id;
    }
    const kernel::Body& body(const std::string& id) {
        const kernel::Body* b = m.body(id);
        REQUIRE(b);
        return *b;
    }
    double area(const std::string& id) { return kernel::massProperties(body(id)).area; }
    double volume(const std::string& id) { return kernel::massProperties(body(id)).volume; }
};

// A sketch with lines through the given points (closed if asked); returns
// the sketch JSON and the curve ids.
std::pair<Json, std::vector<std::string>> polyline(const std::vector<std::pair<double, double>>& pts, bool closed) {
    sketch::Sketch s;
    std::vector<std::string> p, c;
    for (auto [x, y] : pts) p.push_back(s.addPoint(x, y));
    for (std::size_t i = 0; i + 1 < p.size(); ++i) c.push_back(s.addLine(p[i], p[i + 1]));
    if (closed) c.push_back(s.addLine(p.back(), p.front()));
    return {s.toJson(), c};
}

std::pair<Json, std::string> circle(double r) {
    sketch::Sketch s;
    const auto c = s.addCircle(s.addPoint(0, 0), r);
    return {s.toJson(), c};
}

Json refs(const std::string& owner, const std::vector<std::string>& ids) {
    Json a = Json::array();
    for (const auto& id : ids) a.push_back(owner + "|" + id);
    return a;
}

}  // namespace

TEST_CASE("Surfaces swept from curves", "[surface]") {
    Fixture f;
    // An open L of lines 10 + 20 long, extruded 5 up: a bent wall.
    auto [lj, lc] = polyline({{0, 0}, {10, 0}, {10, 20}}, false);
    const auto s1 = f.add("sketch", {{"plane", "XY"}, {"sketch", lj}});
    const auto e = f.add("surface_extrude", {{"curves", refs(s1, lc)}, {"distance", "5"}});
    CHECK(kernel::isSurface(f.body(e)));
    CHECK(f.area(e) == Approx(30 * 5));
    CHECK(f.volume(e) == Approx(0).margin(1e-6));
    CHECK(f.body(e).faceNames.front().find(e + ":side[") == 0);

    // A line at x = 10 on XZ revolved around Z: a cylinder wall.
    auto [rj, rc] = polyline({{10, 0}, {10, 20}}, false);
    const auto s2 = f.add("sketch", {{"plane", "XZ"}, {"sketch", rj}});
    const auto r = f.add("surface_revolve", {{"curves", refs(s2, rc)}, {"axis", "Z"}, {"angle", "360 deg"}});
    CHECK(f.area(r) == Approx(2 * pi * 10 * 20).epsilon(1e-4));

    // Loft between circles r = 10 at z = 0 and r = 5 at z = 20: a cone wall.
    auto [c1, id1] = circle(10);
    auto [c2, id2] = circle(5);
    const auto a = f.add("sketch", {{"plane", "XY"}, {"sketch", c1}});
    const auto b = f.add("sketch", {{"plane", "XY"}, {"offset", "20"}, {"sketch", c2}});
    const auto l = f.add("surface_loft", {{"sections", Json::array({a + "|" + id1, b + "|" + id2})}});
    const double slant = std::hypot(20.0, 5.0);
    CHECK(f.area(l) == Approx(pi * (10 + 5) * slant).epsilon(1e-3));
}

TEST_CASE("Patch, stitch and thicken make solids from sheets", "[surface]") {
    Fixture f;
    // A box from sheets: the four walls extruded from a closed rectangle,
    // and the bottom and top as patches.
    auto [rj, rc] = polyline({{0, 0}, {20, 0}, {20, 10}, {0, 10}}, true);
    const auto s0 = f.add("sketch", {{"plane", "XY"}, {"sketch", rj}});
    const auto s1 = f.add("sketch", {{"plane", "XY"}, {"offset", "8"}, {"sketch", rj}});
    const auto walls = f.add("surface_extrude", {{"curves", refs(s0, rc)}, {"distance", "8"}});
    const auto bottom = f.add("patch", {{"boundary", refs(s0, rc)}});
    const auto top = f.add("patch", {{"boundary", refs(s1, rc)}});
    CHECK(f.area(bottom) == Approx(200));
    const auto st = f.add("stitch", {{"bodies", Json::array({walls, bottom, top})}});
    CHECK_FALSE(kernel::isSurface(f.body(walls)));
    CHECK(f.m.bodies().size() == 1);
    CHECK(f.volume(walls) == Approx(20 * 10 * 8).epsilon(1e-6));
    (void)st;

    // A round patch thickened by 2: a disc.
    Fixture g;
    auto [cj, cid] = circle(5);
    const auto s = g.add("sketch", {{"plane", "XY"}, {"sketch", cj}});
    const auto p = g.add("patch", {{"boundary", Json::array({s + "|" + cid})}});
    g.add("thicken", {{"body", p}, {"thickness", "2"}});
    CHECK(g.volume(p) == Approx(pi * 25 * 2).epsilon(1e-6));
    auto [lo, hi] = kernel::boundingBox(g.body(p));
    CHECK(hi.z - lo.z == Approx(2));
}

TEST_CASE("Offset, extend and trim sheets", "[surface]") {
    Fixture f;
    auto [sq, sc] = polyline({{-5, -5}, {5, -5}, {5, 5}, {-5, 5}}, true);
    const auto s = f.add("sketch", {{"plane", "XY"}, {"sketch", sq}});
    const auto p = f.add("patch", {{"boundary", refs(s, sc)}});

    // Offset: a copy 3 mm away along the normal.
    const auto o = f.add("offset_surface", {{"bodies", Json::array({p})}, {"distance", "3"}});
    CHECK(f.area(o) == Approx(100));
    auto [olo, ohi] = kernel::boundingBox(f.body(o));
    CHECK(std::abs(olo.z) == Approx(3));

    // Extend by 2 past every edge: 14 x 14.
    const auto x = f.add("extend_surface", {{"body", o}, {"distance", "2"}});
    (void)x;
    CHECK(f.area(o) == Approx(14 * 14).epsilon(1e-6));

    // Trim by the YZ plane: half stays, on the +x side (or -x when flipped).
    const auto t = f.add("trim_surface", {{"body", p}, {"plane", "YZ"}});
    (void)t;
    CHECK(f.area(p) == Approx(50));
    auto [lo, hi] = kernel::boundingBox(f.body(p));
    CHECK(lo.x == Approx(0).margin(1e-6));

    // Trim by a solid: keep the quarter inside a box.
    Fixture g;
    auto [sq2, sc2] = polyline({{-5, -5}, {5, -5}, {5, 5}, {-5, 5}}, true);
    const auto s2 = g.add("sketch", {{"plane", "XY"}, {"sketch", sq2}});
    const auto p2 = g.add("patch", {{"boundary", refs(s2, sc2)}});
    const auto box = g.add("box", {{"width", "10"}, {"depth", "10"}, {"height", "2"},
                                   {"corner", Json::array({"0", "0", "-1"})}});
    g.add("trim_surface", {{"body", p2}, {"tool", box}, {"keep", "inside"}});
    CHECK(g.area(p2) == Approx(25));
}

TEST_CASE("A triangle mesh becomes B-rep", "[surface][mesh]") {
    // Triangles of a meshed 10 mm cube, as separate faces (like an STL).
    TopoDS_Shape cube = BRepPrimAPI_MakeBox(10, 10, 10).Shape();
    BRepMesh_IncrementalMesh(cube, 1.0);
    TopoDS_Compound tris;
    BRep_Builder bb;
    bb.MakeCompound(tris);
    int count = 0;
    for (TopExp_Explorer ex(cube, TopAbs_FACE); ex.More(); ex.Next()) {
        TopLoc_Location loc;
        const TopoDS_Face& face = TopoDS::Face(ex.Current());
        auto tri = BRep_Tool::Triangulation(face, loc);
        REQUIRE_FALSE(tri.IsNull());
        for (int i = 1; i <= tri->NbTriangles(); ++i) {
            int a, b, c;
            tri->Triangle(i).Get(a, b, c);
            if (face.Orientation() == TopAbs_REVERSED) std::swap(b, c);
            BRepBuilderAPI_MakePolygon poly(tri->Node(a), tri->Node(b), tri->Node(c), true);
            bb.Add(tris, BRepBuilderAPI_MakeFace(poly.Wire(), true).Face());
            ++count;
        }
    }
    REQUIRE(count >= 12);
    kernel::Body mesh = kernel::adoptShape("m1", tris);
    CHECK(kernel::isSurface(mesh));
    const kernel::Body b = kernel::meshToBrep(mesh, "f2");
    CHECK_FALSE(kernel::isSurface(b));
    CHECK(kernel::massProperties(b).volume == Approx(1000).epsilon(1e-6));
    CHECK(kernel::topology(b).faces == 6);
    CHECK(kernel::isValid(b));
}
