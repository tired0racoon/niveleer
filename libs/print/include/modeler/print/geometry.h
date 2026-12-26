// Small geometry helpers shared by the print library: 4x4 transforms, 2D
// points and convex hulls, and operations on triangle meshes.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/kernel/kernel.h"

#include <gp_Trsf.hxx>

#include <array>
#include <vector>

namespace modeler::print {

using kernel::Mesh;
using kernel::Vec3;

// Row-major 4x4 matrix acting on column vectors: p' = M * p. The last row is
// always (0, 0, 0, 1) for the rigid transforms used here.
using Matrix4 = std::array<double, 16>;

Matrix4 identityMatrix();
Matrix4 multiply(const Matrix4& a, const Matrix4& b);  // a * b (b applied first)
Matrix4 translationMatrix(double x, double y, double z);
Matrix4 rotationZMatrix(double degrees);
// The shortest rotation that turns the unit vector `from` into `to`.
Matrix4 rotationBetween(const Vec3& from, const Vec3& to);
Vec3 transformPoint(const Matrix4& m, const Vec3& p);
Vec3 transformVector(const Matrix4& m, const Vec3& v);  // ignores translation
gp_Trsf toTrsf(const Matrix4& m);
Matrix4 fromTrsf(const gp_Trsf& t);
bool nearlyEqual(const Matrix4& a, const Matrix4& b, double tolerance = 1e-6);

double dot(const Vec3& a, const Vec3& b);
Vec3 cross(const Vec3& a, const Vec3& b);
double length(const Vec3& v);
Vec3 normalized(const Vec3& v);  // (0,0,1) for a zero vector

struct Vec2 {
    double x = 0, y = 0;
    friend bool operator==(const Vec2&, const Vec2&) = default;
};

// Convex hull, counter-clockwise, without collinear points. Fewer than three
// distinct input points give a degenerate hull (the points themselves).
std::vector<Vec2> convexHull(std::vector<Vec2> points);
double polygonArea(const std::vector<Vec2>& polygon);  // signed, CCW positive
// True when two convex polygons (CCW) share interior area or come closer than
// `gap` (separating-axis test on the polygons grown by gap / 2 each, exact for
// the axes of their edges).
bool convexOverlap(const std::vector<Vec2>& a, const std::vector<Vec2>& b, double gap = 0);
// Smallest distance between two convex polygons; 0 when they touch or overlap.
double convexDistance(const std::vector<Vec2>& a, const std::vector<Vec2>& b);

struct Box3 {
    Vec3 min{0, 0, 0}, max{0, 0, 0};
    bool empty = true;
};
Box3 meshBounds(const Mesh& mesh);
// A copy of the mesh with every vertex and normal transformed.
Mesh transformedMesh(const Mesh& mesh, const Matrix4& m);
// Enclosed volume (signed sum of tetrahedra; positive for outward triangles), mm^3.
double meshVolume(const Mesh& mesh);
double meshArea(const Mesh& mesh);
// Convex hull of the mesh projected onto XY.
std::vector<Vec2> meshFootprint(const Mesh& mesh);

}  // namespace modeler::print
