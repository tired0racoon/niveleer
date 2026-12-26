// Shared helpers of the fastener features: placing a feature on a picked face,
// naming the faces of generated tools, and cutting tools into a body.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/model.h"

#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax3.hxx>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace modeler::generators::detail {

// Where a feature sits on a planar face. The frame's origin is the picked
// point on the face, its Z axis points INTO the material (against the face
// normal), and its X axis is the face's aligned x direction turned by the
// `rotation` param.
struct FacePlacement {
    std::string bodyId;
    std::string faceRef;  // "<bodyId>|<faceName>"
    gp_Ax3 frame;         // Z into the material
    kernel::Frame face;   // the face plane, normal outward
};

// Reads `face`, `body` (defaults to the body of the face reference),
// `position` (projected onto the face plane; default: the face centre) and
// `rotation`. Throws FeatureError with a clear message.
FacePlacement facePlacement(features::FeatureContext& ctx);

// A frame from an origin and a direction (Z), with X chosen from `xHint` when
// it is not parallel to Z.
gp_Ax3 makeFrame(const kernel::Vec3& origin, const kernel::Vec3& z, const kernel::Vec3& xHint = {1, 0, 0});

// The frame turned by `angle` (rad) about its Z axis.
gp_Ax3 rotated(const gp_Ax3& frame, double angle);

// Length from the frame origin along +Z that is sure to pass through the
// whole body, plus a margin.
double throughLength(const kernel::Body& body, const gp_Ax3& frame);

// Point in frame coordinates.
gp_Pnt localPoint(const gp_Ax3& f, double x, double y, double z);
// Coordinates of a world point in the frame.
gp_XYZ toLocal(const gp_Ax3& f, const gp_Pnt& p);

// A body around a shape with every face named by `namer` (a role such as
// "bore"); the names become "<featureId>:<role>", with "#k" added when
// several faces share a role (ordered by position, so the names are stable).
using FaceRole = std::function<std::string(const TopoDS_Face&)>;
kernel::Body namedBody(const std::string& id, const std::string& featureId, const TopoDS_Shape& shape,
                       const FaceRole& role);

// Facts about a face, in frame coordinates, for naming.
struct FaceInfo {
    enum class Kind { Plane, Cylinder, Cone, Other } kind = Kind::Other;
    double radius = 0;  // cylinders
    double z = 0;       // planes: height along the frame Z; others: centroid height
    gp_Dir normal;      // planes: in the frame (unit), oriented as the face
};
FaceInfo faceInfo(const TopoDS_Face& face, const gp_Ax3& frame);

// Prism of a polygon given in frame XY coordinates, from z0 to z0 + height.
TopoDS_Shape polygonPrism(const gp_Ax3& frame, const std::vector<std::pair<double, double>>& xy, double z0,
                          double height);
// Corners of a regular hexagon of width `acrossFlats`, corners on the X axis
// (so two flats run parallel to X).
std::vector<std::pair<double, double>> hexagon(double acrossFlats);

// Cuts all tools out of `target` in one boolean; when OCCT fails on the whole
// set (overlapping helical and conical tools can defeat it), cuts them group
// by group instead. A group is the tools whose ids differ only in trailing
// digits ("f4.groove1", "f4.groove2", ...), in the order given. Throws
// kernel::KernelError when that fails too.
kernel::Body robustCut(const kernel::Body& target, const std::vector<kernel::Body>& tools, const std::string& featureId);

// Cuts the tools out of the body `bodyId`. The body keeps its id; when the cut
// splits it, the extra pieces become new bodies. Throws when the tools miss.
void cutBody(features::FeatureContext& ctx, const std::string& bodyId, const std::vector<kernel::Body>& tools);
// Adds a standalone body (or joins it to `joinTo` when that is not empty).
void addOrJoin(features::FeatureContext& ctx, const kernel::Body& body, const std::string& joinTo);

// The clearance of the feature (features::fitClearance) checked to be sane.
double clearance(const features::FeatureContext& ctx);

// Length param in a range; throws FeatureError naming the input otherwise.
double lengthIn(const features::FeatureContext& ctx, const std::string& key, double fallback, double min, double max,
                const std::string& label);

}  // namespace modeler::generators::detail
