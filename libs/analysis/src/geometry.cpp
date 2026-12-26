// SPDX-License-Identifier: MIT
#include "geometry.h"

#include <limits>
#include <map>
#include <random>

namespace modeler::analysis::detail {

namespace {

double cross2(const P2& o, const P2& a, const P2& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); }

double segmentDistance(const P2& p, const P2& a, const P2& b) {
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double len2 = dx * dx + dy * dy;
    double t = len2 > 0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / len2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    const double qx = a.x + t * dx - p.x, qy = a.y + t * dy - p.y;
    return std::sqrt(qx * qx + qy * qy);
}

bool inCircle(const std::pair<P2, double>& c, const P2& p) {
    return std::hypot(p.x - c.first.x, p.y - c.first.y) <= c.second * (1 + 1e-12) + 1e-12;
}

std::pair<P2, double> circleOf2(const P2& a, const P2& b) {
    const P2 c{(a.x + b.x) / 2, (a.y + b.y) / 2};
    return {c, std::hypot(a.x - c.x, a.y - c.y)};
}

std::pair<P2, double> circleOf3(const P2& a, const P2& b, const P2& c) {
    const double bx = b.x - a.x, by = b.y - a.y, cx = c.x - a.x, cy = c.y - a.y;
    const double d = 2 * (bx * cy - by * cx);
    if (std::abs(d) < 1e-18) {
        // Collinear: the circle over the two farthest points.
        auto c1 = circleOf2(a, b), c2 = circleOf2(a, c), c3 = circleOf2(b, c);
        auto best = c1;
        if (c2.second > best.second) best = c2;
        if (c3.second > best.second) best = c3;
        return best;
    }
    const double ux = (cy * (bx * bx + by * by) - by * (cx * cx + cy * cy)) / d;
    const double uy = (bx * (cx * cx + cy * cy) - cx * (bx * bx + by * by)) / d;
    const P2 center{a.x + ux, a.y + uy};
    return {center, std::hypot(ux, uy)};
}

}  // namespace

std::vector<P2> convexHull(std::vector<P2> pts) {
    std::sort(pts.begin(), pts.end(), [](const P2& a, const P2& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    pts.erase(std::unique(pts.begin(), pts.end(),
                          [](const P2& a, const P2& b) { return std::abs(a.x - b.x) < 1e-9 && std::abs(a.y - b.y) < 1e-9; }),
              pts.end());
    if (pts.size() < 3) return pts;
    std::vector<P2> hull(2 * pts.size());
    std::size_t k = 0;
    for (const auto& p : pts) {
        while (k >= 2 && cross2(hull[k - 2], hull[k - 1], p) <= 1e-12) --k;
        hull[k++] = p;
    }
    for (std::size_t i = pts.size() - 1, t = k + 1; i-- > 0;) {
        while (k >= t && cross2(hull[k - 2], hull[k - 1], pts[i]) <= 1e-12) --k;
        hull[k++] = pts[i];
    }
    hull.resize(k - 1);
    return hull;
}

double polygonArea(const std::vector<P2>& poly) {
    double a = 0;
    for (std::size_t i = 0; i < poly.size(); ++i) {
        const P2& p = poly[i];
        const P2& q = poly[(i + 1) % poly.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return a / 2;
}

double signedDistanceToHull(const std::vector<P2>& hull, const P2& p) {
    if (hull.empty()) return -std::numeric_limits<double>::infinity();
    if (hull.size() == 1) return -std::hypot(p.x - hull[0].x, p.y - hull[0].y);
    if (hull.size() == 2) return -segmentDistance(p, hull[0], hull[1]);
    bool inside = true;
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < hull.size(); ++i) {
        const P2& a = hull[i];
        const P2& b = hull[(i + 1) % hull.size()];
        if (cross2(a, b, p) < 0) inside = false;
        best = std::min(best, segmentDistance(p, a, b));
    }
    return inside ? best : -best;
}

std::pair<P2, double> enclosingCircle(std::vector<P2> pts) {
    if (pts.empty()) return {{0, 0}, 0};
    // Welzl's algorithm, iterative form, on shuffled points.
    std::mt19937 rng(12345);
    std::shuffle(pts.begin(), pts.end(), rng);
    std::pair<P2, double> c{pts[0], 0};
    for (std::size_t i = 1; i < pts.size(); ++i) {
        if (inCircle(c, pts[i])) continue;
        c = {pts[i], 0};
        for (std::size_t j = 0; j < i; ++j) {
            if (inCircle(c, pts[j])) continue;
            c = circleOf2(pts[i], pts[j]);
            for (std::size_t k = 0; k < j; ++k)
                if (!inCircle(c, pts[k])) c = circleOf3(pts[i], pts[j], pts[k]);
        }
    }
    return c;
}

std::pair<double, double> rotatedExtent(const std::vector<P2>& pts, double angle) {
    const double c = std::cos(angle), s = std::sin(angle);
    double x0 = std::numeric_limits<double>::infinity(), x1 = -x0, y0 = x0, y1 = -x0;
    for (const auto& p : pts) {
        const double x = c * p.x - s * p.y, y = s * p.x + c * p.y;
        x0 = std::min(x0, x), x1 = std::max(x1, x);
        y0 = std::min(y0, y), y1 = std::max(y1, y);
    }
    if (pts.empty()) return {0, 0};
    return {x1 - x0, y1 - y0};
}

std::vector<Vec3> sphereDirections(int count) {
    std::vector<Vec3> out;
    const double golden = std::numbers::pi * (3.0 - std::sqrt(5.0));
    for (int i = 0; i < count; ++i) {
        const double z = 1.0 - 2.0 * (i + 0.5) / count;
        const double r = std::sqrt(std::max(0.0, 1.0 - z * z));
        const double phi = golden * i;
        out.push_back({r * std::cos(phi), r * std::sin(phi), z});
    }
    return out;
}

std::pair<Vec3, Vec3> planeAxes(const Vec3& up) {
    const Vec3 u = perpendicular(up);
    return {u, cross(up, u)};
}

OrientationScore scoreOrientation(const AnalysisMesh& mesh, const Vec3& upIn, const Vec3& com, double overhangDeg,
                                  double bedTolerance) {
    OrientationScore s;
    const Vec3 up = normalized(upIn);
    s.up = up;
    const std::size_t nv = mesh.coarseVertexCount ? mesh.coarseVertexCount : mesh.vertexCount();
    double lo = std::numeric_limits<double>::infinity(), hi = -lo;
    for (std::size_t i = 0; i < nv; ++i) {
        const double h = dot(mesh.vertex(i), up);
        lo = std::min(lo, h), hi = std::max(hi, h);
    }
    s.height = hi - lo;
    const double limit = std::sin(radians(overhangDeg));  // -n.up above this is an overhang
    const auto [u, v] = planeAxes(up);
    std::vector<P2> contact;
    for (std::size_t t = 0; t < mesh.triangleCount(); ++t) {
        const Vec3 n = mesh.normal(t);
        const double down = -dot(n, up);
        double top = -std::numeric_limits<double>::infinity();
        for (int k = 0; k < 3; ++k) top = std::max(top, dot(mesh.corner(t, k), up));
        const bool onBed = top <= lo + bedTolerance;
        if (onBed && down > 0.9) {
            s.contactArea += mesh.triangleAreas[t];
            for (int k = 0; k < 3; ++k) {
                const Vec3 p = mesh.corner(t, k);
                contact.push_back({dot(p, u), dot(p, v)});
            }
        } else if (!onBed && down > limit) {
            s.overhangArea += mesh.triangleAreas[t];
        }
    }
    // Single points or lines touching the bed still hold the part up.
    for (std::size_t i = 0; i < nv; ++i) {
        const Vec3 p = mesh.vertex(i);
        if (dot(p, up) <= lo + bedTolerance) contact.push_back({dot(p, u), dot(p, v)});
    }
    const std::vector<P2> hull = convexHull(contact);
    const double d = signedDistanceToHull(hull, {dot(com, u), dot(com, v)});
    const double h = std::max(dot(com, up) - lo, 1e-9);
    s.tipAngle = degrees(std::atan2(d, h));
    return s;
}

std::vector<Vec3> candidateUps(const AnalysisMesh& mesh, int sampled) {
    // Large flat faces: group triangles by face and keep faces whose
    // triangles all share one normal.
    std::map<std::uint32_t, std::pair<Vec3, double>> faces;  // face -> (normal sum, area)
    std::map<std::uint32_t, bool> flat;
    for (std::size_t t = 0; t < mesh.triangleCount(); ++t) {
        const std::uint32_t f = mesh.triangleFace[t];
        const Vec3 n = mesh.normal(t);
        auto it = faces.find(f);
        if (it == faces.end()) {
            faces[f] = {n * mesh.triangleAreas[t], mesh.triangleAreas[t]};
            flat[f] = true;
        } else {
            if (dot(normalized(it->second.first), n) < 0.9999) flat[f] = false;
            it->second.first = it->second.first + n * mesh.triangleAreas[t];
            it->second.second += mesh.triangleAreas[t];
        }
    }
    std::vector<std::pair<double, Vec3>> flats;
    for (const auto& [f, na] : faces)
        if (flat[f]) flats.push_back({na.second, -normalized(na.first)});
    std::sort(flats.begin(), flats.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<Vec3> out;
    auto addUnique = [&](const Vec3& d) {
        for (const auto& e : out)
            if (sameDirection(e, d, 2.0)) return;
        out.push_back(d);
    };
    for (std::size_t i = 0; i < flats.size() && i < 48; ++i) addUnique(flats[i].second);
    for (const Vec3& d : {Vec3{0, 0, 1}, Vec3{0, 0, -1}, Vec3{1, 0, 0}, Vec3{-1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, -1, 0}})
        addUnique(d);
    for (const Vec3& d : sphereDirections(sampled)) addUnique(d);
    return out;
}

std::vector<std::string> facesOf(const AnalysisMesh& mesh, const std::vector<std::uint32_t>& tris) {
    std::vector<std::string> out;
    std::vector<char> seen(mesh.faceNames.size(), 0);
    for (auto t : tris) {
        const std::uint32_t f = mesh.triangleFace[t];
        if (f < seen.size() && !seen[f]) {
            seen[f] = 1;
            out.push_back(mesh.faceNames[f]);
        }
    }
    return out;
}

double areaOf(const AnalysisMesh& mesh, const std::vector<std::uint32_t>& tris) {
    double a = 0;
    for (auto t : tris) a += mesh.triangleAreas[t];
    return a;
}

Vec3 areaCentroid(const AnalysisMesh& mesh, const std::vector<std::uint32_t>& tris) {
    Vec3 c;
    double a = 0;
    for (auto t : tris) {
        c = c + mesh.centroid(t) * mesh.triangleAreas[t];
        a += mesh.triangleAreas[t];
    }
    return a > 0 ? c * (1.0 / a) : (tris.empty() ? Vec3{} : mesh.centroid(tris.front()));
}

std::string featureOfFace(const std::string& faceName) {
    const auto colon = faceName.find(':');
    return colon == std::string::npos ? std::string() : faceName.substr(0, colon);
}

}  // namespace modeler::analysis::detail
