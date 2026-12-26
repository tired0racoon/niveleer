// Joint generators: valid solids, expected sizes, clearance applied.
// SPDX-License-Identifier: MIT
#include "modeler/generators/joints.h"

#include "test_helpers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <numbers>

using namespace modeler;
using Catch::Approx;
using core::Json;
using gentest::boxParams;

namespace {

features::FeatureRegistry registry() {
    auto reg = features::FeatureRegistry::withBuiltins();
    generators::registerJointFeatures(reg);
    return reg;
}

double shoelace(const std::vector<std::pair<double, double>>& p) {
    double a = 0;
    for (std::size_t i = 0; i < p.size(); ++i) {
        const auto& [x0, y0] = p[i];
        const auto& [x1, y1] = p[(i + 1) % p.size()];
        a += x0 * y1 - x1 * y0;
    }
    return std::abs(a) / 2;
}

}  // namespace

TEST_CASE("Snap fit adds a hook of the expected size", "[joints][snap_fit]") {
    const auto reg = registry();
    core::Document doc;
    const std::string base = doc.addFeature("box", boxParams(0, 0, 0, 20, 20, 5));
    features::Model m(doc, reg);
    m.recompute();
    const double v0 = gentest::volume(m, base);
    const std::string f = doc.addFeature("snap_fit", {{"face", base + "|" + base + ":zmax"}});
    gentest::requireOk(m, f);

    // Default hook: L 12, w 6, t 2, tip 1.2, depth 1.2, 30 deg lead-in, 90 deg catch.
    const double rise = 1.2 / std::tan(30 * std::numbers::pi / 180), land = 0.2 + 0.25 * 1.2;
    const double zr = 12 - rise - land;
    const double area = shoelace({{-1, 0}, {1, 0}, {0.2, zr}, {1.4, zr}, {1.4, 12 - rise}, {0.2, 12}, {-1, 12}});
    const auto& b = gentest::body(m, base);
    CHECK(kernel::isValid(b));
    CHECK(gentest::volume(m, base) == Approx(v0 + area * 6).epsilon(1e-6));
    CHECK(kernel::boundingBox(b).second.z == Approx(17).margin(1e-6));
    // The faces of the hook carry names from the feature.
    bool named = false;
    for (const auto& n : b.faceNames) named |= n.rfind(f + ":snap.catch", 0) == 0;
    CHECK(named);
}

TEST_CASE("Snap fit catch pocket keeps the clearance", "[joints][snap_fit]") {
    for (double c : {0.2, 0.4}) {
        const auto reg = registry();
        core::Document doc;
        gentest::setClearance(doc, c);
        const std::string base = doc.addFeature("box", boxParams(-10, -10, 0, 20, 20, 5));
        // Mating block in front of the hook, overlapping its head.
        const std::string mate = doc.addFeature("box", boxParams(1 + c, -6, 9, 8, 12, 12));
        const std::string f = doc.addFeature("snap_fit", {{"face", base + "|" + base + ":zmax"}, {"catchBody", mate}});
        features::Model m(doc, reg);
        gentest::requireOk(m, f);
        const auto& hook = gentest::body(m, base);
        const auto& catchBody = gentest::body(m, mate);
        CHECK(kernel::isValid(catchBody));
        CHECK_FALSE(kernel::interferes(hook, catchBody));
        CHECK(kernel::distance(hook, catchBody) == Approx(c).margin(1e-4));
    }
}

TEST_CASE("Snap fit rejects bad input", "[joints][snap_fit]") {
    const auto reg = registry();
    core::Document doc;
    const std::string base = doc.addFeature("box", boxParams(0, 0, 0, 20, 20, 5));
    const std::string f = doc.addFeature("snap_fit", {{"face", base + "|" + base + ":zmax"}, {"hookDepth", 8}});
    features::Model m(doc, reg);
    gentest::requireError(m, f);
    const std::string g = doc.addFeature("snap_fit", {{"face", "nope|x"}});
    gentest::requireError(m, g);
}

TEST_CASE("Dovetail rail and groove with clearance", "[joints][dovetail]") {
    auto grooveArea = [](double w, double h, double flare, double c) {
        const double half = w / 2 + c / std::cos(flare), hh = h + c;
        return 2 * (half * hh + std::tan(flare) * hh * hh / 2);
    };
    const double flare = 15 * std::numbers::pi / 180;
    double removed[2] = {0, 0};
    int k = 0;
    for (double c : {0.2, 0.4}) {
        const auto reg = registry();
        core::Document doc;
        gentest::setClearance(doc, c);
        const std::string a = doc.addFeature("box", boxParams(0, 0, 0, 40, 20, 10));
        const std::string b = doc.addFeature("box", boxParams(0, 0, 10, 40, 20, 10));
        features::Model m(doc, reg);
        m.recompute();
        const double va = gentest::volume(m, a), vb = gentest::volume(m, b);
        const std::string f = doc.addFeature(
            "dovetail", {{"face", a + "|" + a + ":zmax"}, {"targetBody", b}, {"length", 30}, {"rotation", 90}});
        gentest::requireOk(m, f);
        const auto& A = gentest::body(m, a);
        const auto& B = gentest::body(m, b);
        CHECK(kernel::isValid(A));
        CHECK(kernel::isValid(B));
        // Rail: trapezoid 8 wide at the root, 4 high, 15 deg flare, 30 long.
        const double railArea = 2 * (4.0 * 4 + std::tan(flare) * 16 / 2);
        CHECK(gentest::volume(m, a) == Approx(va + railArea * 30).epsilon(1e-6));
        // Groove: the rail grown by the clearance, 2c longer.
        removed[k] = vb - gentest::volume(m, b);
        CHECK(removed[k] == Approx(grooveArea(8, 4, flare, c) * (30 + 2 * c)).epsilon(1e-6));
        CHECK_FALSE(kernel::interferes(A, B));
        ++k;
    }
    CHECK(removed[1] > removed[0]);
}

TEST_CASE("Dovetail splits a part into two that slide together", "[joints][dovetail]") {
    const auto reg = registry();
    core::Document doc;
    const std::string a = doc.addFeature("box", boxParams(0, 0, 0, 40, 20, 20));
    const std::string f = doc.addFeature("dovetail", {{"mode", "split"}, {"body", a}, {"plane", "XY"}, {"offset", 8}});
    features::Model m(doc, reg);
    gentest::requireOk(m, f);
    REQUIRE(m.bodies().size() == 2);
    const auto& lower = gentest::body(m, a);
    const auto& upper = gentest::body(m, f + ".b1");
    CHECK(kernel::isValid(lower));
    CHECK(kernel::isValid(upper));
    CHECK_FALSE(kernel::interferes(lower, upper));
    // The rail runs through the whole part: the lower part reaches up to 8 + 4.
    CHECK(kernel::boundingBox(lower).second.z == Approx(12).margin(1e-6));
    const double total = gentest::volume(m, a) + gentest::volume(m, f + ".b1");
    CHECK(total < 40 * 20 * 20);
    CHECK(total > 40 * 20 * 20 - 40 * 5);  // only the clearance shell is lost
}

TEST_CASE("Press-fit pins across a split", "[joints][press_pin]") {
    for (const char* fit : {"slip", "press"}) {
        for (double c : {0.2, 0.3}) {
            const auto reg = registry();
            core::Document doc;
            gentest::setClearance(doc, c);
            const std::string a = doc.addFeature("box", boxParams(0, 0, 0, 30, 20, 10));
            const std::string b = doc.addFeature("box", boxParams(0, 0, 10, 30, 20, 10));
            const std::string f = doc.addFeature(
                "press_pin", {{"face", a + "|" + a + ":zmax"},
                              {"body2", b},
                              {"fit", fit},
                              {"points", Json::array({Json::array({8, 10, 10}), Json::array({22, 10, 10})})}});
            features::Model m(doc, reg);
            gentest::requireOk(m, f);
            REQUIRE(m.bodies().size() == 4);
            const auto& pin = gentest::body(m, f + ".pin1");
            CHECK(kernel::isValid(pin));
            CHECK(pin.name == "Pin 1");
            const auto [lo, hi] = kernel::boundingBox(pin);
            CHECK(hi.z - lo.z == Approx(6 + 6 - 2 * c).margin(1e-6));
            CHECK(hi.x - lo.x == Approx(4).margin(1e-6));
            const double gap = std::string(fit) == "slip" ? c : c - 0.1;
            CHECK(kernel::distance(pin, gentest::body(m, a)) == Approx(gap).margin(1e-5));
            CHECK(kernel::distance(pin, gentest::body(m, b)) == Approx(gap).margin(1e-5));
            CHECK(kernel::isValid(gentest::body(m, a)));
        }
    }
}

TEST_CASE("Living hinge thins a band of a plate", "[joints][living_hinge]") {
    const auto reg = registry();
    core::Document doc;
    const std::string p = doc.addFeature("box", boxParams(0, 0, 0, 60, 30, 3));
    features::Model m(doc, reg);
    m.recompute();
    const double v0 = gentest::volume(m, p);
    const std::string f = doc.addFeature("living_hinge", {{"face", p + "|" + p + ":zmax"}, {"style", "thin"}});
    gentest::requireOk(m, f);
    // Groove 8 wide leaving 0.6 mm; bottom corners rounded with r = 1.2.
    const double d = 3 - 0.6, r = 1.2;
    const double area = 8 * d - 2 * (1 - std::numbers::pi / 4) * r * r;
    CHECK(gentest::volume(m, p) == Approx(v0 - area * 60).epsilon(1e-4));
    CHECK(kernel::isValid(gentest::body(m, p)));

    const std::string g = doc.addFeature("living_hinge", {{"face", p + "|" + p + ":zmax"},
                                                          {"style", "slots"},
                                                          {"position", Json::array({30, 6, 3})}});
    gentest::requireOk(m, g);
    CHECK(kernel::isValid(gentest::body(m, p)));
    CHECK(gentest::volume(m, p) < v0 - area * 60 - 10);
    CHECK(m.bodies().size() == 1);
}

TEST_CASE("Living hinge joins two plates", "[joints][living_hinge]") {
    const auto reg = registry();
    core::Document doc;
    const std::string a = doc.addFeature("box", boxParams(0, 0, 0, 40, 20, 3));
    const std::string b = doc.addFeature("box", boxParams(0, 24, 0, 40, 20, 3));
    const std::string f = doc.addFeature("living_hinge", {{"mode", "join"}, {"face", a + "|" + a + ":zmax"}, {"body2", b}});
    features::Model m(doc, reg);
    gentest::requireOk(m, f);
    REQUIRE(m.bodies().size() == 1);
    CHECK(kernel::isValid(gentest::body(m, a)));
    // Two plates plus the strip across the 4 mm gap (0.6 thick, 40 long).
    CHECK(gentest::volume(m, a) == Approx(2 * 40 * 20 * 3 + 0.6 * 4 * 40).epsilon(1e-6));
}

TEST_CASE("Print-in-place hinge keeps the clearance between its leaves", "[joints][hinge]") {
    double gaps[2] = {0, 0};
    int k = 0;
    for (double c : {0.3, 0.5}) {
        const auto reg = registry();
        core::Document doc;
        gentest::setClearance(doc, c);
        const std::string f = doc.addFeature("print_in_place_hinge", Json::object());
        features::Model m(doc, reg);
        gentest::requireOk(m, f);
        REQUIRE(m.bodies().size() == 2);
        const auto& a = gentest::body(m, f);
        const auto& b = gentest::body(m, f + ".b1");
        CHECK(a.name == "Hinge leaf A");
        CHECK(kernel::isValid(a));
        CHECK(kernel::isValid(b));
        CHECK(kernel::topology(a).solids == 1);
        CHECK(kernel::topology(b).solids == 1);
        CHECK_FALSE(kernel::interferes(a, b));
        gaps[k] = kernel::distance(a, b);
        CHECK(gaps[k] == Approx(c).margin(1e-5));
        // The hinge rests on z = 0 and spans 30 x 30.
        const auto [lo, hi] = kernel::boundingBox(a);
        CHECK(lo.z == Approx(0).margin(1e-6));
        CHECK(hi.x - lo.x == Approx(30).margin(1e-6));
        ++k;
    }
    CHECK(gaps[1] > gaps[0]);
}

TEST_CASE("Print-in-place hinge on a face and with a feature clearance", "[joints][hinge]") {
    const auto reg = registry();
    core::Document doc;
    const std::string base = doc.addFeature("box", boxParams(0, 0, 0, 50, 50, 5));
    const std::string f = doc.addFeature(
        "print_in_place_hinge", {{"face", base + "|" + base + ":zmax"}, {"clearance", "0.35 mm"}, {"knuckles", 7}});
    features::Model m(doc, reg);
    gentest::requireOk(m, f);
    const auto& a = gentest::body(m, f);
    CHECK(kernel::boundingBox(a).first.z == Approx(5).margin(1e-6));
    CHECK(kernel::distance(a, gentest::body(m, f + ".b1")) == Approx(0.35).margin(1e-5));
    const std::string bad = doc.addFeature("print_in_place_hinge", {{"knuckles", 4}});
    gentest::requireError(m, bad);
}

TEST_CASE("Joint commands round-trip through JSON", "[joints][descriptor]") {
    const auto reg = registry();
    const auto cmds = generators::jointCommands();
    REQUIRE(cmds.size() == 5);
    for (const auto& c : cmds) {
        INFO(c.id);
        CHECK(c.group == "Joints");
        CHECK(c.tab == "Model");
        CHECK(c.icon.rfind("<svg", 0) == 0);
        CHECK(reg.find(c.featureType) != nullptr);
        CHECK_FALSE(c.inputs.empty());
        const Json j = features::toJson(c);
        const auto back = features::commandFromJson(Json::parse(j.dump()));
        CHECK(features::toJson(back) == j);
        for (const auto& a : c.arrows) {
            bool found = false;
            for (const auto& in : c.inputs) found |= in.key == a.input;
            CHECK(found);
        }
    }
}
