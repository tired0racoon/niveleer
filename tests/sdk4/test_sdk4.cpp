// Plugin SDK 4: history features from plugins, commands described as JSON,
// mesh processors, slicer integrations and analysis checks; switching plugins
// off and on; the toolchain check; designs that open without their plugin.
// SPDX-License-Identifier: MIT
#include "../unique_temp.h"
#include "modeler/features/command_descriptor.h"
#include "modeler/features/model.h"
#include "modeler/io/mdl.h"
#include "modeler/kernel/kernel.h"
#include "modeler/pluginhost/plugin_manager.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>

using namespace modeler;
using Catch::Approx;
namespace fs = std::filesystem;

namespace {

constexpr const char* kPluginId = "test.sdk4.native";
constexpr const char* kBlock = "test.sdk4.block";

fs::path scratch(const char* name) {
    auto d = modeler::tests::uniqueTemp("modeler_sdk4_tests") / name;
    fs::remove_all(d);
    fs::create_directories(d);
    return d;
}

double volume(const features::Model& m, const std::string& bodyId) {
    const kernel::Body* b = m.body(bodyId);
    return b ? kernel::massProperties(*b).volume : -1.0;
}

core::Json box(double x, double size) {
    return {{"corner", {std::to_string(x), "0", "0"}},
            {"width", std::to_string(size)},
            {"depth", std::to_string(size)},
            {"height", std::to_string(size)}};
}

// f1 box 10, f2 plugin cube 6 next to it, f3 joins them, f4 a separate box 2.
struct Design {
    std::string box1, block, join, box2;
};

Design buildDesign(core::Document& doc, const features::FeatureRegistry& registry) {
    Design d;
    d.box1 = doc.addFeature("box", box(0, 10));
    d.block = features::addRegisteredFeature(doc, registry, kBlock, {{"size", "6 mm"}, {"corner", {"10", "0", "0"}}});
    d.join = doc.addFeature("combine", {{"operation", "join"}, {"target", d.box1}, {"tools", {d.block}}});
    d.box2 = doc.addFeature("box", box(40, 2));
    return d;
}

// A plugin manager with the test plugin installed (a copy in `dir`) and attached
// to the registries.
struct Host {
    features::FeatureRegistry registry = features::FeatureRegistry::withBuiltins();
    features::CommandRegistry commands;
    pluginhost::PluginManager pm;
    explicit Host(const fs::path& dir) {
        pm.attach(&registry, &commands);
        std::string error;
        REQUIRE(pm.install(MODELER_SDK4_NATIVE_PLUGIN, dir, error).value_or("") == kPluginId);
    }
};

}  // namespace

TEST_CASE("an SDK 4 plugin registers features, a command, a mesh processor, a slicer and a check", "[sdk4]") {
    const fs::path dir = scratch("register");
    Host h(dir);
    const auto* rec = h.pm.plugin(kPluginId);
    REQUIRE(rec);
    CHECK(rec->loaded);
    CHECK(rec->sdkVersion == 4);
    CHECK(rec->toolchain == pluginhost::PluginManager::hostToolchain());
    CHECK(rec->featureError.empty());
    CHECK(rec->features.size() == 2);
    CHECK(h.pm.featureTypes().size() == 2);
    CHECK(h.pm.pluginForFeatureType(kBlock) == kPluginId);
    CHECK(h.pm.pluginForFeatureType("box").empty());
    CHECK(h.pm.pluginForCommand(kBlock) == kPluginId);
    CHECK(h.pm.findMeshProcessor("test.sdk4.scale"));
    CHECK(h.pm.findSlicer("test.sdk4.slicer"));
    CHECK(h.pm.findCheck("test.sdk4.count"));

    // Attached registries have the plugin's feature types and command.
    REQUIRE(h.registry.find(kBlock));
    CHECK(h.registry.pluginOf(kBlock) == kPluginId);
    CHECK(h.registry.pluginOf("box").empty());
    CHECK(h.registry.find("box"));
    REQUIRE(h.commands.find(kBlock));

    SECTION("the command round-trips through JSON") {
        const features::CommandDescriptor& c = *h.commands.find(kBlock);
        CHECK(c.name == "Test Block");
        CHECK(c.group == "Test");
        CHECK(c.featureType == kBlock);
        REQUIRE(c.inputs.size() == 2);
        CHECK(c.inputs[0].kind == features::InputKind::Length);
        CHECK(c.inputs[0].defaultValue == "6 mm");
        REQUIRE(c.inputs[0].max);
        CHECK(*c.inputs[0].max == Approx(500));
        CHECK(c.inputs[1].kind == features::InputKind::Point);
        CHECK(c.inputs[1].optional);
        REQUIRE(c.arrows.size() == 1);
        CHECK(c.arrows[0].direction == "z");
        CHECK(c.fixedParams == core::Json{{"variant", "plain"}});
        const auto again = features::commandFromJson(features::toJson(c));
        CHECK(features::toJson(again) == features::toJson(c));
        REQUIRE(h.pm.commands().size() == 1);
        CHECK(features::toJson(h.pm.commands()[0]) == features::toJson(c));
    }

    SECTION("the plugin feature computes and is recorded with its plugin") {
        core::Document doc;
        const Design d = buildDesign(doc, h.registry);
        CHECK(doc.feature(d.block)->plugin == kPluginId);
        CHECK(doc.feature(d.box1)->plugin.empty());
        features::Model model(doc, h.registry);
        model.recompute();
        CHECK_FALSE(model.hasErrors());
        CHECK(model.status(d.block).health == features::FeatureHealth::Ok);
        CHECK(model.isEditable(d.block));
        CHECK(volume(model, d.box1) == Approx(1000 + 216).epsilon(1e-6));
        // The result is kept for saving; built-in features are not cached.
        CHECK(doc.hasCachedGeometry(d.block));
        CHECK_FALSE(doc.hasCachedGeometry(d.box1));
        const core::FeatureGeometry* g = doc.cachedGeometry(d.block);
        REQUIRE(g);
        CHECK(g->bodies.size() == 1);
        CHECK(g->bodyIds == std::vector<std::string>{d.box1, d.block});
        // The plugin id is saved with the design and read back.
        const auto again = core::Document::fromJson(doc.toJson());
        CHECK(again.feature(d.block)->plugin == kPluginId);
    }

    SECTION("a feature added with Document::addFeature gets its plugin on recompute") {
        core::Document doc;
        const std::string id = doc.addFeature(kBlock, {{"size", "3"}});
        CHECK(doc.feature(id)->plugin.empty());
        features::Model model(doc, h.registry);
        model.recompute();
        CHECK(doc.feature(id)->plugin == kPluginId);
    }
}

TEST_CASE("SDK 4 mesh processors, slicers and checks run through the host", "[sdk4]") {
    const fs::path dir = scratch("runners");
    Host h(dir);
    const kernel::Mesh cube = kernel::tessellate(kernel::makeBox("b", {0, 0, 0}, 1, 1, 1), {0.01, 0.5, false});
    REQUIRE(cube.triangleCount() == 12);

    SECTION("mesh processor") {
        auto* p = h.pm.findMeshProcessor("test.sdk4.scale");
        REQUIRE(p);
        CHECK(std::string(p->defaultOptions()) == R"({"factor": 2})");
        kernel::Mesh m = cube;
        std::vector<pluginhost::ExportMessage> messages;
        REQUIRE(pluginhost::processMesh(*p, m, R"({"factor": 3})", messages));
        float maxCoord = 0;
        for (float v : m.positions) maxCoord = std::max(maxCoord, v);
        CHECK(maxCoord == Approx(3.0f));
        CHECK(m.indices == cube.indices);
        REQUIRE_FALSE(messages.empty());
        CHECK(messages.back().text == "scaled");
        // A broken result is refused and the mesh stays as it was.
        kernel::Mesh n = cube;
        CHECK_FALSE(pluginhost::processMesh(*p, n, R"({"break": true})", messages));
        CHECK(n.positions == cube.positions);
        CHECK(n.indices == cube.indices);
    }

    SECTION("mesh processors run before export") {
        pluginhost::PluginManager formats;
        formats.loadDirectory(MODELER_PLUGIN_DIR);
        auto* stl = formats.findExporter("stl");
        REQUIRE(stl);
        const fs::path out = dir / "plain.stl", scaled = dir / "scaled.stl";
        const std::vector<kernel::Body> bodies{kernel::makeBox("b", {0, 0, 0}, 1, 1, 1)};
        std::vector<pluginhost::ExportMessage> messages;
        REQUIRE(pluginhost::exportBodies(*stl, bodies, "t", out, "{}", messages));
        REQUIRE(pluginhost::exportBodies(*stl, bodies, "t", scaled, "{}",
                                         {{h.pm.findMeshProcessor("test.sdk4.scale"), R"({"factor": 10})"}}, messages));
        auto text = [](const fs::path& p) {
            std::ifstream f(p, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(f), {});
        };
        CHECK(text(out) != text(scaled));
        CHECK(fs::file_size(scaled) > 0);
    }

    SECTION("slicer integration") {
        auto* s = h.pm.findSlicer("test.sdk4.slicer");
        REQUIRE(s);
        const fs::path root = dir / "programs";
        fs::create_directories(root / "Fake Slicer");
        fs::create_directories(root / "Other");
        std::ofstream(root / "Fake Slicer" / "fakeslicer.exe") << "x";
        const auto found = pluginhost::findSlicerInstallations(*s, {root, dir / "missing"});
        REQUIRE(found.size() == 1);
        CHECK(found[0] == root / "Fake Slicer" / "fakeslicer.exe");
        const auto argv = pluginhost::slicerCommandLine(*s, found[0], dir / "plate 1.3mf");
        REQUIRE(argv.size() == 3);
        CHECK(fs::path(argv[0]) == found[0]);
        CHECK(argv[1] == "--load");
        CHECK(fs::path(argv[2]) == dir / "plate 1.3mf");
        CHECK(pluginhost::slicerCommandLine(*s, {}, dir / "a.3mf").empty());
        // The default roots exist on this machine (or there are none).
        for (const auto& r : pluginhost::defaultSlicerSearchRoots()) CHECK(fs::is_directory(r));
    }

    SECTION("analysis check") {
        auto* c = h.pm.findCheck("test.sdk4.count");
        REQUIRE(c);
        CHECK_FALSE(std::string(c->description()).empty());
        const kernel::Mesh big = kernel::tessellate(kernel::makeSphere("s", {0, 0, 0}, 5), {0.01, 0.5, false});
        std::vector<core::Json> issues;
        std::vector<pluginhost::ExportMessage> messages;
        REQUIRE(pluginhost::runCheck(*c, {cube, big}, R"({"limit": 12})", issues, messages));
        REQUIRE(issues.size() == 1);  // the cube has 12 triangles, not more; malformed issues are dropped
        CHECK(issues[0]["mesh"] == 1);
        CHECK(issues[0]["severity"] == "warning");
        CHECK(issues[0]["value"] == big.triangleCount());
        issues.clear();
        REQUIRE(pluginhost::runCheck(*c, {cube, big}, "{}", issues, messages));
        CHECK(issues.size() == 2);
    }
}

TEST_CASE("switching an SDK 4 plugin off removes its features and commands, on adds them back", "[sdk4]") {
    const fs::path dir = scratch("toggle");
    Host h(dir);
    core::Document doc;
    const Design d = buildDesign(doc, h.registry);
    features::Model model(doc, h.registry);
    model.recompute();
    REQUIRE_FALSE(model.hasErrors());

    std::string error;
    REQUIRE(h.pm.setEnabled(kPluginId, false, &error));
    CHECK_FALSE(h.registry.find(kBlock));
    CHECK_FALSE(h.registry.find("test.sdk4.stretch"));
    CHECK_FALSE(h.commands.find(kBlock));
    CHECK(h.registry.find("box"));  // built-ins stay
    CHECK(h.pm.pluginForFeatureType(kBlock).empty());
    CHECK(h.pm.featureTypes().empty());
    CHECK(h.pm.commands().empty());
    CHECK_FALSE(h.pm.findMeshProcessor("test.sdk4.scale"));
    CHECK_FALSE(h.pm.findSlicer("test.sdk4.slicer"));
    CHECK_FALSE(h.pm.findCheck("test.sdk4.count"));

    // The open design keeps its geometry from the cached result.
    model.recomputeTypesChanged();
    CHECK(model.status(d.block).health == features::FeatureHealth::Warning);
    CHECK(model.status(d.block).missingPlugin == kPluginId);
    CHECK_FALSE(model.isEditable(d.block));
    CHECK(volume(model, d.box1) == Approx(1216).epsilon(1e-6));

    REQUIRE(h.pm.setEnabled(kPluginId, true, &error));
    CHECK(h.registry.find(kBlock));
    CHECK(h.registry.pluginOf(kBlock) == kPluginId);
    CHECK(h.commands.find(kBlock));
    CHECK(h.pm.findMeshProcessor("test.sdk4.scale"));
    model.recomputeTypesChanged();
    CHECK(model.status(d.block).health == features::FeatureHealth::Ok);
    CHECK(model.status(d.block).missingPlugin.empty());
    CHECK(model.isEditable(d.block));

    SECTION("detach removes everything; one-off apply and unapply") {
        h.pm.detach();
        CHECK_FALSE(h.registry.find(kBlock));
        CHECK_FALSE(h.commands.find(kBlock));
        features::FeatureRegistry other;
        features::CommandRegistry otherCommands;
        CHECK(h.pm.applyPlugin(kPluginId, &other, &otherCommands) == 3);
        CHECK(other.find(kBlock));
        CHECK(otherCommands.find(kBlock));
        CHECK(h.pm.unapplyPlugin(kPluginId, &other, &otherCommands) == 3);
        CHECK(other.types().empty());
        CHECK(otherCommands.all().empty());
    }
}

TEST_CASE("a design opens with the cached result when its plugin is missing", "[sdk4]") {
    const fs::path dir = scratch("missing");
    const fs::path file = dir / "design.mdl";
    Design d;
    std::string stretchId;
    {
        Host h(dir / "plugins");
        core::Document doc;
        d = buildDesign(doc, h.registry);
        // A plugin feature that changes an existing body.
        stretchId = features::addRegisteredFeature(doc, h.registry, "test.sdk4.stretch",
                                                   {{"body", d.box2}, {"grow", "5 mm"}});
        features::Model model(doc, h.registry);
        model.recompute();
        REQUIRE_FALSE(model.hasErrors());
        CHECK(volume(model, d.box2) == Approx(15 * 100).epsilon(1e-6));
        io::saveDocument(doc, file);

        // The plugin is removed: its file is deleted and its types are gone.
        std::string error;
        REQUIRE(h.pm.uninstall(kPluginId, error));
        CHECK_FALSE(h.registry.find(kBlock));
        CHECK_FALSE(fs::exists(dir / "plugins" / fs::path(MODELER_SDK4_NATIVE_PLUGIN).filename()));
    }

    const features::FeatureRegistry registry = features::FeatureRegistry::withBuiltins();
    core::Document doc = io::loadDocument(file);
    REQUIRE(doc.feature(d.block));
    CHECK(doc.feature(d.block)->plugin == kPluginId);
    CHECK(doc.hasCachedGeometry(d.block));
    CHECK(doc.hasCachedGeometry(stretchId));

    SECTION("with the cached geometry") {
        features::Model model(doc, registry);
        model.recompute();
        const auto st = model.status(d.block);
        CHECK(st.health == features::FeatureHealth::Warning);
        CHECK(st.message == "Needs plugin 'test.sdk4.native'");
        CHECK(st.missingPlugin == kPluginId);
        CHECK_FALSE(st.editable);
        CHECK_FALSE(model.isEditable(d.block));
        CHECK(model.isEditable(d.box1));
        CHECK(model.status(stretchId).missingPlugin == kPluginId);
        // The features after it compute on the cached body.
        CHECK(model.status(d.join).health == features::FeatureHealth::Ok);
        CHECK(model.status(d.box2).health == features::FeatureHealth::Ok);
        CHECK_FALSE(model.hasErrors());
        CHECK(volume(model, d.box1) == Approx(1216).epsilon(1e-6));
        CHECK(volume(model, d.box2) == Approx(1500).epsilon(1e-6));
        CHECK_FALSE(model.body(d.block));  // joined into box1
        // The cached face names came back: the joined body is fully named.
        const kernel::Body* joined = model.body(d.box1);
        REQUIRE(joined);
        for (const auto& n : joined->faceNames) CHECK_FALSE(n.empty());

        // Saving again without the plugin keeps the cache.
        const fs::path again = dir / "again.mdl";
        io::saveDocument(doc, again);
        core::Document reopened = io::loadDocument(again);
        REQUIRE(reopened.cachedGeometry(d.block));
        CHECK(*reopened.cachedGeometry(d.block) == *doc.cachedGeometry(d.block));
    }

    SECTION("an earlier change is flagged: the cached result does not follow it") {
        doc.setFeatureParams(d.box1, box(0, 12));
        features::Model model(doc, registry);
        model.recompute();
        const auto st = model.status(d.block);
        CHECK(st.health == features::FeatureHealth::Warning);
        CHECK(st.message.find("Needs plugin 'test.sdk4.native'") == 0);
        CHECK(st.message.find("saved with the design") != std::string::npos);
    }

    SECTION("without cached geometry the feature is an error and later features still compute") {
        doc.clearCachedGeometry(d.block);
        features::Model model(doc, registry);
        model.recompute();
        const auto st = model.status(d.block);
        CHECK(st.health == features::FeatureHealth::Error);
        CHECK(st.message.find("Needs plugin 'test.sdk4.native'") != std::string::npos);
        CHECK(st.missingPlugin == kPluginId);
        CHECK_FALSE(model.isEditable(d.block));
        CHECK(model.status(d.join).health == features::FeatureHealth::Error);  // its tool is missing
        CHECK(model.status(d.box2).health == features::FeatureHealth::Ok);
        CHECK(volume(model, d.box1) == Approx(1000).epsilon(1e-6));  // the state before the block
        CHECK(model.body(d.box2));
    }

    SECTION("a plain JSON copy has no cache") {
        const fs::path json = dir / "design.json";
        std::ofstream(json) << doc.toJson().dump();
        core::Document plain = io::loadDocument(json);
        CHECK_FALSE(plain.hasCachedGeometry(d.block));
        features::Model model(plain, registry);
        model.recompute();
        CHECK(model.status(d.block).health == features::FeatureHealth::Error);
        CHECK(model.status(d.box2).health == features::FeatureHealth::Ok);
    }

    SECTION("undo keeps the cache") {
        core::UndoStack undo(doc);
        {
            core::UndoTransaction t(undo, "Remove");
            doc.removeFeature(d.box2);
        }
        REQUIRE(undo.undo());
        CHECK(doc.hasCachedGeometry(d.block));
        CHECK(doc.hasCachedGeometry(stretchId));
        // Another design opened in the same document drops the stale cache.
        core::Document other;
        other.addFeature("box", box(0, 1));
        doc.restore(other);
        CHECK_FALSE(doc.hasCachedGeometry(d.block));
    }
}

TEST_CASE("an older document without plugin ids loads unchanged", "[sdk4]") {
    core::Document doc;
    doc.addFeature("box", box(0, 10));
    const core::Json j = doc.toJson();
    CHECK_FALSE(j["features"][0].contains("plugin"));
    const auto again = core::Document::fromJson(j);
    CHECK(again.features()[0].plugin.empty());
    CHECK(again.toJson() == j);

    // An unknown type without a plugin id keeps the old message.
    core::Document unknown;
    const std::string id = unknown.addFeature("no.such.type", {});
    const features::FeatureRegistry registry = features::FeatureRegistry::withBuiltins();
    features::Model model(unknown, registry);
    model.recompute();
    CHECK(model.status(id).health == features::FeatureHealth::Error);
    CHECK(model.status(id).message.find("Unknown feature type") == 0);
    CHECK(model.status(id).missingPlugin == "no.such.type");
    CHECK_FALSE(model.isEditable(id));
}

TEST_CASE("a plugin built with another toolchain loads without its features", "[sdk4]") {
    features::FeatureRegistry registry = features::FeatureRegistry::withBuiltins();
    features::CommandRegistry commands;
    std::vector<std::string> log;
    pluginhost::PluginManager pm([&](sdk::LogLevel, const std::string& m) { log.push_back(m); });
    pm.attach(&registry, &commands);
    REQUIRE(pm.load(MODELER_SDK4_MISMATCH_PLUGIN));
    const auto* rec = pm.plugin("test.sdk4.mismatch");
    REQUIRE(rec);
    CHECK(rec->loaded);
    CHECK(rec->toolchain == "othercc-1/otherlib/release/api1");
    CHECK(rec->features.empty());
    CHECK(rec->featureError.find("othercc-1/otherlib/release/api1") != std::string::npos);
    CHECK(rec->featureError.find(pluginhost::PluginManager::hostToolchain()) != std::string::npos);
    CHECK_FALSE(registry.find("test.sdk4.other"));
    CHECK(pm.featureTypes().empty());
    CHECK(pm.findMeshProcessor("test.sdk4.identity"));  // its plain C parts load
    CHECK(commands.find("test.sdk4.other"));            // commands are plain JSON
    bool logged = false;
    for (const auto& m : log) logged = logged || m.find("history features are not loaded") != std::string::npos;
    CHECK(logged);
}

TEST_CASE("the host toolchain tag names compiler, library, runtime and API", "[sdk4]") {
    const std::string tag = pluginhost::PluginManager::hostToolchain();
    CHECK(tag == MODELER_SDK_TOOLCHAIN);
    CHECK(std::count(tag.begin(), tag.end(), '/') == 3);
    CHECK(tag.find("unknown") == std::string::npos);
    CHECK(tag.substr(tag.size() - 4) == "api" MODELER_SDK_STR(MODELER_NATIVE_API_VERSION));
}

TEST_CASE("plugins built for older SDKs behave as before", "[sdk4]") {
    pluginhost::PluginManager pm;
    REQUIRE(pm.load(MODELER_SDK4_V3_PLUGIN));
    const auto* v3 = pm.plugin("test.v3");
    REQUIRE(v3);
    CHECK(v3->loaded);
    CHECK(v3->sdkVersion == 3);
    CHECK(v3->toolchain.empty());
    CHECK(v3->description == "Written for SDK 3.");
    CHECK(pm.findExporter("null3"));

    pm.loadDirectory(MODELER_PLUGIN_DIR);
    CHECK(pm.plugin("org.modeler.formats"));
    CHECK(pm.plugin("org.modeler.render"));
    CHECK(pm.findExporter("stl"));
    CHECK(pm.findImporter("step"));
    CHECK(pm.findRenderer("org.modeler.pathtracer"));

    const std::size_t before = pm.errors().size();
    CHECK_FALSE(pm.load(MODELER_BAD_PLUGIN));
    REQUIRE(pm.errors().size() == before + 1);
    CHECK(pm.errors().back().message.find("SDK version 999") != std::string::npos);
    CHECK_FALSE(pm.plugin("test.bad-version"));
}
