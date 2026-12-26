// SPDX-License-Identifier: MIT
#include "fixture.h"

#include "modeler/features/fit.h"

#include <stdexcept>

using namespace fastener_tests;

TEST_CASE("Metric tables cover M2 to M20", "[fasteners]") {
    const auto& sizes = generators::metricSizes();
    REQUIRE(sizes.size() == 12);
    CHECK(sizes.front().name == "M2");
    CHECK(sizes.back().name == "M20");
    for (const auto& s : sizes) {
        INFO(s.name);
        CHECK(s.coarsePitch > s.finePitch);
        CHECK(s.holeFine < s.holeNormal);
        CHECK(s.holeNormal < s.holeCoarse);
        CHECK(s.holeFine > s.diameter);
        CHECK(s.socketHeadDiameter > s.diameter);
        CHECK(s.countersunkHeadDiameter > s.diameter);
        CHECK(s.nutAcrossFlats > s.diameter);
    }
    auto m3 = generators::findMetricSize("m3");
    REQUIRE(m3);
    CHECK(m3->coarsePitch == Approx(0.5));
    CHECK(m3->holeNormal == Approx(3.4));
    CHECK(m3->nutAcrossFlats == Approx(5.5));
    CHECK(m3->socketHeadDiameter == Approx(5.5));
    CHECK(generators::findMetricSize("M7") == std::nullopt);
}

TEST_CASE("Insert table covers M2 to M5", "[fasteners]") {
    const auto& sizes = generators::insertSizes();
    REQUIRE(sizes.size() == 5);
    auto m3 = generators::findInsertSize("M3");
    REQUIRE(m3);
    CHECK(m3->holeDiameter == Approx(4.0));
    CHECK(m3->holeDepth > m3->insertLength);
    CHECK_FALSE(generators::findInsertSize("M6"));
}

TEST_CASE("Thread radii follow the basic profile and the clearance", "[fasteners]") {
    const double P = 1.25;
    CHECK(generators::threadDepth(P) == Approx(5.0 / 8.0 * std::sqrt(3.0) / 2.0 * P));
    const auto ext = generators::externalThreadRadii(8, P, 0.2);
    const auto in = generators::internalThreadRadii(8, P, 0.2);
    CHECK(ext.crest == Approx(3.8));
    CHECK(ext.root == Approx(4 - generators::threadDepth(P) - 0.2));
    CHECK(in.root == Approx(4.2));
    CHECK(in.crest == Approx(4 - generators::threadDepth(P) + 0.2));
    // External shrinks, internal grows: the gap between them is twice the clearance.
    CHECK(in.root - ext.crest == Approx(0.4));
    CHECK(in.crest - ext.root == Approx(0.4));
}

TEST_CASE("Test clearances and station indices", "[fasteners][calibration]") {
    const auto cs = generators::testClearances(0.1, 0.5, 0.05);
    REQUIRE(cs.size() == 9);
    CHECK(cs.front() == Approx(0.1));
    CHECK(cs.back() == Approx(0.5));
    CHECK(generators::clearanceForTestIndex(0.1, 0.05, 3) == Approx(0.25));
    CHECK(generators::clearanceForTestIndex(0.1, 0.05, 0) == Approx(0.1));
    CHECK(generators::testClearances(0.2, 0.2, 0.1).size() == 1);
    CHECK_THROWS_AS(generators::testClearances(0.5, 0.1, 0.05), std::invalid_argument);
    CHECK_THROWS_AS(generators::testClearances(0.1, 0.5, 0), std::invalid_argument);
}

TEST_CASE("The chosen clearance is stored as a document parameter", "[fasteners][calibration]") {
    core::Document doc;
    CHECK_FALSE(generators::documentFitClearance(doc));
    generators::setDocumentFitClearance(doc, 0.25);
    const core::Parameter* p = doc.parameters().find(features::kFitClearanceParameter);
    REQUIRE(p != nullptr);
    CHECK(p->kind == core::ValueKind::Length);
    REQUIRE(generators::documentFitClearance(doc));
    CHECK(*generators::documentFitClearance(doc) == Approx(0.25));
    generators::setDocumentFitClearance(doc, 0.15);  // replaces it
    CHECK(*generators::documentFitClearance(doc) == Approx(0.15));
    CHECK_THROWS(generators::setDocumentFitClearance(doc, -0.1));
}
