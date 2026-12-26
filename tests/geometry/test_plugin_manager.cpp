// The built-in plugins (exchange formats, render) and the plugin manager:
// switching plugins off and on, installing and removing them.
// SPDX-License-Identifier: MIT
#include "../unique_temp.h"
#include "modeler/kernel/kernel.h"
#include "modeler/pluginhost/plugin_manager.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

using namespace modeler;
using Catch::Approx;
namespace fs = std::filesystem;

namespace {

fs::path scratch(const char* name) {
    auto d = modeler::tests::uniqueTemp("modeler_plugin_manager_tests") / name;
    fs::remove_all(d);
    fs::create_directories(d);
    return d;
}

std::string bytes(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

kernel::Body part() {
    kernel::Body box = kernel::makeBox("f1", {0, 0, 0}, 20, 20, 10);
    kernel::Body cyl = kernel::makeCylinder("f2", {10, 10, -1}, {0, 0, 1}, 4, 12);
    kernel::Body b = kernel::boolean(kernel::BooleanOp::Cut, box, {cyl}, "f3");
    b.name = "Part";
    return b;
}

}  // namespace

TEST_CASE("the exchange formats plugin reads and writes the common formats", "[plugins][formats]") {
    pluginhost::PluginManager pm;
    pm.loadDirectory(MODELER_PLUGIN_DIR);
    const auto* rec = pm.plugin("org.modeler.formats");
    REQUIRE(rec);
    CHECK(rec->builtIn);
    CHECK_FALSE(rec->description.empty());
    for (const char* ext : {"step", "iges", "brep", "stl", "3mf", "obj", "ply", "glb", "gltf"}) {
        INFO(ext);
        CHECK(pm.findExporter(ext));
    }
    for (const char* ext : {"step", "igs", "brep", "stl", "obj", "ply"}) {
        INFO(ext);
        CHECK(pm.findImporter(ext));
    }
}

TEST_CASE("IGES and BREP keep exact geometry, mesh formats are well formed", "[plugins][formats]") {
    pluginhost::PluginManager pm;
    pm.loadDirectory(MODELER_PLUGIN_DIR);
    const fs::path dir = scratch("formats");
    const kernel::Body p = part();
    const double volume = kernel::massProperties(p).volume;
    std::vector<pluginhost::ExportMessage> msgs;

    for (const char* ext : {"igs", "brep"}) {
        INFO(ext);
        const fs::path file = dir / (std::string("part.") + ext);
        REQUIRE(pluginhost::exportBodies(*pm.findExporter(ext), {p}, "part", file, "{}", msgs));
        std::vector<pluginhost::ImportedBody> bodies;
        REQUIRE(pluginhost::importFile(*pm.findImporter(ext), file, "{}", bodies, msgs));
        REQUIRE(bodies.size() == 1);
        kernel::Body back = kernel::adoptShape("m", kernel::fromBrep(bodies[0].brep));
        CHECK(kernel::massProperties(back).volume == Approx(volume).epsilon(1e-4));
    }

    // PLY: written and read back as a closed mesh of the same volume.
    {
        const fs::path file = dir / "part.ply";
        REQUIRE(pluginhost::exportBodies(*pm.findExporter("ply"), {p}, "part", file, "{}", msgs));
        std::vector<pluginhost::ImportedBody> bodies;
        REQUIRE(pluginhost::importFile(*pm.findImporter("ply"), file, "{}", bodies, msgs));
        REQUIRE(bodies.size() == 1);
        const kernel::Body solid = kernel::meshToBrep(kernel::adoptShape("m", kernel::fromBrep(bodies[0].brep)), "f9");
        CHECK(kernel::massProperties(solid).volume == Approx(volume).epsilon(0.02));
    }

    // OBJ written by us reads back.
    {
        const fs::path file = dir / "part.obj";
        REQUIRE(pluginhost::exportBodies(*pm.findExporter("obj"), {p}, "part", file, "{}", msgs));
        std::vector<pluginhost::ImportedBody> bodies;
        CHECK(pluginhost::importFile(*pm.findImporter("obj"), file, "{}", bodies, msgs));
    }

    // GLB: header, version 2, the length of the file, a JSON chunk first.
    {
        const fs::path file = dir / "part.glb";
        REQUIRE(pluginhost::exportBodies(*pm.findExporter("glb"), {p}, "part", file, "{}", msgs));
        const std::string b = bytes(file);
        REQUIRE(b.size() > 20);
        std::uint32_t magic, version, length, chunk;
        std::memcpy(&magic, b.data(), 4);
        std::memcpy(&version, b.data() + 4, 4);
        std::memcpy(&length, b.data() + 8, 4);
        std::memcpy(&chunk, b.data() + 16, 4);
        CHECK(magic == 0x46546C67);
        CHECK(version == 2);
        CHECK(length == b.size());
        CHECK(chunk == 0x4E4F534A);
        CHECK(b.find("\"POSITION\"") != std::string::npos);
        // Text glTF carries the buffer inside.
        const fs::path text = dir / "part.gltf";
        REQUIRE(pluginhost::exportBodies(*pm.findExporter("gltf"), {p}, "part", text, "{}", msgs));
        CHECK(bytes(text).find("data:application/octet-stream;base64,") != std::string::npos);
    }

    // 3MF: a zip package.
    {
        const fs::path file = dir / "part.3mf";
        REQUIRE(pluginhost::exportBodies(*pm.findExporter("3mf"), {p}, "part", file, "{}", msgs));
        CHECK(bytes(file).rfind("PK", 0) == 0);
    }
    fs::remove_all(dir);
}

TEST_CASE("a plugin can be switched off and on while the host runs", "[plugins][manager]") {
    pluginhost::PluginManager pm;
    pm.loadDirectory(MODELER_PLUGIN_DIR);
    REQUIRE(pm.findExporter("stl"));
    REQUIRE(pm.setEnabled("org.modeler.formats", false));
    CHECK(pm.findExporter("stl") == nullptr);
    CHECK(pm.importers().empty());
    CHECK_FALSE(pm.plugin("org.modeler.formats")->loaded);
    CHECK(pm.disabled().count("org.modeler.formats"));
    REQUIRE(pm.setEnabled("org.modeler.formats", true));
    CHECK(pm.findExporter("stl"));
    CHECK(pm.plugin("org.modeler.formats")->loaded);

    // Disabled from the start: listed with its name, not started.
    pluginhost::PluginManager off;
    off.setDisabled({"org.modeler.render"});
    off.loadDirectory(MODELER_PLUGIN_DIR);
    const auto* render = off.plugin("org.modeler.render");
    REQUIRE(render);
    CHECK(render->name == "Render");
    CHECK_FALSE(render->enabled);
    CHECK_FALSE(render->loaded);
    CHECK(off.renderers().empty());
    REQUIRE(off.setEnabled("org.modeler.render", true));
    CHECK(off.findRenderer("org.modeler.pathtracer"));

    std::string error;
    CHECK_FALSE(pm.uninstall("org.modeler.formats", error));  // built in: off, not removed
    CHECK_FALSE(error.empty());
}

TEST_CASE("plugins are installed into a folder and removed again", "[plugins][manager]") {
    const fs::path dir = scratch("installed");
    pluginhost::PluginManager pm;  // no built-in plugins loaded, so the render plugin is new here
    std::string error;
    const auto id = pm.install(fs::path(MODELER_PLUGIN_DIR) / "modeler_render" MODELER_PLUGIN_EXT, dir, error);
    INFO(error);
    REQUIRE(id);
    CHECK(*id == "org.modeler.render");
    CHECK(fs::exists(dir / "modeler_render" MODELER_PLUGIN_EXT));
    CHECK_FALSE(pm.plugin(*id)->builtIn);
    CHECK(pm.findRenderer(""));

    // The same file again: refused.
    CHECK_FALSE(pm.install(fs::path(MODELER_PLUGIN_DIR) / "modeler_render" MODELER_PLUGIN_EXT, dir, error));
    // Not a plugin: refused, nothing left behind.
    std::ofstream(dir.parent_path() / "junk" MODELER_PLUGIN_EXT) << "not a library";
    CHECK_FALSE(pm.install(dir.parent_path() / "junk" MODELER_PLUGIN_EXT, dir, error));
    CHECK_FALSE(fs::exists(dir / "junk" MODELER_PLUGIN_EXT));
    CHECK_FALSE(pm.install(MODELER_BAD_PLUGIN, dir, error));
    CHECK_FALSE(fs::exists(dir / fs::path(MODELER_BAD_PLUGIN).filename()));

    REQUIRE(pm.uninstall(*id, error));
    CHECK(pm.plugin(*id) == nullptr);
    CHECK(pm.renderers().empty());
    CHECK_FALSE(fs::exists(dir / "modeler_render" MODELER_PLUGIN_EXT));
    fs::remove_all(dir.parent_path());
}

TEST_CASE("the render plugin draws the model over the backdrop", "[plugins][render]") {
    pluginhost::PluginManager pm;
    pm.loadDirectory(MODELER_PLUGIN_DIR);
    sdk::IRenderer* renderer = pm.findRenderer("org.modeler.pathtracer");
    REQUIRE(renderer);

    pluginhost::RenderJob job;
    job.bodies = {part()};
    sdk::RenderMaterial red;
    red.baseColor[0] = 0.8f, red.baseColor[1] = 0.05f, red.baseColor[2] = 0.05f;
    job.materials = {red};
    job.camera.eye[0] = 60, job.camera.eye[1] = -60, job.camera.eye[2] = 50;
    job.camera.target[0] = 10, job.camera.target[1] = 10, job.camera.target[2] = 5;
    job.width = 64;
    job.height = 48;
    job.optionsJson = R"({"samples": 4, "background": "white"})";
    std::vector<std::uint8_t> image;
    int passes = 0;
    std::atomic<bool> cancel{false};
    std::vector<pluginhost::ExportMessage> msgs;
    REQUIRE(pluginhost::renderBodies(
        *renderer, job,
        [&](const std::uint8_t* rgba, int done, int) {
            image.assign(rgba, rgba + job.width * job.height * 4);
            passes = done;
        },
        cancel, msgs));
    CHECK(passes == 4);
    REQUIRE(image.size() == 64u * 48 * 4);
    auto at = [&](int x, int y) { return &image[(std::size_t(y) * 64 + x) * 4]; };
    // The corner is the white backdrop, the middle is the red part.
    CHECK(int(at(0, 0)[0]) > 240);
    CHECK(int(at(0, 0)[1]) > 240);
    CHECK(int(at(32, 24)[0]) > int(at(32, 24)[1]) + 40);

    // Stopping returns early without a crash.
    cancel = true;
    CHECK_FALSE(pluginhost::renderBodies(*renderer, job, {}, cancel, msgs));
}
