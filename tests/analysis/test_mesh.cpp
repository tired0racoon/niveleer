// SPDX-License-Identifier: MIT
#include "shapes.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <numbers>
#include <random>

using namespace modeler;
using Catch::Approx;
using testshapes::countOf;
using testshapes::runChecks;

TEST_CASE("Analysis mesh keeps the face of every triangle", "[analysis][mesh]") {
    const auto box = kernel::makeBox("b", {0, 0, 0}, 20, 10, 5);
    const auto m = analysis::buildAnalysisMesh(box);
    REQUIRE(m.triangleCount() > 12);  // refined beyond the two triangles per face
    CHECK(m.triangleFace.size() == m.triangleCount());
    CHECK(m.triangleAreas.size() == m.triangleCount());
    CHECK(m.faceNames == box.faceNames);
    CHECK(m.area() == Approx(2 * (20 * 10 + 20 * 5 + 10 * 5)).epsilon(1e-9));
    // Watertight after welding and refinement: every edge has a neighbour.
    for (auto n : m.neighbors) CHECK(n >= 0);
    // Normals point out of the box: the face named zmax faces +Z.
    for (std::size_t t = 0; t < m.triangleCount(); ++t) {
        if (m.faceName(t) == "b:zmax") CHECK(m.normal(t).z == Approx(1));
        if (m.faceName(t) == "b:zmin") CHECK(m.normal(t).z == Approx(-1));
    }
    // Refinement respects the requested edge length.
    analysis::MeshOptions opt;
    opt.maxEdgeLength = 1.0;
    const auto fine = analysis::buildAnalysisMesh(box, opt);
    for (std::size_t t = 0; t < fine.triangleCount(); ++t)
        for (int k = 0; k < 3; ++k) {
            const auto a = fine.corner(t, k), b = fine.corner(t, (k + 1) % 3);
            CHECK(std::hypot(a.x - b.x, a.y - b.y, a.z - b.z) <= 1.0 + 1e-9);
        }
}

TEST_CASE("BVH ray casts and nearest points match brute force", "[analysis][bvh]") {
    const auto body = kernel::makeSphere("s", {1, 2, 3}, 5);
    const auto m = analysis::buildAnalysisMesh(body);
    const analysis::Bvh bvh(m);

    // From the centre every ray hits the sphere at about the radius.
    std::mt19937 rng(7);
    std::normal_distribution<double> g;
    for (int i = 0; i < 200; ++i) {
        kernel::Vec3 d{g(rng), g(rng), g(rng)};
        const auto hit = bvh.raycast({1, 2, 3}, d);
        REQUIRE(hit);
        const double len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        CHECK(hit->distance * len == Approx(5).margin(0.06));
    }
    // A ray past the sphere misses.
    CHECK_FALSE(bvh.raycast({20, 2, 3}, {0, 1, 0}));
    // Nearest point from outside lies on the surface along the line to the centre.
    const auto near = bvh.nearest({11, 2, 3});
    REQUIRE(near);
    CHECK(near->distance == Approx(5).margin(0.06));
    CHECK(near->point.x == Approx(6).margin(0.06));
    // Limited search radius.
    CHECK_FALSE(bvh.nearest({30, 2, 3}, 1.0));

    // Brute-force comparison for random rays from outside.
    std::uniform_real_distribution<double> u(-10, 10);
    for (int i = 0; i < 100; ++i) {
        const kernel::Vec3 o{u(rng), u(rng), 15};
        const kernel::Vec3 d{u(rng) * 0.05, u(rng) * 0.05, -1};
        const auto hit = bvh.raycast(o, d);
        double best = 1e300;
        for (std::size_t t = 0; t < m.triangleCount(); ++t) {
            // Möller–Trumbore, reference version.
            const auto a = m.corner(t, 0), b = m.corner(t, 1), c = m.corner(t, 2);
            const kernel::Vec3 e1{b.x - a.x, b.y - a.y, b.z - a.z}, e2{c.x - a.x, c.y - a.y, c.z - a.z};
            const kernel::Vec3 p{d.y * e2.z - d.z * e2.y, d.z * e2.x - d.x * e2.z, d.x * e2.y - d.y * e2.x};
            const double det = e1.x * p.x + e1.y * p.y + e1.z * p.z;
            if (std::abs(det) < 1e-18) continue;
            const kernel::Vec3 tv{o.x - a.x, o.y - a.y, o.z - a.z};
            const double uu = (tv.x * p.x + tv.y * p.y + tv.z * p.z) / det;
            if (uu < 0 || uu > 1) continue;
            const kernel::Vec3 q{tv.y * e1.z - tv.z * e1.y, tv.z * e1.x - tv.x * e1.z, tv.x * e1.y - tv.y * e1.x};
            const double vv = (d.x * q.x + d.y * q.y + d.z * q.z) / det;
            if (vv < 0 || uu + vv > 1) continue;
            const double tt = (e2.x * q.x + e2.y * q.y + e2.z * q.z) / det;
            if (tt > 0) best = std::min(best, tt);
        }
        if (best < 1e300) {
            REQUIRE(hit);
            CHECK(hit->distance == Approx(best).epsilon(1e-9));
        } else {
            CHECK_FALSE(hit);
        }
    }
}

TEST_CASE("Report survives a JSON round trip", "[analysis][json]") {
    // A thin plate with a hole lying on its side gives several kinds of issues.
    auto plate = kernel::makeBox("p", {0, 0, 0}, 30, 20, 0.5);
    auto block = kernel::makeBox("q", {40, 0, 0}, 20, 20, 20);
    auto hole = kernel::makeCylinder("h", {50, -1, 10}, {0, 1, 0}, 3, 22);
    block = kernel::boolean(kernel::BooleanOp::Cut, block, {hole}, "h");
    analysis::AnalysisRequest req;
    req.bodies.push_back({plate, std::nullopt, std::nullopt});
    req.bodies.push_back({block, std::nullopt, kernel::Vec3{0, 0, 1}});
    const auto report = analysis::analyze(req);
    REQUIRE(report.issues.size() >= 3);
    CHECK(report.failures.empty());

    const auto j = analysis::toJson(report);
    const auto back = analysis::reportFromJson(nlohmann::json::parse(j.dump()));
    CHECK(analysis::toJson(back).dump() == j.dump());
    REQUIRE(back.issues.size() == report.issues.size());
    for (std::size_t i = 0; i < back.issues.size(); ++i) {
        CHECK(back.issues[i].checkId == report.issues[i].checkId);
        CHECK(back.issues[i].fix.has_value() == report.issues[i].fix.has_value());
    }
    REQUIRE(back.bodies.size() == 2);
    CHECK(back.bodies[0].mesh.triangleCount() == report.bodies[0].mesh.triangleCount());
    // The short form leaves meshes out.
    const auto shortJson = analysis::toJson(report, false);
    CHECK_FALSE(shortJson["bodies"][0].contains("mesh"));
    CHECK(shortJson["summary"]["warnings"].get<std::size_t>() == report.count(analysis::Severity::Warning));
}

TEST_CASE("Heat values lie in 0..1 with one per triangle", "[analysis][heat]") {
    auto block = kernel::makeBox("q", {0, 0, 0}, 20, 20, 20);
    auto hole = kernel::makeCylinder("h", {10, -1, 10}, {0, 1, 0}, 3, 22);
    block = kernel::boolean(kernel::BooleanOp::Cut, block, {hole}, "h");
    auto pin = kernel::makeCylinder("pin", {40, 0, 0}, {0, 0, 1}, 1, 30);
    auto fin = kernel::makeBox("fin", {60, 0, 0}, 0.3, 10, 10);
    analysis::AnalysisRequest req;
    for (auto* b : {&block, &pin, &fin}) req.bodies.push_back({*b, std::nullopt, kernel::Vec3{1, 0, 1}});
    req.settings.bedX = 50;  // so oversize paints too
    const auto report = analysis::analyze(req);
    CHECK(report.failures.empty());
    REQUIRE(report.checks.size() == 9);
    for (const auto& b : report.bodies) {
        CHECK(b.heat.size() == report.checks.size());
        for (const auto& [check, values] : b.heat) {
            CHECK(values.size() == b.mesh.triangleCount());
            for (float v : values) {
                CHECK(v >= 0.0f);
                CHECK(v <= 1.0f);
            }
        }
    }
    // Something got painted.
    float maxHeat = 0;
    for (const auto& b : report.bodies)
        for (const auto& [check, values] : b.heat)
            for (float v : values) maxHeat = std::max(maxHeat, v);
    CHECK(maxHeat > 0.5f);
}

TEST_CASE("Checks can be switched off and their thresholds overridden", "[analysis][options]") {
    const auto plate = kernel::makeBox("p", {0, 0, 0}, 30, 20, 1.0);
    // 1 mm passes the default 0.8 mm wall...
    CHECK(countOf(runChecks({plate}, {"thin_walls"}), "thin_walls") == 0);
    // ...but not a 1.2 mm minimum given per check.
    const auto strict = runChecks({plate}, {"thin_walls"}, {}, {{"checks", {{"thin_walls", {{"minWall", 1.2}}}}}});
    CHECK(countOf(strict, "thin_walls") == 1);
    // A bigger nozzle raises the minimum wall with it.
    const auto big = runChecks({plate}, {"thin_walls"}, {}, {{"settings", {{"nozzle", 0.6}}}});
    CHECK(big.settings.minWall == Approx(1.2));
    CHECK(countOf(big, "thin_walls") == 1);
    // Disabled by the request.
    const auto off = runChecks({plate}, {"thin_walls"}, {},
                               {{"checks", {{"thin_walls", {{"minWall", 1.2}, {"enabled", false}}}}}});
    CHECK(off.checks.empty());
    CHECK(off.issues.empty());
    // Options and defaults are visible for the UI.
    const auto reg = analysis::CheckRegistry::withBuiltins();
    REQUIRE(reg.all().size() == 9);
    for (const auto* c : reg.all()) {
        CHECK_FALSE(c->name().empty());
        CHECK_FALSE(c->description().empty());
        CHECK(c->defaultOptions({}).is_object());
    }
    // Bad options are refused with a message.
    analysis::AnalysisRequest req;
    req.bodies.push_back({plate, std::nullopt, std::nullopt});
    CHECK_THROWS_AS(analysis::applyOptions(req, {{"bodies", {{"nope", {{"load", {0, 0, 1}}}}}}}), std::invalid_argument);
    CHECK_THROWS_AS(analysis::applyOptions(req, {{"bodies", {{"p", {{"placement", {1, 2, 3}}}}}}}), std::invalid_argument);
    CHECK_THROWS_AS(analysis::applyOptions(req, {{"settings", {{"overhangAngle", 95}}}}), std::invalid_argument);
}

TEST_CASE("Placement and build direction turn the part before checking", "[analysis][frames]") {
    // A horizontal hole along Y...
    auto block = kernel::makeBox("q", {0, 0, 0}, 20, 20, 20);
    auto hole = kernel::makeCylinder("h", {10, -1, 10}, {0, 1, 0}, 3, 22);
    block = kernel::boolean(kernel::BooleanOp::Cut, block, {hole}, "h");
    CHECK(countOf(runChecks({block}, {"horizontal_holes"}), "horizontal_holes") == 1);

    // ...becomes vertical when the layout turns the block 90 degrees about X.
    analysis::AnalysisRequest req;
    analysis::Matrix4 turn = {1, 0, 0, 0, 0, 0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1};
    req.bodies.push_back({block, turn, std::nullopt});
    auto reg = analysis::CheckRegistry::withBuiltins();
    for (const auto* c : reg.all()) reg.setEnabled(c->id(), c->id() == std::string("horizontal_holes"));
    CHECK(analysis::analyze(req, reg).issuesOf("horizontal_holes").empty());

    // The same with the build direction along +Y instead of a placement.
    analysis::AnalysisRequest req2;
    req2.settings.buildDirection = {0, 1, 0};
    req2.bodies.push_back({block, std::nullopt, std::nullopt});
    CHECK(analysis::analyze(req2, reg).issuesOf("horizontal_holes").empty());

    // Locations and the report mesh are in model coordinates.
    analysis::AnalysisRequest req3;
    analysis::Matrix4 lift = {1, 0, 0, 100, 0, 1, 0, 0, 0, 0, 1, 50, 0, 0, 0, 1};
    req3.bodies.push_back({block, lift, std::nullopt});
    const auto r3 = analysis::analyze(req3, reg);
    REQUIRE(r3.issues.size() == 1);
    CHECK(r3.issues[0].location.x == Approx(10).margin(1e-6));
    CHECK(r3.issues[0].location.z == Approx(13).margin(1e-3));  // top of the hole
    double maxX = -1e9;
    for (std::size_t i = 0; i < r3.bodies[0].mesh.vertexCount(); ++i) maxX = std::max(maxX, r3.bodies[0].mesh.vertex(i).x);
    CHECK(maxX == Approx(20).margin(1e-6));
}
