// Procedural texture patterns. All are written for this project: a small
// integer hash, periodic value noise and periodic cell (Worley-style) noise,
// combined into height profiles. Every pattern repeats exactly over its
// period, so textures tile without seams.
// SPDX-License-Identifier: MIT
#include "modeler/mesh/texture.h"

#include "internal.h"

#include <cmath>
#include <numbers>

namespace modeler::mesh {

using detail::clamp01;
using detail::smoothstep;

const char* toString(Pattern p) {
    switch (p) {
        case Pattern::Knurl: return "knurl";
        case Pattern::Leather: return "leather";
        case Pattern::Wood: return "wood";
        case Pattern::Honeycomb: return "honeycomb";
        case Pattern::Voronoi: return "voronoi";
        case Pattern::Fabric: return "fabric";
        case Pattern::Stone: return "stone";
        case Pattern::Hammered: return "hammered";
        case Pattern::Image: return "image";
    }
    return "knurl";
}

const std::vector<Pattern>& allPatterns() {
    static const std::vector<Pattern> all{Pattern::Knurl,  Pattern::Leather, Pattern::Wood,     Pattern::Honeycomb, Pattern::Voronoi,
                                          Pattern::Fabric, Pattern::Stone,   Pattern::Hammered, Pattern::Image};
    return all;
}

Pattern patternFromString(const std::string& s) {
    for (Pattern p : allPatterns())
        if (s == toString(p)) return p;
    throw MeshError("Unknown texture pattern '" + s + "'");
}

namespace {

constexpr double kSqrt3 = 1.7320508075688772;

// ----- Hash and noise -----

std::uint32_t hash3(std::int64_t x, std::int64_t y, std::uint32_t seed) {
    std::uint32_t h = seed * 0x9E3779B1u;
    h ^= static_cast<std::uint32_t>(x) * 0x85EBCA77u;
    h = (h << 13u) | (h >> 19u);
    h ^= static_cast<std::uint32_t>(y) * 0xC2B2AE3Du;
    h ^= h >> 16u;
    h *= 0x7FEB352Du;
    h ^= h >> 15u;
    h *= 0x846CA68Bu;
    h ^= h >> 16u;
    return h;
}

double hash01(std::int64_t x, std::int64_t y, std::uint32_t seed) {
    return static_cast<double>(hash3(x, y, seed) >> 8u) / static_cast<double>(1u << 24u);
}

std::int64_t wrap(std::int64_t i, std::int64_t period) {
    std::int64_t r = i % period;
    return r < 0 ? r + period : r;
}

// Value noise that repeats every (px, py) lattice cells; 0..1.
double valueNoise(double x, double y, int px, int py, std::uint32_t seed) {
    const double fx = std::floor(x), fy = std::floor(y);
    const auto ix = static_cast<std::int64_t>(fx), iy = static_cast<std::int64_t>(fy);
    double tx = x - fx, ty = y - fy;
    tx = tx * tx * tx * (tx * (tx * 6 - 15) + 10);  // quintic fade: smooth first and second derivative
    ty = ty * ty * ty * (ty * (ty * 6 - 15) + 10);
    auto at = [&](std::int64_t i, std::int64_t j) { return hash01(wrap(i, px), wrap(j, py), seed); };
    const double a = at(ix, iy) + (at(ix + 1, iy) - at(ix, iy)) * tx;
    const double b = at(ix, iy + 1) + (at(ix + 1, iy + 1) - at(ix, iy + 1)) * tx;
    return a + (b - a) * ty;
}

// Several octaves of value noise; each octave doubles the frequency and the
// lattice period, so the sum keeps the period of the first octave.
double fbm(double x, double y, int px, int py, std::uint32_t seed, int octaves) {
    double sum = 0, amp = 0.5, norm = 0;
    for (int o = 0; o < octaves; ++o) {
        sum += amp * valueNoise(x, y, px, py, seed + static_cast<std::uint32_t>(o) * 101u);
        norm += amp;
        x *= 2;
        y *= 2;
        px *= 2;
        py *= 2;
        amp *= 0.5;
    }
    return sum / norm;
}

// Distances to the nearest and second nearest feature point; one jittered
// point per unit cell, the cells repeating every (px, py).
struct Cells {
    double f1 = 1e9, f2 = 1e9;
    std::uint32_t id = 0;  // hash of the nearest cell
};

Cells cells(double x, double y, int px, int py, std::uint32_t seed, double jitter = 0.85) {
    const auto ix = static_cast<std::int64_t>(std::floor(x)), iy = static_cast<std::int64_t>(std::floor(y));
    Cells c;
    for (std::int64_t j = iy - 1; j <= iy + 1; ++j)
        for (std::int64_t i = ix - 1; i <= ix + 1; ++i) {
            const std::int64_t wi = wrap(i, px), wj = wrap(j, py);
            const double ox = 0.5 + jitter * (hash01(wi, wj, seed) - 0.5);
            const double oy = 0.5 + jitter * (hash01(wi, wj, seed ^ 0x5bd1e995u) - 0.5);
            const double dx = static_cast<double>(i) + ox - x, dy = static_cast<double>(j) + oy - y;
            const double d = std::sqrt(dx * dx + dy * dy);
            if (d < c.f1) {
                c.f2 = c.f1;
                c.f1 = d;
                c.id = hash3(wi, wj, seed + 7u);
            } else if (d < c.f2) {
                c.f2 = d;
            }
        }
    return c;
}

double frac(double v) { return v - std::floor(v); }

// ----- Patterns -----

// Square pyramids; turned 45 degrees they are the diamonds of a knurl.
double knurl(double u, double v) {
    const double a = std::abs(2 * frac(u) - 1), b = std::abs(2 * frac(v) - 1);
    return clamp01((1 - std::max(a, b)) * 1.12);
}

// Raised hexagonal cells with grooves between them; centres one unit apart.
double honeycomb(double u, double v) {
    const double rowH = kSqrt3 / 2;
    const auto row = static_cast<std::int64_t>(std::floor(v / rowH));
    double d1 = 1e9, d2 = 1e9;
    for (std::int64_t r = row - 1; r <= row + 2; ++r) {
        const double off = (wrap(r, 2) == 1) ? 0.5 : 0.0;
        const double cy = static_cast<double>(r) * rowH + rowH / 2;
        const auto col = static_cast<std::int64_t>(std::floor(u - off));
        for (std::int64_t c = col - 1; c <= col + 2; ++c) {
            const double cx = static_cast<double>(c) + off + 0.5;
            const double d = std::hypot(u - cx, v - cy);
            if (d < d1) {
                d2 = d1;
                d1 = d;
            } else if (d < d2) {
                d2 = d;
            }
        }
    }
    return smoothstep(0.05, 0.2, d2 - d1);
}

double voronoi(double u, double v, std::uint32_t seed) {
    const Cells c = cells(u, v, 4, 4, seed);
    return smoothstep(0.0, 0.2, c.f2 - c.f1);
}

double leather(double u, double v, std::uint32_t seed) {
    const Cells c = cells(u, v, 8, 8, seed, 0.95);
    const double pebble = smoothstep(0.0, 0.35, c.f2 - c.f1);
    const double grain = fbm(u * 2, v * 2, 16, 16, seed + 31u, 3);
    return clamp01(0.78 * pebble + 0.22 * grain);
}

// Grain lines along u, wavy and uneven; repeats every 8 units.
double wood(double u, double v, std::uint32_t seed) {
    const double wave = fbm(u * 0.5, v * 0.5, 4, 4, seed, 3);  // period 8 in u and v
    const double t = v + 1.6 * (wave - 0.5);
    const double ring = 0.5 + 0.5 * std::cos(2 * std::numbers::pi * t);
    const double fine = fbm(u * 0.25, v * 4, 2, 32, seed + 17u, 2);  // fine streaks along the grain
    return clamp01(1 - 0.8 * smoothstep(0.55, 1.0, ring) - 0.2 * fine);
}

// Plain weave: threads along u and v passing over and under each other.
double fabric(double u, double v) {
    const double fu = frac(u), fv = frac(v);
    const double across = 2 * fu - 1, along = 2 * fv - 1;
    const double warpProfile = std::sqrt(std::max(0.0, 1 - across * across));
    const double weftProfile = std::sqrt(std::max(0.0, 1 - along * along));
    const double iu = std::floor(u), iv = std::floor(v);
    // How high each thread lies: 1 where it passes over, 0 where under.
    const double warpOver = 0.5 + 0.5 * std::sin(std::numbers::pi * (v + iu));
    const double weftOver = 0.5 - 0.5 * std::sin(std::numbers::pi * (u + iv));
    const double warp = warpProfile * (0.45 + 0.55 * warpOver);
    const double weft = weftProfile * (0.45 + 0.55 * weftOver);
    return clamp01(std::max(warp, weft));
}

// Rounded cobbles of different heights with mortar joints.
double stone(double u, double v, std::uint32_t seed) {
    const Cells c = cells(u, v, 5, 5, seed, 0.9);
    const double joint = smoothstep(0.02, 0.3, c.f2 - c.f1);
    const double height = 0.8 + 0.2 * (static_cast<double>(c.id >> 8u) / static_cast<double>(1u << 24u));
    const double rough = fbm(u * 2, v * 2, 10, 10, seed + 3u, 3);
    return clamp01(joint * height * (0.88 + 0.12 * rough));
}

// Overlapping round dents of a peen hammer.
double hammered(double u, double v, std::uint32_t seed) {
    const Cells c = cells(u, v, 4, 4, seed, 0.9);
    const double r = c.f1 / 0.7;
    return clamp01(r * r);
}

}  // namespace

std::array<double, 2> patternPeriod(Pattern p, const HeightMap* image) {
    switch (p) {
        case Pattern::Knurl: return {1, 1};
        case Pattern::Honeycomb: return {1, kSqrt3};
        case Pattern::Voronoi: return {4, 4};
        case Pattern::Leather: return {8, 8};
        case Pattern::Wood: return {8, 8};
        case Pattern::Fabric: return {2, 2};
        case Pattern::Stone: return {5, 5};
        case Pattern::Hammered: return {4, 4};
        case Pattern::Image:
            if (image && !image->empty()) return {1, static_cast<double>(image->height) / image->width};
            return {1, 1};
    }
    return {1, 1};
}

double evaluatePattern(Pattern p, double u, double v, std::uint32_t seed, const HeightMap* image) {
    switch (p) {
        case Pattern::Knurl: return knurl(u, v);
        case Pattern::Honeycomb: return honeycomb(u, v);
        case Pattern::Voronoi: return voronoi(u, v, seed);
        case Pattern::Leather: return leather(u, v, seed);
        case Pattern::Wood: return wood(u, v, seed);
        case Pattern::Fabric: return fabric(u, v);
        case Pattern::Stone: return stone(u, v, seed);
        case Pattern::Hammered: return hammered(u, v, seed);
        case Pattern::Image: {
            if (!image || image->empty()) return 1.0;
            const double aspect = static_cast<double>(image->height) / image->width;
            return clamp01(image->sampleWrapped(u, v / aspect));
        }
    }
    return 1.0;
}

}  // namespace modeler::mesh
