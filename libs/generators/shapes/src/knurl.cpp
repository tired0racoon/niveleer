// Knurling on an outer round face as B-rep geometry (not a texture): V grooves
// along the axis (straight, exact) or two sets of helical grooves crossing
// each other (diamond; the helical faces are made of flat facets). Only the
// length of the picked face is knurled.
//
// The grooves are made in one boolean: a ring around the face minus a star
// shaped "keep" profile (straight), or minus the common part of a left- and
// a right-hand twisted star (diamond).
//
// params: face (a round face, "<bodyId>|<faceName>"), pattern ("straight" |
//         "diamond"), pitch (groove spacing on the surface), depth, angle
//         (helix angle of the diamond grooves against the axis)
// SPDX-License-Identifier: MIT
#include "shapes_internal.h"

#include "describe.h"
#include "support.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepTools.hxx>
#include <TopoDS.hxx>
#include <gp_Cylinder.hxx>

#include <algorithm>
#include <cmath>

namespace modeler::generators {

namespace {

using namespace support;
using features::FeatureContext;
using features::FeatureError;

// Star outline: N V-grooves of the given depth cut into a circle of radius R;
// 80% of the pitch is grooved, 20% stays on the original surface.
std::vector<gp_Pnt2d> keepStar(int n, double R, double depth) {
    const double step = 2 * kPi / n;
    // Each V side runs from the groove bottom to a point just outside the
    // surface (by eps), placed so that it crosses the surface at +-0.4 step;
    // then the outline steps radially out and follows a chord outside R to
    // the next groove. No vertex lies on the surface itself.
    const double eps = 0.05 * depth;
    const double half = 0.4 * step * (depth + eps) / depth;
    const double rOut = (R + depth) / std::cos((step - 2 * half) / 2);
    auto at = [](double r, double ang) { return gp_Pnt2d(r * std::cos(ang), r * std::sin(ang)); };
    std::vector<gp_Pnt2d> pts;
    for (int k = 0; k < n; ++k) {
        const double a = k * step;
        pts.push_back(at(rOut, a - half));
        pts.push_back(at(R + eps, a - half));
        pts.push_back(at(R - depth, a));
        pts.push_back(at(R + eps, a + half));
        pts.push_back(at(rOut, a + half));
    }
    return pts;
}

class KnurlFeature final : public features::FeatureType {
public:
    std::string type() const override { return "knurl"; }
    std::string displayName() const override { return "Knurl"; }
    void execute(FeatureContext& ctx) const override {
        std::string ref;
        if (ctx.has("face")) {
            const auto refs = ctx.strings("face");
            if (!refs.empty()) ref = refs.front();
        }
        if (ref.empty()) throw FeatureError("Pick a round face to knurl");
        auto [bodyId, faceName] = splitRef(ref);
        if (bodyId.empty()) bodyId = ctx.string("body", "");
        const kernel::Body* body = ctx.state().find(bodyId);
        if (!body) throw FeatureError("Body '" + bodyId + "' no longer exists");
        const TopoDS_Shape s = kernel::findByName(*body, faceName);
        if (s.IsNull() || s.ShapeType() != TopAbs_FACE) throw FeatureError("Face '" + faceName + "' no longer exists");
        const TopoDS_Face face = TopoDS::Face(s);
        BRepAdaptor_Surface surf(face);
        if (surf.GetType() != GeomAbs_Cylinder) throw FeatureError("Knurling needs a round (cylindrical) face");
        const gp_Cylinder cyl = surf.Cylinder();
        const double R = cyl.Radius();

        double u0, u1, v0, v1;
        BRepTools::UVBounds(face, u0, u1, v0, v1);
        // An outer face has its normal pointing away from the axis.
        gp_Pnt p;
        gp_Vec nrm;
        BRepGProp_Face(face).Normal((u0 + u1) / 2, (v0 + v1) / 2, p, nrm);
        const gp_Ax1 axis = cyl.Axis();
        const gp_Vec radial = gp_Vec(axis.Location(), p) - gp_Vec(axis.Direction()) * gp_Vec(axis.Location(), p).Dot(gp_Vec(axis.Direction()));
        if (nrm.Dot(radial) <= 0) throw FeatureError("Knurling needs an outer round face, not the inside of a hole");
        if (u1 - u0 < 2 * kPi - 1e-6) ctx.warn("The round face is not a full circle; the knurl follows the whole circle");

        const std::string pattern = choiceIn(ctx, "pattern", "diamond", {"straight", "diamond"}, "Pattern");
        const double pitch = lengthIn(ctx, "pitch", 1.5, 0.3, 50, "Pitch");
        const double depth = lengthIn(ctx, "depth", 0.5, 0.05, 10, "Depth");
        const double angle = angleIn(ctx, "angle", 30, 5, 60, "Angle");
        if (depth >= 0.8 * R) throw FeatureError("The knurl is deeper than the part allows");
        const int n = std::max(6, static_cast<int>(std::lround(2 * kPi * R / pitch)));
        const int cuts = pattern == "diamond" ? 2 * n : n;
        if (cuts > 2000) throw FeatureError("The knurl would need " + std::to_string(cuts) + " grooves: use a coarser pitch");
        if (cuts > (pattern == "diamond" ? 120 : 400))
            ctx.warn("The knurl has " + std::to_string(cuts) + " grooves; recompute will be slow (a coarser pitch is faster)");

        const double H = v1 - v0;
        Frame f;
        const gp_Pnt o = axis.Location().Translated(gp_Vec(axis.Direction()) * v0);
        f.origin = {o.X(), o.Y(), o.Z()};
        f.normal = {axis.Direction().X(), axis.Direction().Y(), axis.Direction().Z()};
        const gp_Dir xd = cyl.Position().XDirection();
        f.xDir = {xd.X(), xd.Y(), xd.Z()};
        const gp_Dir yd = axis.Direction().Crossed(xd);
        f.yDir = {yd.X(), yd.Y(), yd.Z()};

        const std::vector<gp_Pnt2d> star = keepStar(n, R, depth);
        TopoDS_Shape keep;
        if (pattern == "straight") {
            keep = prismZ(polygonFace(star), H);
        } else {
            // Helical grooves as flat facets: smooth twisted surfaces crossing each
            // other make the boolean very slow. Each slice turns by at most 0.4 of
            // the groove spacing.
            const double twist = H * std::tan(angle) / R;
            const int slices = std::clamp(static_cast<int>(std::ceil(twist / (0.4 * 2 * kPi / n))), 2, 64);
            keep = common(twistedPolyhedron(star, H, twist, slices), twistedPolyhedron(star, H, -twist, slices),
                          "Diamond knurl");
        }
        const TopoDS_Shape ring = cylinder(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), R + 2 * depth + 1, H);
        const TopoDS_Shape grooves = cut(ring, {keep}, "Knurl");
        const std::string fid = ctx.featureId();
        cutFrom(ctx, bodyId, placedBody(fid, "", grooves, toWorld(f), fid, [](const TopoDS_Face&) {
                    return std::string("knurl.groove");
                }));
    }
};

}  // namespace

std::unique_ptr<features::FeatureType> makeKnurlFeature() { return std::make_unique<KnurlFeature>(); }

features::CommandDescriptor knurlCommand() {
    using namespace describe;
    features::CommandDescriptor d;
    d.id = "shapes.knurl";
    d.name = "Knurl";
    d.description = "Straight or diamond knurling on a round face, for grip.";
    d.group = "Shapes";
    d.featureType = "knurl";
    d.icon = icon(
        R"(<path class="round" d="M13 13V51A19 7.5 0 0 0 51 51V13Z"/>)"
        R"(<ellipse class="top" cx="32" cy="13" rx="19" ry="7.5"/>)"
        R"(<path class="accent-line" d="M14 28L27 56" stroke-width="2.8"/>)"
        R"(<path class="accent-line" d="M14 41L21 56" stroke-width="2.8"/>)"
        R"(<path class="accent-line" d="M19 19L37 58" stroke-width="2.8"/>)"
        R"(<path class="accent-line" d="M31 21L46 54" stroke-width="2.8"/>)"
        R"(<path class="accent-line" d="M43 19L50 35" stroke-width="2.8"/>)"
        R"(<path class="accent-line" d="M50 28L37 57" stroke-width="2.8"/>)"
        R"(<path class="accent-line" d="M50 41L43 56" stroke-width="2.8"/>)"
        R"(<path class="accent-line" d="M45 19L27 57" stroke-width="2.8"/>)"
        R"(<path class="accent-line" d="M33 21L18 54" stroke-width="2.8"/>)"
        R"(<path class="accent-line" d="M21 19L14 35" stroke-width="2.8"/>)");
    d.inputs.push_back(pick("face", "Round face", features::InputKind::Face, false, "The outer round face to knurl."));
    d.inputs.push_back(choice("pattern", "Pattern", "diamond", {{"diamond", "Diamond"}, {"straight", "Straight"}},
                              "Crossed helical grooves, or grooves along the axis."));
    d.inputs.push_back(length("pitch", "Pitch", 1.5, 0.3, 50, "Groove spacing around the face."));
    d.inputs.push_back(length("depth", "Depth", 0.5, 0.05, 10, "Groove depth."));
    d.inputs.push_back(visibleWhen(angle("angle", "Angle", 30, 5, 60, "Angle of the diamond grooves against the axis."),
                                   "pattern", "diamond"));
    d.arrows = {arrow("depth", "face-center:face", "radial")};
    return d;
}

}  // namespace modeler::generators
