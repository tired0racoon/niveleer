// SPDX-License-Identifier: MIT
#include "shapes.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <numbers>

using namespace modeler;
using Catch::Approx;
using core::Json;
using testshapes::countOf;
using testshapes::runChecks;

namespace {

features::FeatureRegistry registryWithRepairs() {
    auto reg = features::FeatureRegistry::withBuiltins();
    analysis::registerAnalysisFeatures(reg);
    return reg;
}

// A 20 mm block with a 6 mm hole along Y through its middle.
struct HoleBlock {
    core::Document doc;
    std::string box;
    HoleBlock() {
        box = doc.addFeature("box", {{"corner", Json::array({0, 0, 0})}, {"width", "20"}, {"depth", "20"}, {"height", "20"}});
        const std::string cyl = doc.addFeature(
            "cylinder", {{"center", Json::array({10, -1, 10})}, {"axis", Json::array({0, 1, 0})}, {"radius", "3"}, {"height", "22"}});
        doc.addFeature("combine", {{"target", box}, {"tools", Json::array({cyl})}, {"operation", "cut"}});
    }
};

std::size_t faceCount(const kernel::Body& b) { return b.faceNames.size(); }

}  // namespace

TEST_CASE("The teardrop fix makes a horizontal hole pass", "[analysis][repair][teardrop]") {
    HoleBlock hb;
    const auto reg = registryWithRepairs();
    features::Model model(hb.doc, reg);
    model.recompute();
    REQUIRE_FALSE(model.hasErrors());
    const double before = kernel::massProperties(model.bodies()[0]).volume;

    auto report = runChecks({model.bodies()[0]}, {"horizontal_holes"});
    REQUIRE(countOf(report, "horizontal_holes") == 1);
    const analysis::Fix fix = *report.issuesOf("horizontal_holes")[0]->fix;

    // Apply the suggested fix as an ordinary history feature.
    const std::string fid = hb.doc.addFeature(fix.featureType, fix.params);
    model.recompute();
    INFO(model.status(fid).message);
    REQUIRE(model.status(fid).health == features::FeatureHealth::Ok);
    REQUIRE(model.bodies().size() == 1);
    const auto& fixed = model.bodies()[0];
    CHECK(kernel::isValid(fixed));
    CHECK(kernel::topology(fixed).solids == 1);
    // The added void: the two triangles between the roof lines and the circle,
    // r^2 (1 - pi/4) for 45 degrees, times the length.
    const double added = 9 * (1 - std::numbers::pi / 4) * 20;
    CHECK(before - kernel::massProperties(fixed).volume == Approx(added).epsilon(0.02));
    // The outer box is untouched.
    for (const char* f : {":xmin", ":xmax", ":zmin", ":zmax"})
        CHECK(std::find(fixed.faceNames.begin(), fixed.faceNames.end(), hb.box + f) != fixed.faceNames.end());
    const auto [lo, hi] = kernel::boundingBox(fixed);
    CHECK(hi.z == Approx(20).margin(1e-6));

    // The fixed hole passes the check.
    CHECK(countOf(runChecks({fixed}, {"horizontal_holes"}), "horizontal_holes") == 0);

    // A flat top works too, and takes away a little less.
    core::Document doc2 = hb.doc;
    Json p = fix.params;
    p["flatTop"] = true;
    doc2.setFeatureParams(fid, p);
    features::Model m2(doc2, reg);
    m2.recompute();
    REQUIRE(m2.status(fid).health == features::FeatureHealth::Ok);
    CHECK(kernel::isValid(m2.bodies()[0]));
    const double flatRemoved = before - kernel::massProperties(m2.bodies()[0]).volume;
    CHECK(flatRemoved > 0);
    CHECK(flatRemoved < added);
    CHECK(countOf(runChecks({m2.bodies()[0]}, {"horizontal_holes"}), "horizontal_holes") == 0);
}

TEST_CASE("The teardrop works on a blind hole and refuses wrong faces", "[analysis][repair][teardrop]") {
    auto block = kernel::makeBox("b", {0, 0, 0}, 20, 20, 20);
    auto blind = kernel::makeCylinder("h", {10, -1, 10}, {0, 1, 0}, 3, 11);  // 10 mm deep
    block = kernel::boolean(kernel::BooleanOp::Cut, block, {blind}, "h");
    const auto r = runChecks({block}, {"horizontal_holes"});
    REQUIRE(countOf(r, "horizontal_holes") == 1);
    const std::string face = r.issuesOf("horizontal_holes")[0]->faceNames[0];
    const auto out = analysis::teardropHole(block, face, {0, 0, 1}, std::numbers::pi / 4, false, "t1");
    CHECK(kernel::isValid(out));
    // Only the 10 mm of the hole grew.
    const double removed = kernel::massProperties(block).volume - kernel::massProperties(out).volume;
    CHECK(removed == Approx(9 * (1 - std::numbers::pi / 4) * 10).epsilon(0.03));
    CHECK(countOf(runChecks({out}, {"horizontal_holes"}), "horizontal_holes") == 0);

    // Not a cylinder.
    CHECK_THROWS_AS(analysis::teardropHole(block, "b:zmax", {0, 0, 1}, 0.78, false, "t2"), features::FeatureError);
    // The hole stands upright when "up" runs along it.
    CHECK_THROWS_AS(analysis::teardropHole(block, face, {0, 1, 0}, 0.78, false, "t3"), features::FeatureError);
    // An outside cylinder is not a hole.
    const auto rod = kernel::makeCylinder("r", {0, 0, 5}, {1, 0, 0}, 5, 20);
    std::string side;
    for (const auto& n : rod.faceNames)
        if (kernel::measure(kernel::findByName(rod, n)).kind == kernel::ShapeMeasure::Kind::Cylinder) side = n;
    REQUIRE_FALSE(side.empty());
    CHECK_THROWS_AS(analysis::teardropHole(rod, side, {0, 0, 1}, 0.78, false, "t4"), features::FeatureError);
}

TEST_CASE("Thicken faces makes a thin wall pass", "[analysis][repair][thicken]") {
    core::Document doc;
    const std::string box =
        doc.addFeature("box", {{"corner", Json::array({0, 0, 0})}, {"width", "30"}, {"depth", "20"}, {"height", "0.5"}});
    const auto reg = registryWithRepairs();
    features::Model model(doc, reg);
    model.recompute();
    auto report = runChecks({model.bodies()[0]}, {"thin_walls"});
    REQUIRE(countOf(report, "thin_walls") == 1);
    const analysis::Fix fix = *report.issuesOf("thin_walls")[0]->fix;
    CHECK(fix.params["distance"] == "0.20 mm");  // (0.8 - 0.5) / 2, rounded up to 0.05

    const std::string fid = doc.addFeature(fix.featureType, fix.params);
    model.recompute();
    INFO(model.status(fid).message);
    REQUIRE(model.status(fid).health == features::FeatureHealth::Ok);
    const auto& b = model.bodies()[0];
    CHECK(kernel::isValid(b));
    CHECK(faceCount(b) == 6);
    const auto [lo, hi] = kernel::boundingBox(b);
    CHECK(hi.z - lo.z == Approx(0.9).margin(1e-6));
    CHECK(hi.x - lo.x == Approx(30).margin(1e-6));  // only the chosen faces moved
    // The moved faces keep their names, so later features still find them.
    CHECK(std::find(b.faceNames.begin(), b.faceNames.end(), box + ":zmax") != b.faceNames.end());
    CHECK(std::find(b.faceNames.begin(), b.faceNames.end(), box + ":zmin") != b.faceNames.end());
    CHECK(countOf(runChecks({b}, {"thin_walls"}), "thin_walls") == 0);
}

TEST_CASE("Thicken faces moves curved faces and thins with a negative distance", "[analysis][repair][thicken]") {
    const auto pin = kernel::makeCylinder("p", {0, 0, 0}, {0, 0, 1}, 3, 10);
    std::string side;
    for (const auto& n : pin.faceNames)
        if (kernel::measure(kernel::findByName(pin, n)).kind == kernel::ShapeMeasure::Kind::Cylinder) side = n;
    REQUIRE_FALSE(side.empty());
    const auto thinner = analysis::thickenFaces(pin, {side}, -0.5, "t1");
    CHECK(kernel::isValid(thinner));
    CHECK(kernel::massProperties(thinner).volume == Approx(std::numbers::pi * 2.5 * 2.5 * 10).epsilon(1e-4));
    const auto thicker = analysis::thickenFaces(pin, {side}, 0.5, "t2");
    CHECK(kernel::isValid(thicker));
    CHECK(kernel::massProperties(thicker).volume == Approx(std::numbers::pi * 3.5 * 3.5 * 10).epsilon(1e-4));

    // Two boxes 0.1 mm apart: the clearance fix opens the gap.
    const auto a = kernel::makeBox("a", {0, 0, 0}, 10, 10, 10);
    const auto c = kernel::makeBox("c", {10.1, 0, 0}, 5, 10, 10);
    auto rep = runChecks({a, c}, {"clearance"});
    REQUIRE(countOf(rep, "clearance") == 1);
    const auto& fix = *rep.issuesOf("clearance")[0]->fix;
    core::Document doc;
    // Recreate the two boxes as features so the fix can apply to them.
    doc.addFeature("box", {{"corner", Json::array({0, 0, 0})}, {"width", "10"}, {"depth", "10"}, {"height", "10"}});
    const std::string cid =
        doc.addFeature("box", {{"corner", Json::array({10.1, 0, 0})}, {"width", "5"}, {"depth", "10"}, {"height", "10"}});
    Json params = fix.params;
    params["body"] = cid;
    params["faces"] = Json::array({cid + "|" + cid + ":xmin"});
    const auto reg = registryWithRepairs();
    const std::string fid = doc.addFeature("thicken_faces", params);
    features::Model model(doc, reg);
    model.recompute();
    REQUIRE(model.status(fid).health == features::FeatureHealth::Ok);
    CHECK(countOf(runChecks(model.bodies(), {"clearance"}), "clearance") == 0);

    CHECK_THROWS_AS(analysis::thickenFaces(pin, {}, 0.5, "t3"), features::FeatureError);
    CHECK_THROWS_AS(analysis::thickenFaces(pin, {side}, 0.0, "t4"), features::FeatureError);
    CHECK_THROWS_AS(analysis::thickenFaces(pin, {"p:nope"}, 0.5, "t5"), features::FeatureError);
}

TEST_CASE("Bed chamfer bevels only the bed contour", "[analysis][repair][bed]") {
    core::Document doc;
    const std::string box =
        doc.addFeature("box", {{"corner", Json::array({0, 0, 0})}, {"width", "20"}, {"depth", "20"}, {"height", "10"}});
    const auto reg = registryWithRepairs();
    features::Model model(doc, reg);
    model.recompute();
    const auto before = model.bodies()[0];
    CHECK(analysis::bedFaces(before, {0, 0, 1}, 0.05) == std::vector<std::string>{box + ":zmin"});
    CHECK(analysis::bedContourEdges(before, {0, 0, 1}, 0.05).size() == 4);

    auto report = runChecks({before}, {"elephant_foot"});
    REQUIRE(countOf(report, "elephant_foot") == 1);
    const std::string fid = doc.addFeature("bed_chamfer", report.issuesOf("elephant_foot")[0]->fix->params);
    model.recompute();
    INFO(model.status(fid).message);
    REQUIRE(model.status(fid).health == features::FeatureHealth::Ok);
    const auto& b = model.bodies()[0];
    CHECK(kernel::isValid(b));
    CHECK(faceCount(b) == 10);  // four chamfer faces added
    // Every new face sits at the bottom; the top edges stay sharp.
    for (const auto& n : b.faceNames) {
        if (n.rfind(fid + ":", 0) != 0) continue;
        const auto f = kernel::findByName(b, n);
        double zmax = 0;
        {
            const auto [flo, fhi] = kernel::boundingBox(kernel::Body{"x", "", true, f, {}});
            zmax = fhi.z;
        }
        CHECK(zmax <= 0.5 + 1e-6);
    }
    CHECK(analysis::bedContourEdges(b, {0, 0, 1}, 0.05).empty());
    CHECK(countOf(runChecks({b}, {"elephant_foot"}), "elephant_foot") == 0);
    CHECK(kernel::massProperties(b).volume == Approx(20 * 20 * 10 - 4 * 20 * 0.5 * 0.5 / 2).epsilon(1e-3));
    const auto [lo, hi] = kernel::boundingBox(b);
    CHECK(hi.z == Approx(10));

    // With a placement that stands the box on its side, the side face is the bed.
    core::Document doc2;
    const std::string box2 =
        doc2.addFeature("box", {{"corner", Json::array({0, 0, 0})}, {"width", "20"}, {"depth", "20"}, {"height", "10"}});
    // Turn -90 degrees about Y: +X goes to +Z, so the xmin face ends up on the bed.
    const std::string fid2 = doc2.addFeature(
        "bed_chamfer", {{"body", box2}, {"size", "0.4 mm"}, {"placement", Json::array({0, 0, -1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1})}});
    features::Model m2(doc2, reg);
    m2.recompute();
    REQUIRE(m2.status(fid2).health == features::FeatureHealth::Ok);
    const auto [lo2, hi2] = kernel::boundingBox(m2.bodies()[0]);
    (void)lo2;
    CHECK(hi2.z == Approx(10));
    CHECK(faceCount(m2.bodies()[0]) == 10);

    // A sphere has no bed face.
    CHECK_THROWS_AS(analysis::bedChamfer(kernel::makeSphere("s", {0, 0, 0}, 5), {0, 0, 1}, 0.5, 0.05, "c"),
                    features::FeatureError);
}

TEST_CASE("Repair commands are described for the generated panels", "[analysis][repair][commands]") {
    const auto reg = registryWithRepairs();
    const auto cmds = analysis::analysisCommands();
    REQUIRE(cmds.size() == 3);
    for (const auto& c : cmds) {
        CHECK(reg.find(c.featureType) != nullptr);
        CHECK_FALSE(c.name.empty());
        CHECK_FALSE(c.inputs.empty());
        // Round trip through JSON, as plugins and the UI see them.
        const auto back = features::commandFromJson(features::toJson(c));
        CHECK(features::toJson(back) == features::toJson(c));
    }
    CHECK(cmds[1].arrows.size() == 1);
}

