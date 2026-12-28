// Parametric box with a lid, as two bodies ("Box" and "Lid").
//
// Lid types:
//   lip   - a plate with a lip that fits inside the walls (friction fit)
//   snap  - the lip carries two ribs that click into grooves in the walls
//   slide - a plate sliding in grooves cut into three walls; the fourth (+x)
//           wall is cut down so the lid can slide in
//
// params: face (optional: the box stands on it), position, rotation, width,
//         depth, height, wall, floor, cornerRadius, lidType, lidThickness,
//         lipHeight, lidPlacement ("beside": upside down next to the box,
//         ready to print; "assembled": in place, with the clearance as the
//         gap), clearance
// SPDX-License-Identifier: MIT
#include "shapes_internal.h"

#include "describe.h"
#include "modeler/features/fit.h"
#include "support.h"

#include <gp_Ax1.hxx>

#include <algorithm>
#include <cmath>

namespace modeler::generators {

namespace {

using namespace support;
using features::FeatureContext;
using features::FeatureError;

TopoDS_Shape roundedBlock(double w, double d, double r, double z0, double z1) {
    return prismZ(faceOf(roundedRectWire(w, d, r, z0)), z1 - z0);
}

class BoxWithLidFeature final : public features::FeatureType {
public:
    std::string type() const override { return "box_with_lid"; }
    std::string displayName() const override { return "Box with Lid"; }
    void execute(FeatureContext& ctx) const override {
        const Placement place = placeOnFace(ctx, false);
        const double w = lengthIn(ctx, "width", 60, 5, 2000, "Width");
        const double d = lengthIn(ctx, "depth", 40, 5, 2000, "Depth");
        const double h = lengthIn(ctx, "height", 30, 3, 2000, "Height");
        const double t = lengthIn(ctx, "wall", 2, 0.4, 50, "Wall");
        const double fl = lengthIn(ctx, "floor", 2, 0.4, 50, "Floor");
        const double r = lengthIn(ctx, "cornerRadius", 4, 0, 500, "Corner radius");
        const std::string lidType = choiceIn(ctx, "lidType", "lip", {"lip", "snap", "slide"}, "Lid type");
        const double tl = lengthIn(ctx, "lidThickness", 2, 0.4, 50, "Lid thickness");
        const double lh = lengthIn(ctx, "lipHeight", 4, 0.5, 200, "Lip height");
        const std::string placement =
            choiceIn(ctx, "lidPlacement", "beside", {"beside", "assembled"}, "Lid placement");
        const double c = features::fitClearance(ctx);

        if (2 * t >= std::min(w, d) - 1) throw FeatureError("The walls leave no room inside: make the box larger");
        if (fl >= h - 1) throw FeatureError("The floor fills the box: make it lower or the box taller");
        if (r > std::min(w, d) / 2) throw FeatureError("The corner radius is larger than half the box");
        const double ri = std::max(r - t, 0.0);  // inside corner radius

        TopoDS_Shape box = cut(roundedBlock(w, d, r, 0, h), {roundedBlock(w - 2 * t, d - 2 * t, ri, fl, h + 1)}, "Box");
        std::vector<TopoDS_Shape> lidParts, boxCuts;

        if (lidType == "slide") {
            const double topLip = std::max(1.0, 0.6 * t);
            const double g1 = h - topLip, g0 = g1 - (tl + 2 * c);
            if (g0 < fl + 2) throw FeatureError("The box is too low for a sliding lid");
            const double gd = t / 2;  // how far the groove goes into the walls
            const double gw = w - 2 * t + 2 * gd, gdp = d - 2 * t + 2 * gd, gr = std::max(r - t + gd, 0.0);
            boxCuts.push_back(roundedBlock(gw, gdp, gr, g0, g1));
            boxCuts.push_back(support::box(0, -gdp / 2, g0, w / 2 + 1, gdp / 2, g1));
            // The +x wall is cut down to the groove so the lid slides in.
            boxCuts.push_back(support::box(w / 2 - t - 1, -gdp / 2, g0, w / 2 + 1, gdp / 2, h + 1));
            const double lz0 = g0 + c;
            lidParts.push_back(roundedBlock(gw - 2 * c, gdp - 2 * c, std::max(gr - c, 0.0), lz0, lz0 + tl));
            lidParts.push_back(support::box(0, -gdp / 2 + c, lz0, w / 2, gdp / 2 - c, lz0 + tl));
        } else {
            const double lipWall = std::min(t, 0.25 * std::min(w, d));
            const double lw = w - 2 * t - 2 * c, ld = d - 2 * t - 2 * c, lr = std::max(r - t - c, 0.0);
            if (lw - 2 * lipWall < 1 || ld - 2 * lipWall < 1) throw FeatureError("The box is too small for a lid lip");
            if (lh > h - fl - c) throw FeatureError("The lip is taller than the inside of the box");
            const double top = h + c;  // the plate floats by the clearance over the rim
            lidParts.push_back(roundedBlock(w, d, r, top, top + tl));
            lidParts.push_back(cut(roundedBlock(lw, ld, lr, top - lh, top + 1e-3),
                                   {roundedBlock(lw - 2 * lipWall, ld - 2 * lipWall, std::max(lr - lipWall, 0.0),
                                                 top - lh - 1, top + 1)},
                                   "Lid lip"));
            if (lidType == "snap") {
                // A rib on each long side of the lip, in a groove in the wall.
                const double br = std::clamp(0.35 * t, 0.3, 0.8);
                const double ribLen = 0.6 * (w - 2 * t);
                const double zr = top - lh / 2;
                for (double side : {-1.0, 1.0}) {
                    const double y = side * ld / 2;
                    lidParts.push_back(cylinder(gp_Pnt(-ribLen / 2, y, zr), gp_Dir(1, 0, 0), br, ribLen));
                    boxCuts.push_back(cylinder(gp_Pnt(-ribLen / 2 - c, y, zr), gp_Dir(1, 0, 0), br + c, ribLen + 2 * c));
                }
            }
        }
        box = unified(cut(box, boxCuts, "Box"));
        TopoDS_Shape lid = unified(fuse(lidParts, "Lid"));
        if (solidCount(box) != 1 || solidCount(lid) != 1) throw FeatureError("The box or the lid came apart");

        if (placement == "beside") {
            // Upside down next to the box, the lid's top face on the bed.
            const auto [lo, hi] = localBounds(lid, Frame{});
            gp_Trsf flip, move;
            flip.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)), kPi);
            move.SetTranslation(gp_Vec(w + 10, 0, hi.Z()));
            lid = moved(lid, move * flip);
        }

        auto roles = [&](const std::string& prefix) {
            return [=](const TopoDS_Face& f) {
                const FaceInfo info = faceInfo(f);
                if (info.planar) {
                    if (info.normal.Z() > 0.99) return prefix + ".top";
                    if (info.normal.Z() < -0.99) return prefix + ".bottom";
                }
                // Outside walls: on the outline, or the outer corner rounds.
                const double ax = std::abs(info.center.X() - (prefix == "lid" && placement == "beside" ? w + 10 : 0));
                const bool outer = info.planar ? ax > w / 2 - 1e-4 || std::abs(info.center.Y()) > d / 2 - 1e-4
                                               : info.cylindrical && std::abs(info.radius - r) < 1e-6;
                return prefix + (outer ? ".side" : ".inner");
            };
        };
        const gp_Trsf world = toWorld(place.frame);
        const std::string fid = ctx.featureId();
        addNew(ctx, placedBody(fid, "Box", box, world, fid, roles("box")));
        addNew(ctx, placedBody(fid + ".lid", "Lid", lid, world, fid, roles("lid")));
    }
};

}  // namespace

std::unique_ptr<features::FeatureType> makeBoxWithLidFeature() { return std::make_unique<BoxWithLidFeature>(); }

features::CommandDescriptor boxWithLidCommand() {
    using namespace describe;
    features::CommandDescriptor d;
    d.id = "shapes.box_with_lid";
    d.name = "Box with Lid";
    d.description = "A box with rounded corners and a matching lid: press-fit lip, snap ribs or sliding.";
    d.group = "Shapes";
    d.featureType = "box_with_lid";
    d.icon = icon(
        R"(<path class="hole" d="M8 35L32 47L56 35L32 23Z"/>)"
        R"(<path class="left" d="M8 35L32 47L32 60L8 48Z"/>)"
        R"(<path class="right" d="M32 47L56 35L56 48L32 60Z"/>)"
        R"(<path class="accent-top" d="M8 18L32 30L56 18L32 6Z"/>)"
        R"(<path class="accent-left" d="M8 18L32 30L32 36L8 24Z"/>)"
        R"(<path class="accent-right" d="M32 30L56 18L56 24L32 36Z"/>)");
    d.inputs = placement(true);
    d.inputs.push_back(length("width", "Width", 60, 5, 2000, "Outside width (x)."));
    d.inputs.push_back(length("depth", "Depth", 40, 5, 2000, "Outside depth (y)."));
    d.inputs.push_back(length("height", "Height", 30, 3, 2000, "Outside height of the box without the lid."));
    d.inputs.push_back(length("wall", "Wall", 2, 0.4, 50, "Wall thickness."));
    d.inputs.push_back(length("floor", "Floor", 2, 0.4, 50, "Floor thickness."));
    d.inputs.push_back(length("cornerRadius", "Corner radius", 4, 0, 500, "Radius of the vertical corners."));
    d.inputs.push_back(choice("lidType", "Lid", "lip",
                              {{"lip", "Press-fit lip"}, {"snap", "Snap ribs"}, {"slide", "Sliding lid"}},
                              "How the lid holds on."));
    d.inputs.push_back(length("lidThickness", "Lid thickness", 2, 0.4, 50, "Thickness of the lid plate."));
    d.inputs.push_back(length("lipHeight", "Lip height", 4, 0.5, 200, "Height of the lip under the lid."));
    d.inputs.push_back(choice("lidPlacement", "Lid placement", "beside",
                              {{"beside", "Beside the box, ready to print"}, {"assembled", "On the box"}},
                              "Where the lid is placed."));
    d.inputs.push_back(clearance());
    d.arrows = {arrow("height", "origin", "z"), arrow("width", "origin", "x"), arrow("depth", "origin", "y")};
    return d;
}

}  // namespace modeler::generators
