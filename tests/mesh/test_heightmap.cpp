// SPDX-License-Identifier: MIT
#include "modeler/mesh/heightmap.h"
#include "modeler/mesh/lithophane.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <numbers>
#include <string>

using namespace modeler;
using Catch::Approx;

namespace {

std::vector<std::uint8_t> bytes(const std::string& s) { return {s.begin(), s.end()}; }

void put16(std::vector<std::uint8_t>& b, std::size_t at, std::uint16_t v) {
    b[at] = static_cast<std::uint8_t>(v & 0xff);
    b[at + 1] = static_cast<std::uint8_t>(v >> 8);
}
void put32(std::vector<std::uint8_t>& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>((v >> (8 * i)) & 0xff);
}

// A minimal BMP: header + info header (+ palette) + rows as given (bottom-up unless height < 0).
std::vector<std::uint8_t> makeBmp(int w, int h, int bpp, const std::vector<std::uint8_t>& palette,
                                  const std::vector<std::uint8_t>& pixels) {
    const std::size_t offset = 54 + palette.size();
    std::vector<std::uint8_t> b(offset, 0);
    b[0] = 'B';
    b[1] = 'M';
    put32(b, 2, static_cast<std::uint32_t>(offset + pixels.size()));
    put32(b, 10, static_cast<std::uint32_t>(offset));
    put32(b, 14, 40);
    put32(b, 18, static_cast<std::uint32_t>(w));
    put32(b, 22, static_cast<std::uint32_t>(h));
    put16(b, 26, 1);
    put16(b, 28, static_cast<std::uint16_t>(bpp));
    put32(b, 46, static_cast<std::uint32_t>(palette.size() / 4));
    std::memcpy(b.data() + 54, palette.data(), palette.size());
    b.insert(b.end(), pixels.begin(), pixels.end());
    return b;
}

mesh::HeightMap gradient(int w, int h) {
    mesh::HeightMap m;
    m.width = w;
    m.height = h;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) m.values.push_back(static_cast<float>(x) / static_cast<float>(w - 1));
    return m;
}

}  // namespace

TEST_CASE("PGM files: binary, ASCII with comments, 16 bit", "[mesh][image]") {
    std::vector<std::uint8_t> p5 = bytes("P5\n# made by hand\n3 2\n255\n");
    for (int v : {0, 51, 255, 102, 153, 204}) p5.push_back(static_cast<std::uint8_t>(v));
    const mesh::HeightMap a = mesh::readHeightMap(p5);
    REQUIRE(a.width == 3);
    REQUIRE(a.height == 2);
    REQUIRE(a.at(0, 0) == Approx(0.0));
    REQUIRE(a.at(1, 0) == Approx(0.2));
    REQUIRE(a.at(2, 0) == Approx(1.0));
    REQUIRE(a.at(0, 1) == Approx(0.4));

    const mesh::HeightMap b = mesh::readPgm(bytes("P2 # comment\n2 2 # size\n10\n0 5\n10 2\n"));
    REQUIRE(b.width == 2);
    REQUIRE(b.at(1, 0) == Approx(0.5));
    REQUIRE(b.at(0, 1) == Approx(1.0));
    REQUIRE(b.at(1, 1) == Approx(0.2));

    std::vector<std::uint8_t> p16 = bytes("P5 2 1 1000\n");
    for (int v : {0x01, 0xF4, 0x03, 0xE8}) p16.push_back(static_cast<std::uint8_t>(v));  // 500, 1000 big-endian
    const mesh::HeightMap c = mesh::readPgm(p16);
    REQUIRE(c.at(0, 0) == Approx(0.5));
    REQUIRE(c.at(1, 0) == Approx(1.0));

    REQUIRE_THROWS_AS(mesh::readPgm(bytes("P5 4 4 255\n12")), mesh::MeshError);
    REQUIRE_THROWS_AS(mesh::readHeightMap(bytes("GIF89a")), mesh::MeshError);
}

TEST_CASE("BMP files: 24-bit with row padding, 8-bit palette, 32-bit top-down", "[mesh][image]") {
    // 2 x 2, 24 bit, bottom-up: rows are 6 bytes + 2 padding.
    const std::vector<std::uint8_t> px24{
        0, 0, 0, 255, 255, 255, 0, 0,       // bottom row: black, white
        0, 0, 255, 0, 255, 0, 0, 0};        // top row: red, green (BGR)
    const mesh::HeightMap a = mesh::readHeightMap(makeBmp(2, 2, 24, {}, px24));
    REQUIRE(a.width == 2);
    REQUIRE(a.height == 2);
    REQUIRE(a.at(0, 0) == Approx(0.299).margin(1e-4));  // red, top-left
    REQUIRE(a.at(1, 0) == Approx(0.587).margin(1e-4));  // green
    REQUIRE(a.at(0, 1) == Approx(0.0));
    REQUIRE(a.at(1, 1) == Approx(1.0).margin(1e-4));

    // 3 x 1, 8 bit with a grey palette of 4 entries; row padded to 4 bytes.
    std::vector<std::uint8_t> pal;
    for (int gi : {0, 85, 170, 255}) {
        const auto g = static_cast<std::uint8_t>(gi);
        pal.insert(pal.end(), {g, g, g, 0});
    }
    const mesh::HeightMap b = mesh::readBmp(makeBmp(3, 1, 8, pal, {3, 1, 2, 0}));
    REQUIRE(b.at(0, 0) == Approx(1.0).margin(1e-4));
    REQUIRE(b.at(1, 0) == Approx(85.0 / 255).margin(1e-4));
    REQUIRE(b.at(2, 0) == Approx(170.0 / 255).margin(1e-4));

    // 1 x 2, 32 bit, top-down (negative height): white above black.
    const mesh::HeightMap c = mesh::readBmp(makeBmp(1, -2, 32, {}, {255, 255, 255, 255, 0, 0, 0, 255}));
    REQUIRE(c.height == 2);
    REQUIRE(c.at(0, 0) == Approx(1.0).margin(1e-4));
    REQUIRE(c.at(0, 1) == Approx(0.0));

    auto rle = makeBmp(2, 2, 24, {}, px24);
    put32(rle, 30, 1);
    REQUIRE_THROWS_AS(mesh::readBmp(rle), mesh::MeshError);
}

TEST_CASE("Base64 and grey bytes round trip", "[mesh][image]") {
    REQUIRE(mesh::encodeBase64(bytes("Man")) == "TWFu");
    REQUIRE(mesh::encodeBase64(bytes("Ma")) == "TWE=");
    REQUIRE(mesh::encodeBase64(bytes("M")) == "TQ==");
    std::vector<std::uint8_t> data;
    for (int i = 0; i < 300; ++i) data.push_back(static_cast<std::uint8_t>(i * 37));
    REQUIRE(mesh::decodeBase64(mesh::encodeBase64(data)) == data);
    REQUIRE_THROWS_AS(mesh::decodeBase64("ab$c"), mesh::MeshError);
    const mesh::HeightMap m = mesh::heightMapFromGray8(2, 1, {0, 255});
    REQUIRE(mesh::toGray8(m) == std::vector<std::uint8_t>{0, 255});
    REQUIRE(m.sample(0.0, 0.5) == Approx(0.0));
    REQUIRE(m.sample(1.0, 0.5) == Approx(1.0));
    REQUIRE(m.sample(0.5, 0.5) == Approx(0.5));
}

TEST_CASE("Flat lithophane has the image's size and thickness range", "[mesh][lithophane]") {
    const mesh::HeightMap img = gradient(40, 20);  // black on the left, white on the right
    mesh::LithophaneOptions o;
    o.width = 40;
    o.border = 0;
    o.resolution = 0.5;
    const mesh::HeightFieldResult r = mesh::lithophaneMesh(img, o);
    const auto c = mesh::checkMesh(r.mesh);
    INFO(mesh::describe(c));
    REQUIRE(c.ok());
    const auto [lo, hi] = mesh::bounds(r.mesh);
    REQUIRE(lo.x == Approx(0.0));
    REQUIRE(hi.x == Approx(40.0));
    REQUIRE(lo.y == Approx(0.0));
    REQUIRE(hi.y == Approx(20.0));
    REQUIRE(lo.z == Approx(0.0));
    REQUIRE(hi.z == Approx(3.0));
    // The top: 3 mm on the black side, 0.8 mm on the white side.
    double thinnest = 10;
    for (const auto& p : r.mesh.positions)
        if (p.z > 0) thinnest = std::min(thinnest, p.z);
    REQUIRE(thinnest == Approx(0.8));
    REQUIRE(mesh::signedVolume(r.mesh) == Approx(40 * 20 * (0.8 + 3.0) / 2).epsilon(0.01));

    // A frame makes it larger, at full thickness all round.
    o.border = 3;
    const mesh::HeightFieldResult framed = mesh::lithophaneMesh(img, o);
    REQUIRE(mesh::checkMesh(framed.mesh).ok());
    const auto [flo, fhi] = mesh::bounds(framed.mesh);
    REQUIRE(fhi.x - flo.x == Approx(46.0));
    REQUIRE(fhi.y - flo.y == Approx(26.0));

    // Negative: white is thick.
    o.border = 0;
    o.negative = true;
    const mesh::HeightFieldResult neg = mesh::lithophaneMesh(img, o);
    double leftTop = 0, rightTop = 0;
    for (const auto& p : neg.mesh.positions) {
        if (p.x < 1e-9) leftTop = std::max(leftTop, p.z);
        if (p.x > 40 - 1e-9) rightTop = std::max(rightTop, p.z);
    }
    REQUIRE(leftTop == Approx(0.8));
    REQUIRE(rightTop == Approx(3.0));

    REQUIRE_THROWS_AS(mesh::lithophaneMesh(mesh::HeightMap{}, o), mesh::MeshError);
    o.maxThickness = 0.5;
    REQUIRE_THROWS_AS(mesh::lithophaneMesh(img, o), mesh::MeshError);
}

TEST_CASE("Curved lithophane and relief are closed", "[mesh][lithophane]") {
    const mesh::HeightMap img = gradient(30, 15);
    mesh::LithophaneOptions o;
    o.width = 60;
    o.curved = true;
    o.arcAngleDeg = 90;
    o.resolution = 1.0;
    const mesh::HeightFieldResult r = mesh::lithophaneMesh(img, o);
    const auto c = mesh::checkMesh(r.mesh);
    INFO(mesh::describe(c));
    REQUIRE(c.ok());
    const auto [lo, hi] = mesh::bounds(r.mesh);
    REQUIRE(hi.z - lo.z == Approx(30 + 2 * 3.0));  // picture height plus the frame
    // Everything lies between the inner radius and the inner radius + max thickness.
    const double inner = (60 + 6) / (std::numbers::pi / 2);
    for (const auto& p : r.mesh.positions) {
        const double rr = std::hypot(p.x, p.y);
        REQUIRE(rr >= inner - 1e-6);
        REQUIRE(rr <= inner + 3.0 + 1e-6);
    }

    mesh::ReliefOptions ro;
    ro.width = 30;
    ro.baseThickness = 1.5;
    ro.height = 2.5;
    ro.resolution = 0.5;
    const mesh::HeightFieldResult rel = mesh::reliefMesh(img, ro);
    REQUIRE(mesh::checkMesh(rel.mesh).ok());
    const auto [rlo, rhi] = mesh::bounds(rel.mesh);
    REQUIRE(rhi.z == Approx(4.0));
    REQUIRE(rlo.z == Approx(0.0));
    REQUIRE(rhi.x == Approx(30.0));
    REQUIRE(rhi.y == Approx(15.0));
}

TEST_CASE("Lithophane resolution is coarsened for huge sample counts", "[mesh][lithophane]") {
    const mesh::HeightMap img = gradient(400, 300);
    mesh::LithophaneOptions o;
    o.width = 200;
    o.resolution = 0.1;
    o.maxSamples = 20000;
    const mesh::HeightFieldResult r = mesh::lithophaneMesh(img, o);
    REQUIRE(r.warnings.size() == 1);
    REQUIRE(static_cast<double>(r.columns) * r.rows < 1.3 * 20000);
    REQUIRE(mesh::checkMesh(r.mesh).ok());
}

#include <chrono>
#include <iostream>

TEST_CASE("Lithophane body timing", "[.][bench]") {
    const mesh::HeightMap img = gradient(200, 150);
    mesh::HeightMap wavy = img;
    for (std::size_t i = 0; i < wavy.values.size(); ++i) wavy.values[i] = static_cast<float>(0.5 + 0.5 * std::sin(i * 0.37));
    mesh::LithophaneOptions o;
    o.resolution = 0.5;
    o.maxSamples = 40000;
    auto t0 = std::chrono::steady_clock::now();
    const auto r = mesh::lithophaneMesh(wavy, o);
    auto t1 = std::chrono::steady_clock::now();
    const kernel::Body b = mesh::meshToBody(r.mesh, "f1");
    auto t2 = std::chrono::steady_clock::now();
    const bool valid = kernel::isValid(b);
    auto t25 = std::chrono::steady_clock::now();
    std::cout << "isValid " << valid << " " << std::chrono::duration<double, std::milli>(t25 - t2).count() << " ms\n";
    t2 = t25;
    const auto mp = kernel::massProperties(b);
    auto t3 = std::chrono::steady_clock::now();
    const auto tm = kernel::tessellate(b, {});
    auto t4 = std::chrono::steady_clock::now();
    auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    std::cout << "tris " << r.mesh.triangleCount() << " mesh " << ms(t0, t1) << " ms, body " << ms(t1, t2) << " ms, mass "
              << ms(t2, t3) << " ms (" << mp.volume << "), tessellate " << ms(t3, t4) << " ms\n";
}
