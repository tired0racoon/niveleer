// SPDX-License-Identifier: MIT
#include "../unique_temp.h"
#include "modeler/mesh/color.h"
#include "modeler/mesh/connectors.h"
#include "modeler/mesh/features.h"
#include "modeler/mesh/texture.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <numbers>
#include <set>

using namespace modeler;
using Catch::Approx;
using core::Json;

namespace {

constexpr double pi = std::numbers::pi;

struct Fixture {
    core::Document doc;
    features::FeatureRegistry registry = [] {
        auto r = features::FeatureRegistry::withBuiltins();
        mesh::registerMeshFeatures(r);
        return r;
    }();
};

std::string grey(int w, int h) {
    std::vector<std::uint8_t> px;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) px.push_back(static_cast<std::uint8_t>(255 * x / (w - 1)));
    return mesh::encodeBase64(px);
}

}  // namespace

TEST_CASE("Mesh features and commands are registered", "[mesh][feature]") {
    Fixture f;
    for (const char* t : {"mesh_boolean", "lithophane", "relief", "split_connectors"}) REQUIRE(f.registry.find(t));
    const auto cmds = mesh::meshCommands();
    REQUIRE(cmds.size() >= 6);
    std::set<std::string> ids, groups;
    bool textureAction = false;
    for (const auto& c : cmds) {
        INFO(c.id);
        REQUIRE(ids.insert(c.id).second);
        groups.insert(c.group);
        REQUIRE(c.icon.rfind("<svg", 0) == 0);
        REQUIRE(c.icon.find("viewBox=\"0 0 24 24\"") != std::string::npos);
        if (!c.featureType.empty()) REQUIRE(f.registry.find(c.featureType));
        else REQUIRE(c.fixedParams.contains("action"));
        if (c.fixedParams.value("action", "") == "texture") textureAction = true;
        // JSON round trip.
        const auto back = features::commandFromJson(features::toJson(c));
        REQUIRE(back.id == c.id);
        REQUIRE(back.inputs.size() == c.inputs.size());
        REQUIRE(back.fixedParams == c.fixedParams);
    }
    REQUIRE(textureAction);
    REQUIRE(groups == std::set<std::string>{"Mesh", "Textures"});
}

TEST_CASE("Texture and colour actions write the document extras", "[mesh][feature]") {
    core::Document doc;
    REQUIRE(mesh::applyMeshAction(doc, {{"action", "texture"}},
                                  {{"faces", Json::array({"f1|f1:zmax", "f1|f1:xmin"})},
                                   {"pattern", "honeycomb"},
                                   {"scale", "3 mm"},
                                   {"depth", 0.8},
                                   {"rotation", "30 deg"}}));
    const auto tex = mesh::readTextures(doc);
    REQUIRE(tex.size() == 2);
    REQUIRE(tex.at("f1|f1:zmax").pattern == mesh::Pattern::Honeycomb);
    REQUIRE(tex.at("f1|f1:zmax").scale == 3.0);
    REQUIRE(tex.at("f1|f1:xmin").rotation == 30.0);
    REQUIRE(mesh::applyMeshAction(doc, {{"action", "texture-clear"}}, {{"faces", Json::array({"f1|f1:xmin"})}}));
    REQUIRE(mesh::readTextures(doc).size() == 1);

    REQUIRE(mesh::applyMeshAction(doc, {{"action", "color"}},
                                  {{"faces", Json::array({"f1|f1:zmax"})}, {"bodies", Json::array({"f2"})}, {"color", "#336699"}}));
    const Json colors = doc.extra(mesh::kColorsExtra);
    REQUIRE(colors.at("f1|f1:zmax") == "#336699");
    REQUIRE(colors.at("f2") == "#336699");
    REQUIRE_THROWS_AS(mesh::applyMeshAction(doc, {{"action", "color"}}, {{"bodies", Json::array({"f2"})}, {"color", "blue"}}),
                      mesh::MeshError);
    REQUIRE_FALSE(mesh::applyMeshAction(doc, {{"action", "dance"}}, Json::object()));
}

TEST_CASE("Lithophane and relief features from an embedded image", "[mesh][feature][lithophane]") {
    Fixture f;
    const auto litho = f.doc.addFeature("lithophane", {{"imageData", grey(20, 10)},
                                                       {"imageWidth", 20},
                                                       {"imageHeight", 10},
                                                       {"width", "40 mm"},
                                                       {"border", "2 mm"},
                                                       {"resolution", "1 mm"},
                                                       {"origin", Json::array({10, 0, 0})}});
    features::Model model(f.doc, f.registry);
    model.recompute();
    INFO(model.status(litho).message);
    REQUIRE(model.status(litho).health == features::FeatureHealth::Ok);
    REQUIRE(model.bodies().size() == 1);
    const kernel::Body& b = model.bodies()[0];
    REQUIRE(kernel::isValid(b));
    REQUIRE(kernel::topology(b).solids == 1);
    const auto [lo, hi] = kernel::boundingBox(b);
    REQUIRE(lo.x == Approx(10).margin(1e-3));
    REQUIRE(hi.x - lo.x == Approx(44).margin(1e-3));
    REQUIRE(hi.y - lo.y == Approx(24).margin(1e-3));
    REQUIRE(hi.z == Approx(3.0).margin(1e-3));
    const double v = kernel::massProperties(b).volume;
    REQUIRE(v > 44 * 24 * 0.8);
    REQUIRE(v < 44 * 24 * 3.0);
    bool hasBottom = false;
    for (const auto& n : b.faceNames) hasBottom = hasBottom || n == litho + ":bottom";
    REQUIRE(hasBottom);

    const auto relief = f.doc.addFeature("relief", {{"imageData", grey(8, 8)}, {"imageWidth", 8}, {"imageHeight", 8},
                                                    {"width", 16}, {"height", 1.5}, {"baseThickness", 1}});
    model.recompute();
    INFO(model.status(relief).message);
    REQUIRE(model.status(relief).health == features::FeatureHealth::Ok);
    REQUIRE(model.bodies().size() == 2);
    REQUIRE(kernel::isValid(model.bodies()[1]));
    REQUIRE(kernel::boundingBox(model.bodies()[1]).second.z == Approx(2.5).margin(1e-3));

    // A missing image is an error on the feature.
    f.doc.setFeatureParams(relief, {{"image", "no_such_image.pgm"}});
    model.recompute();
    REQUIRE(model.status(relief).health == features::FeatureHealth::Error);
    REQUIRE(model.status(relief).message.find("not found") != std::string::npos);
}

TEST_CASE("Lithophane reads a PGM file next to the document", "[mesh][feature][lithophane]") {
    const auto dir = modeler::tests::uniqueTemp("niveleer_mesh_images");
    std::filesystem::create_directories(dir);
    {
        std::ofstream out(dir / "pic.pgm", std::ios::binary);
        out << "P5 4 2 255\n";
        for (int i = 0; i < 8; ++i) out.put(static_cast<char>(i * 30));
    }
    mesh::setImageDirectory(dir.string());
    Fixture f;
    const auto id = f.doc.addFeature("lithophane", {{"image", "pic.pgm"}, {"width", 20}, {"border", 0}, {"resolution", 1}});
    features::Model model(f.doc, f.registry);
    model.recompute();
    mesh::setImageDirectory("");
    std::filesystem::remove_all(dir);
    INFO(model.status(id).message);
    REQUIRE(model.status(id).health == features::FeatureHealth::Ok);
    const auto [lo, hi] = kernel::boundingBox(model.bodies()[0]);
    REQUIRE(hi.x - lo.x == Approx(20).margin(1e-3));
    REQUIRE(hi.y - lo.y == Approx(10).margin(1e-3));
}

TEST_CASE("split_connectors gives two parts and pins with clearance", "[mesh][feature][split]") {
    Fixture f;
    f.doc.setParameter({"fit_clearance", "0.15 mm", core::ValueKind::Length, ""});
    const auto box = f.doc.addFeature("box", {{"width", 60}, {"depth", 20}, {"height", 20}});
    const auto split = f.doc.addFeature("split_connectors", {{"target", box},
                                                             {"origin", Json::array({30, 0, 0})},
                                                             {"normal", Json::array({1, 0, 0})},
                                                             {"connector", "pins"},
                                                             {"pinDiameter", "4 mm"},
                                                             {"pinDepth", "5 mm"}});
    features::Model model(f.doc, f.registry);
    model.recompute();
    INFO(model.status(split).message);
    REQUIRE(model.status(split).health != features::FeatureHealth::Error);
    std::vector<const kernel::Body*> parts, pins;
    for (const auto& b : model.bodies()) (b.id.find(".pin") != std::string::npos ? pins : parts).push_back(&b);
    REQUIRE(parts.size() == 2);
    REQUIRE(pins.size() >= 1);
    REQUIRE(pins.size() <= 3);
    const double holeR = 2 + 0.15, pinVol = pi * 4 * 10;
    for (const auto* p : pins) {
        REQUIRE(kernel::isValid(*p));
        REQUIRE(kernel::massProperties(*p).volume == Approx(pinVol).epsilon(0.002));
    }
    for (const auto* p : parts) {
        REQUIRE(kernel::isValid(*p));
        REQUIRE(kernel::topology(*p).solids == 1);
        // Each half: 30 x 20 x 20 less one hole of depth + clearance per pin.
        const double expected = 12000 - static_cast<double>(pins.size()) * pi * holeR * holeR * (5 + 0.15);
        REQUIRE(kernel::massProperties(*p).volume == Approx(expected).epsilon(0.002));
        for (const auto* q : pins) {
            REQUIRE_FALSE(kernel::interferes(*p, *q));
            REQUIRE(kernel::distance(*p, *q) == Approx(0.15).margin(0.01));
        }
    }
    REQUIRE(model.body(box) != nullptr);

    // A feature clearance wins over the document parameter.
    auto params = f.doc.feature(split)->params;
    params["clearance"] = "0.3 mm";
    f.doc.setFeatureParams(split, params);
    model.recompute();
    for (const auto& b : model.bodies())
        if (b.id.find(".pin") != std::string::npos)
            REQUIRE(kernel::distance(*model.body(box), b) == Approx(0.3).margin(0.01));
}

TEST_CASE("split_connectors with a dovetail key", "[mesh][feature][split]") {
    const kernel::Body box = kernel::makeBox("f1", {0, 0, 0}, 40, 30, 20);
    mesh::ConnectorOptions o;
    o.kind = mesh::ConnectorKind::Dovetail;
    o.keyWidth = 6;
    o.keyDepth = 4;
    o.clearance = 0.2;
    const mesh::SplitResult r = mesh::splitWithConnectors(box, {0, 0, 10}, {0, 0, 1}, o, "f2");
    INFO((r.warnings.empty() ? std::string() : r.warnings[0]));
    REQUIRE(r.parts.size() == 2);
    REQUIRE(r.connectors.size() == 1);
    const kernel::Body& key = r.connectors[0];
    REQUIRE(kernel::isValid(key));
    REQUIRE(key.id == "f2.key1");
    // The key: a bow-tie section 6 mm wide at the cut, 4 mm into each half,
    // running right across the 40 mm long cut face.
    const double section = 2 * (6 + (6 + 4)) / 2.0 * 4;  // two trapezoids
    REQUIRE(kernel::massProperties(key).volume == Approx(section * 40).epsilon(0.01));
    double parts = 0;
    for (const auto& p : r.parts) {
        REQUIRE(kernel::isValid(p));
        REQUIRE_FALSE(kernel::interferes(p, key));
        parts += kernel::massProperties(p).volume;
    }
    REQUIRE(parts < 40 * 30 * 20 - kernel::massProperties(key).volume);
    REQUIRE_THROWS_AS(mesh::splitWithConnectors(box, {0, 0, 50}, {0, 0, 1}, o, "f3"), std::exception);
}
