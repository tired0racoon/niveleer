// 2D sketches: points, curves, geometric constraints and dimensions, a
// numerical constraint solver and the closed regions (profiles) that solid
// features use.
//
// Everything is in sketch coordinates (millimetres in the sketch plane). The
// sketch is stored in feature parameters as JSON; dimension values are
// expressions, so they can use document parameters.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/kernel/kernel.h"

#include <nlohmann/json.hpp>

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace modeler::sketch {

using Json = nlohmann::json;

struct Point {
    std::string id;  // "p1"
    double x = 0, y = 0;
};

enum class CurveType { Line, Circle, Arc, Spline };

struct Curve {
    std::string id;  // "l1", "c1", "a1", "s1"
    CurveType type = CurveType::Line;
    // Line: a = start, b = end. Arc: c = centre, a = start, b = end, running
    // counter-clockwise. Circle: c = centre, radius r. Spline: points pts
    // (interpolated, passing through each of them).
    std::string a, b, c;
    double r = 0;
    std::vector<std::string> pts;
    bool closed = false;        // spline only: periodic
    bool construction = false;  // helper geometry, not part of profiles
};

// Constraint types and their references:
//   coincident (p, q)            horizontal (line) | (p, q)    vertical (line) | (p, q)
//   parallel (l1, l2)            perpendicular (l1, l2)        tangent (line|arc|circle, arc|circle)
//   equal (l1, l2) | (circle/arc, circle/arc)                  concentric (c1, c2)
//   fix (p)                      midpoint (p, line)            pointOnCurve (p, line|circle|arc)
//   symmetric (p, q, line)
// Dimensions (with `value`, an expression):
//   distance (p, q) | (p, line)  hdistance (p, q)  vdistance (p, q)
//   length (line)                radius (circle|arc)          diameter (circle|arc)
//   angle (l1, l2)
struct Constraint {
    std::string id;  // "k1"
    std::string type;
    std::vector<std::string> refs;
    std::string value;      // expression for dimensions ("20 mm", "width/2")
    double x = 0, y = 0;    // fix: the fixed position
    double evaluated = 0;   // value in mm or rad, filled before solving
    bool isDimension() const;
};

class Sketch {
public:
    std::vector<Point> points;
    std::vector<Curve> curves;
    std::vector<Constraint> constraints;

    Point* point(const std::string& id);
    const Point* point(const std::string& id) const;
    Curve* curve(const std::string& id);
    const Curve* curve(const std::string& id) const;

    std::string addPoint(double x, double y);
    std::string addLine(const std::string& a, const std::string& b);
    std::string addCircle(const std::string& centre, double r);
    std::string addArc(const std::string& centre, const std::string& start, const std::string& end);
    std::string addSpline(const std::vector<std::string>& pts, bool closed = false);
    std::string addConstraint(Constraint c);  // assigns the id; returns it

    // Removes a curve or point and everything that depends on it.
    void remove(const std::string& id);
    void removeConstraint(const std::string& id);
    // Points no curve uses and no constraint references.
    void removeOrphanPoints();

    double radiusOf(const Curve& c) const;  // circle radius or arc start radius
    std::pair<double, double> bounds() const;  // largest |x|, |y| (for sizing)

    Json toJson() const;
    static Sketch fromJson(const Json& j);  // throws std::runtime_error

private:
    std::string nextId(const char* prefix);
    std::map<std::string, int> counters_;
};

// ----- Solver -----

struct SolveOptions {
    int maxIterations = 100;
    double tolerance = 1e-9;
    // Point dragged by the mouse: pulled softly towards (x, y).
    std::optional<std::string> dragPoint;
    double dragX = 0, dragY = 0;
};

struct SolveResult {
    bool converged = false;
    double residual = 0;
    int iterations = 0;
    int degreesOfFreedom = 0;
    // Points and curves that can still move (under-constrained).
    std::set<std::string> freeItems;
    // Constraints that could not be satisfied (empty when converged).
    std::vector<std::string> failing;
};

// Evaluates dimension expressions; returns false and a message on errors.
using ValueEvaluator = std::function<std::optional<double>(const Constraint&, std::string& error)>;

// Fills Constraint::evaluated from the expressions (lengths in mm, angles in rad).
// Throws std::runtime_error naming the bad dimension.
void evaluateDimensions(Sketch& sketch, const ValueEvaluator& eval);

// Moves points (and circle radii) so the constraints hold, staying as close
// as possible to the current positions.
SolveResult solve(Sketch& sketch, const SolveOptions& options = {});

// ----- Editing operations -----

// Trim: removes the piece of a line, circle or arc that contains (x, y),
// bounded by its intersections with the other curves. A curve without
// intersections goes entirely. Returns false if nothing changed.
bool trimCurve(Sketch& sketch, const std::string& curveId, double x, double y);

// Extend: lengthens a line or arc at the end nearest to (x, y) up to the
// first curve it meets. Returns false if it meets nothing.
bool extendCurve(Sketch& sketch, const std::string& curveId, double x, double y);

// Offset: copies of lines, circles and arcs at `distance` (positive = away
// from the middle of the selection). Lines whose originals share an end are
// joined at the corner. Returns the new curve ids.
std::vector<std::string> offsetCurves(Sketch& sketch, const std::vector<std::string>& curveIds,
                                      double distance);

// Fillet: rounds the corner where exactly two lines meet at `corner` with an
// arc of `radius`, tangent to both. The lines are shortened to the tangent
// points; the corner point stays, kept on both lines, so dimensions to it
// (and line lengths, which become distances from it) still hold. A radius
// dimension with `radiusText` is added unless it is empty. Returns the arc
// id, or an empty string with `error` saying why.
struct FilletGeometry {
    std::string line1, line2;
    double t1x = 0, t1y = 0, t2x = 0, t2y = 0;  // tangent points on line1, line2
    double cx = 0, cy = 0;                      // arc centre
    // For dragging: the unit bisector into the corner, sin of half the corner
    // angle and the largest radius the two lines allow.
    double bx = 0, by = 0, sinHalf = 1, maxRadius = 0;
};
std::optional<FilletGeometry> filletGeometry(const Sketch& sketch, const std::string& corner, double radius,
                                             std::string* error = nullptr);
std::string filletCorner(Sketch& sketch, const std::string& corner, double radius, const std::string& radiusText,
                         std::string* error = nullptr);
// The corner of two lines: their shared end, or else the point where they
// (or their extensions) cross. Then each line is cut or lengthened to it,
// keeping the part on the side of (k1x, k1y) for line1 and (k2x, k2y) for
// line2. Returns the corner point id, or an empty string with `error`.
std::string cornerOfLines(Sketch& sketch, const std::string& line1, const std::string& line2, double k1x, double k1y,
                          double k2x, double k2y, std::string* error = nullptr);

// ----- Geometry in 3D -----

// World-space edges of the sketch curves, by curve id.
struct SketchShapes {
    std::map<std::string, TopoDS_Shape> edges;  // every curve, construction included
    TopoDS_Shape curves;        // compound of the non-construction curves
    TopoDS_Shape construction;  // compound of the construction curves
    TopoDS_Shape points;        // compound of vertices (all points)
    std::vector<kernel::Profile> profiles;  // closed regions, deterministic order
};

SketchShapes buildShapes(const Sketch& sketch, const kernel::Frame& frame);

// For a sketch on a flat face: the regions of `host` cut by the sketch curves
// that reach the face's border (a face with a hole drawn in it, say) become
// profiles too, named "face" or "face:<curve ids>". `hostEdges` names the
// face's edges, for the side faces made from them.
void addFaceRegions(SketchShapes& shapes, const kernel::Frame& frame, const TopoDS_Face& host,
                    const std::vector<std::pair<TopoDS_Shape, std::string>>& hostEdges);

// Point in sketch coordinates -> world, and back (projection onto the plane).
kernel::Vec3 toWorld(const kernel::Frame& frame, double x, double y);
std::pair<double, double> toSketch(const kernel::Frame& frame, const kernel::Vec3& p);

// Project: adds the edges of `shape` (body edges, faces or curves) projected
// onto the sketch plane: lines, circles and arcs when they stay such, splines
// otherwise. Returns the new curve ids.
std::vector<std::string> projectShape(Sketch& sketch, const kernel::Frame& frame,
                                      const TopoDS_Shape& shape, bool construction);

}  // namespace modeler::sketch
