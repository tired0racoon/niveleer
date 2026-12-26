// SPDX-License-Identifier: MIT
#include "modeler/print/layout.h"
#include "modeler/print/orientation.h"
#include "test_util.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace modeler;
using namespace modeler::print;
using Catch::Approx;

namespace {

Box3 restedBounds(const kernel::Body& body, const Orientation& o) {
    const Mesh m = kernel::tessellate(body, {0.01, 0.5, false});
    return meshBounds(transformedMesh(m, restOnBed(m, o.rotation)));
}

}  // namespace

TEST_CASE("Matrix helpers", "[print][orientation]") {
    const Matrix4 r = rotationBetween({0, 0, 1}, {1, 0, 0});
    const Vec3 v = transformVector(r, {0, 0, 1});
    CHECK(v.x == Approx(1));
    CHECK(v.z == Approx(0).margin(1e-12));
    const Matrix4 flip = rotationBetween({0, 0, 1}, {0, 0, -1});
    CHECK(transformVector(flip, {0, 0, 1}).z == Approx(-1));
    const Matrix4 q = rotationZMatrix(90);
    CHECK(q[0] == 0);
    CHECK(q[1] == -1);
    const Matrix4 m = multiply(translationMatrix(1, 2, 3), rotationZMatrix(30));
    CHECK(nearlyEqual(fromTrsf(toTrsf(m)), m, 1e-12));
}

TEST_CASE("A box rests on the face it is given", "[print][orientation]") {
    const auto box = kernel::makeBox("f1", {5, 5, 5}, 10, 20, 30);
    // Resting on its +X side: the 10 mm width becomes the height.
    auto o = restOnFace(box, "f1|f1:xmax");
    REQUIRE(o);
    CHECK(o->face == "f1:xmax");
    CHECK(o->down.x == Approx(1));
    CHECK(o->score.height == Approx(10).margin(1e-6));
    CHECK(o->score.contactArea == Approx(20 * 30).epsilon(1e-6));
    CHECK(o->score.overhangArea == Approx(0).margin(1e-9));
    const Box3 b = restedBounds(box, *o);
    CHECK(b.min.z == Approx(0).margin(1e-5));
    CHECK(b.max.z - b.min.z == Approx(10).margin(1e-4));

    // The plain face name works too; on its top it stands 30 mm high.
    o = restOnFace(box, "f1:zmax");
    REQUIRE(o);
    CHECK(o->score.height == Approx(30).margin(1e-6));
    CHECK(restedBounds(box, *o).min.z == Approx(0).margin(1e-5));

    // Unknown faces, and faces of another body, give nothing.
    CHECK_FALSE(restOnFace(box, "f1:nope"));
    CHECK_FALSE(restOnFace(box, "f2|f1:xmax"));
    // A curved face cannot carry the body.
    const auto cyl = kernel::makeCylinder("c1", {0, 0, 0}, {0, 0, 1}, 5, 10);
    for (const auto& name : kernel::faceNames(cyl))
        if (kernel::measure(kernel::findByName(cyl, name)).kind == kernel::ShapeMeasure::Kind::Cylinder)
            CHECK_FALSE(restOnFace(cyl, name));
}

TEST_CASE("The largest flat face carries the body", "[print][orientation]") {
    // A tall slab: the largest faces are its 40 x 30 sides (normal +-Y).
    const auto slab = kernel::makeBox("f1", {0, 0, 0}, 40, 4, 30);
    const auto o = largestFlatFace(slab);
    CHECK(std::abs(o.down.y) == Approx(1));
    CHECK(o.score.height == Approx(4).margin(1e-6));
    CHECK(o.score.contactArea == Approx(40 * 30).epsilon(1e-6));
    CHECK((o.face == "f1:ymin" || o.face == "f1:ymax"));

    // A sphere has no flat face: it stays as designed.
    const auto ball = kernel::makeSphere("s1", {0, 0, 0}, 5);
    const auto b = largestFlatFace(ball);
    CHECK(b.down.z == Approx(-1));
    CHECK(b.face.empty());
}

TEST_CASE("The least overhang orientation beats the design orientation", "[print][orientation]") {
    SECTION("an L-shaped bracket") {
        const auto bracket = print_test::overhangingBracket();
        const auto designed = asDesigned(bracket);
        const auto best = leastOverhang(bracket);
        // As designed, the underside of the 30 x 10 arm hangs in the air.
        CHECK(designed.score.overhangArea == Approx(300).epsilon(0.01));
        CHECK(best.score.overhangArea < designed.score.overhangArea);
        CHECK(best.score.overhangArea == Approx(0).margin(1));
        CHECK(best.score.score < designed.score.score);
        CHECK(best.score.contactArea > 0);
        const Box3 b = restedBounds(bracket, best);
        CHECK(b.min.z == Approx(0).margin(1e-5));
        // Lying on its side (an L flat on the bed) is the obvious answer.
        CHECK(best.score.height == Approx(10).margin(1e-6));
    }
    SECTION("a mushroom flips onto its cap") {
        const auto m = print_test::mushroom();
        const auto designed = asDesigned(m);
        const auto best = leastOverhang(m);
        CHECK(designed.score.overhangArea > 500);  // the cap's underside
        CHECK(best.score.overhangArea < designed.score.overhangArea * 0.1);
        CHECK(best.down.z == Approx(1).margin(1e-6));  // the top of the cap goes down
    }
    SECTION("the overhang angle decides what needs support") {
        const auto bracket = print_test::overhangingBracket();
        const Mesh mesh = scoringMesh(bracket);
        OrientationOptions steep;
        steep.overhangAngle = 89.99;  // only (almost) horizontal ceilings count
        CHECK(scoreOrientation(mesh, {0, 0, -1}, steep).overhangArea == Approx(300).epsilon(0.01));
        OrientationOptions flatOnly;
        flatOnly.overhangAngle = 90;  // nothing needs support
        CHECK(scoreOrientation(mesh, {0, 0, -1}, flatOnly).overhangArea == Approx(0));
    }
}

TEST_CASE("Planar faces of a body", "[print][orientation]") {
    const auto box = kernel::makeBox("f1", {0, 0, 0}, 1, 2, 3);
    const auto faces = planarFaces(box);
    REQUIRE(faces.size() == 6);
    double total = 0;
    for (const auto& f : faces) total += f.area;
    CHECK(total == Approx(2 * (2 + 3 + 6)));
}
