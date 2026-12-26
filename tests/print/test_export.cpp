// SPDX-License-Identifier: MIT
#include "modeler/print/stl_zip.h"
#include "modeler/print/threemf.h"
#include "test_util.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <map>

using namespace modeler;
using namespace modeler::print;
using Catch::Approx;

namespace {

Mesh boxMesh(double x, double y, double z, double w, double d, double h) {
    return kernel::tessellate(kernel::makeBox("b", {x, y, z}, w, d, h), {0.01, 0.5, false});
}

std::map<std::string, std::string> entries(const std::filesystem::path& p) {
    std::map<std::string, std::string> m;
    for (auto& [name, data] : readZipEntries(p)) m[name] = data;
    return m;
}

}  // namespace

TEST_CASE("3MF with several objects round-trips", "[print][3mf]") {
    print_test::TempDir dir("3mf");
    std::vector<ThreeMfObject> objects(3);
    objects[0].name = "Bracket <left> & \"right\"";
    objects[0].mesh = boxMesh(0, 0, 0, 10, 20, 5);
    objects[0].color = "#ff0000";
    objects[0].transform = multiply(translationMatrix(50, 60, 0), rotationZMatrix(90));
    objects[1].name = "Lid";
    objects[1].mesh = kernel::tessellate(kernel::makeCylinder("c", {0, 0, 0}, {0, 0, 1}, 10, 4), {0.05, 0.3, false});
    objects[1].color = "#00FF0080";
    objects[1].transform = translationMatrix(120.5, 30.25, 0);
    objects[1].plate = 1;
    // Multi-colour: two palette entries, triangles alternate.
    objects[2].name = "Two colours";
    objects[2].mesh = boxMesh(0, 0, 0, 8, 8, 8);
    objects[2].palette = {"#0000FF", "#FFFF00"};
    for (std::size_t t = 0; t < objects[2].mesh.triangleCount(); ++t) objects[2].triangleColors.push_back(static_cast<std::uint32_t>(t % 2));
    objects[2].transform = translationMatrix(10, 10, 0);

    ThreeMfOptions opts;
    opts.title = "Test & plates";
    opts.plateOffsetX = 264;
    opts.plateOffsetY = 264;
    const auto path = dir / "parts.3mf";
    REQUIRE(writeThreeMf(path, objects, opts).empty());

    const auto r = readThreeMf(path);
    CHECK(r.unit == "millimeter");
    for (const char* f : {"[Content_Types].xml", "_rels/.rels", "3D/3dmodel.model", "Metadata/Slic3r_PE_model.config",
                          "Metadata/model_settings.config"})
        CHECK(std::find(r.files.begin(), r.files.end(), f) != r.files.end());
    REQUIRE(r.objects.size() == 3);
    REQUIRE(r.items.size() == 3);
    for (std::size_t i = 0; i < 3; ++i) {
        INFO(objects[i].name);
        CHECK(r.objects[i].name == objects[i].name);
        CHECK(r.objects[i].triangleCount == objects[i].mesh.triangleCount());
        CHECK(r.objects[i].vertexCount == objects[i].mesh.positions.size() / 3);
        CHECK(r.items[i].objectId == r.objects[i].id);
        // The object's mesh lands where the original transform put it.
        const Box3 want = meshBounds(transformedMesh(objects[i].mesh, objects[i].transform));
        const Box3 got = meshBounds(transformedMesh(r.objects[i].mesh, r.items[i].transform));
        const double dx = objects[i].plate == 1 ? 264 : 0;  // plate 2 sits one plate to the right
        CHECK(got.min.x == Approx(want.min.x + dx).margin(1e-4));
        CHECK(got.min.y == Approx(want.min.y).margin(1e-4));
        CHECK(got.max.z == Approx(want.max.z).margin(1e-4));
    }
    CHECK(nearlyEqual(r.items[0].transform, objects[0].transform, 1e-9));
    CHECK(nearlyEqual(r.items[1].transform, translationMatrix(120.5 + 264, 30.25, 0), 1e-9));
    CHECK(r.objects[0].color == "#FF0000FF");
    CHECK(r.objects[1].color == "#00FF0080");
    CHECK(r.objects[2].color == "#0000FFFF");  // the first palette colour
    REQUIRE(r.objects[2].triangleColors.size() == objects[2].mesh.triangleCount());
    CHECK(r.objects[2].triangleColors[0] == "#0000FFFF");
    CHECK(r.objects[2].triangleColors[1] == "#FFFF00FF");
    CHECK(r.objects[0].triangleColors.empty());

    // The slicer metadata is well-formed and names every object.
    std::string error;
    CHECK(xmlWellFormed(r.metadataPrusa, &error));
    CHECK(xmlWellFormed(r.metadataOrca, &error));
    INFO(error);
    CHECK(r.metadataPrusa.find("value=\"Bracket &lt;left&gt; &amp; &quot;right&quot;\"") != std::string::npos);
    CHECK(r.metadataPrusa.find("lastid=\"" + std::to_string(objects[0].mesh.triangleCount() - 1) + "\"") != std::string::npos);
    CHECK(r.metadataOrca.find("<metadata key=\"plater_id\" value=\"2\"/>") != std::string::npos);
    const auto files = entries(path);
    CHECK(xmlWellFormed(files.at("[Content_Types].xml")));
    CHECK(xmlWellFormed(files.at("_rels/.rels")));
    CHECK(files.at("[Content_Types].xml").find("Extension=\"config\"") != std::string::npos);
}

TEST_CASE("3MF options: baked transforms, no metadata", "[print][3mf]") {
    print_test::TempDir dir("3mf-baked");
    std::vector<ThreeMfObject> objects(1);
    objects[0].name = "Part";
    objects[0].mesh = boxMesh(0, 0, 0, 10, 10, 10);
    objects[0].transform = translationMatrix(5, 6, 7);
    ThreeMfOptions opts;
    opts.bakeTransforms = true;
    opts.slicerMetadata = false;
    REQUIRE(writeThreeMf(dir / "baked.3mf", objects, opts).empty());
    const auto r = readThreeMf(dir / "baked.3mf");
    REQUIRE(r.objects.size() == 1);
    CHECK(r.files.size() == 3);
    CHECK(nearlyEqual(r.items[0].transform, identityMatrix(), 0));
    CHECK(meshBounds(r.objects[0].mesh).min.z == Approx(7));
    CHECK(r.objects[0].color.empty());
    CHECK_FALSE(writeThreeMf(dir / "empty.3mf", {}).empty());
}

TEST_CASE("ZIP of STL files: names, README and parts on the bed", "[print][zip]") {
    print_test::TempDir dir("zip");
    std::vector<StlZipEntry> parts = {
        {"Bracket", boxMesh(0, 0, 12, 10, 10, 10), 0},
        {"Bracket", boxMesh(20, 0, -3, 5, 5, 5), 0},
        {"Lid: top/bottom?", boxMesh(0, 0, 0, 30, 30, 2), 1},
        {"CON", boxMesh(0, 0, 4, 1, 1, 1), 1},
    };
    const auto names = stlFileNames(parts);
    CHECK(names == std::vector<std::string>{"plate1-Bracket.stl", "plate1-Bracket (2).stl", "plate2-Lid_ top_bottom_.stl",
                                            "plate2-CON_.stl"});
    REQUIRE(writeStlZip(dir / "parts.zip", parts, {"My parts", "Generic 220 mm", "Generic PLA"}).empty());
    const auto files = entries(dir / "parts.zip");
    CHECK(files.size() == 5);
    REQUIRE(files.count("README.txt"));
    const std::string& readme = files.at("README.txt");
    CHECK(readme.find("Plate 1:") != std::string::npos);
    CHECK(readme.find("Plate 2:") != std::string::npos);
    CHECK(readme.find("plate2-Lid_ top_bottom_.stl") != std::string::npos);
    CHECK(readme.find("Generic 220 mm") != std::string::npos);
    for (std::size_t i = 0; i < parts.size(); ++i) {
        INFO(names[i]);
        REQUIRE(files.count(names[i]));
        const Mesh m = readBinaryStl(files.at(names[i]));
        CHECK(m.triangleCount() == parts[i].mesh.triangleCount());
        const Box3 b = meshBounds(m);
        CHECK(b.min.z == Approx(0).margin(1e-6));
        const Box3 src = meshBounds(parts[i].mesh);
        CHECK(b.max.z - b.min.z == Approx(src.max.z - src.min.z).margin(1e-5));
        CHECK(b.min.x == Approx(src.min.x).margin(1e-5));  // X and Y stay
    }
    // One plate: no prefix.
    CHECK(stlFileNames({{"a", {}, 0}, {"A", {}, 0}}) == std::vector<std::string>{"a.stl", "A (2).stl"});
}

TEST_CASE("Binary STL round-trip", "[print][zip]") {
    const Mesh m = boxMesh(1, 2, 3, 4, 5, 6);
    const std::string data = binaryStl(m, "solid-free header");
    CHECK(data.size() == 84 + 50 * m.triangleCount());
    const Mesh back = readBinaryStl(data);
    CHECK(back.triangleCount() == m.triangleCount());
    CHECK(meshVolume(back) == Approx(4 * 5 * 6).epsilon(1e-6));
    CHECK_THROWS(readBinaryStl("short"));
}
