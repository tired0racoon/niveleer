// The `thread` feature: printable ISO metric threads.
//
// Modes:
//   external  on a picked cylindrical face of a shaft: the shaft is turned down
//             to the thread's crest and a helical groove is cut;
//   internal  in a picked cylindrical hole: the bore is opened to the thread's
//             minor diameter and a helical ridge is cut into the wall;
//   tapped    a threaded hole at a point of a planar face, with a depth;
//   rod       a threaded rod: standalone, or a stud joined to a picked face;
//   bolt      a standalone bolt with a hex or socket head, standing on its head.
//
// The fit clearance shrinks external threads and grows internal ones on every
// radius. A 45 degree lead-in chamfer is cut at open ends.
// SPDX-License-Identifier: MIT
#include "hole_features.h"
#include "modeler/generators/fasteners.h"
#include "placement.h"
#include "thread_geometry.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepTools.hxx>
#include <Standard_Failure.hxx>
#include <TopoDS.hxx>
#include <gp_Cylinder.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

namespace modeler::generators::detail {

namespace {

using features::FeatureContext;
using features::FeatureError;

struct ThreadSpec {
    MetricSize size;
    double pitch = 0;
    bool leftHand = false;
    bool chamfer = true;
    double clearance = 0;
};

std::string fmtNum(const std::string& fmt, double a, double b = 0) {
    char buf[200];
    std::snprintf(buf, sizeof buf, fmt.c_str(), a, b);
    return buf;
}

// Size, pitch and options; `autoDiameter` picks the size when size is "auto".
ThreadSpec readSpec(FeatureContext& ctx, double autoDiameter = 0, bool internal = false) {
    ThreadSpec t;
    std::string name = ctx.string("size", "M8");
    if (name == "auto" && autoDiameter <= 0) name = "M8";  // nothing to match: a common size
    if (name == "auto") {
        // External: the nominal diameter closest to the shaft. Internal: the
        // tap drill (d - P) closest to the hole.
        double best = 1e9;
        for (const auto& s : metricSizes()) {
            const double ref = internal ? s.diameter - s.coarsePitch : s.diameter;
            if (std::abs(ref - autoDiameter) < best) {
                best = std::abs(ref - autoDiameter);
                name = s.name;
            }
        }
    }
    auto s = findMetricSize(name);
    if (!s) throw FeatureError("Unknown thread size '" + name + "' (use M2 to M20 or auto)");
    t.size = *s;
    const std::string series = ctx.string("series", "coarse");
    if (series == "coarse") t.pitch = s->coarsePitch;
    else if (series == "fine") t.pitch = s->finePitch;
    else throw FeatureError("Unknown pitch series '" + series + "' (use coarse or fine)");
    if (ctx.has("pitch")) {
        t.pitch = ctx.length("pitch");
        if (t.pitch < 0.2 || t.pitch > s->diameter / 2)
            throw FeatureError(fmtNum("The pitch must be between 0.2 and %g mm for this size", s->diameter / 2));
    }
    const std::string hand = ctx.string("hand", "right");
    if (hand != "right" && hand != "left") throw FeatureError("Unknown hand '" + hand + "' (use right or left)");
    t.leftHand = hand == "left";
    t.chamfer = ctx.flag("chamfer", true);
    t.clearance = clearance(ctx);
    return t;
}

// Names the faces of a thread groove or ridge sweep.
FaceRole sweepRoles(const gp_Ax3& frame, double midRadius) {
    return [=](const TopoDS_Face& f) -> std::string {
        try {
            BRepAdaptor_Surface s(f);
            if (s.GetType() == GeomAbs_Plane) return "threadEnd";
            double u0, u1, v0, v1;
            BRepTools::UVBounds(f, u0, u1, v0, v1);
            BRepGProp_Face prop(f);
            gp_Pnt p;
            gp_Vec n;
            prop.Normal((u0 + u1) / 2, (v0 + v1) / 2, p, n);
            if (n.Magnitude() < 1e-12) return "flank";
            n.Normalize();
            const double axial = std::abs(n.Dot(gp_Vec(frame.Direction())));
            if (axial > 0.25) return "flank";
            const gp_XYZ l = toLocal(frame, p);
            return std::hypot(l.X(), l.Y()) < midRadius ? "threadInner" : "threadOuter";
        } catch (const Standard_Failure&) {
            return "flank";
        }
    };
}

// Adds the pieces of a thread groove or ridge to the tools.
void addGroove(std::vector<kernel::Body>& tools, const FeatureContext& ctx, const HelixSweep& sweep,
               const std::string& suffix) {
    const auto pieces = sweepThread(sweep);
    const FaceRole roles = sweepRoles(sweep.frame, (sweep.innerRadius + sweep.outerRadius) / 2);
    for (std::size_t i = 0; i < pieces.size(); ++i)
        tools.push_back(namedBody(ctx.featureId() + suffix + std::to_string(i + 1), ctx.featureId(), pieces[i], roles));
}

// Removes everything outside a 45 degree cone that starts at radius r0 on the
// plane z = zEnd and widens towards -dir (dir = +1: the cone narrows towards
// +z, for an end at the top of an external thread).
kernel::Body externalChamfer(const FeatureContext& ctx, const gp_Ax3& frame, double r0, double outer, double zEnd,
                             int dir, const std::string& suffix) {
    // In coordinates s measured from the end into the material (s = 0 at the end).
    const double sLow = -std::min(1.0, r0 * 0.9);
    const double sHigh = outer + 2 - r0;
    auto z = [&](double s) { return zEnd - dir * s; };
    const TopoDS_Shape shape =
        revolvePolygon(frame, {{r0 + sLow, z(sLow)}, {outer + 2, z(sLow)}, {outer + 2, z(sHigh)}});
    return namedBody(ctx.featureId() + suffix, ctx.featureId(), shape,
                     [](const TopoDS_Face&) { return std::string("chamfer"); });
}

// Removes everything inside a 45 degree cone of radius r0 at z = zEnd that
// narrows into the material (a countersink at a hole entry).
kernel::Body internalChamfer(const FeatureContext& ctx, const gp_Ax3& frame, double r0, double zEnd, int dir,
                             const std::string& suffix) {
    auto z = [&](double s) { return zEnd - dir * s; };
    const TopoDS_Shape shape = revolvePolygon(frame, {{0, z(-1)}, {r0 + 1, z(-1)}, {0, z(r0)}});
    return namedBody(ctx.featureId() + suffix, ctx.featureId(), shape,
                     [](const TopoDS_Face&) { return std::string("chamfer"); });
}

kernel::Body ringBody(const FeatureContext& ctx, const gp_Ax3& frame, double r0, double r1, double z0, double z1,
                      const std::string& suffix, const std::string& role) {
    const TopoDS_Shape shape = revolvePolygon(frame, {{r0, z0}, {r1, z0}, {r1, z1}, {r0, z1}});
    return namedBody(ctx.featureId() + suffix, ctx.featureId(), shape, [=](const TopoDS_Face& f) {
        const FaceInfo info = faceInfo(f, frame);
        if (info.kind != FaceInfo::Kind::Cylinder) return std::string("ringEnd");
        // The cylinder that stays in the body: the inner one of a ring, the outer one of a core.
        if (r0 < 1e-9) return role;
        return std::abs(info.radius - r0) < std::abs(info.radius - r1) ? role : std::string("ringOuter");
    });
}

// ----- A cylindrical face of a body -----

struct CylinderPick {
    std::string bodyId;
    gp_Ax1 axis;  // the cylinder axis
    double radius = 0;
    double v0 = 0, v1 = 0;  // extent along the axis
    bool shaft = true;      // material inside (a shaft) or outside (a hole)
    bool free0 = false, free1 = false;  // nothing beyond the end at v0 / v1
};

CylinderPick pickCylinder(FeatureContext& ctx) {
    const std::string ref = ctx.string("face");
    if (ref.empty()) throw FeatureError("Pick a cylindrical face for the thread");
    const auto bar = ref.find('|');
    if (bar == std::string::npos || bar == 0) throw FeatureError("Face reference '" + ref + "' is malformed");
    CylinderPick p;
    p.bodyId = ctx.string("body", ref.substr(0, bar));
    if (p.bodyId != ref.substr(0, bar)) throw FeatureError("The picked face does not belong to the target body");
    const kernel::Body* body = ctx.state().find(p.bodyId);
    if (!body) throw FeatureError("Body '" + p.bodyId + "' no longer exists");
    const TopoDS_Shape shape = kernel::findByName(*body, ref.substr(bar + 1));
    if (shape.IsNull() || shape.ShapeType() != TopAbs_FACE)
        throw FeatureError("Face '" + ref.substr(bar + 1) + "' no longer exists on " + body->name);
    const TopoDS_Face face = TopoDS::Face(shape);
    try {
        BRepAdaptor_Surface s(face);
        if (s.GetType() != GeomAbs_Cylinder) throw FeatureError("Pick a cylindrical face for the thread");
        const gp_Cylinder cyl = s.Cylinder();
        p.axis = cyl.Axis();
        p.radius = cyl.Radius();
        double u0, u1;
        BRepTools::UVBounds(face, u0, u1, p.v0, p.v1);
        // Which side the material is on: the face normal against the radial direction.
        BRepGProp_Face prop(face);
        gp_Pnt pt;
        gp_Vec n;
        prop.Normal((u0 + u1) / 2, (p.v0 + p.v1) / 2, pt, n);
        const gp_XYZ onAxis = p.axis.Location().XYZ() +
                              p.axis.Direction().XYZ() * (pt.XYZ() - p.axis.Location().XYZ()).Dot(p.axis.Direction().XYZ());
        p.shaft = n.XYZ().Dot(pt.XYZ() - onAxis) > 0;
        // Open ends: just beyond each end, at half the radius, is outside the body.
        BRepClass3d_SolidClassifier cls(body->shape);
        auto beyond = [&](double v, double sign) {
            const gp_Dir& d = p.axis.Direction();
            gp_Dir radial = std::abs(d.X()) < 0.9 ? gp_Dir(gp_Vec(d) ^ gp_Vec(1, 0, 0)) : gp_Dir(gp_Vec(d) ^ gp_Vec(0, 1, 0));
            const gp_Pnt q(p.axis.Location().XYZ() + d.XYZ() * (v + sign * 0.05) + radial.XYZ() * (p.radius * 0.5));
            cls.Perform(q, 1e-6);
            return cls.State() == TopAbs_OUT;
        };
        p.free0 = beyond(p.v0, -1);
        p.free1 = beyond(p.v1, +1);
    } catch (const Standard_Failure& e) {
        throw FeatureError(std::string("Could not read the picked face: ") + e.what());
    }
    if (p.v1 - p.v0 < 1e-6) throw FeatureError("The picked face has no length");
    return p;
}

// Frame at the start end of the thread, Z running along the face.
gp_Ax3 cylinderFrame(const CylinderPick& p, bool startAtV1) {
    const gp_Dir d = p.axis.Direction();
    const gp_Pnt o(p.axis.Location().XYZ() + d.XYZ() * (startAtV1 ? p.v1 : p.v0));
    const gp_Dir z = startAtV1 ? d.Reversed() : d;
    return makeFrame({o.X(), o.Y(), o.Z()}, {z.X(), z.Y(), z.Z()});
}

// ----- The feature -----

class ThreadFeature final : public features::FeatureType {
public:
    std::string type() const override { return "thread"; }
    std::string displayName() const override { return "Thread"; }
    void execute(FeatureContext& ctx) const override {
        const std::string mode = ctx.string("mode", "external");
        if (mode == "external" || mode == "internal") onCylinder(ctx, mode == "internal");
        else if (mode == "tapped") tapped(ctx);
        else if (mode == "rod") rod(ctx);
        else if (mode == "bolt") bolt(ctx);
        else throw FeatureError("Unknown thread mode '" + mode + "' (use external, internal, tapped, rod or bolt)");
    }

private:
    static void onCylinder(FeatureContext& ctx, bool internal) {
        const CylinderPick pick = pickCylinder(ctx);
        if (internal && pick.shaft) throw FeatureError("The picked face is a shaft; use an external thread");
        if (!internal && !pick.shaft) throw FeatureError("The picked face is a hole; use an internal thread");
        const ThreadSpec t = readSpec(ctx, pick.radius * 2, internal);
        const double P = t.pitch, h = threadDepth(P);

        // Start at an open end (the top one when both are open); `reverse` flips.
        bool atV1 = pick.free1 || !pick.free0;
        if (ctx.flag("reverse", false)) atV1 = !atV1;
        const bool startFree = atV1 ? pick.free1 : pick.free0;
        const bool otherFree = atV1 ? pick.free0 : pick.free1;
        const double faceLength = pick.v1 - pick.v0;
        const double length = ctx.has("length") ? ctx.length("length") : faceLength;
        if (length <= P / 2) throw FeatureError(fmtNum("The thread length must be more than half a pitch (%g mm)", P / 2));
        if (length > faceLength + 1e-6)
            throw FeatureError(fmtNum("The thread is longer than the face (%g mm > %g mm)", length, faceLength));
        const bool full = length >= faceLength - 1e-6;
        const bool endFree = full && otherFree;
        const gp_Ax3 frame = cylinderFrame(pick, atV1);
        const double R = pick.radius;

        std::vector<kernel::Body> tools;
        const double zA = startFree ? -P : 0.0;           // groove start, past an open end
        const double zB = endFree ? length + P : length;  // groove end
        if (!internal) {
            const ThreadRadii r = externalThreadRadii(t.size.diameter, P, t.clearance);
            if (R < r.root + 0.25 * h)
                throw FeatureError(fmtNum("The shaft is too thin for " + t.size.name + ": it needs at least %.2f mm", 2 * (r.root + 0.25 * h)));
            if (R > t.size.diameter / 2 + 0.5)
                ctx.warn(fmtNum("The shaft is turned down from %.2f mm to the thread diameter %.2f mm", 2 * R, 2 * r.crest));
            if (R > r.crest + 1e-6)
                tools.push_back(ringBody(ctx, frame, r.crest, R + 1, startFree ? -1 : 0, endFree ? length + 1 : length, ".ring", "crest"));
            addGroove(tools, ctx, externalGroove(frame, P, std::min(R, r.crest), r.root, zA, zB, t.leftHand), ".groove");
            if (t.chamfer && startFree) tools.push_back(externalChamfer(ctx, frame, r.root - 0.1 * h, R, 0, -1, ".chamfer1"));
            if (t.chamfer && endFree) tools.push_back(externalChamfer(ctx, frame, r.root - 0.1 * h, R, length, 1, ".chamfer2"));
        } else {
            const ThreadRadii r = internalThreadRadii(t.size.diameter, P, t.clearance);
            if (R > r.root - 0.25 * h)
                throw FeatureError(fmtNum("The hole is too wide for " + t.size.name + ": it must be under %.2f mm", 2 * (r.root - 0.25 * h)));
            if (R < r.crest - 1e-6)
                tools.push_back(ringBody(ctx, frame, 0, r.crest, startFree ? -1 : 0, endFree ? length + 1 : length, ".bore", "bore"));
            addGroove(tools, ctx, internalRidge(frame, P, std::max(R, r.crest), r.root, zA, zB, t.leftHand), ".ridge");
            if (t.chamfer && startFree) tools.push_back(internalChamfer(ctx, frame, r.root + 0.1 * h, 0, -1, ".chamfer1"));
            if (t.chamfer && endFree) tools.push_back(internalChamfer(ctx, frame, r.root + 0.1 * h, length, 1, ".chamfer2"));
        }
        cutBody(ctx, pick.bodyId, tools);
    }

    static void tapped(FeatureContext& ctx) {
        const FacePlacement at = facePlacement(ctx);
        const ThreadSpec t = readSpec(ctx);
        const double P = t.pitch, h = threadDepth(P);
        const ThreadRadii r = internalThreadRadii(t.size.diameter, P, t.clearance);
        const kernel::Body& body = *ctx.state().find(at.bodyId);
        double depth = ctx.has("depth") ? ctx.length("depth") : 2 * t.size.diameter;
        if (depth < 0) throw FeatureError("The depth cannot be negative");
        const bool through = depth <= 1e-9;
        if (through) depth = throughLength(body, at.frame);
        if (depth < P) throw FeatureError(fmtNum("The tapped hole must be at least one pitch deep (%g mm)", P));

        std::vector<kernel::Body> tools;
        tools.push_back(ringBody(ctx, at.frame, 0, r.crest, -0.5, depth, ".bore", "bore"));
        addGroove(tools, ctx, internalRidge(at.frame, P, r.crest, r.root, -P, through ? depth + P : depth, t.leftHand), ".ridge");
        if (t.chamfer) tools.push_back(internalChamfer(ctx, at.frame, r.root + 0.1 * h, 0, -1, ".chamfer1"));
        cutBody(ctx, at.bodyId, tools);
    }

    // Frame of a standalone part: on a picked face (Z out of it), else at
    // `position` with Z up.
    static gp_Ax3 partFrame(FeatureContext& ctx, std::string* joinTo) {
        if (ctx.has("face") && !ctx.string("face").empty()) {
            const FacePlacement at = facePlacement(ctx);
            if (joinTo) *joinTo = at.bodyId;
            // Out of the face; built anew so the frame stays right-handed (the
            // hand of the helix depends on it).
            return gp_Ax3(at.frame.Location(), at.frame.Direction().Reversed(), at.frame.XDirection());
        }
        const kernel::Vec3 p = ctx.point("position", {0, 0, 0});
        gp_Ax3 f = makeFrame(p, ctx.direction("axis", {0, 0, 1}));
        const double rotation = ctx.has("rotation") ? ctx.angle("rotation") : 0.0;
        return rotated(f, rotation);
    }

    // A threaded shank from z0 to z0 + length (threaded over the last
    // `threadLength`), as a body with named faces.
    static kernel::Body shank(FeatureContext& ctx, const gp_Ax3& frame, const ThreadSpec& t, double z0, double length,
                              double threadLength, bool chamferBase) {
        const double P = t.pitch, h = threadDepth(P);
        const ThreadRadii r = externalThreadRadii(t.size.diameter, P, t.clearance);
        const double z1 = z0 + length;
        const TopoDS_Shape cyl = revolvePolygon(frame, {{0, z0}, {r.crest, z0}, {r.crest, z1}, {0, z1}});
        kernel::Body rod = namedBody(ctx.featureId(), ctx.featureId(), cyl, [&](const TopoDS_Face& f) {
            const FaceInfo info = faceInfo(f, frame);
            if (info.kind == FaceInfo::Kind::Cylinder) return std::string("crest");
            return std::string(info.z > (z0 + z1) / 2 ? "tip" : "base");
        });
        std::vector<kernel::Body> tools;
        const bool fullThread = threadLength >= length - 1e-6;
        const double zA = fullThread ? z0 - P : z1 - threadLength;
        addGroove(tools, ctx, externalGroove(frame, P, r.crest, r.root, zA, z1 + P, t.leftHand), ".groove");
        if (t.chamfer) tools.push_back(externalChamfer(ctx, frame, r.root - 0.1 * h, r.crest, z1, 1, ".chamfer1"));
        if (t.chamfer && chamferBase && fullThread)
            tools.push_back(externalChamfer(ctx, frame, r.root - 0.1 * h, r.crest, z0, -1, ".chamfer2"));
        try {
            return robustCut(rod, tools, ctx.featureId());
        } catch (const kernel::KernelError& e) {
            throw FeatureError(std::string("Could not cut the thread: ") + e.what());
        }
    }

    static void rod(FeatureContext& ctx) {
        const ThreadSpec t = readSpec(ctx);
        std::string joinTo;
        const gp_Ax3 frame = partFrame(ctx, &joinTo);
        const double length = lengthIn(ctx, "length", 20, t.pitch, 1000, "The rod length");
        kernel::Body body = shank(ctx, frame, t, 0, length, length, joinTo.empty());
        addOrJoin(ctx, body, joinTo);
    }

    static void bolt(FeatureContext& ctx) {
        const ThreadSpec t = readSpec(ctx);
        const gp_Ax3 frame = partFrame(ctx, nullptr);
        const MetricSize& m = t.size;
        const std::string head = ctx.string("head", "hex");
        const double length = lengthIn(ctx, "length", 20, t.pitch * 2, 1000, "The bolt length");
        const double threadLength = lengthIn(ctx, "threadLength", length, t.pitch, length, "The thread length");

        // The head stands on the face (z = 0 .. k); the shank goes on from it.
        double k = 0;
        TopoDS_Shape headShape;
        if (head == "hex") {
            k = m.hexHeadHeight;
            headShape = polygonPrism(frame, hexagon(m.nutAcrossFlats), 0, k);
        } else if (head == "socket") {
            k = m.socketHeadHeight;
            headShape = revolvePolygon(frame, {{0, 0}, {m.socketHeadDiameter / 2, 0}, {m.socketHeadDiameter / 2, k}, {0, k}});
        } else {
            throw FeatureError("Unknown head '" + head + "' (use hex or socket)");
        }
        kernel::Body headBody = namedBody(ctx.featureId() + ".head", ctx.featureId(), headShape, [&](const TopoDS_Face& f) {
            const FaceInfo info = faceInfo(f, frame);
            if (info.kind == FaceInfo::Kind::Plane && std::abs(info.normal.Z()) > 0.5)
                return std::string(info.z < k / 2 ? "headTop" : "headSeat");
            return std::string("headSide");
        });
        kernel::Body shankBody = shank(ctx, frame, t, k, length, threadLength, false);
        kernel::Body bolt;
        try {
            bolt = kernel::boolean(kernel::BooleanOp::Join, shankBody, {headBody}, ctx.featureId());
            if (head == "socket") {
                // Hex socket for the key, opening at the top of the head; it is a
                // hole for a metal key, so it grows by the clearance.
                const double s = m.socketKey + 2 * t.clearance;
                const TopoDS_Shape socket = polygonPrism(frame, hexagon(s), -0.5, m.socketDepth + 0.5);
                bolt = kernel::boolean(kernel::BooleanOp::Cut, bolt,
                                       {namedBody(ctx.featureId() + ".socket", ctx.featureId(), socket,
                                                  [](const TopoDS_Face&) { return std::string("socket"); })},
                                       ctx.featureId());
            }
        } catch (const kernel::KernelError& e) {
            throw FeatureError(std::string("Could not build the bolt: ") + e.what());
        }
        bolt.id = ctx.featureId();
        bolt.name.clear();
        addOrJoin(ctx, bolt, {});
    }
};

}  // namespace

void registerThreadFeature(features::FeatureRegistry& registry) { registry.add(std::make_unique<ThreadFeature>()); }

}  // namespace modeler::generators::detail
