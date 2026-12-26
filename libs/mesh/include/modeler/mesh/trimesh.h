// Triangle meshes that remember where they came from. A TriMesh made from a
// body is closed and welded (one vertex where faces meet), and every triangle
// knows the B-rep face it belongs to, so textures and colours chosen on faces
// can be applied to the export mesh while the B-rep itself stays exact.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/kernel/kernel.h"

#include <TopoDS_Face.hxx>

#include <array>
#include <cmath>
#include <cstdint>
#include <iosfwd>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace modeler::mesh {

class MeshError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// ----- Small vector type -----

struct Vec3d {
    double x = 0, y = 0, z = 0;

    Vec3d operator+(const Vec3d& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3d operator-(const Vec3d& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3d operator*(double s) const { return {x * s, y * s, z * s}; }
    Vec3d operator/(double s) const { return {x / s, y / s, z / s}; }
    Vec3d& operator+=(const Vec3d& o) {
        x += o.x;
        y += o.y;
        z += o.z;
        return *this;
    }
    Vec3d operator-() const { return {-x, -y, -z}; }
    bool operator==(const Vec3d&) const = default;
};

inline double dot(const Vec3d& a, const Vec3d& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3d cross(const Vec3d& a, const Vec3d& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double length(const Vec3d& a) { return std::sqrt(dot(a, a)); }
inline Vec3d normalized(const Vec3d& a) {
    const double l = length(a);
    return l > 0 ? a / l : Vec3d{0, 0, 0};
}
inline Vec3d toVec3d(const kernel::Vec3& v) { return {v.x, v.y, v.z}; }
inline kernel::Vec3 toKernel(const Vec3d& v) { return {v.x, v.y, v.z}; }

// ----- Faces of the source body -----

enum class SurfaceKind { Plane, Cylinder, Cone, Sphere, Torus, Other };

// What a mesh needs to know about a B-rep face: its stable name and the shape
// of its surface (to map textures in millimetres and to put new vertices back
// on the true surface when textured faces are refined).
struct FaceInfo {
    std::string name;  // stable face name ("f1:zmax"); "" for meshes without a body
    SurfaceKind kind = SurfaceKind::Other;
    // Plane: origin, axes and outward normal. Cylinder/cone/sphere/torus:
    // origin and axis (normal = axis direction, xDir/yDir across it); radius
    // is the (major) radius.
    Vec3d origin, xDir{1, 0, 0}, yDir{0, 1, 0}, normal{0, 0, 1};
    double radius = 0;
    TopoDS_Face face;  // the face itself (null for meshes without a body)
};

// ----- The mesh -----

struct TriMesh {
    std::string bodyId;  // the body it was made from, if any
    std::vector<Vec3d> positions;
    std::vector<std::array<std::uint32_t, 3>> triangles;  // counter-clockwise seen from outside
    // Per triangle: index into `faces`, or -1 when unknown.
    std::vector<std::int32_t> triangleFace;
    // Per triangle corner (3 per triangle): the (u, v) parameters on the source
    // face, so a vertex on a seam keeps one value per side. Empty when unknown.
    std::vector<std::array<double, 2>> cornerUV;
    std::vector<FaceInfo> faces;

    std::size_t triangleCount() const { return triangles.size(); }
    std::size_t vertexCount() const { return positions.size(); }
    // Index of the face with this name, or -1.
    int faceIndex(const std::string& name) const;
    // Triangles that belong to face `faceIndex`.
    std::size_t trianglesOfFace(int faceIndex) const;
    // Appends another mesh (its faces are appended too).
    void append(const TriMesh& other);
};

struct MeshOptions {
    double linearDeflection = 0.02;  // mm: largest gap between the mesh and the surface
    double angularDeflection = 0.25;  // rad
};

// The body as one closed, welded mesh with face indices aligned with
// body.faceNames (TopExp::MapShapes face order). Throws MeshError when a face
// cannot be meshed.
TriMesh weldedMesh(const kernel::Body& body, const MeshOptions& options = {});

// Plain conversions (no face information).
TriMesh fromKernelMesh(const kernel::Mesh& m);
// With area-weighted vertex normals, for previews.
kernel::Mesh toKernelMesh(const TriMesh& m);

// ----- Measurements and checks -----

double signedVolume(const TriMesh& m);
double surfaceArea(const TriMesh& m);
std::pair<Vec3d, Vec3d> bounds(const TriMesh& m);
// Unit normal of a triangle (zero for a degenerate one).
Vec3d triangleNormal(const TriMesh& m, std::size_t t);

struct MeshCheck {
    std::size_t triangles = 0, vertices = 0;
    std::size_t openEdges = 0;         // edges with one triangle
    std::size_t nonManifoldEdges = 0;  // edges with more than two triangles
    std::size_t misorientedEdges = 0;  // edges whose two triangles disagree on direction
    std::size_t degenerateTriangles = 0;
    std::size_t components = 0;  // connected pieces
    bool closed = false;     // no open and no non-manifold edges
    bool manifold = false;   // every edge has exactly two triangles
    bool oriented = false;   // neighbours agree, and the volume is positive
    double volume = 0;       // mm^3, signed (negative when inside out)
    double area = 0;         // mm^2
    bool ok() const { return closed && manifold && oriented; }
};

MeshCheck checkMesh(const TriMesh& m);
// One sentence, e.g. "closed, 1204 triangles, 8000.0 mm^3" or the problems.
std::string describe(const MeshCheck& c);

// Reverses every triangle (turns the mesh inside out).
void flip(TriMesh& m);
// Merges vertices closer than `tolerance` and drops triangles that collapse.
void weld(TriMesh& m, double tolerance);

// ----- Back to a body -----

struct MeshToBodyOptions {
    // Join neighbouring triangles that lie in one plane and come from the same
    // face into one B-rep face (a box stays six faces).
    bool mergeCoplanar = true;
    // Face names: triangles that know their source face keep its name;
    // the others are named "<featureId>:mesh".
    std::string featureId = "mesh";
};

// A closed, oriented mesh as a solid body with planar faces; an open mesh
// gives a shell. Throws MeshError when the mesh is not manifold.
kernel::Body meshToBody(const TriMesh& m, const std::string& bodyId, const MeshToBodyOptions& options = {});

// ----- STL -----

struct Rgba {
    std::uint8_t r = 200, g = 200, b = 200, a = 255;
    bool operator==(const Rgba&) const = default;
};

// Binary STL. With `triangleColors` (one per triangle) each triangle's
// attribute word holds a 15-bit colour, bit 15 set (the VisCAM/SolidView
// convention most slicers read).
void writeBinaryStl(const TriMesh& m, std::ostream& out, const std::vector<Rgba>* triangleColors = nullptr);
void writeBinaryStl(const TriMesh& m, const std::string& path, const std::vector<Rgba>* triangleColors = nullptr);
// Reads binary or ASCII STL and welds it (for tests and tools).
TriMesh readStl(const std::string& path);

}  // namespace modeler::mesh
