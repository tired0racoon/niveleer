// SPDX-License-Identifier: MIT
#include "modeler/print/geometry.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace modeler::print {

Matrix4 identityMatrix() { return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; }

Matrix4 multiply(const Matrix4& a, const Matrix4& b) {
    Matrix4 r{};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            double s = 0;
            for (int k = 0; k < 4; ++k) s += a[static_cast<std::size_t>(i * 4 + k)] * b[static_cast<std::size_t>(k * 4 + j)];
            r[static_cast<std::size_t>(i * 4 + j)] = s;
        }
    return r;
}

Matrix4 translationMatrix(double x, double y, double z) {
    Matrix4 m = identityMatrix();
    m[3] = x;
    m[7] = y;
    m[11] = z;
    return m;
}

Matrix4 rotationZMatrix(double degrees) {
    // Exact values for quarter turns, so 90° rotations keep integer coordinates.
    double c, s;
    const double q = degrees / 90.0;
    if (std::abs(q - std::round(q)) < 1e-12) {
        const int k = ((static_cast<int>(std::lround(q)) % 4) + 4) % 4;
        constexpr double cs[4] = {1, 0, -1, 0}, sn[4] = {0, 1, 0, -1};
        c = cs[k];
        s = sn[k];
    } else {
        const double a = degrees * std::numbers::pi / 180.0;
        c = std::cos(a);
        s = std::sin(a);
    }
    return {c, -s, 0, 0, s, c, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
}

double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double length(const Vec3& v) { return std::sqrt(dot(v, v)); }
Vec3 normalized(const Vec3& v) {
    const double l = length(v);
    if (l < 1e-300) return {0, 0, 1};
    return {v.x / l, v.y / l, v.z / l};
}

Matrix4 rotationBetween(const Vec3& fromIn, const Vec3& toIn) {
    const Vec3 f = normalized(fromIn), t = normalized(toIn);
    const double c = dot(f, t);
    if (c > 1 - 1e-12) return identityMatrix();
    if (c < -1 + 1e-12) {
        // Half turn about any axis perpendicular to `from`; prefer world X or Y
        // so the result stays tidy for axis-aligned input.
        const Vec3 axis = std::abs(f.x) < 0.9 ? normalized(cross(f, {1, 0, 0})) : normalized(cross(f, {0, 1, 0}));
        const double C = -1;
        const double x = axis.x, y = axis.y, z = axis.z, k = 1 - C;
        return {x * x * k + C, x * y * k, x * z * k, 0, y * x * k, y * y * k + C, y * z * k, 0,
                z * x * k, z * y * k, z * z * k + C, 0, 0, 0, 0, 1};
    }
    const Vec3 v = cross(f, t);
    const double s = length(v);
    const Vec3 axis{v.x / s, v.y / s, v.z / s};
    const double x = axis.x, y = axis.y, z = axis.z, k = 1 - c;
    return {x * x * k + c,     x * y * k - z * s, x * z * k + y * s, 0,
            y * x * k + z * s, y * y * k + c,     y * z * k - x * s, 0,
            z * x * k - y * s, z * y * k + x * s, z * z * k + c,     0,
            0,                 0,                 0,                 1};
}

Vec3 transformPoint(const Matrix4& m, const Vec3& p) {
    return {m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3], m[4] * p.x + m[5] * p.y + m[6] * p.z + m[7],
            m[8] * p.x + m[9] * p.y + m[10] * p.z + m[11]};
}

Vec3 transformVector(const Matrix4& m, const Vec3& v) {
    return {m[0] * v.x + m[1] * v.y + m[2] * v.z, m[4] * v.x + m[5] * v.y + m[6] * v.z,
            m[8] * v.x + m[9] * v.y + m[10] * v.z};
}

gp_Trsf toTrsf(const Matrix4& m) {
    gp_Trsf t;
    t.SetValues(m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11]);
    return t;
}

Matrix4 fromTrsf(const gp_Trsf& t) {
    Matrix4 m = identityMatrix();
    for (int r = 1; r <= 3; ++r)
        for (int c = 1; c <= 4; ++c) m[static_cast<std::size_t>((r - 1) * 4 + (c - 1))] = t.Value(r, c);
    return m;
}

bool nearlyEqual(const Matrix4& a, const Matrix4& b, double tolerance) {
    for (std::size_t i = 0; i < 16; ++i)
        if (std::abs(a[i] - b[i]) > tolerance) return false;
    return true;
}

// ----- 2D -----

namespace {

double cross2(const Vec2& o, const Vec2& a, const Vec2& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); }

// Projection interval of a polygon on an axis.
std::pair<double, double> project(const std::vector<Vec2>& p, double ax, double ay) {
    double lo = std::numeric_limits<double>::max(), hi = -lo;
    for (const auto& v : p) {
        const double d = v.x * ax + v.y * ay;
        lo = std::min(lo, d);
        hi = std::max(hi, d);
    }
    return {lo, hi};
}

double pointSegmentDistance(const Vec2& p, const Vec2& a, const Vec2& b) {
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double l2 = dx * dx + dy * dy;
    double t = l2 > 0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / l2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    const double qx = a.x + t * dx - p.x, qy = a.y + t * dy - p.y;
    return std::sqrt(qx * qx + qy * qy);
}

}  // namespace

std::vector<Vec2> convexHull(std::vector<Vec2> pts) {
    std::sort(pts.begin(), pts.end(), [](const Vec2& a, const Vec2& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
    if (pts.size() < 3) return pts;
    std::vector<Vec2> h(2 * pts.size());
    std::size_t k = 0;
    for (std::size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && cross2(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
        h[k++] = pts[i];
    }
    for (std::size_t i = pts.size() - 1, t = k + 1; i-- > 0;) {
        while (k >= t && cross2(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
        h[k++] = pts[i];
    }
    h.resize(k - 1);
    return h;
}

double polygonArea(const std::vector<Vec2>& p) {
    double a = 0;
    for (std::size_t i = 0, n = p.size(); i < n; ++i) {
        const Vec2& u = p[i];
        const Vec2& v = p[(i + 1) % n];
        a += u.x * v.y - v.x * u.y;
    }
    return a / 2;
}

bool convexOverlap(const std::vector<Vec2>& a, const std::vector<Vec2>& b, double gap) {
    if (a.empty() || b.empty()) return false;
    for (const auto* poly : {&a, &b}) {
        const auto& p = *poly;
        const std::size_t n = p.size();
        if (n < 2) continue;
        for (std::size_t i = 0; i < n; ++i) {
            const Vec2& u = p[i];
            const Vec2& v = p[(i + 1) % n];
            double ax = v.y - u.y, ay = u.x - v.x;
            const double l = std::sqrt(ax * ax + ay * ay);
            if (l < 1e-12) continue;
            ax /= l;
            ay /= l;
            const auto [alo, ahi] = project(a, ax, ay);
            const auto [blo, bhi] = project(b, ax, ay);
            if (blo - ahi >= gap - 1e-9 || alo - bhi >= gap - 1e-9) return false;
        }
    }
    // Degenerate polygons (points, segments): fall back to the exact distance.
    if (a.size() < 3 || b.size() < 3) return convexDistance(a, b) < std::max(gap, 1e-9);
    return true;
}

double convexDistance(const std::vector<Vec2>& a, const std::vector<Vec2>& b) {
    if (a.empty() || b.empty()) return std::numeric_limits<double>::infinity();
    if (a.size() >= 3 && b.size() >= 3 && convexOverlap(a, b, 0)) return 0;
    double best = std::numeric_limits<double>::infinity();
    auto edges = [](const std::vector<Vec2>& p, std::size_t i) {
        return std::pair<Vec2, Vec2>{p[i], p[(i + 1) % p.size()]};
    };
    for (std::size_t i = 0; i < a.size(); ++i)
        for (std::size_t j = 0; j < b.size(); ++j) {
            const auto [b0, b1] = edges(b, j);
            const auto [a0, a1] = edges(a, i);
            best = std::min({best, pointSegmentDistance(a[i], b0, b1), pointSegmentDistance(b[j], a0, a1)});
        }
    return best;
}

// ----- Meshes -----

Box3 meshBounds(const Mesh& mesh) {
    Box3 b;
    for (std::size_t i = 0; i + 2 < mesh.positions.size(); i += 3) {
        const Vec3 p{mesh.positions[i], mesh.positions[i + 1], mesh.positions[i + 2]};
        if (b.empty) {
            b.min = b.max = p;
            b.empty = false;
            continue;
        }
        b.min = {std::min(b.min.x, p.x), std::min(b.min.y, p.y), std::min(b.min.z, p.z)};
        b.max = {std::max(b.max.x, p.x), std::max(b.max.y, p.y), std::max(b.max.z, p.z)};
    }
    return b;
}

Mesh transformedMesh(const Mesh& mesh, const Matrix4& m) {
    Mesh out;
    out.indices = mesh.indices;
    out.positions.resize(mesh.positions.size());
    for (std::size_t i = 0; i + 2 < mesh.positions.size(); i += 3) {
        const Vec3 p = transformPoint(m, {mesh.positions[i], mesh.positions[i + 1], mesh.positions[i + 2]});
        out.positions[i] = static_cast<float>(p.x);
        out.positions[i + 1] = static_cast<float>(p.y);
        out.positions[i + 2] = static_cast<float>(p.z);
    }
    if (mesh.normals.size() == mesh.positions.size()) {
        out.normals.resize(mesh.normals.size());
        for (std::size_t i = 0; i + 2 < mesh.normals.size(); i += 3) {
            const Vec3 n = transformVector(m, {mesh.normals[i], mesh.normals[i + 1], mesh.normals[i + 2]});
            out.normals[i] = static_cast<float>(n.x);
            out.normals[i + 1] = static_cast<float>(n.y);
            out.normals[i + 2] = static_cast<float>(n.z);
        }
    }
    return out;
}

double meshVolume(const Mesh& mesh) {
    // Relative to the first vertex, which keeps the sum accurate far from the origin.
    if (mesh.positions.size() < 3) return 0;
    const double ox = mesh.positions[0], oy = mesh.positions[1], oz = mesh.positions[2];
    double v = 0;
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const float* a = &mesh.positions[mesh.indices[t] * 3];
        const float* b = &mesh.positions[mesh.indices[t + 1] * 3];
        const float* c = &mesh.positions[mesh.indices[t + 2] * 3];
        const Vec3 pa{a[0] - ox, a[1] - oy, a[2] - oz}, pb{b[0] - ox, b[1] - oy, b[2] - oz},
            pc{c[0] - ox, c[1] - oy, c[2] - oz};
        v += dot(pa, cross(pb, pc));
    }
    return v / 6.0;
}

double meshArea(const Mesh& mesh) {
    double s = 0;
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const float* a = &mesh.positions[mesh.indices[t] * 3];
        const float* b = &mesh.positions[mesh.indices[t + 1] * 3];
        const float* c = &mesh.positions[mesh.indices[t + 2] * 3];
        s += length(cross({b[0] - a[0], b[1] - a[1], b[2] - a[2]}, {c[0] - a[0], c[1] - a[1], c[2] - a[2]})) / 2;
    }
    return s;
}

std::vector<Vec2> meshFootprint(const Mesh& mesh) {
    std::vector<Vec2> pts;
    pts.reserve(mesh.positions.size() / 3);
    for (std::size_t i = 0; i + 2 < mesh.positions.size(); i += 3) pts.push_back({mesh.positions[i], mesh.positions[i + 1]});
    return convexHull(std::move(pts));
}

}  // namespace modeler::print
