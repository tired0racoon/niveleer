// SPDX-License-Identifier: MIT
#include "../unique_temp.h"
#include "mesh_check.h"
#include "modeler/kernel/kernel.h"
#include "modeler/pluginhost/plugin_manager.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <tuple>

using namespace modeler;
using Catch::Approx;
namespace fs = std::filesystem;

namespace {

struct StlData {
    std::vector<float> positions;
    std::vector<std::uint32_t> indices;
};

// Reads binary STL and welds identical vertices so the mesh can be checked.
StlData readBinaryStl(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(f)), {});
    REQUIRE(bytes.size() >= 84);
    std::uint32_t n;
    std::memcpy(&n, bytes.data() + 80, 4);
    REQUIRE(bytes.size() == 84 + std::size_t(n) * 50);
    StlData d;
    std::map<std::tuple<float, float, float>, std::uint32_t> ids;
    for (std::uint32_t t = 0; t < n; ++t) {
        const char* rec = bytes.data() + 84 + std::size_t(t) * 50 + 12;
        for (int k = 0; k < 3; ++k) {
            float v[3];
            std::memcpy(v, rec + k * 12, 12);
            auto key = std::make_tuple(v[0], v[1], v[2]);
            auto [it, inserted] = ids.emplace(key, static_cast<std::uint32_t>(d.positions.size() / 3));
            if (inserted) d.positions.insert(d.positions.end(), v, v + 3);
            d.indices.push_back(it->second);
        }
    }
    return d;
}

fs::path tempDir() {
    auto d = modeler::tests::uniqueTemp("modeler_plugin_tests");
    fs::create_directories(d);
    return d;
}

}  // namespace

TEST_CASE("STL plugin loads and registers its exporter", "[plugins]") {
    pluginhost::PluginManager pm;
    pm.loadDirectory(MODELER_PLUGIN_DIR);
    INFO("errors: " << pm.errors().size());
    REQUIRE(pm.findExporter("stl"));
    CHECK(pm.findExporter("org.modeler.stl") == pm.findExporter(".STL"));
    CHECK(pm.findExporter("obj") != nullptr);
    CHECK(pm.findExporter("dwg") == nullptr);
}

TEST_CASE("STL export of a part is watertight with the right volume", "[plugins][stl]") {
    pluginhost::PluginManager pm;
    pm.loadDirectory(MODELER_PLUGIN_DIR);
    auto* stl = pm.findExporter("stl");
    REQUIRE(stl);

    kernel::Body box = kernel::makeBox("f1", {0, 0, 0}, 20, 20, 10);
    kernel::Body cyl = kernel::makeCylinder("f2", {10, 10, -1}, {0, 0, 1}, 4, 12);
    kernel::Body part = kernel::boolean(kernel::BooleanOp::Cut, box, {cyl}, "f3");
    part.name = "Body1";
    const double volume = kernel::massProperties(part).volume;

    auto out = tempDir() / "part.stl";
    std::vector<pluginhost::ExportMessage> msgs;
    REQUIRE(pluginhost::exportBodies(*stl, {part}, "part", out, R"({"deflection": 0.005})", msgs));

    StlData d = readBinaryStl(out);
    auto c = test::checkMesh(d.positions, d.indices);
    CHECK(c.closed);
    CHECK(c.consistentlyOriented);
    CHECK(c.signedVolume == Approx(volume).epsilon(5e-3));

    SECTION("ASCII output") {
        auto txt = tempDir() / "part_ascii.stl";
        REQUIRE(pluginhost::exportBodies(*stl, {part}, "my part", txt, R"({"ascii": true})", msgs));
        std::ifstream f(txt);
        std::string first;
        std::getline(f, first);
        CHECK(first == "solid my_part");
    }
    SECTION("Hidden bodies are skipped; nothing visible is an error") {
        part.visible = false;
        msgs.clear();
        CHECK_FALSE(pluginhost::exportBodies(*stl, {part}, "part", out, "{}", msgs));
        CHECK_FALSE(msgs.empty());
    }
    fs::remove_all(tempDir());
}

TEST_CASE("STEP round trip keeps exact geometry", "[plugins][step]") {
    pluginhost::PluginManager pm;
    pm.loadDirectory(MODELER_PLUGIN_DIR);
    auto* exporter = pm.findExporter("step");
    auto* importer = pm.findImporter("stp");
    REQUIRE(exporter);
    REQUIRE(importer);

    kernel::Body box = kernel::makeBox("f1", {0, 0, 0}, 20, 20, 10);
    kernel::Body cyl = kernel::makeCylinder("f2", {10, 10, -1}, {0, 0, 1}, 4, 12);
    kernel::Body part = kernel::boolean(kernel::BooleanOp::Cut, box, {cyl}, "f3");
    kernel::Body other = kernel::makeSphere("f4", {50, 0, 0}, 5);
    const double v1 = kernel::massProperties(part).volume, v2 = kernel::massProperties(other).volume;

    auto out = tempDir() / "parts.step";
    std::vector<pluginhost::ExportMessage> msgs;
    REQUIRE(pluginhost::exportBodies(*exporter, {part, other}, "parts", out, "{}", msgs));

    std::vector<pluginhost::ImportedBody> bodies;
    REQUIRE(pluginhost::importFile(*importer, out, "{}", bodies, msgs));
    REQUIRE(bodies.size() == 2);
    CHECK(bodies[0].name == "parts");
    kernel::Body a, b;
    a.shape = kernel::fromBrep(bodies[0].brep);
    b.shape = kernel::fromBrep(bodies[1].brep);
    CHECK(kernel::massProperties(a).volume == Approx(v1).epsilon(1e-6));
    CHECK(kernel::massProperties(b).volume == Approx(v2).epsilon(1e-6));

    auto bad = tempDir() / "bad.step";
    std::ofstream(bad) << "not a step file";
    bodies.clear();
    CHECK_FALSE(pluginhost::importFile(*importer, bad, "{}", bodies, msgs));
    fs::remove_all(tempDir());
}

TEST_CASE("STL and OBJ meshes come in as sheets and become solids", "[plugins][mesh]") {
    pluginhost::PluginManager pm;
    pm.loadDirectory(MODELER_PLUGIN_DIR);
    auto* stl = pm.findExporter("stl");
    auto* stlIn = pm.findImporter("stl");
    auto* objIn = pm.findImporter("obj");
    REQUIRE(stl);
    REQUIRE(stlIn);
    REQUIRE(objIn);

    // A box exported as STL (binary and text) comes back as 12 triangles.
    kernel::Body box = kernel::makeBox("f1", {0, 0, 0}, 20, 10, 5);
    box.name = "Box";
    for (const char* opts : {"{}", R"({"ascii": true})"}) {
        auto out = tempDir() / "box.stl";
        std::vector<pluginhost::ExportMessage> msgs;
        REQUIRE(pluginhost::exportBodies(*stl, {box}, "box", out, opts, msgs));
        std::vector<pluginhost::ImportedBody> bodies;
        REQUIRE(pluginhost::importFile(*stlIn, out, "{}", bodies, msgs));
        REQUIRE(bodies.size() == 1);
        kernel::Body mesh = kernel::adoptShape("m1", kernel::fromBrep(bodies[0].brep));
        CHECK(kernel::isSurface(mesh));
        CHECK(kernel::topology(mesh).faces == 12);
        const kernel::Body solid = kernel::meshToBrep(mesh, "f2");
        CHECK(kernel::massProperties(solid).volume == Approx(1000).epsilon(1e-4));
        CHECK(kernel::topology(solid).faces == 6);
    }

    // OBJ: a unit tetrahedron with a quad-free face list and "v/t/n" forms.
    auto obj = tempDir() / "tet.obj";
    std::ofstream(obj) << "v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nf 1 3 2\nf 1/1/1 2/2/2 4/4/4\nf 1 4 3\nf 2 3 4\n";
    std::vector<pluginhost::ImportedBody> bodies;
    std::vector<pluginhost::ExportMessage> msgs;
    REQUIRE(pluginhost::importFile(*objIn, obj, "{}", bodies, msgs));
    REQUIRE(bodies.size() == 1);
    CHECK(bodies[0].name == "tet");
    kernel::Body tet = kernel::adoptShape("m2", kernel::fromBrep(bodies[0].brep));
    const kernel::Body tetSolid = kernel::meshToBrep(tet, "f3");
    CHECK(kernel::massProperties(tetSolid).volume == Approx(1.0 / 6).epsilon(1e-6));

    auto bad = tempDir() / "bad.obj";
    std::ofstream(bad) << "nothing here";
    bodies.clear();
    CHECK_FALSE(pluginhost::importFile(*objIn, bad, "{}", bodies, msgs));
    fs::remove_all(tempDir());
}

TEST_CASE("Broken plugins are rejected without crashing", "[plugins]") {
    pluginhost::PluginManager pm;
    auto dir = tempDir() / "broken";
    fs::create_directories(dir);
    {
        std::ofstream(dir / "not_a_library.dll") << "this is not a shared library";
        std::ofstream(dir / "not_a_library.so") << "this is not a shared library";
        std::ofstream(dir / "not_a_library.dylib") << "this is not a shared library";
    }
    pm.loadDirectory(dir);
    CHECK(pm.plugins().empty());
    CHECK(pm.errors().size() == 1);

    // Built by tests/CMakeLists.txt: returns PluginInfo with a wrong SDK version.
    CHECK_FALSE(pm.load(MODELER_BAD_PLUGIN));
    CHECK(pm.errors().back().message.find("SDK version") != std::string::npos);
    fs::remove_all(tempDir());
}
