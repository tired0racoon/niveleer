// Involute gear: spur, helical or herringbone, with an optional bore (round,
// with a flat, or with a key slot).
//
// Tooth geometry (standard full-depth teeth): pitch radius r = m z / 2,
// base radius rb = r cos(a), tip radius r + m, root radius r - 1.25 m. A flank
// point at radius p lies at the polar angle
//     phi(p) = psi + inv(a) - inv(acos(rb / p)),   inv(x) = tan(x) - x,
// from the tooth centre line, where psi is half the tooth thickness at the
// pitch circle as an angle. Below the base circle the flank runs radially down
// to the root circle. Each tooth is thinned by half the clearance (at the
// pitch circle), so two meshing gears have the clearance as backlash.
//
// params: face (optional), position, rotation, module, teeth, pressureAngle,
//         width, style ("spur" | "helical" | "herringbone"), helixAngle,
//         bore (diameter, 0 = none), boreType ("round" | "dflat" | "key"),
//         flatDepth, keyWidth, keyDepth, clearance
// SPDX-License-Identifier: MIT
#include "shapes_internal.h"

#include "describe.h"
#include "modeler/features/fit.h"
#include "modeler/generators/shapes.h"
#include "support.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepTools.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <NCollection_HArray1.hxx>
#include <TopoDS.hxx>
#include <gp_Ax1.hxx>

#include <algorithm>
#include <cmath>

namespace modeler::generators {

GearDimensions gearDimensions(double module, int teeth, double pressureAngleRad) {
    GearDimensions g;
    g.pitch = module * teeth;
    g.tip = module * (teeth + 2);
    g.root = module * (teeth - 2.5);
    g.base = g.pitch * std::cos(pressureAngleRad);
    return g;
}

namespace {

using namespace support;
using features::FeatureContext;
using features::FeatureError;

double inv(double x) { return std::tan(x) - x; }

TopoDS_Wire gearOutline(double m, int z, double alpha, double thinning) {
    const GearDimensions g = gearDimensions(m, z, alpha);
    const double r = g.pitch / 2, rb = g.base / 2, ra = g.tip / 2, rf = g.root / 2;
    if (rf <= 0.1 * m) throw FeatureError("Too few teeth for this module");
    const double psi = (kPi * m / 2 - thinning) / (2 * r);
    auto phi = [&](double p) { return psi + inv(alpha) - inv(std::acos(std::min(1.0, rb / p))); };
    const double rs = std::max(rb, rf);
    if (phi(ra) <= 0.002) throw FeatureError("The teeth come to a point: use a smaller pressure angle or more teeth");
    const double step = 2 * kPi / z;
    if (step - 2 * phi(rs) <= 1e-3) throw FeatureError("The teeth overlap at the root: use more teeth");

    auto polar = [](double p, double a) { return gp_Pnt(p * std::cos(a), p * std::sin(a), 0); };
    // One flank as a smooth curve through points from rs to ra (sign = +1 upper, -1 lower).
    auto flank = [&](double centre, double sign, bool rootFirst) {
        const int n = 12;
        occ::handle<NCollection_HArray1<gp_Pnt>> pts = new NCollection_HArray1<gp_Pnt>(1, n);
        for (int i = 0; i < n; ++i) {
            // Denser near the base circle, where the involute bends most.
            const double t = static_cast<double>(i) / (n - 1);
            const double p = rs + (ra - rs) * (1 - std::cos(t * kPi / 2));
            const int idx = rootFirst ? i + 1 : n - i;
            pts->SetValue(idx, polar(p, centre + sign * phi(p)));
        }
        GeomAPI_Interpolate interp(pts, false, 1e-9);
        interp.Perform();
        if (!interp.IsDone()) throw FeatureError("Gear tooth flank failed");
        return BRepBuilderAPI_MakeEdge(occ::handle<Geom_Curve>(interp.Curve())).Edge();
    };
    auto arc = [&](double p, double a0, double a1) {
        occ::handle<Geom_TrimmedCurve> c = GC_MakeArcOfCircle(polar(p, a0), polar(p, (a0 + a1) / 2), polar(p, a1)).Value();
        return BRepBuilderAPI_MakeEdge(occ::handle<Geom_Curve>(c)).Edge();
    };

    BRepBuilderAPI_MakeWire wire;
    for (int k = 0; k < z; ++k) {
        const double c = k * step;
        if (rb > rf) wire.Add(BRepBuilderAPI_MakeEdge(polar(rf, c - phi(rs)), polar(rs, c - phi(rs))).Edge());
        wire.Add(flank(c, -1, true));
        wire.Add(arc(ra, c - phi(ra), c + phi(ra)));
        wire.Add(flank(c, +1, false));
        if (rb > rf) wire.Add(BRepBuilderAPI_MakeEdge(polar(rs, c + phi(rs)), polar(rf, c + phi(rs))).Edge());
        wire.Add(arc(rf, c + phi(rs), c + step - phi(rs)));
    }
    if (!wire.IsDone()) throw FeatureError("Gear outline failed");
    return wire.Wire();
}

class GearFeature final : public features::FeatureType {
public:
    std::string type() const override { return "gear"; }
    std::string displayName() const override { return "Gear"; }
    void execute(FeatureContext& ctx) const override {
        const Placement place = placeOnFace(ctx, false);
        const double m = lengthIn(ctx, "module", 1, 0.2, 50, "Module");
        const int z = intIn(ctx, "teeth", 20, 6, 400, "Teeth");
        const double alpha = angleIn(ctx, "pressureAngle", 20, 10, 30, "Pressure angle");
        const double w = lengthIn(ctx, "width", 6, 0.5, 1000, "Width");
        const std::string style = choiceIn(ctx, "style", "spur", {"spur", "helical", "herringbone"}, "Style");
        const double beta = style == "spur" ? 0.0 : angleIn(ctx, "helixAngle", 20, 1, 45, "Helix angle");
        const double bore = lengthIn(ctx, "bore", 0, 0, 1000, "Bore");
        const std::string boreType = choiceIn(ctx, "boreType", "round", {"round", "dflat", "key"}, "Bore type");
        const double c = features::fitClearance(ctx);
        const GearDimensions g = gearDimensions(m, z, alpha);

        const TopoDS_Wire outline = gearOutline(m, z, alpha, c / 2);
        TopoDS_Shape gear;
        const double r = g.pitch / 2;
        if (style == "spur") {
            gear = prismZ(faceOf(outline), w);
        } else if (style == "helical") {
            gear = twistedPrism(outline, w, w * std::tan(beta) / r);
        } else {
            const double twist = (w / 2) * std::tan(beta) / r;
            const TopoDS_Shape lower = twistedPrism(outline, w / 2, twist);
            gp_Trsf turn, up;
            turn.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), twist);
            up.SetTranslation(gp_Vec(0, 0, w / 2));
            const TopoDS_Shape upper = moved(twistedPrism(TopoDS::Wire(moved(outline, turn)), w / 2, -twist), up);
            gear = fuse({lower, upper}, "Herringbone gear");
        }

        double boreR = 0;
        if (bore > 0) {
            boreR = bore / 2 + c;
            if (boreR > g.root / 2 - 1.0) throw FeatureError("The bore leaves less than 1 mm under the teeth");
            TopoDS_Shape hole = cylinder(gp_Pnt(0, 0, -1), gp_Dir(0, 0, 1), boreR, w + 2);
            if (boreType == "dflat") {
                const double flat = lengthIn(ctx, "flatDepth", 0.1 * bore, 0.05, bore / 2, "Flat depth");
                const double xf = bore / 2 - flat + c;
                hole = common(hole, box(-boreR - 1, -boreR - 1, -2, xf, boreR + 1, w + 2), "D-shaped bore");
            } else if (boreType == "key") {
                const double kw = lengthIn(ctx, "keyWidth", std::max(1.0, bore / 4), 0.5, bore, "Key width");
                const double kd = lengthIn(ctx, "keyDepth", kw / 2, 0.2, bore, "Key depth");
                const double outer = bore / 2 + kd + c;
                if (outer > g.root / 2 - 0.8) throw FeatureError("The key slot reaches the teeth");
                hole = fuse({hole, box(0, -kw / 2 - c, -1, outer, kw / 2 + c, w + 1)}, "Keyed bore");
            }
            gear = cut(gear, {hole}, "Gear bore");
        }

        const double ra = g.tip / 2, rf = g.root / 2;
        auto role = [=](const TopoDS_Face& f) {
            BRepAdaptor_Surface s(f);
            if (s.GetType() == GeomAbs_Plane) {
                const FaceInfo info = faceInfo(f);
                if (std::abs(info.normal.Z()) > 0.99) return std::string(info.normal.Z() > 0 ? "gear.top" : "gear.bottom");
                return std::string(boreR > 0 && std::hypot(info.center.X(), info.center.Y()) < boreR + 1e-6 ? "gear.bore"
                                                                                                            : "gear.flank");
            }
            double u0, u1, v0, v1;
            BRepTools::UVBounds(f, u0, u1, v0, v1);
            const gp_Pnt p = s.Value((u0 + u1) / 2, (v0 + v1) / 2);
            const double rho = std::hypot(p.X(), p.Y());
            if (std::abs(rho - ra) < 1e-3) return std::string("gear.tip");
            if (std::abs(rho - rf) < 1e-3) return std::string("gear.root");
            if (boreR > 0 && rho < boreR + 1e-3) return std::string("gear.bore");
            return std::string("gear.flank");
        };
        const std::string fid = ctx.featureId();
        addNew(ctx, placedBody(fid, "Gear", gear, toWorld(place.frame), fid, role));
    }
};

}  // namespace

std::unique_ptr<features::FeatureType> makeGearFeature() { return std::make_unique<GearFeature>(); }

features::CommandDescriptor gearCommand() {
    using namespace describe;
    features::CommandDescriptor d;
    d.id = "shapes.gear";
    d.name = "Gear";
    d.description = "An involute spur, helical or herringbone gear with backlash from the fit clearance.";
    d.group = "Shapes";
    d.featureType = "gear";
    d.icon = icon(
        R"(<path class="left" d="M47.9 35L47.9 39L41.4 41.4L40.4 44.2L43.8 50.2L41.3 53.3L34.8 50.9L32.2 52.4L31 59.2L27 59.9L23.5 53.9L20.6 53.4L15.3 57.8L11.8 55.8L13 49L11.1 46.8L4.2 46.7L2.8 43L8.1 38.5L8.1 35.5L2.8 31L4.2 27.3L11.1 27.2L13 25L11.8 18.2L15.3 16.2L20.6 20.6L23.5 20.1L27 14.1L31 14.8L32.2 21.6L34.8 23.1L41.3 20.7L43.8 23.8L40.4 29.8L41.4 32.6Z"/>)"
        R"(<circle class="hole" cx="25" cy="37" r="7"/>)"
        R"(<path class="accent-left" d="M63.4 16.5L62.7 19.5L57.6 19.8L56.4 21.4L57.2 26.4L54.5 27.7L51 23.9L49 23.9L45.5 27.7L42.8 26.4L43.6 21.4L42.4 19.8L37.3 19.5L36.6 16.5L41.1 14L41.5 12L38.6 7.8L40.5 5.5L45.2 7.4L47 6.5L48.5 1.6L51.5 1.6L53 6.5L54.8 7.4L59.5 5.5L61.4 7.8L58.5 12L58.9 14Z"/>)"
        R"(<circle class="paper" cx="50" cy="15" r="3"/>)");
    d.inputs = placement(true);
    d.inputs.push_back(length("module", "Module", 1, 0.2, 50, "Tooth size: pitch diameter divided by the tooth count."));
    d.inputs.push_back(integer("teeth", "Teeth", 20, 6, 400, "Number of teeth."));
    d.inputs.push_back(angle("pressureAngle", "Pressure angle", 20, 10, 30, "20 deg is the common standard."));
    d.inputs.push_back(length("width", "Width", 6, 0.5, 1000, "Face width."));
    d.inputs.push_back(choice("style", "Style", "spur", {{"spur", "Spur"}, {"helical", "Helical"}, {"herringbone", "Herringbone"}},
                              "Straight, slanted or V-shaped teeth."));
    d.inputs.push_back(angle("helixAngle", "Helix angle", 20, 1, 45, "Slant of helical and herringbone teeth."));
    d.inputs.push_back(length("bore", "Bore", 5, 0, 1000, "Shaft diameter; 0 for no bore (the clearance is added)."));
    d.inputs.push_back(choice("boreType", "Bore type", "round", {{"round", "Round"}, {"dflat", "With a flat"}, {"key", "With a key slot"}},
                              "Shape of the bore."));
    d.inputs.push_back(visibleWhen(length("flatDepth", "Flat depth", 0.5, 0.05, 500, "Depth of the flat on the shaft."),
                                   "boreType", "dflat"));
    d.inputs.push_back(visibleWhen(length("keyWidth", "Key width", 2, 0.5, 500, "Width of the key."), "boreType", "key"));
    d.inputs.push_back(visibleWhen(length("keyDepth", "Key depth", 1, 0.2, 500, "How deep the key slot goes."), "boreType", "key"));
    d.inputs.push_back(clearance());
    d.arrows = {arrow("width", "origin", "z")};
    return d;
}

}  // namespace modeler::generators
