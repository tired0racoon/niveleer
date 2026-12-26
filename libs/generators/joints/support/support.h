// Geometry and placement helpers shared by the joint and shape generators.
// Not a public API: the generator libraries link it privately.
//
// Generators build their solids in a local frame (x, y on the picked face, z
// along its outward normal), then move them into place with toWorld().
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/model.h"
#include "modeler/kernel/kernel.h"

#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pnt.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Trsf.hxx>

#include <functional>
#include <utility>
#include <numbers>
#include <string>
#include <vector>

namespace modeler::generators::support {

using kernel::Frame;
using kernel::Vec3;

inline constexpr double kPi = std::numbers::pi;
inline constexpr double kTol = 1e-7;

// ----- Parameters -----

// Length / angle / integer input with a default and a range check; the
// message names the input with `label`.
double lengthIn(const features::FeatureContext& ctx, const std::string& key, double fallback, double min,
                double max, const std::string& label);
double angleIn(const features::FeatureContext& ctx, const std::string& key, double fallbackDeg, double minDeg,
               double maxDeg, const std::string& label);  // radians
int intIn(const features::FeatureContext& ctx, const std::string& key, int fallback, int min, int max,
          const std::string& label);
// A choice input: throws when the value is not one of `allowed`.
std::string choiceIn(const features::FeatureContext& ctx, const std::string& key, const std::string& fallback,
                     const std::vector<std::string>& allowed, const std::string& label);
// A list of [x, y, z] points (or a single point) under `key`; empty when missing.
std::vector<Vec3> pointsIn(const features::FeatureContext& ctx, const std::string& key);

// "<bodyId>|<faceName>" split at the first bar.
std::pair<std::string, std::string> splitRef(const std::string& ref);

// ----- Placement on a picked face -----

struct Placement {
    std::string bodyId;    // empty when nothing was picked (standalone at the origin)
    std::string faceName;  // empty when nothing was picked
    Frame frame;           // z = outward normal of the face; origin = position
};

// Reads `face` ("<bodyId>|<faceName>", or a bare face name of `body`), then
// `position` (projected onto the face plane; default the face centre) and
// `rotation` (deg about the normal). The face must be flat. With
// required = false and no face, the frame is the world XY plane at `position`.
Placement placeOnFace(features::FeatureContext& ctx, bool required = true, const std::string& faceKey = "face",
                      const std::string& positionKey = "position");

// The flat face of a placement (null when nothing was picked).
TopoDS_Face placementFace(const features::FeatureContext& ctx, const Placement& p);

// Transformation from the local frame to world coordinates.
gp_Trsf toWorld(const Frame& f);
// Rotation that takes the x and y axes to `x` and `y` (z to x cross y).
gp_Trsf basis(const gp_Dir& x, const gp_Dir& y);
// Axis-aligned bounds of a world-space shape in the frame's local coordinates.
std::pair<gp_Pnt, gp_Pnt> localBounds(const TopoDS_Shape& shape, const Frame& f);
Frame rotatedAboutNormal(Frame f, double angle);
Frame offsetFrame(Frame f, double dz);
// World point -> local (x, y, z) in the frame.
Vec3 toLocal(const Frame& f, const Vec3& world);
Vec3 fromLocal(const Frame& f, const Vec3& local);

// ----- Naming -----

// Gives a role (e.g. "magnet.floor") to a face of a finished shape in world space.
using RoleFn = std::function<std::string(const TopoDS_Face&)>;

// A body whose faces are named "<featureId>:<role>", "#k" added to repeats.
kernel::Body namedBody(const std::string& id, const std::string& name, const TopoDS_Shape& shape,
                       const std::string& featureId, const RoleFn& role);

// Names the faces of a shape built in local coordinates (role sees local
// faces), then places it with `toWorld` (the face order is kept).
kernel::Body placedBody(const std::string& id, const std::string& name, const TopoDS_Shape& localShape,
                        const gp_Trsf& toWorld, const std::string& featureId, const RoleFn& role);

// The direction of a planar face's outward normal in the local frame of the
// shape it was built in; (0, 0, 0) for curved faces.
gp_Vec localNormal(const TopoDS_Face& face);

// A role from the face's direction in `frame`: "<prefix>.top" (normal along
// +z), ".bottom" (-z), ".side" (other planes), ".round" (cylinders, cones),
// ".surface" (anything else).
std::string roleInFrame(const TopoDS_Face& face, const Frame& frame, const std::string& prefix);
RoleFn rolesInFrame(const Frame& frame, const std::string& prefix);

// Surface kind and data used by role functions.
struct FaceInfo {
    bool planar = false;
    bool cylindrical = false;
    gp_Dir normal{0, 0, 1};  // planar faces: outward normal
    double radius = 0;       // cylinders
    gp_Pnt center;           // area centre
};
FaceInfo faceInfo(const TopoDS_Face& face);

// ----- Solids in local coordinates -----

TopoDS_Face polygonFace(const std::vector<gp_Pnt2d>& points, double z = 0);
TopoDS_Wire polygonWire(const std::vector<gp_Pnt2d>& points, double z = 0);
// Rectangle w x h centred on (cx, cy) with corner radius r (0 = sharp), at height z.
TopoDS_Wire roundedRectWire(double w, double h, double r, double z = 0, double cx = 0, double cy = 0);
TopoDS_Face faceOf(const TopoDS_Wire& outer);
TopoDS_Face circleFace(double cx, double cy, double r, double z = 0);
// Straight extrusion of a planar face along z (dz may be negative).
TopoDS_Shape prismZ(const TopoDS_Shape& face, double dz);
TopoDS_Shape prism(const TopoDS_Shape& face, const gp_Vec& v);
TopoDS_Shape box(double x0, double y0, double z0, double x1, double y1, double z1);
TopoDS_Shape cylinder(const gp_Pnt& base, const gp_Dir& axis, double r, double h);
// Solid of revolution about the z axis of a closed (r, z) polygon (r >= 0).
TopoDS_Shape revolveZ(const std::vector<gp_Pnt2d>& rz);
// Solid bounded by planar polygons (vertex indices into `points`, any winding).
TopoDS_Shape polyhedron(const std::vector<gp_Pnt>& points, const std::vector<std::vector<int>>& faces);
// Loft through closed wires with matching edge counts (ruled = flat between sections).
TopoDS_Shape loft(const std::vector<TopoDS_Wire>& sections, bool ruled);
// The planar face swept up z by `height` while turning by `twist` (rad) about
// the z axis: helical gears and knurling. Only the outer wire is used.
TopoDS_Shape twistedPrism(const TopoDS_Wire& profile, double height, double twist);
// The same for a polygon, with flat triangular facets: `segments` slices,
// each turned linearly. Booleans between such solids stay fast where smooth
// twisted surfaces would make them crawl (crossing knurl grooves).
TopoDS_Shape twistedPolyhedron(const std::vector<gp_Pnt2d>& polygon, double height, double twist, int segments);

// ----- Booleans on raw shapes (throw FeatureError with `what` on failure) -----

TopoDS_Shape fuse(const std::vector<TopoDS_Shape>& shapes, const char* what);
TopoDS_Shape cut(const TopoDS_Shape& a, const std::vector<TopoDS_Shape>& tools, const char* what);
TopoDS_Shape common(const TopoDS_Shape& a, const TopoDS_Shape& b, const char* what);
TopoDS_Shape compound(const std::vector<TopoDS_Shape>& shapes);
TopoDS_Shape moved(const TopoDS_Shape& s, const gp_Trsf& t);
// Merges coplanar and co-cylindrical faces (cleaner names and meshes).
TopoDS_Shape unified(const TopoDS_Shape& s);
int solidCount(const TopoDS_Shape& s);
double volumeOf(const TopoDS_Shape& s);
double areaOf(const TopoDS_Shape& s);

// ----- Applying results to the model -----

// Fuses the tool into the body (the body keeps its id and name).
void joinInto(features::FeatureContext& ctx, const std::string& bodyId, const kernel::Body& tool);
// Removes the tool from the body; throws when the tool misses the body.
void cutFrom(features::FeatureContext& ctx, const std::string& bodyId, const kernel::Body& tool);
// Adds a new body (one per solid of `body`).
void addNew(features::FeatureContext& ctx, const kernel::Body& body);

// Thickness of `shape` from `point` along `dir`: distance to the first face
// crossed (0 when nothing is hit).
double thicknessAlong(const TopoDS_Shape& shape, const Vec3& point, const Vec3& dir);

// Pretty number for messages: "1.25".
std::string mm(double v);

}  // namespace modeler::generators::support
