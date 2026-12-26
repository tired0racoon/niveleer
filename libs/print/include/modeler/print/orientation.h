// Print orientation: which way a body lies on the bed.
//
// An orientation is a rotation of the design-space body; the rotation sends
// the body's "down" direction to -Z. Resting it on the bed (lowest point at
// z = 0) and moving it on the plate is done by the layout (see plan.h).
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/kernel/kernel.h"
#include "modeler/print/geometry.h"

#include <optional>
#include <string>
#include <vector>

namespace modeler::print {

struct OrientationOptions {
    // Faces steeper than this (degrees from vertical) need support.
    double overhangAngle = 45;
    // Directions sampled evenly on the sphere, besides the planar face normals.
    int sampleCount = 60;
    // Weight of the part height, as a share of the total surface area at a
    // height equal to the body's bounding-box diagonal.
    double heightWeight = 0.02;
    // Weight of a small bed contact, as a share of the total surface area for
    // no contact at all; contact of `goodContactShare` of the area or more costs nothing.
    double contactWeight = 1.0;
    double goodContactShare = 0.02;
    // Mesh used for scoring; 0 = chosen from the body size.
    double scoringDeflection = 0;
};

struct OrientationScore {
    double overhangArea = 0;  // mm^2 of faces that need support (bed contact excluded)
    double contactArea = 0;   // mm^2 of faces lying on the bed
    double height = 0;        // mm, part height on the bed
    double totalArea = 0;     // mm^2, whole surface
    double score = 0;         // lower is better: overhang + height and contact terms
};

struct Orientation {
    Matrix4 rotation = identityMatrix();  // rotation only, no translation
    Vec3 down{0, 0, -1};                  // design-space direction that points to the bed
    std::string face;                     // stable face name when resting on a planar face
    OrientationScore score;
};

// A planar face of a body that could carry it.
struct PlanarFace {
    std::string name;  // stable face name
    Vec3 normal;       // outward
    Vec3 origin;       // a point on the face
    double area = 0;
};
std::vector<PlanarFace> planarFaces(const kernel::Body& body);

// The rotation sending `down` to -Z (the shortest one).
Matrix4 rotationForDown(const Vec3& down);
// Rotation, then translation so the lowest point is at z = 0 (x and y kept).
Matrix4 restOnBed(const Mesh& mesh, const Matrix4& rotation);
// Scores the mesh (in design space) lying with `down` towards the bed.
OrientationScore scoreOrientation(const Mesh& mesh, const Vec3& down, const OrientationOptions& options = {});

// The mesh used to score orientations of a body (coarser than the export mesh).
Mesh scoringMesh(const kernel::Body& body, const OrientationOptions& options = {});

// Rests the body on a planar face. `face` is a stable face name or a
// "<bodyId>|<faceName>" reference. nullopt when the face does not exist or is
// not planar.
std::optional<Orientation> restOnFace(const kernel::Body& body, const std::string& face,
                                      const OrientationOptions& options = {});
// The largest flat face that can carry the body (coplanar faces on the bottom
// plane count together). Bodies without such a face keep their design orientation.
Orientation largestFlatFace(const kernel::Body& body, const OrientationOptions& options = {});
// Candidates: the planar face normals, the design orientation and evenly
// sampled directions; the lowest score wins (ties go to the earlier candidate).
Orientation leastOverhang(const kernel::Body& body, const OrientationOptions& options = {});
Orientation asDesigned(const kernel::Body& body, const OrientationOptions& options = {});

// The same with a mesh computed once by the caller (scoringMesh(body)).
std::optional<Orientation> restOnFace(const kernel::Body& body, const Mesh& mesh, const std::string& face,
                                      const OrientationOptions& options);
Orientation largestFlatFace(const kernel::Body& body, const Mesh& mesh, const OrientationOptions& options);
Orientation leastOverhang(const kernel::Body& body, const Mesh& mesh, const OrientationOptions& options);
Orientation asDesigned(const Mesh& mesh, const OrientationOptions& options);

}  // namespace modeler::print
