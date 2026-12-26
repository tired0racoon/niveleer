// SPDX-License-Identifier: MIT
#include "../unique_temp.h"
#include "modeler/mesh/color.h"
#include "modeler/mesh/trimesh.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <numbers>
#include <set>

using namespace modeler;
using Catch::Approx;

namespace {

constexpr double pi = std::numbers::pi;

// A sphere body with a spout and a handle: curved faces of several kinds
// meeting along curved edges.
kernel::Body teapotLike() {
    kernel::Body pot = kernel::makeSphere("f1", {0, 0, 20}, 20);
    kernel::Body spout = kernel::makeCylinder("f2", {10, 0, 15}, {1, 0, 0.8}, 4, 25);
    kernel::Body handle = kernel::makeTorus("f3", {-20, 0, 22}, {0, 1, 0}, 9, 2.5);
    return kernel::boolean(kernel::BooleanOp::Join, pot, {spout, handle}, "f4");
}

void requireClosed(const mesh::TriMesh& m) {
    const mesh::MeshCheck c = mesh::checkMesh(m);
    INFO(mesh::describe(c));
    REQUIRE(c.closed);
    REQUIRE(c.manifold);
    REQUIRE(c.oriented);
    REQUIRE(c.misorientedEdges == 0);
    REQUIRE(c.components == 1);
}

}  // namespace

TEST_CASE("Welded box mesh is closed with one face index per triangle", "[mesh]") {
    const kernel::Body box = kernel::makeBox("f1", {0, 0, 0}, 10, 20, 30);
    const mesh::TriMesh m = mesh::weldedMesh(box);
    requireClosed(m);
    REQUIRE(m.vertexCount() == 8);
    REQUIRE(m.triangleCount() == 12);
    REQUIRE(mesh::signedVolume(m) == Approx(6000.0));
    REQUIRE(mesh::surfaceArea(m) == Approx(2 * (200 + 300 + 600)));
    REQUIRE(m.faces.size() == 6);
    REQUIRE(m.triangleFace.size() == m.triangleCount());
    REQUIRE(m.cornerUV.size() == 3 * m.triangleCount());
    for (std::size_t f = 0; f < 6; ++f) {
        REQUIRE(m.faces[f].name == box.faceNames[f]);
        REQUIRE(m.faces[f].kind == mesh::SurfaceKind::Plane);
        REQUIRE(m.trianglesOfFace(static_cast<int>(f)) == 2);
    }
    // Plane normals of the faces point out of the box.
    for (std::size_t t = 0; t < m.triangleCount(); ++t) {
        const auto& info = m.faces[static_cast<std::size_t>(m.triangleFace[t])];
        REQUIRE(mesh::dot(mesh::triangleNormal(m, t), info.normal) == Approx(1.0));
    }
}

TEST_CASE("Welded cylinder and sphere meshes are closed with the right volume", "[mesh]") {
    const kernel::Body cyl = kernel::makeCylinder("f1", {0, 0, 0}, {0, 0, 1}, 10, 20);
    const mesh::TriMesh mc = mesh::weldedMesh(cyl);
    requireClosed(mc);
    REQUIRE(mesh::signedVolume(mc) == Approx(pi * 100 * 20).epsilon(0.005));
    int side = -1;
    for (std::size_t f = 0; f < mc.faces.size(); ++f)
        if (mc.faces[f].kind == mesh::SurfaceKind::Cylinder) side = static_cast<int>(f);
    REQUIRE(side >= 0);
    REQUIRE(mc.faces[static_cast<std::size_t>(side)].radius == Approx(10));

    const kernel::Body sphere = kernel::makeSphere("f2", {5, 5, 5}, 12);
    const mesh::TriMesh ms = mesh::weldedMesh(sphere);
    requireClosed(ms);
    REQUIRE(mesh::signedVolume(ms) == Approx(4.0 / 3.0 * pi * 12 * 12 * 12).epsilon(0.005));
}

TEST_CASE("Welded teapot-like body is closed and manifold", "[mesh]") {
    const kernel::Body pot = teapotLike();
    REQUIRE(kernel::isValid(pot));
    const mesh::TriMesh m = mesh::weldedMesh(pot);
    requireClosed(m);
    REQUIRE(mesh::signedVolume(m) == Approx(kernel::massProperties(pot).volume).epsilon(0.01));
    // Every face of the body has triangles.
    for (std::size_t f = 0; f < m.faces.size(); ++f) REQUIRE(m.trianglesOfFace(static_cast<int>(f)) > 0);
}

TEST_CASE("Mesh back to a body merges coplanar triangles and keeps face names", "[mesh]") {
    const kernel::Body box = kernel::makeBox("f1", {1, 2, 3}, 10, 20, 30);
    const kernel::Body back = mesh::meshToBody(mesh::weldedMesh(box), "f1");
    REQUIRE(kernel::isValid(back));
    REQUIRE(kernel::topology(back).solids == 1);
    REQUIRE(kernel::topology(back).faces == 6);
    REQUIRE(kernel::massProperties(back).volume == Approx(6000.0));
    std::set<std::string> a(box.faceNames.begin(), box.faceNames.end()), b(back.faceNames.begin(), back.faceNames.end());
    REQUIRE(a == b);

    mesh::MeshToBodyOptions noMerge;
    noMerge.mergeCoplanar = false;
    const kernel::Body tris = mesh::meshToBody(mesh::weldedMesh(box), "f1", noMerge);
    REQUIRE(kernel::isValid(tris));
    REQUIRE(kernel::topology(tris).faces == 12);
    REQUIRE(kernel::massProperties(tris).volume == Approx(6000.0));
}

TEST_CASE("Mesh checks find open, flipped and inside-out meshes", "[mesh]") {
    mesh::TriMesh m = mesh::weldedMesh(kernel::makeBox("f1", {0, 0, 0}, 1, 1, 1));
    mesh::TriMesh open = m;
    open.triangles.pop_back();
    open.triangleFace.pop_back();
    const auto c1 = mesh::checkMesh(open);
    REQUIRE_FALSE(c1.closed);
    REQUIRE(c1.openEdges == 3);
    REQUIRE(mesh::describe(c1).find("open edges") != std::string::npos);

    mesh::TriMesh flipped = m;
    std::swap(flipped.triangles[0][1], flipped.triangles[0][2]);
    REQUIRE(mesh::checkMesh(flipped).misorientedEdges == 3);
    REQUIRE_FALSE(mesh::checkMesh(flipped).oriented);

    mesh::TriMesh inside = m;
    mesh::flip(inside);
    const auto c3 = mesh::checkMesh(inside);
    REQUIRE(c3.manifold);
    REQUIRE_FALSE(c3.oriented);
    REQUIRE(c3.volume == Approx(-1.0));
}

TEST_CASE("Binary STL round trip keeps the mesh", "[mesh]") {
    const mesh::TriMesh m = mesh::weldedMesh(kernel::makeCylinder("f1", {0, 0, 0}, {0, 0, 1}, 5, 8));
    const auto dir = modeler::tests::uniqueTemp("niveleer_mesh_roundtrip");
    std::filesystem::create_directories(dir);
    const auto path = (dir / "roundtrip.stl").string();
    std::vector<mesh::Rgba> colors(m.triangleCount(), mesh::Rgba{255, 0, 0, 255});
    mesh::writeBinaryStl(m, path, &colors);
    REQUIRE(std::filesystem::file_size(path) == 84 + 50 * m.triangleCount());
    const mesh::TriMesh back = mesh::readStl(path);
    std::filesystem::remove(path);
    REQUIRE(back.triangleCount() == m.triangleCount());
    REQUIRE(back.vertexCount() == m.vertexCount());
    requireClosed(back);
    REQUIRE(mesh::signedVolume(back) == Approx(mesh::signedVolume(m)).epsilon(1e-5));
}

TEST_CASE("Colours: palette and one index per triangle", "[mesh][color]") {
    REQUIRE(mesh::parseColor("#ff8000") == mesh::Rgba{255, 128, 0, 255});
    REQUIRE(mesh::parseColor("#f80") == mesh::Rgba{255, 136, 0, 255});
    REQUIRE(mesh::parseColor("#11223344") == mesh::Rgba{0x11, 0x22, 0x33, 0x44});
    REQUIRE_FALSE(mesh::parseColor("red"));
    REQUIRE_FALSE(mesh::parseColor("#12345"));
    REQUIRE(mesh::formatColor({1, 2, 3, 255}) == "#010203");
    REQUIRE(mesh::formatColor({1, 2, 3, 4}) == "#01020304");

    const kernel::Body box = kernel::makeBox("f1", {0, 0, 0}, 10, 10, 10);
    const mesh::TriMesh m = mesh::weldedMesh(box);
    core::Document doc;
    mesh::setBodyColor(doc, "f1", mesh::Rgba{200, 0, 0, 255});
    mesh::setFaceColor(doc, "f1", box.faceNames[2], mesh::Rgba{0, 0, 255, 255});
    mesh::setFaceColor(doc, "f1", box.faceNames[4], mesh::Rgba{0, 0, 255, 255});
    mesh::setFaceColor(doc, "f9", "f9:xmin", mesh::Rgba{0, 255, 0, 255});  // another body: ignored
    const nlohmann::json colors = doc.extra(mesh::kColorsExtra);
    REQUIRE(colors.at("f1") == "#c80000");

    const mesh::ColoredMesh cm = mesh::coloredMesh(m, colors);
    REQUIRE(cm.palette.size() == 2);
    REQUIRE(cm.palette[0] == mesh::Rgba{200, 0, 0, 255});
    REQUIRE(cm.palette[1] == mesh::Rgba{0, 0, 255, 255});
    REQUIRE(cm.triangleCount() == m.triangleCount());
    REQUIRE(cm.positions.size() == 3 * m.vertexCount());
    for (std::size_t t = 0; t < m.triangleCount(); ++t) {
        const int f = m.triangleFace[t];
        REQUIRE(cm.triangleColor[t] == ((f == 2 || f == 4) ? 1u : 0u));
    }
    REQUIRE(cm.perTriangle().size() == m.triangleCount());

    // Without any colour: one palette entry, the fallback.
    const mesh::ColoredMesh plain = mesh::coloredMesh(m, nullptr, mesh::Rgba{1, 2, 3, 255});
    REQUIRE(plain.palette.size() == 1);
    REQUIRE(plain.palette[0] == mesh::Rgba{1, 2, 3, 255});

    // Removing entries.
    mesh::setBodyColor(doc, "f1", std::nullopt);
    REQUIRE_FALSE(doc.extra(mesh::kColorsExtra).contains("f1"));
}
