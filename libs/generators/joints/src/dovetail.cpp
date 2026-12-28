// Dovetail joint: a rail whose sides flare outwards, sliding into a matching
// groove. Two modes:
//   pair  - the rail stands on a picked face of one body; the groove (rail
//           grown by the clearance) is cut into `targetBody`, which should sit
//           where it will be assembled.
//   split - the body is split by a plane into two parts; the rail runs right
//           across the cut on the first part and the second part gets the
//           groove, so they slide together.
//
// params: mode ("pair" | "split"), face, position, rotation (rail runs along
//         the face y axis turned by `rotation`), targetBody (pair), body +
//         plane + offset (split), length (pair; split rails run through),
//         width (at the root), height, angle (flare of each side), taper
//         (narrowing along the rail, deg; 0 = parallel), clearance
// SPDX-License-Identifier: MIT
#include "joints_internal.h"

#include "describe.h"
#include "modeler/features/fit.h"
#include "support.h"

#include <algorithm>
#include <cmath>

namespace modeler::generators {

namespace {

using namespace support;
using features::FeatureContext;
using features::FeatureError;

struct Rail {
    double rootWidth, height, flare, taper, length;
};

// Rail along local y from -length/2 to +length/2, standing on z = 0, grown by
// `grow` on every side except the root (which goes `grow` below z = 0 too).
TopoDS_Shape railSolid(const Rail& r, double grow, double extraLength) {
    const double z0 = grow > 0 ? -grow : 0.0, z1 = r.height + grow;
    // A grown flank stays parallel to the original: push it out by `grow` along its normal.
    const double flareShift = grow / std::cos(r.flare);  // horizontal shift of the flank
    const double halfRootG = r.rootWidth / 2 + flareShift + (z0 - 0) * std::tan(r.flare);
    const double halfTopG = r.rootWidth / 2 + flareShift + z1 * std::tan(r.flare);
    const double y0 = -r.length / 2 - extraLength, y1 = r.length / 2 + extraLength;
    // Taper: both flanks move inwards by the same amount along y, so the sides stay flat.
    const double shrink0 = (y0 + r.length / 2) * std::tan(r.taper), shrink1 = (y1 + r.length / 2) * std::tan(r.taper);
    if (halfRootG - shrink1 <= 0.05) throw FeatureError("The taper closes the rail: lower the taper or shorten it");
    const std::vector<gp_Pnt> p = {
        {-(halfRootG - shrink0), y0, z0}, {halfRootG - shrink0, y0, z0}, {halfTopG - shrink0, y0, z1},
        {-(halfTopG - shrink0), y0, z1},  {-(halfRootG - shrink1), y1, z0}, {halfRootG - shrink1, y1, z0},
        {halfTopG - shrink1, y1, z1},     {-(halfTopG - shrink1), y1, z1}};
    return polyhedron(p, {{0, 1, 2, 3}, {4, 7, 6, 5}, {0, 4, 5, 1}, {3, 2, 6, 7}, {0, 3, 7, 4}, {1, 5, 6, 2}});
}

std::string railRole(const TopoDS_Face& f, const std::string& prefix) {
    const gp_Vec n = localNormal(f);
    if (n.Z() > 0.99) return prefix + ".top";
    if (n.Z() < -0.99) return prefix + ".root";
    if (std::abs(n.Y()) > 0.9) return prefix + ".end";
    return prefix + ".flank";
}

Rail readRail(FeatureContext& ctx, bool needLength) {
    Rail r;
    r.rootWidth = lengthIn(ctx, "width", 8, 1, 200, "Rail width");
    r.height = lengthIn(ctx, "height", 4, 0.5, 100, "Rail height");
    r.flare = angleIn(ctx, "angle", 15, 5, 35, "Dovetail angle");
    r.taper = angleIn(ctx, "taper", 0, 0, 5, "Taper");
    r.length = needLength ? lengthIn(ctx, "length", 30, 2, 2000, "Rail length") : 0.0;
    return r;
}

class DovetailFeature final : public features::FeatureType {
public:
    std::string type() const override { return "dovetail"; }
    std::string displayName() const override { return "Dovetail"; }
    void execute(FeatureContext& ctx) const override {
        const std::string mode = choiceIn(ctx, "mode", "pair", {"pair", "split"}, "Mode");
        mode == "split" ? split(ctx) : pair(ctx);
    }

private:
    static void pair(FeatureContext& ctx) {
        const Placement place = placeOnFace(ctx);
        const Rail r = readRail(ctx, true);
        const double c = features::fitClearance(ctx);
        const std::string fid = ctx.featureId();
        const gp_Trsf world = toWorld(place.frame);

        const std::string target = ctx.string("targetBody", "");
        if (!target.empty()) {
            if (target == place.bodyId) throw FeatureError("The groove must be cut into another body");
            if (!ctx.state().find(target)) throw FeatureError("Body '" + target + "' no longer exists");
            // The groove runs a little past both rail ends so its ends stay open.
            const TopoDS_Shape groove = railSolid(r, c, c);
            cutFrom(ctx, target, placedBody(fid, "", groove, world, fid,
                                            [](const TopoDS_Face& f) { return railRole(f, "groove"); }));
        }
        joinInto(ctx, place.bodyId,
                 placedBody(fid, "", railSolid(r, 0, 0), world, fid,
                            [](const TopoDS_Face& f) { return railRole(f, "rail"); }));
    }

    static void split(FeatureContext& ctx) {
        const std::string bodyId = ctx.string("body", "");
        const kernel::Body* original = ctx.state().find(bodyId);
        if (!original) throw FeatureError(bodyId.empty() ? "Pick the body to split" : "Body '" + bodyId + "' no longer exists");
        const kernel::Body body = *original;
        Frame plane = kernel::alignedFrame(features::resolvePlane(ctx.string("plane", "XY"), ctx.state()));
        plane = offsetFrame(plane, ctx.length("offset", 0.0));
        // Centre the rail on the body unless a position is given.
        const auto [lo, hi] = kernel::boundingBox(body);
        const Vec3 centre = ctx.has("position")
                                ? ctx.point("position")
                                : Vec3{(lo.x + hi.x) / 2, (lo.y + hi.y) / 2, (lo.z + hi.z) / 2};
        const Vec3 local = toLocal(plane, centre);
        plane.origin = fromLocal(plane, {local.x, local.y, 0});
        if (ctx.has("rotation")) plane = rotatedAboutNormal(plane, ctx.angle("rotation"));

        Rail r = readRail(ctx, false);
        const double diag = std::sqrt((hi.x - lo.x) * (hi.x - lo.x) + (hi.y - lo.y) * (hi.y - lo.y) +
                                      (hi.z - lo.z) * (hi.z - lo.z));
        r.length = 2 * diag + 2;
        r.taper = 0;  // a rail through the whole part slides on straight
        const double c = features::fitClearance(ctx);
        const std::string fid = ctx.featureId();
        const gp_Trsf world = toWorld(plane);

        auto pieces = kernel::splitByPlane(body, plane.origin, plane.normal, fid);
        if (pieces.size() != 2)
            throw FeatureError(pieces.size() < 2 ? "The plane does not cross the body"
                                                 : "The plane cuts the body into more than two parts");
        // The rail sits on the first part's cut face and reaches into the
        // second part, but only where the body was.
        kernel::Body railTool =
            placedBody(fid, "", railSolid(r, 0, 0), world, fid, [](const TopoDS_Face& f) { return railRole(f, "rail"); });
        TopoDS_Shape railInside = common(railTool.shape, body.shape, "Dovetail rail");
        if (volumeOf(railInside) < 1e-6) throw FeatureError("The rail misses the body: move it onto the cut");
        kernel::Body grooveTool = placedBody(fid, "", railSolid(r, c, 0), world, fid,
                                             [](const TopoDS_Face& f) { return railRole(f, "groove"); });

        const double tipH = thicknessAlong(pieces[1].shape, plane.origin, plane.normal);
        if (tipH > 0 && tipH < r.height + c + 0.4)
            ctx.warn("The second part is only " + mm(tipH) + " mm thick at the rail: the groove nearly breaks through");

        ctx.state().replace(pieces[0]);
        kernel::Body second = pieces[1];
        second.name = body.name + " (2)";
        ctx.state().add(second);
        // Rail faces keep their names through the common: name the trimmed rail by its own roles.
        kernel::Body railBody = namedBody(fid, "", railInside, fid, [&](const TopoDS_Face& f) {
            const FaceInfo info = faceInfo(f);
            if (!info.planar) return std::string("rail.flank");
            const double nz = info.normal.X() * plane.normal.x + info.normal.Y() * plane.normal.y +
                              info.normal.Z() * plane.normal.z;
            if (nz > 0.99) return std::string("rail.top");
            if (nz < -0.99) return std::string("rail.root");
            const double ny = info.normal.X() * plane.yDir.x + info.normal.Y() * plane.yDir.y +
                              info.normal.Z() * plane.yDir.z;
            return std::string(std::abs(ny) > 0.9 ? "rail.end" : "rail.flank");
        });
        joinInto(ctx, pieces[0].id, railBody);
        cutFrom(ctx, second.id, grooveTool);
    }
};

}  // namespace

std::unique_ptr<features::FeatureType> makeDovetailFeature() { return std::make_unique<DovetailFeature>(); }

features::CommandDescriptor dovetailCommand() {
    using namespace describe;
    features::CommandDescriptor d;
    d.id = "joints.dovetail";
    d.name = "Dovetail";
    d.description = "A flared rail and a matching groove with clearance, or a part split in two that slides together.";
    d.group = "Joints";
    d.featureType = "dovetail";
    d.icon = icon(
        R"(<path class="top" d="M6 5H58V30H42L48 12H16L22 30H6Z"/>)"
        R"(<path class="accent-left" d="M26 40L20 17H44L38 40Z"/>)"
        R"(<rect class="left" x="6" y="40" width="52" height="19"/>)");
    d.inputs.push_back(choice("mode", "Mode", "pair",
                              {{"pair", "Rail and groove"}, {"split", "Split a part"}},
                              "Join two parts, or split one part into two that slide together."));
    for (auto in : placement(true)) d.inputs.push_back(visibleWhen(in, "mode", "pair"));
    d.inputs.push_back(visibleWhen(pick("targetBody", "Groove body", features::InputKind::Body, true,
                                        "The groove is cut into this part."),
                                   "mode", "pair"));
    d.inputs.push_back(
        visibleWhen(pick("body", "Body", features::InputKind::Body, false, "The part to split."), "mode", "split"));
    d.inputs.push_back(visibleWhen(pick("plane", "Split plane", features::InputKind::Plane, false,
                                        "Plane or flat face the part is split along."),
                                   "mode", "split"));
    d.inputs.push_back(visibleWhen(length("offset", "Offset", 0, -1000, 1000, "Moves the split plane along its normal."),
                                   "mode", "split"));
    d.inputs.push_back(visibleWhen(length("length", "Length", 30, 2, 2000, "Rail length."), "mode", "pair"));
    d.inputs.push_back(length("width", "Width", 8, 1, 200, "Rail width at its root."));
    d.inputs.push_back(length("height", "Height", 4, 0.5, 100, "Rail height."));
    d.inputs.push_back(angle("angle", "Angle", 15, 5, 35, "How much each side flares outwards."));
    d.inputs.push_back(visibleWhen(angle("taper", "Taper", 0, 0, 5, "Narrows the rail along its length so it wedges tight."),
                                   "mode", "pair"));
    d.inputs.push_back(clearance());
    d.arrows = {arrow("height"), arrow("length", "face-center:face", "y")};
    return d;
}

}  // namespace modeler::generators
