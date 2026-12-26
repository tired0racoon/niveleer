// The tolerance test piece and the calibration round trip.
// SPDX-License-Identifier: MIT
#include "fixture.h"

#include "modeler/features/fit.h"

using namespace fastener_tests;

TEST_CASE("Tolerance test has one peg and one hole per clearance", "[fasteners][calibration]") {
    Fixture t;
    const std::string f = t.doc.addFeature("tolerance_test", {{"start", "0.1 mm"}, {"stop", "0.5 mm"}, {"step", "0.05 mm"}});
    auto& m = t.computeOk(f);
    const auto cs = generators::testClearances(0.1, 0.5, 0.05);
    REQUIRE(m.bodies().size() == cs.size() + 1);  // the plate and nine pegs
    const auto& plate = body(m, f);
    CHECK(kernel::isValid(plate));
    for (double c : cs) {
        INFO("clearance " << c);
        CHECK(hasRadius(plate, 2.5 + c));
    }
    for (std::size_t i = 1; i <= cs.size(); ++i) {
        const auto& peg = body(m, f + ".b" + std::to_string(i));
        CHECK(kernel::isValid(peg));
        CHECK(hasRadius(peg, 2.5));
        // Printed in place: a gap all round, never touching the plate.
        CHECK(kernel::distance(peg, plate) == Approx(cs[i - 1]).margin(1e-4));
    }
    // Tally marks: a dot is one, a notch is five (stations 1..9).
    int dots = 0, notches = 0;
    for (int i = 1; i <= 9; ++i) dots += i % 5, notches += i / 5;
    CHECK(countFaces(plate, ".dot", ":bottom") == dots);
    CHECK(countFaces(plate, ".notch", ":zmin") == notches);
    CHECK(countFaces(plate, ".corner") >= 1);
}

TEST_CASE("Tolerance test with slots and a separate layout", "[fasteners][calibration]") {
    Fixture t;
    const std::string f = t.doc.addFeature("tolerance_test", {{"style", "slots"},
                                                              {"layout", "separate"},
                                                              {"start", "0.1 mm"},
                                                              {"stop", "0.3 mm"},
                                                              {"step", "0.1 mm"},
                                                              {"position", Json::array({10, 20, 0})}});
    auto& m = t.computeOk(f);
    REQUIRE(m.bodies().size() == 4);
    const auto& plate = body(m, f);
    CHECK(kernel::isValid(plate));
    const auto [lo, hi] = tightBox(plate);
    CHECK(lo.x == Approx(10).margin(1e-6));
    CHECK(lo.y == Approx(20).margin(1e-6));
    CHECK(lo.z == Approx(0).margin(1e-6));
    for (int i = 1; i <= 3; ++i) {
        const auto& s = body(m, f + ".b" + std::to_string(i));
        CHECK(kernel::isValid(s));
        CHECK_FALSE(kernel::interferes(s, plate));
    }
}

TEST_CASE("Tolerance test validates its range", "[fasteners][calibration]") {
    Fixture t;
    const std::string a = t.doc.addFeature("tolerance_test", {{"start", "0.5 mm"}, {"stop", "0.1 mm"}});
    const std::string b = t.doc.addFeature("tolerance_test", {{"step", "0.01 mm"}});
    auto& m = t.compute();
    CHECK(m.status(a).health == features::FeatureHealth::Error);
    CHECK(m.status(b).health == features::FeatureHealth::Error);
    CHECK(m.status(b).message.find("stations") != std::string::npos);
}

TEST_CASE("Calibration round trip: the chosen station drives every hole", "[fasteners][calibration]") {
    Fixture t;
    const std::string test = t.doc.addFeature("tolerance_test", {{"position", Json::array({0, -40, 0})}});
    const std::string blk = t.box(20, 20, 10);
    const std::string hole = t.doc.addFeature("bolt_hole", {{"face", blk + "|" + blk + ":zmax"}, {"size", "M4"}, {"head", "none"}});
    auto& m = t.computeOk(hole);
    CHECK(hasRadius(body(m, blk), 2.0 + features::kDefaultFitClearance));
    // The user printed it and station 4 was the first free one.
    const double chosen = generators::clearanceForTestIndex(0.1, 0.05, 3);
    generators::setDocumentFitClearance(t.doc, chosen);
    t.computeOk(hole);
    CHECK(hasRadius(body(m, blk), 2.0 + 0.25));
    CHECK(m.status(test).health == features::FeatureHealth::Ok);
}
