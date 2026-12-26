// SPDX-License-Identifier: MIT
#include "shapes.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

using namespace modeler;
using Catch::Approx;
using testshapes::countOf;
using testshapes::prismXZ;
using testshapes::runChecks;

namespace {

bool hasFace(const analysis::Issue& i, const std::string& face) {
    return std::find(i.faceNames.begin(), i.faceNames.end(), face) != i.faceNames.end();
}

}  // namespace

TEST_CASE("A 0.5 mm wall is flagged and a 2 mm wall is not", "[analysis][thin]") {
    const auto thin = kernel::makeBox("t", {0, 0, 0}, 30, 20, 0.5);
    const auto r = runChecks({thin}, {"thin_walls"});
    REQUIRE(countOf(r, "thin_walls") == 1);
    const auto& issue = *r.issuesOf("thin_walls")[0];
    CHECK(issue.value == Approx(0.5).margin(1e-6));
    CHECK(issue.unit == "mm");
    CHECK(issue.severity == analysis::Severity::Warning);
    CHECK(hasFace(issue, "t:zmax"));
    CHECK(hasFace(issue, "t:zmin"));
    REQUIRE(issue.fix);
    CHECK(issue.fix->featureType == "thicken_faces");
    CHECK(issue.fix->params["body"] == "t");
    // Heat follows 1 - t / min: 1 - 0.5 / 0.8.
    const auto& heat = r.bodies[0].heat.at("thin_walls");
    CHECK(*std::max_element(heat.begin(), heat.end()) == Approx(1 - 0.5 / 0.8).margin(1e-4));

    const auto thick = kernel::makeBox("k", {0, 0, 0}, 30, 20, 2);
    CHECK(countOf(runChecks({thick}, {"thin_walls"}), "thin_walls") == 0);

    // Below the nozzle width it is an error.
    const auto paper = kernel::makeBox("p", {0, 0, 0}, 30, 20, 0.3);
    const auto rp = runChecks({paper}, {"thin_walls"});
    REQUIRE(countOf(rp, "thin_walls") == 1);
    CHECK(rp.issuesOf("thin_walls")[0]->severity == analysis::Severity::Error);
}

TEST_CASE("A wall of a hollow box is measured through the material only", "[analysis][thin]") {
    auto outer = kernel::makeBox("o", {0, 0, 0}, 30, 30, 20);
    auto inner = kernel::makeBox("i", {0.6, 0.6, 0.6}, 28.8, 28.8, 20);  // open top, 0.6 mm walls
    auto cup = kernel::boolean(kernel::BooleanOp::Cut, outer, {inner}, "i");
    const auto r = runChecks({cup}, {"thin_walls"});
    REQUIRE(countOf(r, "thin_walls") >= 1);
    for (const auto* i : r.issuesOf("thin_walls")) CHECK(i->value == Approx(0.6).margin(1e-3));
}

TEST_CASE("A 60 degree overhang is flagged, 30 degrees is not, the bed never", "[analysis][overhang]") {
    // A wall with a ledge growing out of it at 60 degrees from vertical.
    const auto steep = prismXZ("s", {{0, 0}, {10, 0}, {10, 5}, {18.66, 10}, {18.66, 12}, {0, 12}}, 10);
    const auto r = runChecks({steep}, {"overhangs"});
    // The face lying on the bed, from the report mesh.
    const auto& mesh = r.bodies[0].mesh;
    std::string bedFace;
    for (std::size_t t = 0; t < mesh.triangleCount(); ++t)
        if (mesh.normal(t).z < -0.999 && mesh.centroid(t).z < 1e-9) bedFace = mesh.faceName(t);
    REQUIRE_FALSE(bedFace.empty());
    std::size_t regions = 0;
    for (const auto* i : r.issuesOf("overhangs")) {
        if (i->severity == analysis::Severity::Info) continue;  // the orientation hint
        ++regions;
        CHECK(i->value == Approx(60).margin(0.5));
        CHECK(i->unit == "deg");
        CHECK_FALSE(hasFace(*i, bedFace));
    }
    CHECK(regions == 1);
    const auto& heat = r.bodies[0].heat.at("overhangs");
    for (std::size_t t = 0; t < mesh.triangleCount(); ++t)
        if (mesh.faceName(t) == bedFace) CHECK(heat[t] == 0.0f);

    const auto gentle = prismXZ("g", {{0, 0}, {10, 0}, {10, 5}, {15, 13.66}, {15, 15.66}, {0, 15.66}}, 10);
    const auto rg = runChecks({gentle}, {"overhangs"});
    CHECK(rg.issuesOf("overhangs").empty());

    // A plain box: its bottom lies on the bed, nothing to report, no heat there.
    const auto box = kernel::makeBox("b", {0, 0, 0}, 20, 20, 10);
    const auto rb = runChecks({box}, {"overhangs"});
    CHECK(rb.issues.empty());
    const auto& boxHeat = rb.bodies[0].heat.at("overhangs");
    CHECK(*std::max_element(boxHeat.begin(), boxHeat.end()) == 0.0f);

    // The same box lifted above another part: its bottom is now an overhang.
    const auto lifted = kernel::makeBox("l", {0, 0, 20}, 20, 20, 10);
    const auto base = kernel::makeBox("base", {30, 0, 0}, 5, 5, 5);
    const auto rl = runChecks({lifted, base}, {"overhangs"}, {}, {{"checks", {{"overhangs", {{"suggestOrientation", false}}}}}});
    REQUIRE(countOf(rl, "overhangs") == 1);
    CHECK(hasFace(*rl.issuesOf("overhangs")[0], "l:zmin"));
}

TEST_CASE("Short bridges are not overhangs, long ones are", "[analysis][overhang]") {
    // A block with a tunnel along Y: its ceiling is a bridge between the walls.
    auto tunnelBlock = [](double width) {
        auto block = kernel::makeBox("b", {0, 0, 0}, 30, 20, 10);
        auto tunnel = kernel::makeBox("t", {15 - width / 2, -1, 0}, width, 22, 4);
        return kernel::boolean(kernel::BooleanOp::Cut, block, {tunnel}, "t");
    };
    const nlohmann::json noHint = {{"checks", {{"overhangs", {{"suggestOrientation", false}}}}}};
    CHECK(countOf(runChecks({tunnelBlock(4)}, {"overhangs"}, {}, noHint), "overhangs") == 0);
    CHECK(countOf(runChecks({tunnelBlock(14)}, {"overhangs"}, {}, noHint), "overhangs") == 1);
}

TEST_CASE("A part with overhangs gets a better orientation suggested", "[analysis][overhang][orientation]") {
    // An upside-down T: printed as given, the arms overhang; on its back it is flat.
    const auto t = prismXZ("t", {{8, 0}, {12, 0}, {12, 10}, {20, 10}, {20, 14}, {0, 14}, {0, 10}, {8, 10}}, 30);
    const auto r = runChecks({t}, {"overhangs"});
    const analysis::Issue* hint = nullptr;
    for (const auto* i : r.issuesOf("overhangs"))
        if (i->severity == analysis::Severity::Info) hint = i;
    REQUIRE(hint);
    REQUIRE(hint->fix);
    CHECK(hint->fix->kind == analysis::FixKind::Layout);
    const auto up = hint->fix->params["up"];
    // Upside down: the top of the T goes on the bed.
    CHECK(up[2].get<double>() == Approx(-1).margin(1e-6));
}

TEST_CASE("Horizontal holes are flagged, vertical ones are not", "[analysis][holes]") {
    auto block = kernel::makeBox("b", {0, 0, 0}, 20, 20, 20);
    auto across = kernel::makeCylinder("h", {10, -1, 10}, {0, 1, 0}, 3, 22);
    auto horizontal = kernel::boolean(kernel::BooleanOp::Cut, block, {across}, "h");
    const auto r = runChecks({horizontal}, {"horizontal_holes"});
    REQUIRE(countOf(r, "horizontal_holes") == 1);
    const auto& i = *r.issuesOf("horizontal_holes")[0];
    CHECK(i.value == Approx(6));
    REQUIRE(i.faceNames.size() == 1);
    CHECK(i.faceNames[0].rfind("h:", 0) == 0);
    REQUIRE(i.fix);
    CHECK(i.fix->featureType == "teardrop_hole");
    CHECK(i.fix->params["face"] == "b|" + i.faceNames[0]);

    auto down = kernel::makeCylinder("v", {10, 10, -1}, {0, 0, 1}, 3, 22);
    auto vertical = kernel::boolean(kernel::BooleanOp::Cut, block, {down}, "v");
    CHECK(countOf(runChecks({vertical}, {"horizontal_holes"}), "horizontal_holes") == 0);

    // A round boss on the outside is not a hole.
    auto boss = kernel::makeCylinder("c", {0, 0, 5}, {1, 0, 0}, 5, 20);
    CHECK(countOf(runChecks({boss}, {"horizontal_holes"}), "horizontal_holes") == 0);

    // Holes below the size threshold print fine.
    auto tiny = kernel::makeCylinder("s", {10, -1, 10}, {0, 1, 0}, 0.75, 22);
    auto small = kernel::boolean(kernel::BooleanOp::Cut, block, {tiny}, "s");
    CHECK(countOf(runChecks({small}, {"horizontal_holes"}), "horizontal_holes") == 0);
}

TEST_CASE("Sharp bed edges are reported with a bed chamfer fix", "[analysis][elephant]") {
    const auto box = kernel::makeBox("b", {0, 0, 0}, 20, 20, 10);
    const auto r = runChecks({box}, {"elephant_foot"});
    REQUIRE(countOf(r, "elephant_foot") == 1);
    const auto& i = *r.issuesOf("elephant_foot")[0];
    CHECK(i.value == 4);
    CHECK(i.faceNames == std::vector<std::string>{"b:zmin"});
    REQUIRE(i.fix);
    CHECK(i.fix->featureType == "bed_chamfer");
    CHECK(i.fix->params["size"] == "0.50 mm");

    // A sphere has no flat bottom: nothing to chamfer.
    CHECK(countOf(runChecks({kernel::makeSphere("s", {0, 0, 0}, 5)}, {"elephant_foot"}), "elephant_foot") == 0);
}

TEST_CASE("Details thinner than the nozzle are flagged", "[analysis][details]") {
    // A plate with a small 0.3 mm fin standing on it.
    auto plate = kernel::makeBox("p", {0, 0, 0}, 20, 20, 3);
    auto fin = kernel::makeBox("f", {10, 8, 3}, 0.3, 3, 1.5);
    auto part = kernel::boolean(kernel::BooleanOp::Join, plate, {fin}, "f");
    const auto r = runChecks({part}, {"small_details", "thin_walls"});
    REQUIRE(countOf(r, "small_details") == 1);
    CHECK(r.issuesOf("small_details")[0]->value == Approx(0.3).margin(1e-3));
    CHECK(countOf(r, "thin_walls") == 0);  // a detail, not a wall
    // A 0.6 mm fin is above the nozzle width.
    auto fin6 = kernel::makeBox("f", {10, 8, 3}, 0.6, 3, 1.5);
    auto part6 = kernel::boolean(kernel::BooleanOp::Join, plate, {fin6}, "f");
    CHECK(countOf(runChecks({part6}, {"small_details"}), "small_details") == 0);
}

TEST_CASE("A tall thin pin is unstable, a cube is not", "[analysis][stability]") {
    const auto pin = kernel::makeCylinder("pin", {0, 0, 0}, {0, 0, 1}, 1.5, 30);
    const auto r = runChecks({pin}, {"stability"});
    REQUIRE(countOf(r, "stability") == 1);
    const auto& i = *r.issuesOf("stability")[0];
    CHECK(i.value == Approx(std::atan2(1.5, 15) * 180 / 3.141592653589793).margin(0.5));
    REQUIRE(i.fix);
    // Lying down it rests on a line, so a brim is the way to go.
    bool brim = i.fix->kind == analysis::FixKind::Slicer;
    for (const auto& a : i.alternatives) brim = brim || a.kind == analysis::FixKind::Slicer;
    CHECK(brim);

    CHECK(countOf(runChecks({kernel::makeBox("c", {0, 0, 0}, 20, 20, 20)}, {"stability"}), "stability") == 0);

    // A cone on its tip falls over.
    const auto cone = kernel::makeCone("k", {0, 0, 0}, {0, 0, 1}, 0.01, 10, 20);
    const auto rc = runChecks({cone}, {"stability"});
    REQUIRE(countOf(rc, "stability") == 1);
    REQUIRE(rc.issuesOf("stability")[0]->fix);
    CHECK(rc.issuesOf("stability")[0]->fix->kind == analysis::FixKind::Layout);  // stand it on its base
}

TEST_CASE("Parts larger than the bed are flagged with a turn or split", "[analysis][oversize]") {
    analysis::PrintSettings s;  // 220 x 220 x 250
    CHECK(countOf(runChecks({kernel::makeBox("ok", {0, 0, 0}, 200, 200, 200)}, {"oversize"}, s), "oversize") == 0);

    // Fits only across the diagonal.
    const auto bar = kernel::makeBox("bar", {0, 0, 0}, 250, 20, 10);
    const auto r = runChecks({bar}, {"oversize"}, s);
    REQUIRE(countOf(r, "oversize") == 1);
    const auto& i = *r.issuesOf("oversize")[0];
    CHECK(i.severity == analysis::Severity::Error);
    CHECK(i.value == Approx(30));
    REQUIRE(i.fix);
    CHECK(i.fix->kind == analysis::FixKind::Layout);
    const double turn = std::abs(i.fix->params["rotateZ"].get<double>());
    CHECK(turn > 20);
    CHECK(turn < 70);

    // Too tall: lay it down.
    const auto tower = kernel::makeBox("tower", {0, 0, 0}, 20, 20, 260);  // lying down it fits diagonally
    const auto rt = runChecks({tower}, {"oversize"}, s);
    REQUIRE(countOf(rt, "oversize") == 1);
    REQUIRE(rt.issuesOf("oversize")[0]->fix);
    const auto upj = rt.issuesOf("oversize")[0]->fix->params["up"];
    CHECK(std::abs(upj[2].get<double>()) < 1e-6);

    // Too big any way: split.
    const auto beam = kernel::makeBox("beam", {0, 0, 0}, 400, 20, 10);
    const auto rs = runChecks({beam}, {"oversize"}, s);
    REQUIRE(countOf(rs, "oversize") == 1);
    REQUIRE(rs.issuesOf("oversize")[0]->fix);
    CHECK(rs.issuesOf("oversize")[0]->fix->kind == analysis::FixKind::Advice);
    CHECK(rs.issuesOf("oversize")[0]->fix->params["pieces"].get<int>() == 2);

    // A round bed: turning does not help, the circle decides.
    analysis::PrintSettings round;
    round.roundBed = true;
    round.bedX = round.bedY = 200;
    CHECK(countOf(runChecks({kernel::makeBox("sq", {0, 0, 0}, 130, 130, 10)}, {"oversize"}, round), "oversize") == 0);
    CHECK(countOf(runChecks({kernel::makeBox("sq", {0, 0, 0}, 150, 150, 10)}, {"oversize"}, round), "oversize") == 1);
}

TEST_CASE("Parts printed in place need clearance", "[analysis][clearance]") {
    const auto a = kernel::makeBox("a", {0, 0, 0}, 10, 10, 10);
    const auto close = kernel::makeBox("b", {10.1, 0, 0}, 5, 10, 10);
    const auto r = runChecks({a, close}, {"clearance"});
    REQUIRE(countOf(r, "clearance") == 1);
    const auto& i = *r.issuesOf("clearance")[0];
    CHECK(i.severity == analysis::Severity::Warning);
    CHECK(i.value == Approx(0.1).margin(1e-6));
    CHECK(i.bodyId == "b");  // the smaller part gets the fix
    CHECK(i.relatedBodies == std::vector<std::string>{"a"});
    CHECK(hasFace(i, "b:xmin"));
    REQUIRE(i.fix);
    CHECK(i.fix->featureType == "thicken_faces");
    CHECK(i.fix->params["distance"] == "-0.25 mm");

    const auto far = kernel::makeBox("b", {10.5, 0, 0}, 5, 10, 10);
    CHECK(countOf(runChecks({a, far}, {"clearance"}), "clearance") == 0);

    const auto overlap = kernel::makeBox("b", {9, 0, 0}, 5, 10, 10);
    const auto ro = runChecks({a, overlap}, {"clearance"});
    REQUIRE(countOf(ro, "clearance") == 1);
    CHECK(ro.issuesOf("clearance")[0]->severity == analysis::Severity::Error);
    CHECK(ro.issuesOf("clearance")[0]->value == Approx(-100).margin(1e-6));
}

TEST_CASE("A load across the layers is flagged and an orientation suggested", "[analysis][load]") {
    const auto bar = kernel::makeBox("bar", {0, 0, 0}, 60, 10, 10);
    auto withLoad = [&](kernel::Vec3 load) {
        auto reg = analysis::CheckRegistry::withBuiltins();
        for (const auto* c : reg.all()) reg.setEnabled(c->id(), c->id() == std::string("load_direction"));
        analysis::AnalysisRequest req;
        req.bodies.push_back({bar, std::nullopt, load});
        return analysis::analyze(req, reg);
    };
    const auto pulled = withLoad({0, 0, 1});
    REQUIRE(countOf(pulled, "load_direction") == 1);
    const auto& i = *pulled.issuesOf("load_direction")[0];
    CHECK(i.value == Approx(90));
    REQUIRE(i.fix);
    const auto up = i.fix->params["up"];
    CHECK(std::abs(up[2].get<double>()) < 0.3);  // the load ends up along the layers
    CHECK(countOf(withLoad({1, 0, 0}), "load_direction") == 0);
    CHECK(countOf(withLoad({1, 0, 0.3}), "load_direction") == 0);
}
