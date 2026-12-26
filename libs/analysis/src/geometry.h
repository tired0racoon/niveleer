// Small vector and planar geometry helpers shared by the analyzer sources.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/analysis/analysis.h"

#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_IndexedMap.hxx>
#include <NCollection_List.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <string>
#include <vector>

namespace modeler::analysis::detail {

using ShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;
using EdgeFaceMap = NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher>;

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator-(const Vec3& a) { return {-a.x, -a.y, -a.z}; }
inline Vec3 operator*(const Vec3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator*(double s, const Vec3& a) { return a * s; }
inline double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double length(const Vec3& a) { return std::sqrt(dot(a, a)); }
inline Vec3 normalized(const Vec3& a) {
    const double l = length(a);
    return l > 1e-300 ? a * (1.0 / l) : Vec3{0, 0, 0};
}
inline double distance(const Vec3& a, const Vec3& b) { return length(a - b); }

inline gp_Pnt toPnt(const Vec3& v) { return {v.x, v.y, v.z}; }
inline gp_Vec toGpVec(const Vec3& v) { return {v.x, v.y, v.z}; }
inline Vec3 toVec(const gp_XYZ& p) { return {p.X(), p.Y(), p.Z()}; }
inline Vec3 toVec(const gp_Pnt& p) { return {p.X(), p.Y(), p.Z()}; }
inline Vec3 toVec(const gp_Dir& p) { return {p.X(), p.Y(), p.Z()}; }
inline Vec3 toVec(const gp_Vec& p) { return {p.X(), p.Y(), p.Z()}; }

inline double degrees(double rad) { return rad * 180.0 / std::numbers::pi; }
inline double radians(double deg) { return deg * std::numbers::pi / 180.0; }

// Any unit vector perpendicular to n.
inline Vec3 perpendicular(const Vec3& n) {
    const Vec3 a = std::abs(n.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    return normalized(cross(n, a));
}

// "0.50" etc. for messages.
inline std::string fmt(double v, int decimals = 2) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    return buf;
}
inline std::string mm(double v) { return fmt(v) + " mm"; }
// A measured value that is below a limit, rounded down so it never reads
// as equal to the limit.
inline std::string mmDown(double v) { return fmt(std::floor(v * 100 + 1e-3) / 100) + " mm"; }
inline nlohmann::json vecJson(const Vec3& v) { return nlohmann::json::array({v.x, v.y, v.z}); }

// Rounds a length up to a step (for fix parameters people read).
inline double roundUp(double v, double step) { return std::ceil(v / step - 1e-9) * step; }

// ----- Planar geometry -----

struct P2 {
    double x = 0, y = 0;
};

// Convex hull (counter-clockwise, no collinear points). Fewer than three
// points come back as they are (deduplicated).
std::vector<P2> convexHull(std::vector<P2> pts);
double polygonArea(const std::vector<P2>& poly);  // signed, CCW positive
// Distance from p to the boundary of a convex CCW polygon: positive inside,
// negative outside. A hull with fewer than three points gives minus the
// distance to its points or segment.
double signedDistanceToHull(const std::vector<P2>& hull, const P2& p);
// Smallest circle around the points: {centre, radius}.
std::pair<P2, double> enclosingCircle(std::vector<P2> pts);
// Width and depth of the points' bounding rectangle after turning them by
// `angle` (rad) about the origin.
std::pair<double, double> rotatedExtent(const std::vector<P2>& pts, double angle);

// ----- Directions and frames -----

// Roughly evenly spread unit vectors over the sphere (Fibonacci lattice).
std::vector<Vec3> sphereDirections(int count);
// Orthonormal frame (u, v) of the plane perpendicular to `up`.
std::pair<Vec3, Vec3> planeAxes(const Vec3& up);

// ----- Orientation scoring on a mesh (print frame) -----

struct OrientationScore {
    Vec3 up;                  // print-frame direction that points up
    double overhangArea = 0;  // mm^2 beyond the overhang angle, bed excluded
    double contactArea = 0;   // mm^2 lying on the bed
    double tipAngle = 0;      // deg the part can lean before it tips over
    double height = 0;        // extent along up
};

// Scores the mesh resting on the bed with `up` pointing up. `centerOfMass`
// in the same frame as the mesh.
OrientationScore scoreOrientation(const AnalysisMesh& mesh, const Vec3& up, const Vec3& centerOfMass,
                                  double overhangDeg, double bedTolerance);
// Candidate up directions: resting on each large flat face, plus a spread of
// sampled directions.
std::vector<Vec3> candidateUps(const AnalysisMesh& mesh, int sampled);

// True when the angle between two directions is below `deg`.
inline bool sameDirection(const Vec3& a, const Vec3& b, double deg) {
    return dot(normalized(a), normalized(b)) > std::cos(radians(deg));
}

// Connected groups of the triangles for which `member` is true, joined across
// shared edges.
template <class Pred>
std::vector<std::vector<std::uint32_t>> triangleRegions(const AnalysisMesh& mesh, Pred member) {
    const std::size_t n = mesh.triangleCount();
    std::vector<int> seen(n, 0);
    std::vector<std::vector<std::uint32_t>> regions;
    std::vector<std::uint32_t> stack;
    for (std::size_t t = 0; t < n; ++t) {
        if (seen[t] || !member(t)) continue;
        regions.emplace_back();
        auto& region = regions.back();
        stack.push_back(static_cast<std::uint32_t>(t));
        seen[t] = 1;
        while (!stack.empty()) {
            const std::uint32_t cur = stack.back();
            stack.pop_back();
            region.push_back(cur);
            for (int k = 0; k < 3; ++k) {
                const std::int32_t nb = mesh.neighbors[3 * cur + static_cast<std::size_t>(k)];
                if (nb < 0) continue;
                const auto u = static_cast<std::size_t>(nb);
                if (seen[u] || !member(u)) continue;
                seen[u] = 1;
                stack.push_back(static_cast<std::uint32_t>(nb));
            }
        }
    }
    return regions;
}

// Distinct face names of the triangles, in first-seen order.
std::vector<std::string> facesOf(const AnalysisMesh& mesh, const std::vector<std::uint32_t>& tris);
double areaOf(const AnalysisMesh& mesh, const std::vector<std::uint32_t>& tris);
Vec3 areaCentroid(const AnalysisMesh& mesh, const std::vector<std::uint32_t>& tris);

// Feature id that made a face, from its stable name ("f4:fillet[...]" -> "f4").
std::string featureOfFace(const std::string& faceName);

}  // namespace modeler::analysis::detail
