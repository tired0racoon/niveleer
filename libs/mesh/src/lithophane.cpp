// Lithophanes and reliefs: a closed block whose top follows a height field.
// SPDX-License-Identifier: MIT
#include "modeler/mesh/lithophane.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <numbers>
#include <optional>
#include <sstream>

namespace modeler::mesh {

namespace {

// Sample positions along one side: border, picture, border, each split
// evenly, so the frame edge falls exactly on a grid line.
std::vector<double> axisSamples(double border, double inner, double res) {
    std::vector<double> xs{0.0};
    auto run = [&](double from, double len, int minCells) {
        if (len <= 0) return;
        const int n = std::max(minCells, static_cast<int>(std::ceil(len / res - 1e-9)));
        for (int i = 1; i <= n; ++i) xs.push_back(from + len * i / n);
    };
    run(0, border, 1);
    run(border, inner, 2);
    run(border + inner, border, 1);
    return xs;
}

struct Block {
    std::vector<double> xs, ys;  // sample positions
    double border = 0, innerW = 0, innerH = 0;
};

// The closed block: top at z = top(x, y), bottom at z = 0. The bottom only
// has the outline's vertices, triangulated in strips across x.
TriMesh buildBlock(const Block& b, const std::function<double(double, double)>& top) {
    const int nx = static_cast<int>(b.xs.size()), ny = static_cast<int>(b.ys.size());
    TriMesh m;
    m.positions.reserve(static_cast<std::size_t>(nx) * ny + 2 * static_cast<std::size_t>(nx + ny));
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) m.positions.push_back({b.xs[static_cast<std::size_t>(i)], b.ys[static_cast<std::size_t>(j)],
                                                            top(b.xs[static_cast<std::size_t>(i)], b.ys[static_cast<std::size_t>(j)])});
    auto F = [&](int i, int j) { return static_cast<std::uint32_t>(j * nx + i); };
    std::map<std::pair<int, int>, std::uint32_t> backIdx;
    auto B = [&](int i, int j) {
        auto [it, inserted] = backIdx.emplace(std::make_pair(i, j), static_cast<std::uint32_t>(m.positions.size()));
        if (inserted) m.positions.push_back({b.xs[static_cast<std::size_t>(i)], b.ys[static_cast<std::size_t>(j)], 0.0});
        return it->second;
    };
    auto tri = [&](std::uint32_t a, std::uint32_t c, std::uint32_t d) { m.triangles.push_back({a, c, d}); };

    // Top: two triangles per cell, the diagonal alternating for symmetry.
    for (int j = 0; j + 1 < ny; ++j)
        for (int i = 0; i + 1 < nx; ++i) {
            const auto a = F(i, j), bb = F(i + 1, j), c = F(i + 1, j + 1), d = F(i, j + 1);
            if ((i + j) % 2 == 0) {
                tri(a, bb, c);
                tri(a, c, d);
            } else {
                tri(a, bb, d);
                tri(bb, c, d);
            }
        }
    // Bottom: one convex strip per column, fanned from a corner that is not
    // in line with the side points (nx >= 3 always).
    for (int i = 0; i + 1 < nx; ++i) {
        std::vector<std::uint32_t> poly;  // counter-clockwise seen from +Z
        const bool first = i == 0, last = i + 1 == nx - 1;
        if (first) {
            poly.push_back(B(1, 0));
            poly.push_back(B(1, ny - 1));
            for (int j = ny - 1; j >= 0; --j) poly.push_back(B(0, j));
        } else if (last) {
            poly.push_back(B(i, 0));
            for (int j = 0; j < ny; ++j) poly.push_back(B(i + 1, j));
            poly.push_back(B(i, ny - 1));
        } else {
            poly = {B(i, 0), B(i + 1, 0), B(i + 1, ny - 1), B(i, ny - 1)};
        }
        for (std::size_t k = 1; k + 1 < poly.size(); ++k) tri(poly[0], poly[k + 1], poly[k]);  // facing down
    }
    // Walls along the outline, counter-clockwise seen from +Z.
    std::vector<std::pair<int, int>> loop;
    for (int i = 0; i < nx - 1; ++i) loop.push_back({i, 0});
    for (int j = 0; j < ny - 1; ++j) loop.push_back({nx - 1, j});
    for (int i = nx - 1; i > 0; --i) loop.push_back({i, ny - 1});
    for (int j = ny - 1; j > 0; --j) loop.push_back({0, j});
    for (std::size_t k = 0; k < loop.size(); ++k) {
        const auto [pi, pj] = loop[k];
        const auto [qi, qj] = loop[(k + 1) % loop.size()];
        tri(B(pi, pj), B(qi, qj), F(qi, qj));
        tri(B(pi, pj), F(qi, qj), F(pi, pj));
    }
    // Faces: 0 = top, 1 = bottom, 2 = walls (named, so the body's faces get
    // "<featureId>:top" and so on).
    m.triangleFace.assign(m.triangles.size(), 2);
    const std::size_t topCount = static_cast<std::size_t>(nx - 1) * static_cast<std::size_t>(ny - 1) * 2;
    std::fill(m.triangleFace.begin(), m.triangleFace.begin() + static_cast<std::ptrdiff_t>(topCount), 0);
    std::fill(m.triangleFace.begin() + static_cast<std::ptrdiff_t>(topCount), m.triangleFace.end() - static_cast<std::ptrdiff_t>(2 * loop.size()), 1);
    for (const char* name : {"top", "bottom", "side"}) {
        FaceInfo f;
        f.name = name;
        m.faces.push_back(f);
    }
    return m;
}

Block makeBlock(const HeightMap& image, double width, double border, double& res, std::size_t maxSamples,
                std::vector<std::string>& warnings) {
    if (image.empty()) throw MeshError("The image is empty");
    if (!(width > 0)) throw MeshError("The width must be positive");
    if (!(res > 0)) throw MeshError("The resolution must be positive");
    if (border < 0) throw MeshError("The border must not be negative");
    Block b;
    b.border = border;
    b.innerW = width;
    b.innerH = width * image.height / image.width;
    const double totalW = b.innerW + 2 * border, totalH = b.innerH + 2 * border;
    const double samples = (totalW / res + 1) * (totalH / res + 1);
    if (maxSamples > 0 && samples > static_cast<double>(maxSamples)) {
        const double coarser = std::sqrt(totalW * totalH / static_cast<double>(maxSamples));
        std::ostringstream os;
        os.precision(2);
        os << std::fixed << "The resolution was coarsened from " << res << " mm to " << coarser
           << " mm to keep the mesh at about " << maxSamples << " samples";
        warnings.push_back(os.str());
        res = coarser;
    }
    // Finer than the image's own pixels gains nothing.
    const double pixel = width / image.width;
    if (res < pixel / 2) res = pixel / 2;
    b.xs = axisSamples(border, b.innerW, res);
    b.ys = axisSamples(border, b.innerH, res);
    return b;
}

// Image value 0..1 at a point of the block, or nullopt in the border.
std::optional<double> imageAt(const HeightMap& image, const Block& b, double x, double y) {
    const double eps = 1e-9;
    if (x < b.border - eps || x > b.border + b.innerW + eps || y < b.border - eps || y > b.border + b.innerH + eps)
        return std::nullopt;
    const double u = (x - b.border) / b.innerW;
    const double v = 1.0 - (y - b.border) / b.innerH;  // image row 0 is the top
    return image.sample(u, v);
}

}  // namespace

HeightFieldResult lithophaneMesh(const HeightMap& image, const LithophaneOptions& o) {
    if (!(o.minThickness > 0)) throw MeshError("The minimum thickness must be positive");
    if (!(o.maxThickness > o.minThickness)) throw MeshError("The maximum thickness must be larger than the minimum");
    if (o.curved && !(o.arcAngleDeg > 0 && o.arcAngleDeg < 360))
        throw MeshError("The arc angle must be more than 0 and less than 360 degrees");
    HeightFieldResult r;
    double res = o.resolution;
    const Block b = makeBlock(image, o.width, o.border, res, o.maxSamples, r.warnings);
    const double span = o.maxThickness - o.minThickness;
    const bool hasBorder = o.border > 0;
    r.mesh = buildBlock(b, [&](double x, double y) {
        const double eps = 1e-9;
        const bool inside = x > b.border + eps && x < b.border + b.innerW - eps && y > b.border + eps &&
                            y < b.border + b.innerH - eps;
        if (hasBorder && !inside) return o.maxThickness;  // the frame
        const double u = std::clamp((x - b.border) / b.innerW, 0.0, 1.0);
        const double v = 1.0 - std::clamp((y - b.border) / b.innerH, 0.0, 1.0);  // image row 0 is the top
        const double grey = image.sample(u, v);
        return o.negative ? o.minThickness + span * grey : o.maxThickness - span * grey;
    });
    r.columns = static_cast<int>(b.xs.size());
    r.rows = static_cast<int>(b.ys.size());
    if (o.curved) {
        // Bend round the Z axis: x runs along the arc of the back (inner)
        // surface, the thickness points outwards, image up is +Z.
        const double totalW = b.xs.back();
        const double angle = o.arcAngleDeg * std::numbers::pi / 180.0;
        const double radius = totalW / angle;
        for (auto& p : r.mesh.positions) {
            const double theta = (p.x - totalW / 2) / radius;
            const double rr = radius + p.z;
            p = {rr * std::sin(theta), -rr * std::cos(theta), p.y};
        }
    }
    if (signedVolume(r.mesh) < 0) flip(r.mesh);
    return r;
}

HeightFieldResult reliefMesh(const HeightMap& image, const ReliefOptions& o) {
    if (!(o.baseThickness > 0)) throw MeshError("The base thickness must be positive");
    if (!(o.height > 0)) throw MeshError("The relief height must be positive");
    HeightFieldResult r;
    double res = o.resolution;
    const Block b = makeBlock(image, o.width, o.border, res, o.maxSamples, r.warnings);
    r.mesh = buildBlock(b, [&](double x, double y) {
        const auto v = imageAt(image, b, x, y);
        if (!v) return o.baseThickness;
        return o.baseThickness + o.height * (o.invert ? 1.0 - *v : *v);
    });
    r.columns = static_cast<int>(b.xs.size());
    r.rows = static_cast<int>(b.ys.size());
    if (signedVolume(r.mesh) < 0) flip(r.mesh);
    return r;
}

}  // namespace modeler::mesh
