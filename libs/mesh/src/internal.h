// Helpers shared by the mesh library sources (not installed).
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/mesh/trimesh.h"

#include <NCollection_IndexedMap.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Shape.hxx>

#include <algorithm>
#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace modeler::mesh {

using ShapeIndex = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;

}  // namespace modeler::mesh

namespace modeler::mesh::detail {

// Merges points closer than a tolerance (a hash grid of cells twice as big).
class Welder {
public:
    explicit Welder(double tolerance) : tol_(tolerance), cell_(2 * tolerance) {}
    std::uint32_t add(const Vec3d& p, std::vector<Vec3d>& positions);

private:
    static std::uint64_t key(long long x, long long y, long long z);
    double tol_, cell_;
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> grid_;
};

// A welding tolerance relative to the size of the point set.
double weldTolerance(const std::vector<Vec3d>& pts);

inline std::uint64_t edgeKey(std::uint32_t a, std::uint32_t b) {
    if (a > b) std::swap(a, b);
    return (static_cast<std::uint64_t>(a) << 32) | b;
}
inline std::uint32_t edgeLo(std::uint64_t k) { return static_cast<std::uint32_t>(k >> 32); }
inline std::uint32_t edgeHi(std::uint64_t k) { return static_cast<std::uint32_t>(k & 0xffffffffu); }

struct EdgeUse {
    int count = 0;      // triangles using the edge
    int direction = 0;  // +1 per use as lo->hi, -1 per use as hi->lo
    std::array<std::uint32_t, 2> tris{0, 0};  // the first two triangles
};
using EdgeMap = std::unordered_map<std::uint64_t, EdgeUse>;
EdgeMap buildEdgeMap(const TriMesh& m);

inline double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }
inline double smoothstep(double e0, double e1, double x) {
    if (e0 == e1) return x < e0 ? 0.0 : 1.0;
    const double t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3 - 2 * t);
}

}  // namespace modeler::mesh::detail
