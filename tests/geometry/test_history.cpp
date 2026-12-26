// History robustness: the result cache, the fallback matching of references
// and their repair, and recomputing edits made early in the history.
// SPDX-License-Identifier: MIT
#include "modeler/features/model.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace modeler;
using Catch::Approx;
using core::Json;
using features::FeatureHealth;

TEST_CASE("Recompute reuses cached results for undo and repeated values", "[history][cache]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    const auto b = doc.addFeature("box", {{"width", "20"}, {"depth", "20"}, {"height", "20"}});
    const auto f = doc.addFeature("fillet", {{"body", b}, {"edges", Json::array({"f1:xmax|f1:zmax"})}, {"radius", "2"}});
    features::Model m(doc, reg);
    m.recompute();
    REQUIRE(m.status(f).health == FeatureHealth::Ok);
    const double v20 = kernel::massProperties(m.bodies().front()).volume;

    // A new width recomputes both features.
    Json p = doc.feature(b)->params;
    p["width"] = "30";
    doc.setFeatureParams(b, p);
    m.recompute();
    CHECK(m.lastRecomputedCount() == 2);
    CHECK(m.lastCachedCount() == 0);

    // Back to 20: both results come from the cache, the geometry is the same.
    p["width"] = "20";
    doc.setFeatureParams(b, p);
    m.recompute();
    CHECK(m.lastRecomputedCount() == 0);
    CHECK(m.lastCachedCount() == 2);
    CHECK(kernel::massProperties(m.bodies().front()).volume == Approx(v20));
    CHECK(m.status(f).health == FeatureHealth::Ok);

    // Parameters are part of the key.
    doc.setParameter({"r", "3 mm"});
    p = doc.feature(f)->params;
    p["radius"] = "r";
    doc.setFeatureParams(f, p);
    m.recompute();
    const double v3 = kernel::massProperties(m.bodies().front()).volume;
    doc.setParameter({"r", "4 mm"});
    m.recompute();
    CHECK(kernel::massProperties(m.bodies().front()).volume < v3);

    // A preview model shares the cache: what it computed is reused.
    core::Document scratch = doc;
    p["radius"] = "5";
    scratch.setFeatureParams(f, p);
    features::Model preview(scratch, m);
    preview.recompute();
    CHECK(preview.lastRecomputedCount() == 1);
    doc.setFeatureParams(f, p);
    m.recompute();
    CHECK(m.lastRecomputedCount() == 0);
    CHECK(m.lastCachedCount() == 1);
}

TEST_CASE("References that changed are found again and can be repaired", "[history][naming]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    const auto b = doc.addFeature("box", {{"width", "20"}, {"depth", "20"}, {"height", "20"}});
    // An edge name as it would read if the x-max face had been split before:
    // the face now has no "#1", the fallback finds the same edge.
    const auto f = doc.addFeature("fillet", {{"edges", Json::array({b + "|f1:xmax#1|f1:zmax"})}, {"radius", "2"}});
    features::Model m(doc, reg);
    m.recompute();
    const auto st = m.status(f);
    REQUIRE(st.health == FeatureHealth::Warning);
    REQUIRE(st.repairs.size() == 1);
    CHECK(st.repairs[0].first == "f1:xmax#1|f1:zmax");
    CHECK(st.repairs[0].second == "f1:xmax|f1:zmax");
    CHECK(m.bodies().front().faceNames.size() == 7);  // the fillet was made

    // Writing the repair into the parameters makes the reference exact again.
    doc.setFeatureParams(f, features::applyRepairs(doc.feature(f)->params, st.repairs));
    CHECK(doc.feature(f)->params["edges"][0] == b + "|f1:xmax|f1:zmax");
    m.recompute();
    CHECK(m.status(f).health == FeatureHealth::Ok);

    // A name that matches nothing is still an error naming the reference.
    doc.setFeatureParams(f, {{"edges", Json::array({b + "|f1:nothing|f1:zmax"})}, {"radius", "2"}});
    m.recompute();
    CHECK(m.status(f).health == FeatureHealth::Error);
    CHECK(m.status(f).message.find("f1:nothing") != std::string::npos);

    // Faces: "A" when only "A#1", "A#2" exist picks "A#1".
    kernel::Body body = m.bodies().front();
    for (auto& n : body.faceNames)
        if (n == "f1:ymin") n = "f1:ymin#1";
    (void)kernel::takeNameRepairs();
    CHECK_FALSE(kernel::findByName(body, "f1:ymin").IsNull());
    const auto rep = kernel::takeNameRepairs();
    REQUIRE(rep.size() == 1);
    CHECK(rep[0].second == "f1:ymin#1");
}

TEST_CASE("Shell works on bodies made by joining", "[history][shell]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    // An L-shaped block from two joined boxes, then hollowed with the top open.
    const auto a = doc.addFeature("box", {{"width", "40"}, {"depth", "20"}, {"height", "10"}});
    const auto b = doc.addFeature("box", {{"width", "20"}, {"depth", "20"}, {"height", "20"},
                                          {"corner", Json::array({"0", "0", "0"})}});
    const auto j = doc.addFeature("combine", {{"target", a}, {"tools", Json::array({b})}, {"operation", "join"}});
    features::Model m(doc, reg);
    m.recompute();
    REQUIRE(m.status(j).health == FeatureHealth::Ok);
    REQUIRE(m.bodies().size() == 1);
    const double solid = kernel::massProperties(m.bodies()[0]).volume;
    CHECK(solid == Approx(40 * 20 * 10 + 20 * 20 * 10));
    // The top of the tall part.
    std::string top;
    for (const auto& n : m.bodies()[0].faceNames)
        if (n.find("zmax") != std::string::npos && n.rfind(b, 0) == 0) top = n;
    REQUIRE_FALSE(top.empty());
    const auto s = doc.addFeature("shell", {{"faces", Json::array({a + "|" + top})}, {"thickness", "2"}});
    m.recompute();
    INFO(m.status(s).message);
    REQUIRE(m.status(s).health == FeatureHealth::Ok);
    const double v = kernel::massProperties(m.bodies()[0]).volume;
    CHECK(v < solid * 0.6);
    CHECK(v > 0);
    CHECK(kernel::isValid(m.bodies()[0]));
}

TEST_CASE("Shell on joined bodies with flush faces", "[history][shell]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    // Two overlapping boxes of the same height: their tops are one plane.
    const auto a = doc.addFeature("box", {{"width", "40"}, {"depth", "20"}, {"height", "10"}});
    const auto b = doc.addFeature("box", {{"width", "30"}, {"depth", "20"}, {"height", "10"},
                                          {"corner", Json::array({"25", "0", "0"})}});
    doc.addFeature("combine", {{"target", a}, {"tools", Json::array({b})}, {"operation", "join"}});
    features::Model m(doc, reg);
    m.recompute();
    REQUIRE(m.bodies().size() == 1);
    std::vector<std::string> tops;
    for (const auto& n : m.bodies()[0].faceNames)
        if (n.find("zmax") != std::string::npos) tops.push_back(n);
    INFO("top faces: " << tops.size());
    Json faces = Json::array({a + "|" + tops.front()});
    const auto s = doc.addFeature("shell", {{"faces", faces}, {"thickness", "2"}});
    m.recompute();
    INFO(m.status(s).message);
    REQUIRE(m.status(s).health == FeatureHealth::Ok);
    const double v = kernel::massProperties(m.bodies()[0]).volume;
    // 55 x 20 x 10 block, walls 2, floor 2, open top: 11000 - 51*16*8.
    CHECK(v == Approx(55 * 20 * 10 - 51 * 16 * 8).epsilon(1e-3));
}

TEST_CASE("Shell of a pot joined with a slanted spout", "[history][shell]") {
    auto reg = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    const auto pot = doc.addFeature("cylinder", {{"radius", "30"}, {"height", "50"}});
    const auto spout = doc.addFeature("cylinder", {{"radius", "6"}, {"height", "45"},
                                                   {"center", Json::array({"20", "0", "15"})},
                                                   {"axis", Json::array({"1", "0", "0.8"})}});
    doc.addFeature("combine", {{"target", pot}, {"tools", Json::array({spout})}, {"operation", "join"}});
    features::Model m(doc, reg);
    m.recompute();
    REQUIRE(m.bodies().size() == 1);
    const double solid = kernel::massProperties(m.bodies()[0]).volume;
    std::string top;
    for (const auto& n : m.bodies()[0].faceNames)
        if (n == pot + ":top" || n == pot + ":zmax" || n.find(pot + ":top") == 0) top = n;
    if (top.empty())
        for (const auto& n : m.bodies()[0].faceNames) UNSCOPED_INFO("face " << n);
    REQUIRE_FALSE(top.empty());
    const auto s = doc.addFeature("shell", {{"faces", Json::array({pot + "|" + top})}, {"thickness", "2"}});
    m.recompute();
    INFO(m.status(s).message);
    REQUIRE(m.status(s).health != FeatureHealth::Error);
    const double v = kernel::massProperties(m.bodies()[0]).volume;
    CHECK(v > 0.1 * solid);
    CHECK(v < 0.4 * solid);
    CHECK(kernel::isValid(m.bodies()[0]));
}
