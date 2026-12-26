// SPDX-License-Identifier: MIT
#include "modeler/print/arrange.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <numbers>

using namespace modeler::print;
using Catch::Approx;

namespace {

std::vector<Vec2> rect(double w, double d) { return convexHull({{-w / 2, -d / 2}, {w / 2, -d / 2}, {w / 2, d / 2}, {-w / 2, d / 2}}); }

std::vector<Vec2> disk(double r, int n = 48) {
    std::vector<Vec2> pts;
    for (int i = 0; i < n; ++i) {
        const double a = 2 * std::numbers::pi * i / n;
        pts.push_back({r * std::cos(a), r * std::sin(a)});
    }
    return convexHull(pts);
}

PrinterProfile bed(double size, int plates = 16, BedShape shape = BedShape::Rectangular) {
    PrinterProfile p;
    p.id = "test";
    p.name = "Test";
    p.bedX = p.bedY = size;
    p.bedShape = shape;
    p.maxPlates = plates;
    return p;
}

std::vector<ArrangeItem> tenParts() {
    std::vector<ArrangeItem> items;
    const double sizes[10][2] = {{60, 40}, {50, 50}, {80, 20}, {30, 30}, {45, 25},
                                 {20, 70}, {35, 35}, {25, 25}, {40, 15}, {55, 30}};
    for (int i = 0; i < 10; ++i) {
        ArrangeItem it;
        it.id = "p" + std::to_string(i);
        it.footprint = i == 3 ? disk(15) : rect(sizes[i][0], sizes[i][1]);
        items.push_back(it);
    }
    return items;
}

// Places every arranged footprint and checks spacing, bed and plate limits.
std::vector<std::vector<Vec2>> check(const std::vector<ArrangeItem>& items, const ArrangeResult& r,
                                     const PrinterProfile& printer, const ArrangeOptions& o) {
    REQUIRE(r.items.size() == items.size());
    std::vector<std::vector<Vec2>> placed(items.size());
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (!r.items[i].placed) continue;
        placed[i] = placeFootprint(rotateFootprint(items[i].footprint, r.items[i].rotation), r.items[i].position);
        INFO(items[i].id);
        CHECK(insideBed(placed[i], printer, o.margin - 1e-6));
        CHECK(r.items[i].plate < printer.maxPlates);
    }
    for (std::size_t i = 0; i < items.size(); ++i)
        for (std::size_t j = i + 1; j < items.size(); ++j) {
            if (!r.items[i].placed || !r.items[j].placed || r.items[i].plate != r.items[j].plate) continue;
            INFO(items[i].id << " / " << items[j].id);
            CHECK(convexDistance(placed[i], placed[j]) >= o.spacing - 1e-6);
        }
    return placed;
}

}  // namespace

TEST_CASE("Convex hull and polygon distance", "[print][arrange]") {
    const auto h = convexHull({{0, 0}, {2, 0}, {1, 1}, {2, 2}, {0, 2}, {1, 0}});
    CHECK(h.size() == 4);
    CHECK(polygonArea(h) == Approx(4));
    const auto a = rect(2, 2);
    const auto b = placeFootprint(rect(2, 2), {5, 0});
    CHECK(convexDistance(a, b) == Approx(3));
    CHECK_FALSE(convexOverlap(a, b, 2.9));
    CHECK(convexOverlap(a, b, 3.1));
    CHECK(convexDistance(a, placeFootprint(a, {1, 1})) == 0);
    const auto r90 = rotateFootprint(rect(4, 2), 90);
    CHECK(r90.size() == 4);
    double maxY = 0;
    for (const auto& p : r90) maxY = std::max(maxY, p.y);
    CHECK(maxY == Approx(2));
}

TEST_CASE("Ten parts fit on a 220 mm bed without overlaps", "[print][arrange]") {
    const auto items = tenParts();
    const auto printer = bed(220);
    ArrangeOptions o;
    const auto r = arrange(items, printer, o);
    CHECK(r.notPlaced.empty());
    CHECK(r.plateCount == 1);
    check(items, r, printer, o);
    // Deterministic: the same input gives the same result.
    const auto again = arrange(items, printer, o);
    for (std::size_t i = 0; i < items.size(); ++i) {
        CHECK(again.items[i].position == r.items[i].position);
        CHECK(again.items[i].rotation == r.items[i].rotation);
    }
}

TEST_CASE("Parts overflow to more plates on a small bed", "[print][arrange]") {
    const auto items = tenParts();
    const auto printer = bed(110);
    ArrangeOptions o;
    const auto r = arrange(items, printer, o);
    CHECK(r.notPlaced.empty());
    CHECK(r.plateCount >= 2);
    check(items, r, printer, o);

    // With a limit of one plate, what does not fit is reported.
    const auto one = bed(110, 1);
    const auto r1 = arrange(items, one, o);
    CHECK(r1.plateCount == 1);
    CHECK_FALSE(r1.notPlaced.empty());
    for (const auto& it : r1.items)
        if (!it.placed) CHECK(it.reason.find("no room") != std::string::npos);
    check(items, r1, one, o);
}

TEST_CASE("Parts on a round bed stay inside the circle", "[print][arrange]") {
    const auto items = tenParts();
    const auto printer = bed(220, 16, BedShape::Circular);
    ArrangeOptions o;
    o.margin = 2;
    const auto r = arrange(items, printer, o);
    CHECK(r.notPlaced.empty());
    check(items, r, printer, o);
    // The first (largest) part sits in the middle.
    std::size_t largest = 0;
    for (std::size_t i = 0; i < items.size(); ++i)
        if (polygonArea(items[i].footprint) > polygonArea(items[largest].footprint)) largest = i;
    CHECK(std::hypot(r.items[largest].position.x - 110, r.items[largest].position.y - 110) < 1e-6);
}

TEST_CASE("Fixed parts stay; too large parts are reported", "[print][arrange]") {
    auto items = tenParts();
    items[0].fixed = true;
    items[0].position = {110, 110};
    items[0].plate = 0;
    ArrangeItem huge;
    huge.id = "huge";
    huge.footprint = rect(300, 20);
    items.push_back(huge);
    const auto printer = bed(220);
    ArrangeOptions o;
    const auto r = arrange(items, printer, o);
    CHECK(r.items[0].position == Vec2{110, 110});
    CHECK(r.items[0].rotation == 0);
    REQUIRE(r.notPlaced.size() == 1);
    CHECK(r.notPlaced[0] == "huge");
    CHECK(r.items.back().reason == "larger than the bed");
    CHECK(largerThanBed(huge.footprint, printer));
    CHECK_FALSE(largerThanBed(rect(200, 20), printer));
    check(items, r, printer, o);

    // A long part fits only when turned.
    ArrangeItem lng;
    lng.id = "long";
    lng.footprint = rect(30, 200);
    const auto narrow = [] {
        PrinterProfile p = bed(220);
        p.bedY = 100;
        return p;
    }();
    const auto rl = arrange({lng}, narrow, o);
    REQUIRE(rl.items[0].placed);
    CHECK(std::fmod(rl.items[0].rotation, 180.0) == 90);
    ArrangeOptions noTurn = o;
    noTurn.allowRotation = false;
    CHECK_FALSE(arrange({lng}, narrow, noTurn).items[0].placed);
}

TEST_CASE("Many parts of mixed shapes arrange over several plates", "[print][arrange]") {
    std::vector<ArrangeItem> items;
    for (int i = 0; i < 60; ++i) {
        ArrangeItem it;
        it.id = "m" + std::to_string(i);
        const double w = 10 + (i * 37) % 50, d = 8 + (i * 23) % 40;
        if (i % 4 == 0) it.footprint = disk(w / 2);
        else if (i % 4 == 1) it.footprint = convexHull({{0, 0}, {w, 0}, {w / 3, d}});  // triangles
        else it.footprint = rotateFootprint(rect(w, d), 15.0 * (i % 6));
        // Centre on the bounding box, as the plan does.
        double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
        for (const auto& p : it.footprint) {
            x0 = std::min(x0, p.x);
            x1 = std::max(x1, p.x);
            y0 = std::min(y0, p.y);
            y1 = std::max(y1, p.y);
        }
        it.footprint = placeFootprint(it.footprint, {-(x0 + x1) / 2, -(y0 + y1) / 2});
        items.push_back(it);
    }
    const auto printer = bed(180);
    ArrangeOptions o;
    o.spacing = 3;
    const auto r = arrange(items, printer, o);
    CHECK(r.notPlaced.empty());
    CHECK(r.plateCount >= 2);
    check(items, r, printer, o);
}
