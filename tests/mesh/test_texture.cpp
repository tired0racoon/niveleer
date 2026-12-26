// SPDX-License-Identifier: MIT
#include "modeler/mesh/texture.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace modeler;
using Catch::Approx;

namespace {

int faceOf(const kernel::Body& b, const std::string& suffix) {
    for (std::size_t i = 0; i < b.faceNames.size(); ++i)
        if (b.faceNames[i].size() >= suffix.size() &&
            b.faceNames[i].compare(b.faceNames[i].size() - suffix.size(), suffix.size(), suffix) == 0)
            return static_cast<int>(i);
    return -1;
}

mesh::TextureSpec knurl(double scale = 2, double depth = 0.6) {
    mesh::TextureSpec s;
    s.pattern = mesh::Pattern::Knurl;
    s.scale = scale;
    s.depth = depth;
    s.rotation = 45;
    return s;
}

std::shared_ptr<mesh::HeightMap> testImage() {
    auto img = std::make_shared<mesh::HeightMap>();
    img->width = 16;
    img->height = 8;
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 16; ++x) img->values.push_back(static_cast<float>((x * 7 + y * 13) % 17) / 16.0f);
    return img;
}

}  // namespace

TEST_CASE("Every pattern stays in range and tiles", "[mesh][texture]") {
    const auto img = testImage();
    for (mesh::Pattern p : mesh::allPatterns()) {
        INFO(mesh::toString(p));
        const auto period = mesh::patternPeriod(p, img.get());
        REQUIRE(period[0] > 0);
        REQUIRE(period[1] > 0);
        double lo = 1, hi = 0;
        for (int i = 0; i < 37; ++i)
            for (int j = 0; j < 29; ++j) {
                const double u = -3.1 + i * 0.173, v = -2.3 + j * 0.211;
                const double h = mesh::evaluatePattern(p, u, v, 7, img.get());
                REQUIRE(h >= 0.0);
                REQUIRE(h <= 1.0);
                lo = std::min(lo, h);
                hi = std::max(hi, h);
                REQUIRE(mesh::evaluatePattern(p, u + period[0], v, 7, img.get()) == Approx(h).margin(1e-6));
                REQUIRE(mesh::evaluatePattern(p, u, v + period[1], 7, img.get()) == Approx(h).margin(1e-6));
                REQUIRE(mesh::evaluatePattern(p, u - 2 * period[0], v + 3 * period[1], 7, img.get()) == Approx(h).margin(1e-6));
            }
        // A pattern that is flat would be no texture at all.
        REQUIRE(hi - lo > 0.3);
    }
    // Seeds change the random patterns.
    double diff = 0;
    for (int i = 0; i < 50; ++i)
        diff += std::abs(mesh::evaluatePattern(mesh::Pattern::Voronoi, i * 0.077, i * 0.051, 1) -
                         mesh::evaluatePattern(mesh::Pattern::Voronoi, i * 0.077, i * 0.051, 2));
    REQUIRE(diff > 1.0);
    REQUIRE(mesh::patternFromString("honeycomb") == mesh::Pattern::Honeycomb);
    REQUIRE_THROWS_AS(mesh::patternFromString("plaid"), mesh::MeshError);
}

TEST_CASE("A textured cube stays closed, the bed face stays flat", "[mesh][texture]") {
    const kernel::Body box = kernel::makeBox("f1", {0, 0, 0}, 20, 20, 20);
    const mesh::TriMesh plain = mesh::weldedMesh(box);
    const int top = faceOf(box, ":zmax"), side = faceOf(box, ":xmax"), bed = faceOf(box, ":zmin");
    REQUIRE(top >= 0);
    REQUIRE(side >= 0);
    REQUIRE(bed >= 0);
    mesh::TextureOptions opts;
    const mesh::TextureResult r = mesh::applyTextures(plain, {{top, knurl()}, {side, knurl()}}, opts);
    REQUIRE(r.texturedFaces == 2);
    REQUIRE(r.warnings.empty());

    const mesh::MeshCheck c = mesh::checkMesh(r.mesh);
    INFO(mesh::describe(c));
    REQUIRE(c.ok());
    REQUIRE(c.components == 1);
    REQUIRE(r.mesh.triangleCount() > 1000);

    // Untextured faces keep exactly their triangles.
    for (int f = 0; f < 6; ++f) {
        if (f == top || f == side) continue;
        REQUIRE(r.mesh.trianglesOfFace(f) == plain.trianglesOfFace(f));
    }
    // The bed face is still flat at z = 0.
    for (std::size_t t = 0; t < r.mesh.triangleCount(); ++t)
        if (r.mesh.triangleFace[t] == bed)
            for (auto v : r.mesh.triangles[t]) REQUIRE(r.mesh.positions[v].z == Approx(0.0).margin(1e-12));
    // Nothing moved out of the box (the texture goes into the surface), and
    // the edges of textured faces stayed where they were.
    const auto [lo, hi] = mesh::bounds(r.mesh);
    REQUIRE(lo.x >= -1e-9);
    REQUIRE(hi.x <= 20 + 1e-9);
    REQUIRE(hi.z <= 20 + 1e-9);
    REQUIRE(hi.z == Approx(20.0));
    // Volume removed: some, but less than depth times area of the two faces.
    const double removed = 8000.0 - mesh::signedVolume(r.mesh);
    REQUIRE(removed > 0.15 * 0.6 * 800);
    REQUIRE(removed < 0.6 * 800);
    // The deepest point is about the texture depth below the face.
    double deepest = 20;
    for (std::size_t t = 0; t < r.mesh.triangleCount(); ++t)
        if (r.mesh.triangleFace[t] == top)
            for (auto v : r.mesh.triangles[t]) deepest = std::min(deepest, r.mesh.positions[v].z);
    REQUIRE(deepest < 20 - 0.5);
    REQUIRE(deepest >= 20 - 0.6 - 1e-9);
}

TEST_CASE("Texture options: bed face, minimum depth, overhangs", "[mesh][texture]") {
    const kernel::Body box = kernel::makeBox("f1", {0, 0, 0}, 10, 10, 10);
    const mesh::TriMesh plain = mesh::weldedMesh(box);
    const int bed = faceOf(box, ":zmin"), top = faceOf(box, ":zmax");

    // The face on the bed stays smooth, with a warning.
    const mesh::TextureResult onBed = mesh::applyTextures(plain, {{bed, knurl()}});
    REQUIRE(onBed.texturedFaces == 0);
    REQUIRE(onBed.warnings.size() == 1);
    REQUIRE(onBed.mesh.triangleCount() == plain.triangleCount());

    // Without keeping it smooth, the face points straight down (a ceiling
    // seen from the printer): the overhang limit fades the texture out.
    mesh::TextureOptions free;
    free.keepBedFaceSmooth = false;
    const mesh::TextureResult down = mesh::applyTextures(plain, {{bed, knurl()}}, free);
    REQUIRE(down.texturedFaces == 1);
    REQUIRE(mesh::checkMesh(down.mesh).ok());
    REQUIRE(mesh::signedVolume(down.mesh) == Approx(1000.0));

    // Too shallow for the nozzle: raised to half the nozzle, with a warning.
    mesh::TextureOptions nozzle;
    nozzle.nozzle = 0.6;
    const mesh::TextureResult shallow = mesh::applyTextures(plain, {{top, knurl(2, 0.1)}}, nozzle);
    REQUIRE(shallow.warnings.size() == 1);
    REQUIRE(shallow.warnings[0].find("raised to 0.3") != std::string::npos);
    double deepest = 10;
    for (const auto& p : shallow.mesh.positions) deepest = std::min(deepest, p.z > 5 ? p.z : 10.0);
    REQUIRE(deepest < 10 - 0.2);
    REQUIRE(deepest >= 10 - 0.3 - 1e-9);
}

TEST_CASE("Textured cylinder and sphere stay closed", "[mesh][texture]") {
    const kernel::Body cyl = kernel::makeCylinder("f1", {0, 0, 0}, {0, 0, 1}, 8, 15);
    const mesh::TriMesh m = mesh::weldedMesh(cyl);
    int side = -1;
    for (std::size_t f = 0; f < m.faces.size(); ++f)
        if (m.faces[f].kind == mesh::SurfaceKind::Cylinder) side = static_cast<int>(f);
    REQUIRE(side >= 0);
    for (mesh::Pattern p : {mesh::Pattern::Knurl, mesh::Pattern::Honeycomb, mesh::Pattern::Wood}) {
        mesh::TextureSpec s;
        s.pattern = p;
        s.scale = 2.5;
        s.depth = 0.5;
        const mesh::TextureResult r = mesh::applyTextures(m, {{side, s}});
        const auto c = mesh::checkMesh(r.mesh);
        INFO(mesh::toString(p) << ": " << mesh::describe(c));
        REQUIRE(c.ok());
        // New vertices sit on the true cylinder before displacement, so the
        // textured radius stays within [r - depth, r].
        for (const auto& q : r.mesh.positions) REQUIRE(std::hypot(q.x, q.y) <= 8 + 1e-6);
        REQUIRE(mesh::signedVolume(r.mesh) < mesh::signedVolume(m));
    }

    const kernel::Body sphere = kernel::makeSphere("f2", {0, 0, 10}, 10);
    const mesh::TriMesh ms = mesh::weldedMesh(sphere);
    mesh::TextureSpec stone;
    stone.pattern = mesh::Pattern::Stone;
    stone.scale = 3;
    stone.depth = 0.4;
    std::map<int, mesh::TextureSpec> all;
    for (std::size_t f = 0; f < ms.faces.size(); ++f) all[static_cast<int>(f)] = stone;
    const mesh::TextureResult rs = mesh::applyTextures(ms, all);
    INFO(mesh::describe(mesh::checkMesh(rs.mesh)));
    REQUIRE(mesh::checkMesh(rs.mesh).ok());
}

TEST_CASE("Textures are stored in the document extras", "[mesh][texture]") {
    const kernel::Body box = kernel::makeBox("f1", {0, 0, 0}, 10, 10, 10);
    core::Document doc;
    mesh::TextureSpec s = knurl(1.5, 0.4);
    s.seed = 9;
    s.invert = true;
    mesh::setFaceTexture(doc, "f1", "f1:zmax", s);
    mesh::TextureSpec img;
    img.pattern = mesh::Pattern::Image;
    img.heightMap = testImage();
    mesh::setFaceTexture(doc, "f1", "f1:ymin", img);
    mesh::setFaceTexture(doc, "f1", "f1:gone", s);

    const auto stored = mesh::readTextures(doc);
    REQUIRE(stored.size() == 3);
    const auto& back = stored.at("f1|f1:zmax");
    REQUIRE(back.pattern == mesh::Pattern::Knurl);
    REQUIRE(back.scale == 1.5);
    REQUIRE(back.depth == 0.4);
    REQUIRE(back.rotation == 45);
    REQUIRE(back.seed == 9u);
    REQUIRE(back.invert);
    const auto& backImg = stored.at("f1|f1:ymin");
    REQUIRE(backImg.heightMap);
    REQUIRE(backImg.heightMap->width == 16);
    REQUIRE(backImg.heightMap->height == 8);
    REQUIRE(backImg.heightMap->values[5] == Approx(img.heightMap->values[5]).margin(1.0 / 255));

    const mesh::TextureResult r = mesh::texturedMesh(box, doc.extra(mesh::kTexturesExtra));
    REQUIRE(r.texturedFaces == 2);
    REQUIRE(r.warnings.size() == 1);
    REQUIRE(r.warnings[0].find("f1:gone") != std::string::npos);
    REQUIRE(mesh::checkMesh(r.mesh).ok());

    mesh::setFaceTexture(doc, "f1", "f1:gone", std::nullopt);
    REQUIRE(mesh::readTextures(doc).size() == 2);
    mesh::writeTextures(doc, {});
    REQUIRE(doc.extra(mesh::kTexturesExtra).is_null());
}
