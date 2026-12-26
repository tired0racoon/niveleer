// Printable metric threads.
// SPDX-License-Identifier: MIT
#include "fixture.h"

#include <IntCurvesFace_ShapeIntersector.hxx>
#include <gp_Lin.hxx>

#include <chrono>

using namespace fastener_tests;

namespace {

constexpr double pi = std::numbers::pi;
constexpr double tan30 = 0.57735026918962576;

// Cross-section area of a printable external thread (basic profile, flat
// root P/4, flat crest P/8): constant along the axis, so volume = area * L.
double externalSectionArea(double crest, double root, double P) {
    // Axial share of material at radius r: 3/4 at the root, 1/8 at the crest.
    const int n = 2000;
    double a = pi * root * root;
    for (int i = 0; i < n; ++i) {
        const double r = root + (crest - root) * (i + 0.5) / n;
        const double share = 0.75 - 2 * (r - root) * tan30 / P;
        a += 2 * pi * r * share * (crest - root) / n;
    }
    return a;
}

// Heights where a line parallel to the Z axis enters the material, from
// the line-body intersections (each span between two hits is classified).
std::vector<double> entries(const kernel::Body& b, double x, double y, double z0, double z1, double /*step*/ = 0) {
    IntCurvesFace_ShapeIntersector inter;
    inter.Load(b.shape, 1e-7);
    inter.Perform(gp_Lin(gp_Pnt(x, y, 0), gp_Dir(0, 0, 1)), z0, z1);
    std::vector<double> hits{z0};
    for (int i = 1; i <= inter.NbPnt(); ++i) hits.push_back(inter.WParameter(i));
    hits.push_back(z1);
    std::sort(hits.begin(), hits.end());
    std::vector<double> out;
    bool was = inside(b, x, y, z0);
    for (std::size_t i = 0; i + 1 < hits.size(); ++i) {
        if (hits[i + 1] - hits[i] < 1e-6) continue;
        const bool now = inside(b, x, y, (hits[i] + hits[i + 1]) / 2);
        if (now && !was && i > 0) out.push_back(hits[i]);
        was = now;
    }
    return out;
}

}  // namespace

TEST_CASE("M8 x 20 threaded rod: valid, volume and pitch", "[fasteners][thread]") {
    Fixture t;
    const std::string f = t.doc.addFeature("thread", {{"mode", "rod"}, {"size", "M8"}, {"length", "20 mm"}, {"chamfer", false}});
    const auto start = std::chrono::steady_clock::now();
    auto& m = t.computeOk(f);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    WARN("M8 x 20 rod computed in " << seconds << " s");
    // Target: under 2 s on a desktop. Shared CI machines and containers are much
    // slower and noisier, so only a gross regression fails the test.
    CHECK(seconds < 15.0);

    const auto& b = body(m, f);
    CHECK(kernel::isValid(b));
    CHECK(kernel::topology(b).solids == 1);
    const auto ext = generators::externalThreadRadii(8, 1.25, 0.2);
    const double expected = externalSectionArea(ext.crest, ext.root, 1.25) * 20;
    CHECK(volume(b) == Approx(expected).epsilon(0.01));
    CHECK(volume(b) < pi * ext.crest * ext.crest * 20);
    CHECK(volume(b) > pi * ext.root * ext.root * 20);
    CHECK(hasRadius(b, ext.crest));

    const auto [lo, hi] = tightBox(b);
    CHECK(lo.z == Approx(0).margin(1e-6));
    CHECK(hi.z == Approx(20).margin(1e-6));
    CHECK(hi.x == Approx(ext.crest).margin(0.01));

    // Pitch: along a line at mid-depth the material comes back every 1.25 mm.
    const double rMid = (ext.crest + ext.root) / 2;
    const auto in = entries(b, rMid, 0, 1.0, 19.0, 0.01);
    REQUIRE(in.size() >= 12);
    REQUIRE(in.size() <= 15);
    const double pitch = (in.back() - in.front()) / static_cast<double>(in.size() - 1);
    CHECK(pitch == Approx(1.25).margin(0.01));
}

TEST_CASE("Thread hand: the helix turns the right way", "[fasteners][thread]") {
    auto phaseShift = [](const std::string& hand) {
        Fixture t;
        const std::string f = t.doc.addFeature(
            "thread", {{"mode", "rod"}, {"size", "M6"}, {"length", "10 mm"}, {"hand", hand}, {"chamfer", false}});
        auto& m = t.computeOk(f);
        const auto& b = body(m, f);
        const auto ext = generators::externalThreadRadii(6, 1.0, 0.2);
        const double r = (ext.crest + ext.root) / 2;
        const auto a = entries(b, r, 0, 2.0, 6.0, 0.005);  // at angle 0
        const auto q = entries(b, 0, r, 2.0, 6.0, 0.005);  // a quarter turn on
        REQUIRE(!a.empty());
        REQUIRE(!q.empty());
        double d = std::fmod(q.front() - a.front(), 1.0);
        if (d < 0) d += 1.0;
        return d;
    };
    // Right hand: a quarter turn counter-clockwise rises a quarter pitch.
    CHECK(phaseShift("right") == Approx(0.25).margin(0.02));
    CHECK(phaseShift("left") == Approx(0.75).margin(0.02));
}

TEST_CASE("Fine pitch and custom pitch", "[fasteners][thread]") {
    Fixture t;
    const std::string f = t.doc.addFeature(
        "thread", {{"mode", "rod"}, {"size", "M10"}, {"series", "fine"}, {"length", "8 mm"}, {"chamfer", false}});
    auto& m = t.computeOk(f);
    const auto& b = body(m, f);
    CHECK(kernel::isValid(b));
    const auto ext = generators::externalThreadRadii(10, 1.25, 0.2);
    const auto in = entries(b, (ext.crest + ext.root) / 2, 0, 0.5, 7.5, 0.01);
    REQUIRE(in.size() >= 4);
    CHECK((in.back() - in.front()) / static_cast<double>(in.size() - 1) == Approx(1.25).margin(0.01));
}

TEST_CASE("External thread on a picked shaft", "[fasteners][thread]") {
    Fixture t;
    const std::string cyl = t.doc.addFeature("cylinder", {{"center", Json::array({0, 0, 0})}, {"radius", 4}, {"height", 25}});
    const std::string f = t.doc.addFeature(
        "thread", {{"mode", "external"}, {"face", cyl + "|" + cyl + ":side"}, {"size", "auto"}, {"length", "12 mm"}});
    auto& m = t.computeOk(f);
    const auto& b = body(m, cyl);
    CHECK(kernel::isValid(b));
    CHECK(kernel::topology(b).solids == 1);
    const auto ext = generators::externalThreadRadii(8, 1.25, 0.2);  // auto picked M8
    CHECK(hasRadius(b, ext.crest));
    // Threaded at the top end (both ends are open: the top one is used), the rest untouched.
    CHECK(inside(b, 3.95, 0, 5.0));
    CHECK_FALSE(inside(b, 3.95, 0, 20.0));  // turned down to the crest
    const auto in = entries(b, (ext.crest + ext.root) / 2, 0, 14.0, 24.0, 0.01);
    REQUIRE(in.size() >= 6);
    CHECK((in.back() - in.front()) / static_cast<double>(in.size() - 1) == Approx(1.25).margin(0.01));
    // The lead-in chamfer at the top end.
    CHECK_FALSE(inside(b, ext.root + 0.05, 0, 24.98));
}

TEST_CASE("Internal thread in a picked hole grows with the clearance", "[fasteners][thread]") {
    Fixture t;
    const std::string blk = t.box(20, 20, 12, -10, -10, 0);
    const std::string cyl = t.doc.addFeature("cylinder", {{"center", Json::array({0, 0, -1})}, {"radius", 3.4}, {"height", 14}});
    t.doc.addFeature("combine", {{"target", blk}, {"tools", Json::array({cyl})}, {"operation", "cut"}});
    const std::string f = t.doc.addFeature("thread", {{"mode", "internal"}, {"face", blk + "|" + cyl + ":side"}, {"size", "auto"}});
    auto& m = t.computeOk(f);
    const auto& b = body(m, blk);
    CHECK(kernel::isValid(b));
    const auto in = generators::internalThreadRadii(8, 1.25, 0.2);
    CHECK(hasRadius(b, in.crest));  // the bore opened to the minor diameter + clearance
    // Between the nominal and the grown major radius the line crosses the
    // thread again and again; beyond the grown radius it stays in material.
    CHECK(entries(b, 4.1, 0, 3, 9).size() >= 3);
    CHECK(entries(b, in.root + 0.05, 0, 3, 9).empty());
    CHECK(inside(b, in.root + 0.05, 0, 6));
}

TEST_CASE("External thread clears the nominal diameter", "[fasteners][thread]") {
    Fixture t;
    const std::string f = t.doc.addFeature("thread", {{"mode", "rod"}, {"size", "M8"}, {"length", "10 mm"}});
    auto& m = t.computeOk(f);
    const auto& b = body(m, f);
    // Nothing between the shrunk crest and the nominal radius.
    CHECK(entries(b, 3.9, 0, 2, 8).empty());
    CHECK_FALSE(inside(b, 3.9, 0, 5));
}

TEST_CASE("Tapped hole at a point", "[fasteners][thread]") {
    Fixture t;
    const std::string blk = t.box(20, 20, 15);
    const std::string f = t.doc.addFeature("thread", {{"mode", "tapped"},
                                                      {"face", blk + "|" + blk + ":zmax"},
                                                      {"size", "M5"},
                                                      {"depth", "8 mm"}});
    auto& m = t.computeOk(f);
    const auto& b = body(m, blk);
    CHECK(kernel::isValid(b));
    const auto in = generators::internalThreadRadii(5, 0.8, 0.2);
    CHECK(hasRadius(b, in.crest));
    CHECK_FALSE(inside(b, 10, 10, 15 - 4));   // inside the hole
    CHECK(inside(b, 10, 10, 15 - 8.5));       // below its bottom
}

TEST_CASE("Bolts with hex and socket heads", "[fasteners][thread]") {
    for (const char* head : {"hex", "socket"}) {
        INFO(head);
        Fixture t;
        const std::string f = t.doc.addFeature(
            "thread", {{"mode", "bolt"}, {"size", "M6"}, {"head", head}, {"length", "16 mm"}, {"position", Json::array({5, 5, 0})}});
        auto& m = t.computeOk(f);
        const auto& b = body(m, f);
        CHECK(kernel::isValid(b));
        CHECK(kernel::topology(b).solids == 1);
        const auto [lo, hi] = tightBox(b);
        const double k = std::string(head) == "hex" ? 4.0 : 6.0;
        CHECK(lo.z == Approx(0).margin(1e-6));
        CHECK(hi.z == Approx(k + 16).margin(1e-6));
        CHECK((hi.x + lo.x) / 2 == Approx(5).margin(1e-3));
        if (std::string(head) == "socket") CHECK_FALSE(inside(b, 5, 5, 1.0));  // the key socket
    }
}

TEST_CASE("Threaded stud on a face joins the body", "[fasteners][thread]") {
    Fixture t;
    const std::string blk = t.box(20, 20, 5);
    const std::string f = t.doc.addFeature("thread", {{"mode", "rod"},
                                                      {"face", blk + "|" + blk + ":zmax"},
                                                      {"size", "M5"},
                                                      {"length", "10 mm"}});
    auto& m = t.computeOk(f);
    REQUIRE(m.bodies().size() == 1);
    const auto& b = body(m, blk);
    CHECK(kernel::isValid(b));
    CHECK(volume(b) > 20 * 20 * 5 + 50);
    const auto [lo, hi] = tightBox(b);
    CHECK(hi.z == Approx(15).margin(1e-6));
}

TEST_CASE("Thread errors are clear", "[fasteners][thread]") {
    Fixture t;
    const std::string thin = t.doc.addFeature("cylinder", {{"center", Json::array({0, 0, 0})}, {"radius", 2}, {"height", 10}});
    const std::string a = t.doc.addFeature("thread", {{"mode", "external"}, {"face", thin + "|" + thin + ":side"}, {"size", "M8"}});
    const std::string b = t.doc.addFeature("thread", {{"mode", "internal"}, {"face", thin + "|" + thin + ":side"}});
    const std::string c = t.doc.addFeature("thread", {{"mode", "external"}, {"face", thin + "|" + thin + ":side"}, {"length", "30 mm"}});
    const std::string d = t.doc.addFeature("thread", {{"mode", "spiral"}});
    auto& m = t.compute();
    CHECK(m.status(a).health == features::FeatureHealth::Error);
    CHECK(m.status(a).message.find("too thin") != std::string::npos);
    CHECK(m.status(b).health == features::FeatureHealth::Error);
    CHECK(m.status(b).message.find("shaft") != std::string::npos);
    CHECK(m.status(c).health == features::FeatureHealth::Error);
    CHECK(m.status(d).health == features::FeatureHealth::Error);
}

TEST_CASE("Left- and right-hand threads remove the same material", "[fasteners][thread]") {
    auto rodVolume = [](const char* hand) {
        Fixture t;
        const std::string f = t.doc.addFeature(
            "thread", {{"mode", "rod"}, {"size", "M5"}, {"length", "8 mm"}, {"hand", hand}, {"chamfer", false}});
        auto& m = t.computeOk(f);
        CHECK(kernel::isValid(body(m, f)));
        return volume(body(m, f));
    };
    const double right = rodVolume("right"), left = rodVolume("left");
    const auto ext = generators::externalThreadRadii(5, 0.8, 0.2);
    CHECK(right < 0.95 * std::numbers::pi * ext.crest * ext.crest * 8);
    CHECK(left == Approx(right).epsilon(0.002));
}
