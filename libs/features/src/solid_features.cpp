// Sketch-based and body-modifying features (milestones M3 and M4).
//
// Reference formats in parameters:
//   profiles: "<sketchId>|<profileKey>" or "<bodyId>|<faceName>" (a planar face)
//   curves:   "<sketchId>|<curveId>"    or "<bodyId>|<edgeName>"
//   axes:     "X", "Y", "Z" or a curve reference to a straight line/edge
//   planes:   see resolvePlane()
// SPDX-License-Identifier: MIT
#include "modeler/features/model.h"

#include <TopLoc_Location.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS.hxx>
#include <BRepAdaptor_Surface.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace modeler::features {

namespace {

using kernel::Vec3;

std::pair<std::string, std::string> splitRef(const std::string& ref) {
    const auto bar = ref.find('|');
    if (bar == std::string::npos) return {ref, {}};
    return {ref.substr(0, bar), ref.substr(bar + 1)};
}

Vec3 add(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 scale(const Vec3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
Vec3 neg(const Vec3& a) { return {-a.x, -a.y, -a.z}; }
gp_Pnt pnt(const Vec3& v) { return {v.x, v.y, v.z}; }
gp_Dir gdir(const Vec3& v) {
    if (std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z) < 1e-12) throw FeatureError("A direction has zero length");
    return {v.x, v.y, v.z};
}
Vec3 vec(const gp_XYZ& p) { return {p.X(), p.Y(), p.Z()}; }

std::vector<kernel::Profile> resolveProfiles(FeatureContext& ctx, const std::string& key, Vec3* normal = nullptr) {
    std::vector<kernel::Profile> out;
    for (const auto& ref : ctx.strings(key)) {
        auto [owner, name] = splitRef(ref);
        if (name.empty()) throw FeatureError("Profile reference '" + ref + "' is malformed");
        if (const SketchObject* s = ctx.state().sketch(owner)) {
            auto it = std::find_if(s->shapes.profiles.begin(), s->shapes.profiles.end(),
                                   [&](const kernel::Profile& p) { return p.key == name; });
            if (it == s->shapes.profiles.end())
                throw FeatureError("A profile of " + s->name + " no longer exists (the sketch changed)");
            out.push_back(*it);
            if (normal && out.size() == 1) *normal = s->frame.normal;
        } else if (const kernel::Body* b = ctx.state().find(owner)) {
            out.push_back(kernel::profileOfFace(*b, name));
            if (normal && out.size() == 1) {
                auto fr = kernel::planeOfFace(*b, name);
                if (!fr) throw FeatureError("Face '" + name + "' is not flat");
                *normal = fr->normal;
            }
        } else {
            throw FeatureError("'" + owner + "' (used by a profile) no longer exists");
        }
    }
    if (out.empty()) throw FeatureError("Select at least one profile");
    return out;
}

// Edge for a curve reference.
TopoDS_Shape resolveCurve(FeatureContext& ctx, const std::string& ref) {
    auto [owner, name] = splitRef(ref);
    if (const SketchObject* s = ctx.state().sketch(owner)) {
        auto it = s->shapes.edges.find(name);
        if (it == s->shapes.edges.end()) throw FeatureError("Curve " + name + " is missing in " + s->name);
        return it->second;
    }
    if (const kernel::Body* b = ctx.state().find(owner)) {
        TopoDS_Shape e = kernel::findByName(*b, name);
        if (e.IsNull() || e.ShapeType() != TopAbs_EDGE) throw FeatureError("Edge '" + name + "' no longer exists");
        return e;
    }
    throw FeatureError("'" + owner + "' (used by a curve reference) no longer exists");
}

std::vector<std::string> optionalStrings(FeatureContext& ctx, const std::string& key) {
    if (!ctx.has(key)) return {};
    return ctx.strings(key);
}

// Applies a tool body made by a feature: a new body, or combined with targets.
// Empty targets: join merges with bodies the tool touches, cut and intersect
// act on the bodies it overlaps.
void applyResult(FeatureContext& ctx, const kernel::Body& tool) {
    const std::string op = ctx.string("operation", "new");
    std::vector<std::string> targets = optionalStrings(ctx, "targets");
    ModelState& st = ctx.state();

    if (op == "new") {
        for (auto& b : kernel::separateSolids(tool, ctx.featureId())) st.add(b);
        return;
    }
    if (op != "join" && op != "cut" && op != "intersect") throw FeatureError("Unknown operation '" + op + "'");

    if (targets.empty()) {
        for (const auto& b : st.bodies) {
            const bool hit = op == "join" ? kernel::boxesOverlap(b, tool) && kernel::distance(b, tool) < 1e-6
                                          : kernel::interferes(b, tool);
            if (hit) targets.push_back(b.id);
        }
    }
    if (targets.empty()) {
        if (op == "join") {
            // Nothing to join: the result stands alone.
            for (auto& b : kernel::separateSolids(tool, ctx.featureId())) st.add(b);
            ctx.warn("The new solid touches no body, so it became a new body");
            return;
        }
        throw FeatureError(op == "cut" ? "The cut does not reach any body" : "The shape does not overlap any body");
    }
    for (const auto& id : targets)
        if (!st.find(id)) throw FeatureError("Target body '" + id + "' no longer exists");

    if (op == "join") {
        kernel::Body target = *st.find(targets.front());
        std::vector<kernel::Body> tools{tool};
        for (std::size_t i = 1; i < targets.size(); ++i) tools.push_back(*st.find(targets[i]));
        kernel::Body joined = kernel::boolean(kernel::BooleanOp::Join, target, tools, ctx.featureId());
        for (std::size_t i = 1; i < targets.size(); ++i) st.remove(targets[i]);
        auto pieces = kernel::separateSolids(joined, ctx.featureId());
        st.replace(pieces.front());
        for (std::size_t i = 1; i < pieces.size(); ++i) st.add(pieces[i]);
        return;
    }
    const auto bop = op == "cut" ? kernel::BooleanOp::Cut : kernel::BooleanOp::Intersect;
    int k = 0;
    for (const auto& id : targets) {
        kernel::Body result;
        try {
            result = kernel::boolean(bop, *st.find(id), {tool}, ctx.featureId());
        } catch (const kernel::KernelError&) {
            if (bop == kernel::BooleanOp::Cut) {
                // Everything was cut away.
                st.remove(id);
                continue;
            }
            throw;
        }
        auto pieces = kernel::separateSolids(result, ctx.featureId() + (k++ ? "." + std::to_string(k) : ""));
        st.replace(pieces.front());
        for (std::size_t i = 1; i < pieces.size(); ++i) st.add(pieces[i]);
    }
}

// ----- Primitives -----

class ConeFeature final : public FeatureType {
public:
    std::string type() const override { return "cone"; }
    std::string displayName() const override { return "Cone"; }
    void execute(FeatureContext& ctx) const override {
        ctx.state().add(kernel::makeCone(ctx.featureId(), ctx.point("center"), ctx.direction("axis", {0, 0, 1}),
                                         ctx.length("radius"), ctx.length("topRadius"), ctx.length("height")));
    }
};

class TorusFeature final : public FeatureType {
public:
    std::string type() const override { return "torus"; }
    std::string displayName() const override { return "Torus"; }
    void execute(FeatureContext& ctx) const override {
        ctx.state().add(kernel::makeTorus(ctx.featureId(), ctx.point("center"), ctx.direction("axis", {0, 0, 1}),
                                          ctx.length("radius"), ctx.length("tubeRadius")));
    }
};

// ----- Construction geometry -----

kernel::Frame offsetFrame(kernel::Frame f, double offset) {
    f.origin = add(f.origin, scale(f.normal, offset));
    return f;
}

// params: plane, offset, angle, hinge ("x" or "y" axis of the base plane),
//         position (0..1 along the curve when `plane` is a curve or an edge)
class PlaneFeature final : public FeatureType {
public:
    std::string type() const override { return "construction_plane"; }
    std::string displayName() const override { return "Plane"; }
    void execute(FeatureContext& ctx) const override {
        const std::string ref = ctx.string("plane", "XY");
        kernel::Frame f;
        const TopoDS_Shape sub = resolveSubShape(ref, ctx.state());
        if (!sub.IsNull() && sub.ShapeType() == TopAbs_EDGE) {
            auto fr = kernel::frameAcrossCurve(sub, ctx.has("position") ? ctx.number("position") : 0.0);
            if (!fr) throw FeatureError("Cannot place a plane across this curve");
            f = *fr;
        } else if (!sub.IsNull() && sub.ShapeType() == TopAbs_FACE && BRepAdaptor_Surface(TopoDS::Face(sub)).GetType() != GeomAbs_Plane) {
            // A round face: the plane of its circles, across its axis.
            auto fr = kernel::frameAcrossRoundFace(sub);
            if (!fr) throw FeatureError("This face is neither flat nor round: pick a flat face, a round face or an edge");
            f = *fr;
        } else {
            f = resolvePlane(ref, ctx.state());
        }
        const double angle = ctx.has("angle") ? ctx.angle("angle") : 0.0;
        if (std::abs(angle) > 1e-12) {
            const bool aboutY = ctx.string("hinge", "x") == "y";
            gp_Trsf r;
            r.SetRotation(gp_Ax1(pnt(f.origin), gdir(aboutY ? f.yDir : f.xDir)), angle);
            auto rot = [&](const Vec3& v) { return vec(gp_Vec(v.x, v.y, v.z).Transformed(r).XYZ()); };
            f.xDir = rot(f.xDir);
            f.yDir = rot(f.yDir);
            f.normal = rot(f.normal);
        }
        f = offsetFrame(f, ctx.length("offset", 0.0));
        ctx.state().planes.push_back({ctx.featureId(), ctx.record().name, f});
    }
};

// params: ref (axis reference, see resolveAxis), or two plane references
//         ref and ref2: the line where the planes meet
class AxisFeature final : public FeatureType {
public:
    std::string type() const override { return "construction_axis"; }
    std::string displayName() const override { return "Axis"; }
    void execute(FeatureContext& ctx) const override {
        const std::string ref = ctx.string("ref"), ref2 = ctx.string("ref2", "");
        if (ref.empty()) throw FeatureError("Select an edge, a round face or a sketch line");
        AxisObject a{ctx.featureId(), ctx.record().name, {}, {}};
        if (!ref2.empty()) {
            const kernel::Frame p = resolvePlane(ref, ctx.state()), q = resolvePlane(ref2, ctx.state());
            const gp_Vec n1(p.normal.x, p.normal.y, p.normal.z), n2(q.normal.x, q.normal.y, q.normal.z);
            gp_Vec d = n1.Crossed(n2);
            if (d.Magnitude() < 1e-9) throw FeatureError("The two planes are parallel");
            d.Normalize();
            // A point on both planes: solve along the direction perpendicular to d.
            const double h1 = n1.Dot(gp_Vec(p.origin.x, p.origin.y, p.origin.z));
            const double h2 = n2.Dot(gp_Vec(q.origin.x, q.origin.y, q.origin.z));
            const double k = n1.Dot(n2), det = 1 - k * k;
            const gp_Vec o = n1 * ((h1 - h2 * k) / det) + n2 * ((h2 - h1 * k) / det);
            a.origin = vec(o.XYZ());
            a.direction = vec(d.XYZ());
        } else {
            auto [o, d] = resolveAxis(ref, ctx.state());
            a.origin = o;
            a.direction = d;
        }
        ctx.state().axes.push_back(a);
    }
};

// params: ref (point reference, see resolvePoint) or, when it is empty,
//         position [x, y, z]; translate [dx, dy, dz] (optional) moves it from there
class PointFeature final : public FeatureType {
public:
    std::string type() const override { return "construction_point"; }
    std::string displayName() const override { return "Point"; }
    void execute(FeatureContext& ctx) const override {
        const std::string ref = ctx.string("ref", "");
        Vec3 p = ref.empty() ? ctx.point("position") : resolvePoint(ref, ctx.state());
        if (ctx.has("translate")) {
            const Vec3 t = ctx.point("translate");
            p = {p.x + t.x, p.y + t.y, p.z + t.z};
        }
        ctx.state().points.push_back({ctx.featureId(), ctx.record().name, p});
    }
};

// params: plane, offset, sketch { points, curves, constraints }
class SketchFeature final : public FeatureType {
public:
    std::string type() const override { return "sketch"; }
    std::string displayName() const override { return "Sketch"; }
    void execute(FeatureContext& ctx) const override {
        SketchObject s;
        s.id = ctx.featureId();
        s.name = ctx.record().name;
        // "aligned" (sketches made since the axes follow the world): x and y
        // turned to match the world instead of the face's own parametrisation.
        kernel::Frame plane = resolvePlane(ctx.string("plane", "XY"), ctx.state());
        if (ctx.flag("aligned")) plane = kernel::alignedFrame(plane);
        s.frame = offsetFrame(plane, ctx.length("offset", 0.0));
        try {
            s.sketch = sketch::Sketch::fromJson(ctx.record().params.value("sketch", core::Json::object()));
            sketch::evaluateDimensions(s.sketch, [&](const sketch::Constraint& k, std::string& err) {
                return ctx.evaluate(k.value, k.type == "angle" ? core::ValueKind::Angle : core::ValueKind::Length, err);
            });
            s.solve = sketch::solve(s.sketch);
        } catch (const std::runtime_error& e) {
            throw FeatureError(e.what());
        }
        if (!s.solve.converged)
            ctx.warn("Some constraints cannot be satisfied together (" + std::to_string(s.solve.failing.size()) +
                     "); check the dimensions");
        s.shapes = sketch::buildShapes(s.sketch, s.frame);
        // On a flat face of a body: the face cut by the curves gives profiles
        // too, so a hole drawn on the face can be left out of an extrusion.
        if (std::abs(ctx.length("offset", 0.0)) < 1e-9) {
            auto [owner, faceName] = splitRef(ctx.string("plane", "XY"));
            if (const kernel::Body* b = faceName.empty() ? nullptr : ctx.state().find(owner)) {
                try {
                    const kernel::Profile host = kernel::profileOfFace(*b, faceName);
                    sketch::addFaceRegions(s.shapes, s.frame, host.face, host.edgeSources);
                } catch (const std::exception&) {
                    // Not a flat face any more: the sketch keeps its own profiles.
                }
            }
        }
        ctx.state().sketches.push_back(std::move(s));
    }
};

// ----- Sweeps -----

// Extrude up to a face, or up to the first face of a body in the way.
kernel::Body extrudeToObject(FeatureContext& ctx, const std::vector<kernel::Profile>& profiles, const Vec3& normal) {
    const std::string ref = ctx.string("toObject", "");
    if (ref.empty()) throw FeatureError("Select the face or body to extrude up to");
    const auto c = kernel::pointOfShape(profiles.front().face);
    if (!c) throw FeatureError("The profile has no area");
    const Vec3 start = *c;
    TopoDS_Shape face;
    Vec3 dir = normal;
    auto [owner, name] = splitRef(ref);
    if (name.empty()) {
        const kernel::Body* b = ctx.state().find(owner);
        if (!b) throw FeatureError("Body '" + owner + "' no longer exists");
        face = kernel::firstFaceHit(b->shape, start, normal);
        if (face.IsNull()) {
            dir = neg(normal);
            face = kernel::firstFaceHit(b->shape, start, dir);
        }
        if (face.IsNull()) throw FeatureError("The body is not in front of or behind the profile");
    } else {
        face = resolveSubShape(ref, ctx.state());
        if (face.IsNull() || face.ShapeType() != TopAbs_FACE) throw FeatureError("Face '" + name + "' no longer exists");
        const auto fp = kernel::pointOfShape(face);
        if (fp && (fp->x - start.x) * normal.x + (fp->y - start.y) * normal.y + (fp->z - start.z) * normal.z < 0)
            dir = neg(normal);
    }
    return kernel::extrudeToFace(profiles, dir, face, ctx.featureId());
}

// params: profiles, distance, extent (one|symmetric|two|to), distance2, taper,
//         toObject (extent "to": "<bodyId>|<face>" or a body id),
//         operation (new|join|cut|intersect), targets
class ExtrudeFeature final : public FeatureType {
public:
    std::string type() const override { return "extrude"; }
    std::string displayName() const override { return "Extrude"; }
    void execute(FeatureContext& ctx) const override {
        Vec3 normal{0, 0, 1};
        auto profiles = resolveProfiles(ctx, "profiles", &normal);
        if (ctx.string("extent", "one") == "to") {
            applyResult(ctx, extrudeToObject(ctx, profiles, normal));
            return;
        }
        const double d = ctx.length("distance");
        const std::string extent = ctx.string("extent", "one");
        const double taper = ctx.has("taper") ? ctx.angle("taper") : 0.0;
        double fwd = d, back = 0;
        if (extent == "symmetric") fwd = back = std::abs(d) / 2;
        else if (extent == "two") back = ctx.length("distance2");
        Vec3 dir = normal;
        if (extent == "one" && d < 0) {
            dir = neg(normal);
            fwd = -d;
        }
        applyResult(ctx, kernel::extrude(profiles, dir, fwd, back, taper, ctx.featureId()));
    }
};

// params: profiles, axis, angle, operation, targets
class RevolveFeature final : public FeatureType {
public:
    std::string type() const override { return "revolve"; }
    std::string displayName() const override { return "Revolve"; }
    void execute(FeatureContext& ctx) const override {
        auto profiles = resolveProfiles(ctx, "profiles");
        auto [origin, dir] = resolveAxis(ctx.string("axis", "Y"), ctx.state());
        const double angle = ctx.has("angle") ? ctx.angle("angle") : 2 * std::numbers::pi;
        applyResult(ctx, kernel::revolve(profiles, origin, dir, angle, ctx.featureId()));
    }
};

// params: profiles, path (curve references), operation, targets
class SweepFeature final : public FeatureType {
public:
    std::string type() const override { return "sweep"; }
    std::string displayName() const override { return "Sweep"; }
    void execute(FeatureContext& ctx) const override {
        auto profiles = resolveProfiles(ctx, "profiles");
        std::vector<TopoDS_Shape> path;
        for (const auto& ref : ctx.strings("path")) path.push_back(resolveCurve(ctx, ref));
        applyResult(ctx, kernel::sweep(profiles, path, ctx.featureId()));
    }
};

// params: profiles (sections, in order), ruled, operation, targets
class LoftFeature final : public FeatureType {
public:
    std::string type() const override { return "loft"; }
    std::string displayName() const override { return "Loft"; }
    void execute(FeatureContext& ctx) const override {
        auto sections = resolveProfiles(ctx, "profiles");
        applyResult(ctx, kernel::loft(sections, ctx.flag("ruled"), ctx.featureId()));
    }
};

// ----- Body modifications -----

// params: body, faces (to open), thickness
class ShellFeature final : public FeatureType {
public:
    std::string type() const override { return "shell"; }
    std::string displayName() const override { return "Shell"; }
    void execute(FeatureContext& ctx) const override {
        const double t = ctx.length("thickness");
        const auto groups = ctx.refsByBody("faces");
        if (groups.empty()) throw FeatureError("Select the body or the faces to open");
        for (const auto& [id, names] : groups)
            ctx.state().replace(kernel::shell(*ctx.state().find(id), names, t, ctx.featureId()));
    }
};

// params: body, faces, pull [x,y,z], neutral [x,y,z], angle
class DraftFeature final : public FeatureType {
public:
    std::string type() const override { return "draft"; }
    std::string displayName() const override { return "Draft"; }
    void execute(FeatureContext& ctx) const override {
        const auto pull = ctx.direction("pull", {0, 0, 1});
        const auto neutral = ctx.point("neutral");
        const double a = ctx.angle("angle");
        for (const auto& [id, names] : ctx.refsByBody("faces")) {
            if (names.empty()) throw FeatureError("Select the faces to tilt");
            ctx.state().replace(kernel::draft(*ctx.state().find(id), names, pull, neutral, a, ctx.featureId()));
        }
    }
};

// params: body, faces, plane, offset
class SplitFaceFeature final : public FeatureType {
public:
    std::string type() const override { return "split_face"; }
    std::string displayName() const override { return "Split Face"; }
    void execute(FeatureContext& ctx) const override {
        const kernel::Frame f = offsetFrame(resolvePlane(ctx.string("plane", "XY"), ctx.state()), ctx.length("offset", 0.0));
        for (const auto& [id, names] : ctx.refsByBody("faces")) {
            if (names.empty()) throw FeatureError("Select the faces to split");
            ctx.state().replace(kernel::splitFaces(*ctx.state().find(id), names, f.origin, f.normal, ctx.featureId()));
        }
    }
};

// params: center, direction, diameter, depth, holeType (simple|counterbore|countersink),
//         cbDiameter, cbDepth, csDiameter, csAngle, targets
class HoleFeature final : public FeatureType {
public:
    std::string type() const override { return "hole"; }
    std::string displayName() const override { return "Hole"; }
    void execute(FeatureContext& ctx) const override {
        const std::string kind = ctx.string("holeType", "simple");
        double cbD = 0, cbDepth = 0, csD = 0, csA = 0;
        if (kind == "counterbore") cbD = ctx.length("cbDiameter"), cbDepth = ctx.length("cbDepth");
        else if (kind == "countersink") csD = ctx.length("csDiameter"), csA = ctx.angle("csAngle");
        const std::string at = ctx.string("centerRef", "");
        const Vec3 center = at.empty() ? ctx.point("center") : resolvePoint(at, ctx.state());
        kernel::Body tool = kernel::makeHoleTool(ctx.featureId(), center, ctx.direction("direction", {0, 0, -1}),
                                                 ctx.length("diameter"), ctx.length("depth"), cbD, cbDepth, csD, csA);
        applyResult(ctx, tool);
    }
};

gp_Trsf moveTransform(FeatureContext& ctx) {
    gp_Trsf rot;
    const double angle = ctx.has("angle") ? ctx.angle("angle") : 0.0;
    if (std::abs(angle) > 1e-12)
        rot.SetRotation(gp_Ax1(pnt(ctx.point("pivot")), gdir(ctx.direction("axis", {0, 0, 1}))), angle);
    gp_Trsf tr;
    const Vec3 t = ctx.point("translate");
    tr.SetTranslation(gp_Vec(t.x, t.y, t.z));
    return tr * rot;  // rotate first, then move
}

std::vector<kernel::Body> selectedBodies(FeatureContext& ctx) {
    std::vector<kernel::Body> out;
    for (const auto& id : ctx.bodyIds("bodies")) {
        const kernel::Body* b = ctx.state().find(id);
        if (!b) throw FeatureError("Body '" + id + "' no longer exists");
        out.push_back(*b);
    }
    if (out.empty()) throw FeatureError("Select the bodies");
    return out;
}

// Adds transformed copies, or joins them with their originals.
void addCopies(FeatureContext& ctx, const std::vector<kernel::Body>& originals,
               const std::vector<gp_Trsf>& transforms, bool join) {
    ModelState& st = ctx.state();
    int n = 0;
    for (const auto& orig : originals) {
        std::vector<kernel::Body> copies;
        for (const auto& t : transforms) {
            kernel::Body c = kernel::transformed(orig, t);
            c.id = ctx.featureId() + ".b" + std::to_string(++n);
            c.name.clear();
            copies.push_back(std::move(c));
        }
        if (join) {
            kernel::Body joined = kernel::boolean(kernel::BooleanOp::Join, orig, copies, ctx.featureId());
            auto pieces = kernel::separateSolids(joined, ctx.featureId() + ".j" + std::to_string(n));
            st.replace(pieces.front());
            for (std::size_t i = 1; i < pieces.size(); ++i) st.add(pieces[i]);
        } else {
            for (auto& c : copies) st.add(c);
        }
    }
}

// Takes a sketch along with the body made from it.
void moveSketch(SketchObject& s, const gp_Trsf& t) {
    const TopLoc_Location at(t);  // one for all: edges stay the same objects as in their faces
    auto move = [&](TopoDS_Shape& shape) {
        if (!shape.IsNull()) shape = shape.Moved(at);
    };
    auto turned = [&](const Vec3& v) {
        const gp_Vec r = gp_Vec(v.x, v.y, v.z).Transformed(t);
        return Vec3{r.X(), r.Y(), r.Z()};
    };
    const gp_Pnt o = pnt(s.frame.origin).Transformed(t);
    s.frame.origin = {o.X(), o.Y(), o.Z()};
    s.frame.normal = turned(s.frame.normal), s.frame.xDir = turned(s.frame.xDir), s.frame.yDir = turned(s.frame.yDir);
    for (auto& [id, edge] : s.shapes.edges) move(edge);
    move(s.shapes.curves), move(s.shapes.construction), move(s.shapes.points);
    for (auto& p : s.shapes.profiles) {
        p.face = TopoDS::Face(p.face.Moved(at));
        for (auto& [edge, source] : p.edgeSources) move(edge);
    }
}

// params: bodies, translate [x,y,z], pivot [x,y,z], axis [x,y,z], angle, copy,
//         sketches (ids of the sketches that go along; not with copy)
class MoveFeature final : public FeatureType {
public:
    std::string type() const override { return "move"; }
    std::string displayName() const override { return "Move"; }
    void execute(FeatureContext& ctx) const override {
        const gp_Trsf t = moveTransform(ctx);
        auto bodies = selectedBodies(ctx);
        if (ctx.flag("copy")) {
            addCopies(ctx, bodies, {t}, false);
            return;
        }
        for (const auto& b : bodies) ctx.state().replace(kernel::transformed(b, t));
        if (!ctx.has("sketches")) return;
        const auto ids = ctx.strings("sketches");
        for (auto& s : ctx.state().sketches)  // one that was deleted since is not missed
            if (std::find(ids.begin(), ids.end(), s.id) != ids.end()) moveSketch(s, t);
    }
};

// params: bodies, plane, join
class MirrorFeature final : public FeatureType {
public:
    std::string type() const override { return "mirror"; }
    std::string displayName() const override { return "Mirror"; }
    void execute(FeatureContext& ctx) const override {
        const kernel::Frame f = resolvePlane(ctx.string("plane", "YZ"), ctx.state());
        gp_Trsf m;
        m.SetMirror(gp_Ax2(pnt(f.origin), gdir(f.normal)));
        addCopies(ctx, selectedBodies(ctx), {m}, ctx.flag("join"));
    }
};

// params: bodies, direction, count, spacing, direction2, count2, spacing2, join
class RectPatternFeature final : public FeatureType {
public:
    std::string type() const override { return "pattern_rect"; }
    std::string displayName() const override { return "Rectangular Pattern"; }
    void execute(FeatureContext& ctx) const override {
        const int n1 = static_cast<int>(std::lround(ctx.number("count")));
        const int n2 = ctx.has("count2") ? static_cast<int>(std::lround(ctx.number("count2"))) : 1;
        if (n1 < 1 || n2 < 1 || n1 * n2 > 1000) throw FeatureError("Counts must be between 1 and 1000 copies");
        if (n1 * n2 < 2) throw FeatureError("A pattern needs at least two instances");
        const gp_Vec d1(gdir(ctx.direction("direction", {1, 0, 0})));
        const gp_Vec d2(gdir(ctx.direction("direction2", {0, 1, 0})));
        const double s1 = ctx.length("spacing"), s2 = ctx.length("spacing2", 0.0);
        std::vector<gp_Trsf> ts;
        for (int j = 0; j < n2; ++j)
            for (int i = 0; i < n1; ++i) {
                if (i == 0 && j == 0) continue;
                gp_Trsf t;
                t.SetTranslation(d1 * (s1 * i) + d2 * (s2 * j));
                ts.push_back(t);
            }
        addCopies(ctx, selectedBodies(ctx), ts, ctx.flag("join"));
    }
};

// params: bodies, axis, count, angle (total), join
class CircularPatternFeature final : public FeatureType {
public:
    std::string type() const override { return "pattern_circ"; }
    std::string displayName() const override { return "Circular Pattern"; }
    void execute(FeatureContext& ctx) const override {
        const int n = static_cast<int>(std::lround(ctx.number("count")));
        if (n < 2 || n > 1000) throw FeatureError("Count must be between 2 and 1000");
        auto [o, d] = resolveAxis(ctx.string("axis", "Z"), ctx.state());
        const double total = ctx.has("angle") ? ctx.angle("angle") : 2 * std::numbers::pi;
        const bool full = std::abs(std::abs(total) - 2 * std::numbers::pi) < 1e-9;
        const double step = full ? total / n : total / (n - 1);
        std::vector<gp_Trsf> ts;
        for (int i = 1; i < n; ++i) {
            gp_Trsf t;
            t.SetRotation(gp_Ax1(pnt(o), gdir(d)), step * i);
            ts.push_back(t);
        }
        addCopies(ctx, selectedBodies(ctx), ts, ctx.flag("join"));
    }
};

// params: bodies -- takes bodies out of the model from this point on.
class RemoveFeature final : public FeatureType {
public:
    std::string type() const override { return "remove"; }
    std::string displayName() const override { return "Remove"; }
    void execute(FeatureContext& ctx) const override {
        const auto ids = ctx.bodyIds("bodies");
        if (ids.empty()) throw FeatureError("Select the bodies to remove");
        for (const auto& id : ids) {
            if (!ctx.state().find(id)) throw FeatureError("Body '" + id + "' no longer exists");
            ctx.state().remove(id);
        }
    }
};

// params: name, brep (OCCT BREP text) -- bodies brought in by importers
class ImportFeature final : public FeatureType {
public:
    std::string type() const override { return "import"; }
    std::string displayName() const override { return "Import"; }
    void execute(FeatureContext& ctx) const override {
        kernel::Body named = kernel::adoptShape(ctx.featureId(), kernel::fromBrep(ctx.string("brep")));
        named.name = ctx.string("name", "");
        for (auto& piece : kernel::separateSolids(named, ctx.featureId())) ctx.state().add(piece);
    }
};

}  // namespace

TopoDS_Shape resolveSubShape(const std::string& ref, const ModelState& state) {
    auto [owner, name] = splitRef(ref);
    if (name.empty()) return {};
    if (const SketchObject* s = state.sketch(owner)) {
        auto it = s->shapes.edges.find(name);
        return it == s->shapes.edges.end() ? TopoDS_Shape() : it->second;
    }
    if (const kernel::Body* b = state.find(owner)) return kernel::findByName(*b, name);
    return {};
}

std::pair<Vec3, Vec3> resolveAxis(const std::string& ref, const ModelState& state) {
    if (ref == "X") return {{0, 0, 0}, {1, 0, 0}};
    if (ref == "Y") return {{0, 0, 0}, {0, 1, 0}};
    if (ref == "Z") return {{0, 0, 0}, {0, 0, 1}};
    if (const AxisObject* a = state.axis(ref)) return {a->origin, a->direction};
    auto [owner, name] = splitRef(ref);
    if (const SketchObject* s = state.sketch(owner)) {
        const sketch::Curve* c = s->sketch.curve(name);
        if (!c || c->type != sketch::CurveType::Line) throw FeatureError("The axis must be a straight line");
        const sketch::Point* a = s->sketch.point(c->a);
        const sketch::Point* b = s->sketch.point(c->b);
        const Vec3 pa = sketch::toWorld(s->frame, a->x, a->y), pb = sketch::toWorld(s->frame, b->x, b->y);
        return {pa, {pb.x - pa.x, pb.y - pa.y, pb.z - pa.z}};
    }
    if (state.find(owner)) {
        auto axis = kernel::axisOfShape(resolveSubShape(ref, state));
        if (!axis) throw FeatureError("The axis must be a straight or circular edge, or a round face");
        return *axis;
    }
    throw FeatureError("Axis '" + ref + "' not found");
}

Vec3 resolvePoint(const std::string& ref, const ModelState& state) {
    if (const PointObject* p = state.point(ref)) return p->position;
    auto pt = kernel::pointOfShape(resolveSubShape(ref, state));
    if (!pt) throw FeatureError("Point '" + ref + "' not found");
    return *pt;
}

kernel::Frame resolvePlane(const std::string& ref, const ModelState& state) {
    kernel::Frame f;
    if (ref == "XY" || ref.empty()) return f;
    if (ref == "XZ") {  // front: looking along +Y
        f.xDir = {1, 0, 0};
        f.yDir = {0, 0, 1};
        f.normal = {0, -1, 0};
        return f;
    }
    if (ref == "YZ") {  // right: looking along -X
        f.xDir = {0, 1, 0};
        f.yDir = {0, 0, 1};
        f.normal = {1, 0, 0};
        return f;
    }
    if (const PlaneObject* p = state.plane(ref)) return p->frame;
    auto [owner, name] = splitRef(ref);
    if (const kernel::Body* b = state.find(owner); b && !name.empty()) {
        auto fr = kernel::planeOfFace(*b, name);
        if (!fr) throw FeatureError("Face '" + name + "' is not flat, so it cannot hold a plane");
        return *fr;
    }
    throw FeatureError("Plane '" + ref + "' not found");
}

void registerSolidFeatures(FeatureRegistry& r) {
    r.add(std::make_unique<ConeFeature>());
    r.add(std::make_unique<TorusFeature>());
    r.add(std::make_unique<PlaneFeature>());
    r.add(std::make_unique<AxisFeature>());
    r.add(std::make_unique<RemoveFeature>());
    r.add(std::make_unique<PointFeature>());
    r.add(std::make_unique<SketchFeature>());
    r.add(std::make_unique<ExtrudeFeature>());
    r.add(std::make_unique<RevolveFeature>());
    r.add(std::make_unique<SweepFeature>());
    r.add(std::make_unique<LoftFeature>());
    r.add(std::make_unique<ShellFeature>());
    r.add(std::make_unique<DraftFeature>());
    r.add(std::make_unique<SplitFaceFeature>());
    r.add(std::make_unique<HoleFeature>());
    r.add(std::make_unique<MoveFeature>());
    r.add(std::make_unique<MirrorFeature>());
    r.add(std::make_unique<RectPatternFeature>());
    r.add(std::make_unique<CircularPatternFeature>());
    r.add(std::make_unique<ImportFeature>());
}

}  // namespace modeler::features
