// SPDX-License-Identifier: MIT
#include "mesh_check.h"
#include "modeler/kernel/kernel.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <numbers>
#include <set>

using namespace modeler::kernel;
using Catch::Approx;

namespace {
constexpr double pi = std::numbers::pi;
bool contains(const std::vector<std::string>& v, const std::string& s) {
    return std::find(v.begin(), v.end(), s) != v.end();
}
}  // namespace

TEST_CASE("Box has named faces and edges", "[kernel]") {
    Body b = makeBox("f1", {0, 0, 0}, 10, 20, 30);
    CHECK(massProperties(b).volume == Approx(6000));
    CHECK(topology(b).faces == 6);
    std::set<std::string> faces(b.faceNames.begin(), b.faceNames.end());
    CHECK(faces == std::set<std::string>{"f1:xmin", "f1:xmax", "f1:ymin", "f1:ymax", "f1:zmin", "f1:zmax"});

    auto edges = edgeNames(b);
    CHECK(edges.size() == 12);
    CHECK(std::set<std::string>(edges.begin(), edges.end()).size() == 12);
    CHECK(contains(edges, "f1:xmax|f1:ymax"));
    CHECK(isValid(b));
}

TEST_CASE("Invalid primitive inputs are rejected", "[kernel]") {
    CHECK_THROWS_AS(makeBox("f1", {}, 0, 1, 1), KernelError);
    CHECK_THROWS_AS(makeCylinder("f1", {}, {0, 0, 0}, 1, 1), KernelError);
    CHECK_THROWS_AS(makeSphere("f1", {}, -1), KernelError);
}

TEST_CASE("Cut a hole through a box", "[kernel][boolean]") {
    Body box = makeBox("f1", {0, 0, 0}, 10, 10, 10);
    Body cyl = makeCylinder("f2", {5, 5, -1}, {0, 0, 1}, 2, 12);
    Body r = boolean(BooleanOp::Cut, box, {cyl}, "f3");
    CHECK(r.id == "f1");
    CHECK(massProperties(r).volume == Approx(1000 - pi * 4 * 10).epsilon(1e-6));
    CHECK(contains(r.faceNames, "f2:side"));  // the hole wall comes from the cylinder
    CHECK(contains(r.faceNames, "f1:zmax"));
    CHECK(isValid(r));
}

TEST_CASE("Join merges coplanar faces, intersect keeps the overlap", "[kernel][boolean]") {
    Body a = makeBox("f1", {0, 0, 0}, 10, 10, 10);
    Body b = makeBox("f2", {5, 0, 0}, 10, 10, 10);
    Body j = boolean(BooleanOp::Join, a, {b}, "f3");
    CHECK(massProperties(j).volume == Approx(1500));
    CHECK(topology(j).faces == 6);  // coplanar faces merged
    CHECK(topology(j).solids == 1);

    Body i = boolean(BooleanOp::Intersect, a, {b}, "f3");
    CHECK(massProperties(i).volume == Approx(500));

    Body far = makeBox("f4", {100, 0, 0}, 1, 1, 1);
    CHECK_THROWS_AS(boolean(BooleanOp::Intersect, a, {far}, "f5"), KernelError);
}

TEST_CASE("Split a box by a plane", "[kernel][split]") {
    Body box = makeBox("f1", {0, 0, 0}, 10, 10, 10);
    auto pieces = splitByPlane(box, {0, 0, 3}, {0, 0, 1}, "f2");
    REQUIRE(pieces.size() == 2);
    CHECK(pieces[0].id == "f1");
    CHECK(pieces[1].id == "f2.b1");
    CHECK(massProperties(pieces[0]).volume == Approx(300));
    CHECK(massProperties(pieces[1]).volume == Approx(700));
    CHECK(contains(pieces[0].faceNames, "f2:cut"));
    CHECK(contains(pieces[1].faceNames, "f2:cut"));
    CHECK(contains(pieces[0].faceNames, "f1:zmin"));
    CHECK(contains(pieces[1].faceNames, "f1:zmax"));

    CHECK_THROWS_AS(splitByPlane(box, {0, 0, 50}, {0, 0, 1}, "f2"), KernelError);
}

TEST_CASE("Split a box by another body", "[kernel][split]") {
    Body box = makeBox("f1", {0, 0, 0}, 10, 10, 10);
    Body cyl = makeCylinder("f2", {5, 5, -1}, {0, 0, 1}, 2, 12);
    auto pieces = splitByBody(box, cyl, "f3");
    REQUIRE(pieces.size() == 2);
    double total = 0;
    for (const auto& p : pieces) total += massProperties(p).volume;
    CHECK(total == Approx(1000));
}

TEST_CASE("Fillet and chamfer named edges", "[kernel][fillet]") {
    Body box = makeBox("f1", {0, 0, 0}, 10, 10, 10);
    Body f = fillet(box, {"f1:xmax|f1:ymax"}, 1.0, "f2");
    CHECK(massProperties(f).volume == Approx(1000 - (1 - pi / 4) * 10).epsilon(1e-6));
    CHECK(contains(f.faceNames, "f2:fillet[f1:xmax|f1:ymax]"));
    CHECK(topology(f).faces == 7);

    Body c = chamfer(box, {"f1:xmax|f1:ymax"}, 1.0, "f2");
    CHECK(massProperties(c).volume == Approx(1000 - 0.5 * 10));

    CHECK_THROWS_AS(fillet(box, {"f1:nope|f1:zmax"}, 1.0, "f2"), KernelError);
    CHECK_THROWS_AS(fillet(box, {"f1:xmax|f1:ymax"}, 50.0, "f2"), KernelError);
}

TEST_CASE("Edge names survive a size change", "[kernel][naming]") {
    for (double w : {10.0, 25.0}) {
        Body box = makeBox("f1", {0, 0, 0}, w, 10, 10);
        Body cyl = makeCylinder("f2", {w / 2, 5, -1}, {0, 0, 1}, 2, 12);
        Body cut = boolean(BooleanOp::Cut, box, {cyl}, "f3");
        auto edges = edgeNames(cut);
        CHECK(contains(edges, "f1:xmax|f1:zmax"));
        CHECK(contains(edges, "f1:zmax|f2:side"));  // rim of the hole
        Body f = fillet(cut, {"f1:zmax|f2:side"}, 0.5, "f4");
        CHECK(isValid(f));
    }
}

TEST_CASE("Tessellation is watertight and outward", "[kernel][mesh]") {
    SECTION("box") {
        Body b = makeBox("f1", {0, 0, 0}, 10, 10, 10);
        Mesh m = tessellate(b, {});
        auto c = test::checkMesh(m.positions, m.indices);
        CHECK(c.closed);
        CHECK(c.consistentlyOriented);
        CHECK(c.signedVolume == Approx(1000).epsilon(1e-6));
    }
    SECTION("cylinder (seam must be welded)") {
        Body b = makeCylinder("f1", {0, 0, 0}, {0, 0, 1}, 5, 10);
        Mesh m = tessellate(b, {0.01, 0.2, false});
        auto c = test::checkMesh(m.positions, m.indices);
        CHECK(c.closed);
        CHECK(c.consistentlyOriented);
        CHECK(c.signedVolume == Approx(pi * 25 * 10).epsilon(1e-2));
    }
    SECTION("box with a hole and a fillet") {
        Body box = makeBox("f1", {0, 0, 0}, 20, 20, 10);
        Body cyl = makeCylinder("f2", {10, 10, -1}, {0, 0, 1}, 4, 12);
        Body cut = boolean(BooleanOp::Cut, box, {cyl}, "f3");
        Body f = fillet(cut, {"f1:xmax|f1:ymax"}, 2, "f4");
        Mesh m = tessellate(f, {0.01, 0.3, false});
        auto c = test::checkMesh(m.positions, m.indices);
        CHECK(c.closed);
        CHECK(c.consistentlyOriented);
        CHECK(c.signedVolume == Approx(massProperties(f).volume).epsilon(1e-2));
    }
}

TEST_CASE("BREP round trip", "[kernel][io]") {
    Body b = makeBox("f1", {1, 2, 3}, 4, 5, 6);
    TopoDS_Shape s = fromBrep(toBrep(b.shape));
    Body c{"x", "x", true, s, {}};
    CHECK(massProperties(c).volume == Approx(120));
    CHECK_THROWS_AS(fromBrep("garbage"), KernelError);
}

TEST_CASE("Faces and edges are found by name and measured", "[kernel][query]") {
    Body box = makeBox("f1", {0, 0, 0}, 10, 20, 30);
    for (const auto& n : faceNames(box)) CHECK(nameOf(box, findByName(box, n)) == n);
    for (const auto& n : edgeNames(box)) CHECK(nameOf(box, findByName(box, n)) == n);
    CHECK(findByName(box, "nope").IsNull());

    ShapeMeasure top = measure(findByName(box, "f1:zmax"));
    CHECK(top.kind == ShapeMeasure::Kind::Plane);
    CHECK(top.area == Approx(200.0));
    ShapeMeasure edge = measure(findByName(box, "f1:xmin|f1:ymin"));
    CHECK(edge.kind == ShapeMeasure::Kind::Line);
    CHECK(edge.length == Approx(30.0));

    Body cyl = makeCylinder("f2", {0, 0, 0}, {0, 0, 1}, 5, 10);
    bool sawCircle = false, sawCylinder = false;
    for (const auto& n : edgeNames(cyl)) {
        ShapeMeasure m = measure(findByName(cyl, n));
        if (m.kind == ShapeMeasure::Kind::Circle) {
            sawCircle = true;
            CHECK(m.radius == Approx(5.0));
            CHECK(m.length == Approx(2 * pi * 5));
        }
    }
    for (const auto& n : faceNames(cyl)) {
        ShapeMeasure m = measure(findByName(cyl, n));
        if (m.kind == ShapeMeasure::Kind::Cylinder) sawCylinder = m.radius == Approx(5.0);
    }
    CHECK(sawCircle);
    CHECK(sawCylinder);
}
