// The analysis mesh: a body tessellated face by face into one welded triangle
// mesh that remembers, for every triangle, which B-rep face it came from. The
// checks sample it, and the application paints per-triangle values on it as a
// heat map. A bounding volume hierarchy (BVH) over its triangles answers ray
// casts and nearest-point queries.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/kernel/kernel.h"

#include <gp_Trsf.hxx>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace modeler::analysis {

using kernel::Vec3;

struct MeshOptions {
    // Chord tolerance of the tessellation; 0 = from the body size.
    double linearDeflection = 0;
    double angularDeflection = 0.25;  // rad
    // Triangles are split until no edge is longer than this, so that values
    // painted per triangle follow the geometry; 0 = from the body size.
    double maxEdgeLength = 0;
    // Refinement stops before the mesh grows past this many triangles.
    std::size_t maxTriangles = 400000;
};

struct AnalysisMesh {
    std::vector<double> positions;          // xyz per vertex
    std::vector<std::uint32_t> indices;     // three per triangle, outward winding
    std::vector<std::uint32_t> triangleFace;  // per triangle: index into faceNames
    std::vector<double> triangleNormals;    // unit xyz per triangle
    std::vector<double> triangleAreas;      // mm^2 per triangle
    std::vector<std::string> faceNames;     // the body's face names, in TopExp::MapShapes order
    // Vertices [0, coarseVertexCount) come from the B-rep tessellation itself;
    // refinement only adds vertices inside their convex hull after them.
    std::size_t coarseVertexCount = 0;
    // Per triangle, the triangles across its edges (a-b, b-c, c-a); -1 on an
    // open or non-manifold edge.
    std::vector<std::int32_t> neighbors;

    std::size_t triangleCount() const { return indices.size() / 3; }
    std::size_t vertexCount() const { return positions.size() / 3; }
    Vec3 vertex(std::size_t i) const { return {positions[3 * i], positions[3 * i + 1], positions[3 * i + 2]}; }
    Vec3 corner(std::size_t tri, int k) const { return vertex(indices[3 * tri + static_cast<std::size_t>(k)]); }
    Vec3 normal(std::size_t tri) const {
        return {triangleNormals[3 * tri], triangleNormals[3 * tri + 1], triangleNormals[3 * tri + 2]};
    }
    Vec3 centroid(std::size_t tri) const;
    const std::string& faceName(std::size_t tri) const { return faceNames[triangleFace[tri]]; }
    double area() const;

    // Recomputes normals, areas and neighbours from positions and indices.
    void updateDerived();
    // The same mesh moved by a rigid transform.
    AnalysisMesh transformed(const gp_Trsf& trsf) const;
};

// Tessellates `body` (already in the frame wanted) into an analysis mesh.
// Throws kernel::KernelError when a face cannot be meshed.
AnalysisMesh buildAnalysisMesh(const kernel::Body& body, const MeshOptions& options = {});

struct RayHit {
    double distance = 0;
    std::uint32_t triangle = 0;
    Vec3 point;
};

struct NearestPoint {
    double distance = 0;
    std::uint32_t triangle = 0;
    Vec3 point;
};

// Bounding volume hierarchy over the triangles of a mesh (binned surface area
// heuristic). Keeps a pointer to the mesh, which must outlive it.
class Bvh {
public:
    Bvh() = default;
    explicit Bvh(const AnalysisMesh& mesh);

    bool empty() const { return nodes_.empty(); }
    // The closest triangle hit by the ray origin + t * direction with
    // minDistance < t < maxDistance; `skip` is ignored (e.g. the triangle the
    // ray starts on). `direction` need not be unit; distances are in its units.
    std::optional<RayHit> raycast(const Vec3& origin, const Vec3& direction, double minDistance = 0,
                                  double maxDistance = 1e300, std::int64_t skip = -1) const;
    // The closest point on the mesh, searched up to maxDistance.
    std::optional<NearestPoint> nearest(const Vec3& point, double maxDistance = 1e300) const;

private:
    struct Node {
        std::array<float, 3> lo, hi;
        std::uint32_t first = 0;  // leaf: first triangle in order_; inner: right child
        std::uint32_t count = 0;  // leaf: triangle count; inner: 0
    };
    std::uint32_t build(std::uint32_t begin, std::uint32_t end, std::vector<std::array<float, 3>>& centers,
                        std::vector<std::array<float, 6>>& boxes, int depth);

    const AnalysisMesh* mesh_ = nullptr;
    std::vector<Node> nodes_;
    std::vector<std::uint32_t> order_;
};

}  // namespace modeler::analysis
