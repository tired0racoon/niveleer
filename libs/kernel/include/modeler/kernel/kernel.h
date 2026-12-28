// Geometry facade over OpenCascade. Everything above this layer works with
// Body values and stable topology names; OCCT types appear only in Body::shape.
// SPDX-License-Identifier: MIT
#pragma once

#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Trsf.hxx>

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace modeler::kernel {

class KernelError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct Vec3 {
    double x = 0, y = 0, z = 0;
};

// A solid (or, later, surface) body with stable names for its faces.
//
// Topological naming: every face carries a name describing where it came from,
// e.g. "f1:xmax" (side of the box created by feature f1) or
// "f4:fillet[f1:xmax|f1:zmax]". Names are carried through operations via the
// OCCT modification history. An edge is named by the sorted names of its two
// adjacent faces ("f1:xmax|f1:zmax"), with "#k" appended when several edges
// share the same pair (ordered by position).
struct Body {
    std::string id;    // stable across recomputes, e.g. "f1" or "f5.b1"
    std::string name;  // user-visible, e.g. "Body1"
    bool visible = true;
    TopoDS_Shape shape;
    // Face names, aligned with the face order of TopExp::MapShapes(shape, TopAbs_FACE).
    std::vector<std::string> faceNames;
};

struct MassProperties {
    double volume = 0;  // mm^3
    double area = 0;    // mm^2
    Vec3 centroid;
};

struct TopologyCounts {
    int solids = 0, shells = 0, faces = 0, edges = 0, vertices = 0;
};

// ----- Primitives -----
Body makeBox(const std::string& id, const Vec3& corner, double dx, double dy, double dz);
Body makeCylinder(const std::string& id, const Vec3& baseCenter, const Vec3& axis, double radius, double height);
Body makeSphere(const std::string& id, const Vec3& center, double radius);

Body makeCone(const std::string& id, const Vec3& baseCenter, const Vec3& axis, double baseRadius, double topRadius,
              double height);
Body makeTorus(const std::string& id, const Vec3& center, const Vec3& axis, double majorRadius, double minorRadius);

// ----- Planar regions and the solids swept from them -----

// A local coordinate system of a plane (sketches, construction planes).
struct Frame {
    Vec3 origin;
    Vec3 xDir{1, 0, 0};
    Vec3 yDir{0, 1, 0};
    Vec3 normal{0, 0, 1};
};

// A closed planar region (a sketch profile or a planar face of a body).
struct Profile {
    std::string key;   // stable name, e.g. the sketch curves around it
    TopoDS_Face face;  // in world space
    // Boundary edges of `face` and the name of what made them (a sketch curve
    // id); faces swept from an edge are named after it.
    std::vector<std::pair<TopoDS_Shape, std::string>> edgeSources;
};

// Solids swept from profiles. The result is a "tool" body (id = featureId),
// possibly holding several solids; faces are named "<featureId>:side[curve]",
// "<featureId>:start" and "<featureId>:end".
// Extrude: `forward` along `direction`, `backward` against it; `taper` (rad)
// narrows a one-sided extrusion (positive = inwards).
Body extrude(const std::vector<Profile>& profiles, const Vec3& direction, double forward, double backward,
             double taper, const std::string& featureId);
// Revolve around an axis by `angle` (rad, full turn = 2*pi).
Body revolve(const std::vector<Profile>& profiles, const Vec3& axisOrigin, const Vec3& axisDirection, double angle,
             const std::string& featureId);
// Sweep along a chain of edges (in any order, they must connect).
Body sweep(const std::vector<Profile>& profiles, const std::vector<TopoDS_Shape>& path, const std::string& featureId);
// Loft through the outer boundaries of the sections, in order.
Body loft(const std::vector<Profile>& sections, bool ruled, const std::string& featureId);

// Extrude up to a face: the solid starts at the profiles and ends where it meets
// `target` (a face; a planar face counts as its whole, unbounded plane).
Body extrudeToFace(const std::vector<Profile>& profiles, const Vec3& direction, const TopoDS_Shape& target,
                   const std::string& featureId);
// The face of `body` first hit by a ray; null when the ray misses the body.
TopoDS_Shape firstFaceHit(const TopoDS_Shape& body, const Vec3& origin, const Vec3& direction);

// ----- Construction geometry -----

// Axis of a straight edge (origin at its start), of a circular edge (its centre
// and normal) or of a revolved face (cylinder, cone, sphere, torus); nullopt
// for other shapes.
std::optional<std::pair<Vec3, Vec3>> axisOfShape(const TopoDS_Shape& edgeOrFace);
// Plane across a curve at `fraction` (0..1) of its length; the normal is the
// curve tangent there.
std::optional<Frame> frameAcrossCurve(const TopoDS_Shape& edge, double fraction);
// Plane across the axis of a round face (cylinder, cone, sphere, torus, revolved
// face), through the middle of the face: the plane of its circles. The normal
// points up (+Z) where it can. nullopt for other faces.
std::optional<Frame> frameAcrossRoundFace(const TopoDS_Shape& face);
// A representative point: a vertex, the centre of a circular edge, the middle of
// another edge, or the centre of a face.
std::optional<Vec3> pointOfShape(const TopoDS_Shape& shape);
// Where an edge of a body sits between its two faces: the middle of the edge,
// the direction into the material halfway between the faces, and the angle
// between the face normals (0 = tangent faces, pi/2 = a box edge).
struct EdgeCorner {
    Vec3 point, inward;
    double normalAngle = 0;
};
std::optional<EdgeCorner> edgeCorner(const Body& body, const std::string& edgeName);

// Plane of a planar face, oriented along its outward normal; nullopt for other faces.
std::optional<Frame> planeOfFace(const Body& body, const std::string& faceName);
// The same plane (origin and normal kept) with its axes turned to follow the
// world: on a wall, y points up (world Z); on a floor or ceiling, x follows
// world X. The three standard planes come back unchanged.
Frame alignedFrame(const Frame& f);
// Origin and direction of a straight edge; nullopt for other edges.
std::optional<std::pair<Vec3, Vec3>> lineOfEdge(const Body& body, const std::string& edgeName);
// A planar face of a body as a profile (its edges are named after the edge names).
Profile profileOfFace(const Body& body, const std::string& faceName);

// ----- Booleans -----
enum class BooleanOp { Join, Cut, Intersect };

// Combines `tools` into `target`. The result keeps target's id and name.
// `featureId` names faces that have no origin in the inputs.
Body boolean(BooleanOp op, const Body& target, const std::vector<Body>& tools, const std::string& featureId);

// ----- Splitting -----
// Splits a body by an infinite plane. Returns the pieces ordered along the plane
// normal: pieces[0] keeps the target id, others get "<featureId>.b<k>".
// Faces created on the cut are named "<featureId>:cut".
std::vector<Body> splitByPlane(const Body& target, const Vec3& origin, const Vec3& normal,
                               const std::string& featureId);

// Splits a body by another body's surfaces (the tool itself is not consumed).
std::vector<Body> splitByBody(const Body& target, const Body& tool, const std::string& featureId);

// ----- Edge treatments -----
Body fillet(const Body& body, const std::vector<std::string>& edgeNames, double radius, const std::string& featureId);
Body chamfer(const Body& body, const std::vector<std::string>& edgeNames, double distance,
             const std::string& featureId);
// The picked edges together with the edges a fillet or chamfer on them also
// follows: those that run on smoothly (tangent) from them. Stable names.
std::vector<std::string> tangentChain(const Body& body, const std::vector<std::string>& edgeNames);
// How wide the faces beside the picked edges are, across from each edge (to the
// opposite side of the face): the widest rounding or bevel that fits on them.
// Nothing when no face has an opposite side.
struct EdgeRoom {
    double width = 0;
    std::string edge;  // the picked edge with the narrowest face beside it
};
std::optional<EdgeRoom> roomAroundEdges(const Body& body, const std::vector<std::string>& edgeNames);

// ----- Body modifications -----
// Hollows the body with walls of `thickness`, leaving `openFaces` open (none = a closed void).
Body shell(const Body& body, const std::vector<std::string>& openFaces, double thickness, const std::string& featureId);
// Tilts faces by `angle` (rad) relative to the pull direction, hinged on the
// neutral plane through `neutralOrigin` perpendicular to `pull`.
Body draft(const Body& body, const std::vector<std::string>& faces, const Vec3& pull, const Vec3& neutralOrigin,
           double angle, const std::string& featureId);
// Splits faces along their intersection with a plane (the body stays one solid).
Body splitFaces(const Body& body, const std::vector<std::string>& faces, const Vec3& origin, const Vec3& normal,
                const std::string& featureId);
// Moved, rotated or mirrored copy; keeps id, name and face names.
Body transformed(const Body& body, const gp_Trsf& trsf);
// Wraps foreign geometry (an import) as a body: faces are named
// "<id>:face<n>" in a stable order, solids turned outward.
Body adoptShape(const std::string& id, const TopoDS_Shape& shape);
// Tool for a drilled hole starting at `center` and going along `direction`.
// cbDiameter > 0 adds a counterbore of cbDepth; csDiameter > 0 a countersink with csAngle (rad, full angle).
Body makeHoleTool(const std::string& id, const Vec3& center, const Vec3& direction, double diameter, double depth,
                  double cbDiameter, double cbDepth, double csDiameter, double csAngle);
// One body per solid; the first keeps the id, others get "<featureId>.b<k>".
std::vector<Body> separateSolids(const Body& body, const std::string& featureId);
// True when the bounding boxes intersect (cheap pre-check for booleans).
bool boxesOverlap(const Body& a, const Body& b);
// Smallest distance between the bodies (0 when they touch or overlap).
double distance(const Body& a, const Body& b);
// True when the bodies share some volume.
bool interferes(const Body& a, const Body& b);

// ----- Queries -----
std::vector<std::string> edgeNames(const Body& body);
// Every edge of the body with its stable name, degenerate edges left out (one
// naming pass, for listing all edges; nameOf/findByName name one at a time).
std::vector<std::pair<TopoDS_Shape, std::string>> namedEdgeList(const Body& body);
const std::vector<std::string>& faceNames(const Body& body);
// Stable name of a face or edge of `body` (e.g. picked in the viewport); empty if
// the shape is not part of the body.
std::string nameOf(const Body& body, const TopoDS_Shape& faceOrEdge);
// Inverse of nameOf: the face or edge with this stable name, or a null shape.
TopoDS_Shape findByName(const Body& body, const std::string& name);

// ----- Surfaces (bodies made of faces, without volume) and meshes -----

// True for a body with faces but no solid (a sheet).
bool isSurface(const Body& body);
// Sheets swept from curves (sketch curves or body edges). Each pair is a curve
// and the name its faces are called after ("<id>:side[<name>]").
Body extrudeSurface(const std::vector<std::pair<TopoDS_Shape, std::string>>& curves, const Vec3& vector,
                    const std::string& id);
Body revolveSurface(const std::vector<std::pair<TopoDS_Shape, std::string>>& curves, const Vec3& origin,
                    const Vec3& axis, double angle, const std::string& id);
// Each section: the curves of one connected chain.
Body loftSurface(const std::vector<std::vector<TopoDS_Shape>>& sections, const std::string& id);
// A face filling a closed chain of curves (planar when the chain is flat).
Body patch(const std::vector<TopoDS_Shape>& boundary, const std::string& id);
// Sews sheets along shared edges; a closed result becomes a solid.
Body stitch(const std::vector<Body>& bodies, double tolerance, const std::string& id);
// A solid from a sheet: thickness along the face normals (or half each side).
Body thicken(const Body& body, double thickness, bool bothSides, const std::string& featureId);
// A copy of the faces at a distance along their normals.
Body offsetSurface(const Body& body, double distance, const std::string& id);
// Grows a one-face sheet past all its edges.
Body extendSurface(const Body& body, double distance, const std::string& featureId);
// Cuts a sheet and keeps the side the normal points to.
Body trimByPlane(const Body& body, const Vec3& origin, const Vec3& normal, const std::string& featureId);
// Cuts a sheet with a solid and keeps the part inside or outside it.
Body trimByBody(const Body& body, const Body& tool, bool keepInside, const std::string& featureId);
// A triangle mesh (faces of triangles, e.g. from STL) as B-rep: sewn, flat
// neighbours merged, closed meshes made solid.
Body meshToBrep(const Body& body, const std::string& featureId);
// References found only by the fallback matching of names (wanted, used),
// since the last call, in this thread. Lookups above record them.
std::vector<std::pair<std::string, std::string>> takeNameRepairs();

// Geometric description of a face or edge, for display ("Circle R5, 31.4 mm").
struct ShapeMeasure {
    enum class Kind { Unknown, Line, Circle, Ellipse, Curve, Plane, Cylinder, Cone, Sphere, Torus, Surface };
    Kind kind = Kind::Unknown;
    double length = 0;  // edges, mm
    double area = 0;    // faces, mm^2
    double radius = 0;  // circles, cylinders, spheres (major radius for tori)
};
ShapeMeasure measure(const TopoDS_Shape& faceOrEdge);
MassProperties massProperties(const Body& body);
TopologyCounts topology(const Body& body);
bool isValid(const Body& body);
// Axis-aligned bounding box: {min, max}.
std::pair<Vec3, Vec3> boundingBox(const Body& body);

// ----- Tessellation -----
struct TessellationOptions {
    double linearDeflection = 0.01;  // mm
    double angularDeflection = 0.5;  // rad
    bool relative = false;
};

// Watertight triangle mesh: vertices shared between faces are welded, triangles
// are oriented outward.
struct Mesh {
    std::vector<float> positions;  // xyz
    std::vector<float> normals;    // xyz per vertex (averaged)
    std::vector<std::uint32_t> indices;
    std::size_t triangleCount() const { return indices.size() / 3; }
};

Mesh tessellate(const Body& body, const TessellationOptions& options);
// Each face with its own vertices and surface normals, so sharp edges stay
// sharp (for rendering). Meshes the shape it is given: pass a detachedCopy when
// another thread may draw the same body.
Mesh tessellateFaces(const Body& body, const TessellationOptions& options);
// The body with a copy of its geometry that shares nothing with the original.
Body detachedCopy(const Body& body);

// ----- Serialization (OCCT BREP text, used by the geometry cache) -----
std::string toBrep(const TopoDS_Shape& shape);
TopoDS_Shape fromBrep(const std::string& data);

}  // namespace modeler::kernel
