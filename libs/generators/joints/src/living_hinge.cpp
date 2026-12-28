// Living hinge: a thin flexible section that bends many times.
//
//   mode "cut"  - a band across a plate along a line through `position`
//                 (the line runs along the face x axis turned by `rotation`)
//                 is thinned to `thickness` from the picked face, and/or
//                 slotted with staggered relief slots.
//   mode "join" - two separate plates are joined by a thin strip flush with
//                 the picked face; the line runs along the gap between them.
//
// Styles: "thin" (a groove with rounded corners leaving `thickness`),
// "slots" (staggered through slots, the lattice pattern), "thin_slots"
// (both: slots through the thinned band).
//
// params: mode, face, body2 (join), position, rotation (cut), style, width
//         (band width across the line; join: overlap onto each plate),
//         length (along the line, default the whole face), thickness,
//         slotWidth, slotLength, bridge, slotPitch, margin
// SPDX-License-Identifier: MIT
#include "joints_internal.h"

#include "describe.h"
#include "support.h"

#include <BRepExtrema_DistShapeShape.hxx>

#include <algorithm>
#include <cmath>

namespace modeler::generators {

namespace {

using namespace support;
using features::FeatureContext;
using features::FeatureError;

// Groove along x over [x0, x1], width w across y, from z = -depth up past the face.
TopoDS_Shape groove(double x0, double x1, double w, double depth) {
    const double r = std::min({w / 4, depth / 2, 1.5});
    const double top = 2.0;  // above the face
    // The (y, z) outline lies in the XY plane of the wire; basis() stands it up.
    TopoDS_Wire outline = roundedRectWire(w, depth + top, r, 0, 0, (top - depth) / 2);
    TopoDS_Shape s = prismZ(faceOf(outline), x1 - x0);
    gp_Trsf toX = basis(gp_Dir(0, 1, 0), gp_Dir(0, 0, 1));  // (u, v, w) -> (w, u, v)
    gp_Trsf shift;
    shift.SetTranslation(gp_Vec(x0, 0, 0));
    return moved(s, shift * toX);
}

struct SlotPattern {
    double width, length, bridge, pitch;
};

// Staggered slots along x in rows across y in [y0, y1], clipped to [x0, x1],
// from z0 to z1.
std::vector<TopoDS_Shape> slots(const SlotPattern& p, double x0, double x1, double y0, double y1, double z0,
                                double z1) {
    std::vector<TopoDS_Shape> out;
    const double period = p.length + p.bridge;
    int row = 0;
    for (double y = y0 + p.width / 2; y <= y1 - p.width / 2 + 1e-9; y += p.pitch, ++row) {
        const double shift = (row % 2) ? period / 2 : 0.0;
        const double centre = (x0 + x1) / 2;
        // Slots placed symmetrically about the middle of the band.
        const double start = centre - shift - period * std::ceil((centre - x0) / period + 1);
        for (double a = start; a < x1; a += period) {
            const double s0 = std::max(a, x0), s1 = std::min(a + p.length, x1);
            if (s1 - s0 < 1.5 * p.width) continue;
            TopoDS_Wire w = roundedRectWire(s1 - s0, p.width, p.width / 2 - 1e-4, z0, (s0 + s1) / 2, y);
            out.push_back(prismZ(faceOf(w), z1 - z0));
        }
    }
    return out;
}

class LivingHingeFeature final : public features::FeatureType {
public:
    std::string type() const override { return "living_hinge"; }
    std::string displayName() const override { return "Living Hinge"; }
    void execute(FeatureContext& ctx) const override {
        const std::string mode = choiceIn(ctx, "mode", "cut", {"cut", "join"}, "Mode");
        const std::string style = choiceIn(ctx, "style", mode == "join" ? "thin" : "thin_slots",
                                           {"thin", "slots", "thin_slots"}, "Style");
        const double th = lengthIn(ctx, "thickness", 0.6, 0.2, 5, "Hinge thickness");
        SlotPattern pat;
        pat.width = lengthIn(ctx, "slotWidth", 1.0, 0.3, 10, "Slot width");
        pat.length = lengthIn(ctx, "slotLength", 12, 2, 500, "Slot length");
        pat.bridge = lengthIn(ctx, "bridge", 3, 0.5, 100, "Bridge length");
        pat.pitch = lengthIn(ctx, "slotPitch", 2 * pat.width + 0.8, pat.width + 0.3, 50, "Slot pitch");
        const double margin = lengthIn(ctx, "margin", 2, 0, 100, "Margin");
        if (th < 0.4) ctx.warn("A hinge thinner than two layers (about 0.4 mm) tears easily");
        mode == "join" ? join(ctx, style, th, pat, margin) : cutInto(ctx, style, th, pat, margin);
    }

private:
    static void cutInto(FeatureContext& ctx, const std::string& style, double th, const SlotPattern& pat,
                        double margin) {
        const Placement place = placeOnFace(ctx);
        const kernel::Body& body = *ctx.state().find(place.bodyId);
        const double w = lengthIn(ctx, "width", 8, 0.5, 500, "Band width");
        const auto [lo, hi] = localBounds(body.shape, place.frame);
        double x0 = lo.X(), x1 = hi.X();
        if (ctx.has("length")) {
            const double len = lengthIn(ctx, "length", 0, 1, 5000, "Band length");
            x0 = -len / 2;
            x1 = len / 2;
        }
        const Vec3 inside = fromLocal(place.frame, {0, 0, -1e-4});
        const double t = thicknessAlong(body.shape, inside, {-place.frame.normal.x, -place.frame.normal.y,
                                                              -place.frame.normal.z});
        if (t <= 0) throw FeatureError("The hinge position is not over the part");
        if (th >= t - 0.05 && style != "slots")
            throw FeatureError("The part is only " + mm(t) + " mm thick there: make the hinge thinner than that");
        const std::string fid = ctx.featureId();
        std::vector<TopoDS_Shape> tools;
        const double slotBottom = -t - 1;  // slots go right through
        if (style != "slots") tools.push_back(groove(x0 - 1, x1 + 1, w, t - th));
        if (style != "thin") {
            auto s = slots(pat, x0 + margin, x1 - margin, -w / 2, w / 2, slotBottom, 1.0);
            if (s.empty()) throw FeatureError("No slot fits: make the band wider or longer, or the slots shorter");
            if (s.size() > 400) ctx.warn("The hinge has " + std::to_string(s.size()) + " slots; recompute will be slow");
            tools.insert(tools.end(), s.begin(), s.end());
        }
        auto role = [&](const TopoDS_Face& f) {
            const FaceInfo info = faceInfo(f);
            if (info.planar && info.normal.Z() > 0.99 && info.center.Z() < 0) return std::string("hinge.floor");
            if (!info.planar && info.center.Z() < -(t - th) + 0.5 && style != "slots" &&
                std::abs(info.center.Y()) > w / 2 - 2)
                return std::string("hinge.round");
            return std::string(info.planar && std::abs(info.normal.Y()) > 0.99 && std::abs(info.center.Y()) > w / 2 - 1e-6
                                   ? "hinge.wall"
                                   : "hinge.slot");
        };
        cutFrom(ctx, place.bodyId, placedBody(fid, "", fuse(tools, "Living hinge"), toWorld(place.frame), fid, role));
    }

    static void join(FeatureContext& ctx, const std::string& style, double th, const SlotPattern& pat, double margin) {
        Placement place = placeOnFace(ctx);
        const std::string otherId = ctx.string("body2", "");
        if (otherId.empty()) throw FeatureError("Pick the second plate");
        if (otherId == place.bodyId) throw FeatureError("The second plate must be another body");
        const kernel::Body* other = ctx.state().find(otherId);
        if (!other) throw FeatureError("Body '" + otherId + "' no longer exists");
        const kernel::Body& body = *ctx.state().find(place.bodyId);

        // The gap: closest points of the two plates.
        BRepExtrema_DistShapeShape dist(body.shape, other->shape);
        if (!dist.IsDone() || dist.NbSolution() < 1) throw FeatureError("Cannot measure the gap between the plates");
        const double gap = dist.Value();
        if (gap < 1e-4) throw FeatureError("The plates touch: leave a gap for the hinge to bend in");
        if (gap > 100) throw FeatureError("The plates are " + mm(gap) + " mm apart: move them closer");
        const gp_Pnt p1 = dist.PointOnShape1(1), p2 = dist.PointOnShape2(1);
        Frame f = place.frame;
        const Vec3 n = f.normal;
        Vec3 across{p2.X() - p1.X(), p2.Y() - p1.Y(), p2.Z() - p1.Z()};
        const double along = across.x * n.x + across.y * n.y + across.z * n.z;
        across = {across.x - n.x * along, across.y - n.y * along, across.z - n.z * along};
        const double len = std::sqrt(across.x * across.x + across.y * across.y + across.z * across.z);
        if (len < 1e-6) throw FeatureError("The plates must lie side by side, in the plane of the picked face");
        f.yDir = {across.x / len, across.y / len, across.z / len};
        f.xDir = {f.yDir.y * n.z - f.yDir.z * n.y, f.yDir.z * n.x - f.yDir.x * n.z, f.yDir.x * n.y - f.yDir.y * n.x};
        if (!ctx.has("position")) {
            const Vec3 mid{(p1.X() + p2.X()) / 2, (p1.Y() + p2.Y()) / 2, (p1.Z() + p2.Z()) / 2};
            const Vec3 l = toLocal(place.frame, mid);
            f.origin = fromLocal(place.frame, {l.x, l.y, 0});
        }

        const double overlap = lengthIn(ctx, "width", 4, 0.5, 500, "Overlap");
        const auto [lo1, hi1] = localBounds(body.shape, f);
        const auto [lo2, hi2] = localBounds(other->shape, f);
        double x0 = std::max(lo1.X(), lo2.X()), x1 = std::min(hi1.X(), hi2.X());
        if (ctx.has("length")) {
            const double l = lengthIn(ctx, "length", 0, 1, 5000, "Hinge length");
            x0 = -l / 2;
            x1 = l / 2;
        }
        if (x1 - x0 < 1) throw FeatureError("The plates do not face each other along the gap");
        const double half = gap / 2 + overlap;
        const std::string fid = ctx.featureId();
        const gp_Trsf world = toWorld(f);
        TopoDS_Shape strip = box(x0, -half, -th, x1, half, 0);
        kernel::Body stripBody = placedBody(fid, "", strip, world, fid, [](const TopoDS_Face& face) {
            const gp_Vec nn = localNormal(face);
            if (nn.Z() < -0.99) return std::string("hinge.under");
            if (nn.Z() > 0.99) return std::string("hinge.top");
            return std::string("hinge.side");
        });
        if (kernel::distance(stripBody, body) > 1e-6 || kernel::distance(stripBody, *other) > 1e-6)
            throw FeatureError("The hinge strip does not reach both plates: pick the face both plates share");

        const kernel::Body second = *other;
        joinInto(ctx, place.bodyId, stripBody);
        kernel::Body joined = kernel::boolean(kernel::BooleanOp::Join, *ctx.state().find(place.bodyId), {second}, fid);
        ctx.state().remove(second.id);
        ctx.state().replace(joined);

        if (style != "thin") {
            auto s = slots(pat, x0 + margin, x1 - margin, -gap / 2, gap / 2, -th - 1, 1);
            if (s.empty()) throw FeatureError("No slot fits in the gap: widen the gap or narrow the slots");
            cutFrom(ctx, place.bodyId,
                    placedBody(fid, "", fuse(s, "Living hinge"), world, fid,
                               [](const TopoDS_Face&) { return std::string("hinge.slot"); }));
        }
    }
};

}  // namespace

std::unique_ptr<features::FeatureType> makeLivingHingeFeature() { return std::make_unique<LivingHingeFeature>(); }

features::CommandDescriptor livingHingeCommand() {
    using namespace describe;
    features::CommandDescriptor d;
    d.id = "joints.living_hinge";
    d.name = "Living Hinge";
    d.description = "A thin, flexible band that bends many times: cut into a plate, or joining two plates.";
    d.group = "Joints";
    d.featureType = "living_hinge";
    d.icon = icon(
        R"(<path class="accent-line" d="M24 50C40 50 40 46 46 34" stroke-width="7"/>)"
        R"(<path class="left" d="M3 38L27 38L27 54L3 54Z"/>)"
        R"(<path class="top" d="M3 38L9 31L31 31L27 38Z"/>)"
        R"(<path class="left" d="M38 33L50 6L63 12L51 39Z"/>)");
    d.inputs.push_back(choice("mode", "Mode", "cut", {{"cut", "Cut into a plate"}, {"join", "Join two plates"}},
                              "Thin a band of one plate, or bridge the gap between two plates."));
    d.inputs.push_back(pick("face", "Face", features::InputKind::Face, false,
                            "Flat face of the plate; the hinge is flush with it."));
    d.inputs.push_back(pick("position", "Position", features::InputKind::Point, true,
                            "Point on the hinge line; the face centre (or the middle of the gap) when empty."));
    d.inputs.push_back(visibleWhen(angle("rotation", "Rotation", 0, -360, 360, "Turns the hinge line on the face."),
                                   "mode", "cut"));
    d.inputs.push_back(visibleWhen(pick("body2", "Second plate", features::InputKind::Body, false,
                                        "The plate on the other side of the gap."),
                                   "mode", "join"));
    d.inputs.push_back(choice("style", "Style", "thin_slots",
                              {{"thin", "Thin band"}, {"slots", "Relief slots"}, {"thin_slots", "Thin band with slots"}},
                              "How the hinge is made flexible."));
    d.inputs.push_back(length("thickness", "Thickness", 0.6, 0.2, 5,
                              "Hinge thickness; keep at least two layers (0.4 mm at 0.2 mm layers), printed flat."));
    d.inputs.push_back(length("width", "Width", 8, 0.5, 500,
                              "Band width across the line (join: how far the strip overlaps each plate)."));
    CommandInput len = length("length", "Length", 40, 1, 5000, "Length along the line; the whole part when empty.");
    len.defaultValue = nullptr;
    len.optional = true;
    d.inputs.push_back(len);
    d.inputs.push_back(length("slotWidth", "Slot width", 1, 0.3, 10, "Width of each relief slot."));
    d.inputs.push_back(length("slotLength", "Slot length", 12, 2, 500, "Length of each relief slot."));
    d.inputs.push_back(length("bridge", "Bridge", 3, 0.5, 100, "Material left between slots in a row."));
    d.inputs.push_back(length("slotPitch", "Slot pitch", 2.8, 0.6, 50, "Distance between rows of slots."));
    d.inputs.push_back(length("margin", "Margin", 2, 0, 100, "Solid edge left at both ends of the line."));
    d.arrows = {arrow("width", "face-center:face", "y"), arrow("thickness", "face-center:face", "normal")};
    return d;
}

}  // namespace modeler::generators
