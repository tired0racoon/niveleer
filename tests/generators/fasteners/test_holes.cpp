// Insert holes, bolt holes and nut traps.
// SPDX-License-Identifier: MIT
#include "fixture.h"

#include "modeler/features/fit.h"

using namespace fastener_tests;

namespace {

constexpr double pi = std::numbers::pi;

// A 30 x 30 x 12 block; features go on its top face at (15, 15).
struct Block : Fixture {
    std::string id;
    Block() { id = box(30, 30, 12); }
    std::string top() const { return id + "|" + id + ":zmax"; }
    Json at(Json params) const {
        params["face"] = top();
        params["position"] = Json::array({15, 15, 12});
        return params;
    }
};

double planeZ(const kernel::Body& b, const std::string& name) {
    std::string all;
    for (const auto& n : b.faceNames) all += n + " ";
    INFO("faces: " << all);
    auto f = kernel::planeOfFace(b, name);
    REQUIRE(f);
    return f->origin.z;
}

}  // namespace

TEST_CASE("M3 insert hole has the table diameter and depth", "[fasteners][insert]") {
    Block t;
    const double v0 = 30.0 * 30 * 12;
    const std::string f = t.doc.addFeature("insert_hole", t.at({{"size", "M3"}}));
    auto& m = t.computeOk(f);
    const auto& b = body(m, t.id);
    CHECK(kernel::isValid(b));
    CHECK(hasRadius(b, 2.0));  // 4.0 mm at the default clearance
    CHECK(planeZ(b, f + ":floor") == Approx(12 - 6.7));
    CHECK(countFaces(b, f + ":chamfer") == 1);
    // A cylinder of 4 x 6.7 plus a small chamfer ring.
    const double removed = v0 - volume(b);
    CHECK(removed > pi * 4 * 6.7);
    CHECK(removed < pi * 4 * 6.7 + 4.0);
}

TEST_CASE("Insert hole follows the clearance and adds a relief", "[fasteners][insert]") {
    Block t;
    const std::string f = t.doc.addFeature(
        "insert_hole", t.at({{"size", "M3"}, {"clearance", "0.3 mm"}, {"relief", true}, {"reliefDepth", "2 mm"}}));
    auto& m = t.computeOk(f);
    const auto& b = body(m, t.id);
    CHECK(kernel::isValid(b));
    CHECK(hasRadius(b, 2.1));                // table + 2 * (0.3 - 0.2)
    CHECK(hasRadius(b, (3.0 + 0.6) / 2));    // relief: screw diameter + clearance
    CHECK(planeZ(b, f + ":step") == Approx(12 - 6.7));
    CHECK(planeZ(b, f + ":floor") == Approx(12 - 8.7));
}

TEST_CASE("Custom insert hole and invalid sizes", "[fasteners][insert]") {
    Block t;
    const std::string f = t.doc.addFeature(
        "insert_hole", t.at({{"size", "custom"}, {"diameter", "5 mm"}, {"depth", "4 mm"}, {"chamfer", "0 mm"}}));
    const std::string bad = t.doc.addFeature("insert_hole", t.at({{"size", "M9"}}));
    auto& m = t.compute();
    CHECK(m.status(f).health == features::FeatureHealth::Ok);
    CHECK(hasRadius(body(m, t.id), 2.5));
    CHECK(m.status(bad).health == features::FeatureHealth::Error);
    CHECK(m.status(bad).message.find("M9") != std::string::npos);
}

TEST_CASE("Counterbored bolt hole has ISO 4762 room for the head", "[fasteners][bolt]") {
    Block t;
    const std::string f = t.doc.addFeature("bolt_hole", t.at({{"size", "M3"}, {"head", "counterbore"}}));
    auto& m = t.computeOk(f);
    const auto& b = body(m, t.id);
    CHECK(kernel::isValid(b));
    CHECK(hasRadius(b, 1.7));                   // 3 + 2 * 0.2
    CHECK(hasRadius(b, (5.5 + 0.4) / 2));       // head diameter + clearance
    CHECK(planeZ(b, f + ":seat") == Approx(12 - 3.2));  // head height + clearance
    // Through: nothing left on the axis.
    CHECK_FALSE(inside(b, 15, 15, 0.5));
    CHECK(inside(b, 15 + 3.5, 15, 0.5));
}

TEST_CASE("Countersunk bolt hole is 90 degrees and ISO 10642 wide", "[fasteners][bolt]") {
    Block t;
    const std::string f = t.doc.addFeature("bolt_hole", t.at({{"size", "M4"}, {"head", "countersink"}, {"depth", "8 mm"}}));
    auto& m = t.computeOk(f);
    const auto& b = body(m, t.id);
    CHECK(kernel::isValid(b));
    const Bnd_Box cs = facesBox(b, f + ":countersink");
    const double dk = 8.96 + 0.4;
    CHECK(sizeX(cs) == Approx(dk).margin(0.02));
    double x0, y0, z0, x1, y1, z1;
    cs.Get(x0, y0, z0, x1, y1, z1);
    // 90 degrees: as deep as the radial step.
    CHECK(z1 - z0 == Approx((dk - 4.4) / 2).margin(0.02));
    CHECK(planeZ(b, f + ":floor") == Approx(4));
}

TEST_CASE("Bolt hole ISO 273 series", "[fasteners][bolt]") {
    Block t;
    const std::string f = t.doc.addFeature("bolt_hole", t.at({{"size", "M5"}, {"fit", "coarse"}, {"head", "none"}}));
    auto& m = t.computeOk(f);
    CHECK(hasRadius(body(m, t.id), 5.8 / 2));
}

TEST_CASE("Changing fit_clearance in the document resizes holes", "[fasteners][fit]") {
    Block t;
    const std::string f = t.doc.addFeature("bolt_hole", t.at({{"size", "M3"}, {"head", "none"}}));
    auto& m = t.computeOk(f);
    CHECK(hasRadius(body(m, t.id), 1.5 + features::kDefaultFitClearance));
    generators::setDocumentFitClearance(t.doc, 0.35);
    t.computeOk(f);
    CHECK(hasRadius(body(m, t.id), 1.85));
    CHECK_FALSE(hasRadius(body(m, t.id), 1.7));
    // The feature's own clearance wins over the document.
    Json p = t.doc.feature(f)->params;
    p["clearance"] = "0.1 mm";
    t.doc.setFeatureParams(f, p);
    t.computeOk(f);
    CHECK(hasRadius(body(m, t.id), 1.6));
}

TEST_CASE("Nut trap pocket has the ISO 4032 width across flats", "[fasteners][nut]") {
    Block t;
    const std::string f = t.doc.addFeature("nut_trap", t.at({{"size", "M3"}}));
    auto& m = t.computeOk(f);
    const auto& b = body(m, t.id);
    CHECK(kernel::isValid(b));
    int walls = 0;
    const Bnd_Box pocket = facesBox(b, f + ":pocketWall", &walls);
    CHECK(walls == 6);
    const double s = 5.5 + 0.4;
    CHECK(sizeY(pocket) == Approx(s).margin(1e-3));                    // flats parallel to X
    CHECK(sizeX(pocket) == Approx(2 * s / std::sqrt(3.0)).margin(1e-3));  // corners on X
    CHECK(planeZ(b, f + ":pocketFloor") == Approx(12 - (2.4 + 0.4)));
    CHECK(hasRadius(b, 1.7));  // the bolt hole
    CHECK_FALSE(inside(b, 15, 15, 0.5));
}

TEST_CASE("Nut trap rotation turns the hexagon", "[fasteners][nut]") {
    Block t;
    const std::string f = t.doc.addFeature("nut_trap", t.at({{"size", "M4"}, {"rotation", "90 deg"}}));
    auto& m = t.computeOk(f);
    const Bnd_Box pocket = facesBox(body(m, t.id), f + ":pocketWall");
    CHECK(sizeX(pocket) == Approx(7.4).margin(1e-3));
}

TEST_CASE("Side-slot nut trap runs out of the body", "[fasteners][nut]") {
    Block t;
    const std::string f = t.doc.addFeature("nut_trap", t.at({{"size", "M3"}, {"style", "slot"}, {"depth", "3 mm"}}));
    auto& m = t.computeOk(f);
    const auto& b = body(m, t.id);
    CHECK(kernel::isValid(b));
    CHECK(m.bodies().size() == 1);
    const Bnd_Box slot = facesBox(b, f + ":pocketWall");
    double x0, y0, z0, x1, y1, z1;
    slot.Get(x0, y0, z0, x1, y1, z1);
    CHECK(x1 == Approx(30).margin(1e-3));   // reaches the side of the block
    CHECK(y1 - y0 == Approx(5.9).margin(1e-3));
    // Buried: material above the pocket, the nut space below it, open at the side.
    CHECK(inside(b, 15 + 2.5, 15, 12 - 1.5));
    CHECK_FALSE(inside(b, 15 + 2.5, 15, 12 - 4.0));
    CHECK_FALSE(inside(b, 29.5, 15, 12 - 4.0));
}

TEST_CASE("Sacrificial layer closes the bolt hole above the pocket", "[fasteners][nut]") {
    Block t;
    const std::string f = t.doc.addFeature("nut_trap", t.at({{"size", "M3"}, {"sacrificialLayer", "0.3 mm"}}));
    auto& m = t.computeOk(f);
    const auto& b = body(m, t.id);
    CHECK(kernel::isValid(b));
    const double floor = 12 - 2.8;
    CHECK(inside(b, 15, 15, floor - 0.15));         // the layer
    CHECK_FALSE(inside(b, 15, 15, floor - 1.0));    // the bolt hole below it
    CHECK_FALSE(inside(b, 15, 15, floor + 0.5));    // the pocket
}

TEST_CASE("Hole features report clear errors", "[fasteners]") {
    Fixture t;
    const std::string cyl = t.doc.addFeature("cylinder", {{"center", Json::array({0, 0, 0})}, {"radius", 5}, {"height", 10}});
    const std::string curved = t.doc.addFeature("bolt_hole", {{"face", cyl + "|" + cyl + ":side"}, {"size", "M3"}});
    const std::string missing = t.doc.addFeature("insert_hole", {{"size", "M3"}});
    const std::string miss = t.doc.addFeature(
        "bolt_hole", {{"face", cyl + "|" + cyl + ":top"}, {"position", Json::array({30, 30, 10})}, {"size", "M3"}});
    auto& m = t.compute();
    CHECK(m.status(curved).health == features::FeatureHealth::Error);
    CHECK(m.status(curved).message.find("flat") != std::string::npos);
    CHECK(m.status(missing).health == features::FeatureHealth::Error);
    CHECK(m.status(miss).health == features::FeatureHealth::Error);
}
