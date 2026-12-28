// Cantilever snap fit: a tapered beam standing on a face with a hook at its
// end, and optionally the matching catch pocket cut into the mating body.
//
// params: face, position, rotation (the hook points along the face x axis
//         turned by `rotation`), length, width, thickness (at the root),
//         tipThickness, hookDepth, insertionAngle (lead-in face against the
//         beam axis), retentionAngle (catch face against the beam axis;
//         90 deg = permanent, smaller = can be pulled apart), catchBody
//         (optional body id), clearance
// SPDX-License-Identifier: MIT
#include "joints_internal.h"

#include "describe.h"
#include "modeler/features/fit.h"
#include "modeler/generators/joints.h"
#include "support.h"

#include <gp_Ax1.hxx>

#include <cmath>

namespace modeler::generators {

namespace {

using namespace support;
using features::FeatureContext;
using features::FeatureError;

struct Hook {
    double t, tTip, length, width, depth, insertion, retention;
    double catchZ = 0;  // z of the retention face at the beam front
    double frontAtCatch = 0, tipX = 0;
};

// Outline in the (x, z) plane, x across the beam (back face at -t/2).
std::vector<gp_Pnt2d> hookOutline(Hook& h) {
    const double rise = h.depth / std::tan(h.insertion);
    const double undercut = h.depth / std::tan(h.retention);  // 0 at 90 deg
    const double land = 0.2 + 0.25 * h.depth;
    h.catchZ = h.length - rise - land - undercut;
    if (h.catchZ < 0.4 * h.length)
        throw FeatureError("The hook takes more than 60% of the beam: make the beam longer, the hook shallower or "
                           "the insertion angle steeper");
    const double back = -h.t / 2;
    h.frontAtCatch = back + h.tTip;
    h.tipX = h.frontAtCatch + h.depth;
    return {{back, 0},
            {h.t / 2, 0},
            {h.frontAtCatch, h.catchZ},
            {h.tipX, h.catchZ + undercut},
            {h.tipX, h.length - rise},
            {h.frontAtCatch, h.length},
            {back, h.length}};
}

class SnapFitFeature final : public features::FeatureType {
public:
    std::string type() const override { return "snap_fit"; }
    std::string displayName() const override { return "Snap Fit"; }
    void execute(FeatureContext& ctx) const override {
        const Placement place = placeOnFace(ctx);
        Hook h;
        h.length = lengthIn(ctx, "length", 12, 2, 200, "Beam length");
        h.width = lengthIn(ctx, "width", 6, 0.8, 200, "Beam width");
        h.t = lengthIn(ctx, "thickness", 2, 0.4, 30, "Root thickness");
        h.tTip = lengthIn(ctx, "tipThickness", 0.6 * h.t, 0.3, h.t, "Tip thickness");
        h.depth = lengthIn(ctx, "hookDepth", 1.2, 0.1, 20, "Hook depth");
        h.insertion = angleIn(ctx, "insertionAngle", 30, 10, 80, "Insertion angle");
        h.retention = angleIn(ctx, "retentionAngle", 90, 30, 90, "Retention angle");
        const double c = features::fitClearance(ctx);
        const std::string fid = ctx.featureId();

        // Beam with the hook: the outline in XY extruded along z, then stood up
        // so that the outline lies in the XZ plane and the width runs along y.
        const auto outline = hookOutline(h);
        TopoDS_Shape beam = prismZ(polygonFace(outline), h.width);
        gp_Trsf up, centre;
        up.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)), kPi / 2);  // (x, y, z) -> (x, -z, y)
        centre.SetTranslation(gp_Vec(0, h.width / 2, 0));
        beam = moved(beam, centre * up);

        const double tipZ = h.length;
        auto role = [&](const TopoDS_Face& f) -> std::string {
            const gp_Vec n = localNormal(f);
            if (std::abs(n.Y()) > 0.99) return "snap.side";
            if (n.Z() < -0.99) return faceInfo(f).center.Z() < 1e-6 ? "snap.root" : "snap.catch";
            if (n.Z() > 0.99) return faceInfo(f).center.Z() > tipZ - 1e-6 ? "snap.top" : "snap.catch";
            if (n.X() < -0.99) return "snap.back";
            if (n.X() > 0.99) return "snap.land";
            if (n.X() > 0 && n.Z() > 0) return faceInfo(f).center.Z() > h.catchZ ? "snap.lead" : "snap.front";
            if (n.X() > 0 && n.Z() < 0) return "snap.catch";
            return "snap.front";
        };
        const gp_Trsf world = toWorld(place.frame);
        kernel::Body tool = placedBody(fid, "", beam, world, fid, role);

        const double allowed = snapHookDeflection(h.catchZ, h.t, 0.025);
        if (h.depth > allowed)
            ctx.warn("The hook needs " + mm(h.depth) + " mm of bend, but a beam this size bends only about " +
                     mm(allowed) + " mm before it may break: make it longer or thinner, or the hook shallower");

        // Catch pocket in the mating body: the hook head with clearance all round.
        const std::string catchId = ctx.string("catchBody", "");
        if (!catchId.empty()) {
            if (catchId == place.bodyId) throw FeatureError("The catch must be cut into another body");
            if (!ctx.state().find(catchId)) throw FeatureError("Catch body '" + catchId + "' no longer exists");
            TopoDS_Shape pocket = box(h.frontAtCatch - c, -h.width / 2 - c, h.catchZ - c, h.tipX + c, h.width / 2 + c,
                                      h.length + c);
            kernel::Body catchTool = placedBody(fid, "", pocket, world, fid, rolesInFrame(Frame{}, "catch"));
            cutFrom(ctx, catchId, catchTool);
        }
        joinInto(ctx, place.bodyId, tool);
    }
};

}  // namespace

std::unique_ptr<features::FeatureType> makeSnapFitFeature() { return std::make_unique<SnapFitFeature>(); }

features::CommandDescriptor snapFitCommand() {
    using namespace describe;
    features::CommandDescriptor d;
    d.id = "joints.snap_fit";
    d.name = "Snap Fit";
    d.description = "A flexible hook that clicks into a catch. Optionally cuts the catch pocket into the mating part.";
    d.group = "Joints";
    d.featureType = "snap_fit";
    d.icon = icon(
        R"(<path class="left" d="M31 30L56 30L56 52L31 52Z"/>)"
        R"(<path class="left" d="M4 50L60 50L60 60L4 60Z"/>)"
        R"(<path class="accent-left" d="M12 50V8L19 4L38 18V25H23V50Z"/>)");
    d.inputs = placement();
    d.inputs.push_back(length("length", "Length", 12, 2, 200, "Beam length from the face to the tip of the hook."));
    d.inputs.push_back(length("width", "Width", 6, 0.8, 200, "Beam width."));
    d.inputs.push_back(length("thickness", "Thickness", 2, 0.4, 30, "Beam thickness at the root."));
    d.inputs.push_back(length("tipThickness", "Tip thickness", 1.2, 0.3, 30,
                              "Beam thickness under the hook; a taper spreads the strain along the beam."));
    d.inputs.push_back(length("hookDepth", "Hook depth", 1.2, 0.1, 20, "How far the hook sticks out of the beam."));
    d.inputs.push_back(angle("insertionAngle", "Insertion angle", 30, 10, 80,
                             "Lead-in slope against the beam; smaller pushes in more easily."));
    d.inputs.push_back(angle("retentionAngle", "Retention angle", 90, 30, 90,
                             "90 deg holds for good; smaller lets the parts be pulled apart."));
    d.inputs.push_back(pick("catchBody", "Catch body", features::InputKind::Body, true,
                            "Mating part: the pocket for the hook is cut into it."));
    d.inputs.push_back(clearance());
    d.arrows = {arrow("length"), arrow("hookDepth", "face-center:face", "x")};
    return d;
}

}  // namespace modeler::generators
