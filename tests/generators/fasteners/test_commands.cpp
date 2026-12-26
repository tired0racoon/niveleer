// Command descriptors of the fastener features.
// SPDX-License-Identifier: MIT
#include "fixture.h"

#include <set>

using namespace fastener_tests;

TEST_CASE("Every fastener feature has a command", "[fasteners][commands]") {
    const auto cmds = generators::fastenerCommands();
    REQUIRE(cmds.size() == 5);
    std::set<std::string> ids, types;
    for (const auto& c : cmds) {
        INFO(c.id);
        ids.insert(c.id);
        types.insert(c.featureType);
        CHECK(registry().find(c.featureType) != nullptr);
        CHECK(!c.name.empty());
        CHECK(!c.description.empty());
        CHECK(c.tab == "Model");
        CHECK((c.group == "Fasteners" || c.group == "Print"));
        CHECK(c.icon.rfind("<svg", 0) == 0);
        CHECK(c.icon.find("viewBox=\"0 0 24 24\"") != std::string::npos);
        std::set<std::string> keys;
        for (const auto& in : c.inputs) {
            INFO(in.key);
            CHECK(keys.insert(in.key).second);  // unique keys
            if (in.kind == features::InputKind::Choice) {
                REQUIRE(!in.choices.empty());
                bool found = false;
                for (const auto& ch : in.choices) found = found || ch.value == in.defaultValue.get<std::string>();
                CHECK(found);
            }
            if (in.min && in.max) CHECK(*in.min <= *in.max);
        }
        for (const auto& in : c.inputs)
            if (!in.visibleWhenKey.empty()) CHECK(keys.count(in.visibleWhenKey) == 1);
        for (const auto& a : c.arrows) {
            INFO(a.input);
            auto it = std::find_if(c.inputs.begin(), c.inputs.end(), [&](const auto& in) { return in.key == a.input; });
            REQUIRE(it != c.inputs.end());
            CHECK((it->kind == features::InputKind::Length || it->kind == features::InputKind::Angle));
        }
    }
    CHECK(ids.size() == 5);
    CHECK(types == std::set<std::string>{"thread", "insert_hole", "nut_trap", "bolt_hole", "tolerance_test"});
}

TEST_CASE("Fastener commands convert to JSON and back", "[fasteners][commands]") {
    for (const auto& c : generators::fastenerCommands()) {
        INFO(c.id);
        const Json j = features::toJson(c);
        const features::CommandDescriptor back = features::commandFromJson(Json::parse(j.dump()));
        CHECK(features::toJson(back) == j);
        CHECK(back.inputs.size() == c.inputs.size());
        CHECK(back.arrows.size() == c.arrows.size());
    }
}

TEST_CASE("Command defaults make a working feature", "[fasteners][commands]") {
    // Fill the inputs the way the panel does: defaults plus the picked face.
    Fixture t;
    const std::string blk = t.box(40, 40, 20);
    std::vector<std::string> ids;
    double x = 6;
    for (const auto& c : generators::fastenerCommands()) {
        Json params = c.fixedParams;
        for (const auto& in : c.inputs)
            if (!in.defaultValue.is_null()) params[in.key] = in.defaultValue;
        if (c.featureType == "thread") {
            params["mode"] = "tapped";
        } else if (c.featureType == "tolerance_test") {
            params["position"] = Json::array({0, -40, 0});
        }
        if (c.featureType != "tolerance_test") {
            params["face"] = blk + "|" + blk + ":zmax";
            params["position"] = Json::array({x, 20, 20});
            x += 9;
        }
        ids.push_back(t.doc.addFeature(c.featureType, params));
    }
    auto& m = t.compute();
    for (const auto& id : ids) {
        INFO(id << ": " << m.status(id).message);
        CHECK(m.status(id).health != features::FeatureHealth::Error);
    }
    CHECK(kernel::isValid(body(m, blk)));
}
