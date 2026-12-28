// Print-in-place knuckle hinge: two leaves with alternating knuckles around
// one axis, printed already assembled. The pin belongs to the first leaf and
// runs through bores in the second leaf's knuckles. Every gap between the
// two bodies is at least the fit clearance: radially (pin in bore, knuckle in
// the other leaf's relief) and axially (between neighbouring knuckles).
//
// Local layout: the hinge axis runs along x from 0 to `length` at height
// knuckleDiameter / 2, so the knuckles and both leaves rest on z = 0 (the bed,
// or the picked face). Leaf A lies at y < 0, leaf B at y > 0.
//
// params: face (optional), position, rotation, length, leafWidth,
//         leafThickness, knuckleDiameter, knuckles (odd count), pinDiameter,
//         clearance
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

class PrintInPlaceHingeFeature final : public features::FeatureType {
public:
    std::string type() const override { return "print_in_place_hinge"; }
    std::string displayName() const override { return "Print-in-Place Hinge"; }
    void execute(FeatureContext& ctx) const override {
        const Placement place = placeOnFace(ctx, false);
        const double L = lengthIn(ctx, "length", 30, 5, 1000, "Hinge length");
        const double W = lengthIn(ctx, "leafWidth", 15, 2, 1000, "Leaf width");
        const double T = lengthIn(ctx, "leafThickness", 2.5, 0.6, 50, "Leaf thickness");
        const double Dk = lengthIn(ctx, "knuckleDiameter", std::max(6.0, T), T, 100, "Knuckle diameter");
        const int n = intIn(ctx, "knuckles", 5, 3, 51, "Knuckle count");
        const double dp = lengthIn(ctx, "pinDiameter", Dk / 2, 0.8, Dk, "Pin diameter");
        const double c = features::fitClearance(ctx);
        if (n % 2 == 0) throw FeatureError("Use an odd number of knuckles, so leaf A has both ends");
        const double Rk = Dk / 2, rp = dp / 2;
        if (rp + c > Rk - 0.6)
            throw FeatureError("The pin is too thick for the knuckles: the knuckle wall around the bore needs 0.6 mm");
        const double seg = (L - (n - 1) * c) / n;
        if (seg < 1.5) throw FeatureError("Knuckles shorter than 1.5 mm: use fewer knuckles or a longer hinge");
        if (W <= Rk + c) throw FeatureError("The leaves must be wider than the knuckle radius");

        const gp_Dir ax(1, 0, 0);
        const double zc = Rk;
        auto segStart = [&](int i) { return i * (seg + c); };
        auto rod = [&](double x0, double x1, double r) { return cylinder(gp_Pnt(x0, 0, zc), ax, r, x1 - x0); };

        std::vector<TopoDS_Shape> knucklesA, knucklesB, reliefInA, reliefInB, bores;
        for (int i = 0; i < n; ++i) {
            const double x0 = segStart(i), x1 = x0 + seg;
            const bool a = i % 2 == 0;
            (a ? knucklesA : knucklesB).push_back(rod(x0, x1, Rk));
            // Room for this knuckle in the other leaf, with clearance all round.
            (a ? reliefInB : reliefInA).push_back(rod(x0 - c, x1 + c, Rk + c));
            if (!a) bores.push_back(rod(x0 - c, x1 + c, rp + c));
        }
        TopoDS_Shape leafA = cut(box(0, -W, 0, L, 0, T), reliefInA, "Hinge leaf");
        TopoDS_Shape leafB = cut(box(0, 0, 0, L, W, T), reliefInB, "Hinge leaf");
        std::vector<TopoDS_Shape> partsA{leafA, rod(0, L, rp)};
        partsA.insert(partsA.end(), knucklesA.begin(), knucklesA.end());
        std::vector<TopoDS_Shape> partsB{leafB};
        partsB.insert(partsB.end(), knucklesB.begin(), knucklesB.end());
        TopoDS_Shape bodyA = unified(fuse(partsA, "Hinge leaf A"));
        TopoDS_Shape bodyB = unified(cut(fuse(partsB, "Hinge leaf B"), bores, "Hinge bores"));
        if (solidCount(bodyA) != 1 || solidCount(bodyB) != 1)
            throw FeatureError("The hinge came apart: make the leaves thicker or the knuckles larger");

        auto roles = [&](const std::string& prefix) {
            return [=](const TopoDS_Face& f) {
                const FaceInfo info = faceInfo(f);
                if (info.cylindrical) {
                    auto near = [&](double r) { return std::abs(info.radius - r) < 1e-4; };
                    if (near(Rk)) return prefix + ".knuckle";
                    if (near(Rk + c)) return prefix + ".relief";
                    if (near(rp)) return prefix + ".pin";
                    if (near(rp + c)) return prefix + ".bore";
                    return prefix + ".round";
                }
                if (!info.planar) return prefix + ".surface";
                if (std::abs(info.normal.X()) > 0.99) return prefix + ".end";
                if (info.normal.Z() > 0.99) return prefix + ".top";
                if (info.normal.Z() < -0.99) return prefix + ".bottom";
                return prefix + ".edge";
            };
        };
        // The hinge is centred on the position: the axis through it along x.
        gp_Trsf centre;
        centre.SetTranslation(gp_Vec(-L / 2, 0, 0));
        const gp_Trsf world = toWorld(place.frame) * centre;
        const std::string fid = ctx.featureId();
        addNew(ctx, placedBody(fid, "Hinge leaf A", bodyA, world, fid, roles("leafA")));
        addNew(ctx, placedBody(fid + ".b1", "Hinge leaf B", bodyB, world, fid, roles("leafB")));
    }
};

}  // namespace

std::unique_ptr<features::FeatureType> makePrintInPlaceHingeFeature() {
    return std::make_unique<PrintInPlaceHingeFeature>();
}

features::CommandDescriptor printInPlaceHingeCommand() {
    using namespace describe;
    features::CommandDescriptor d;
    d.id = "joints.print_in_place_hinge";
    d.name = "Print-in-Place Hinge";
    d.description = "A knuckle hinge printed already assembled: two leaves and a captive pin, with clearance all round.";
    d.group = "Joints";
    d.featureType = "print_in_place_hinge";
    d.icon = icon(
        R"(<rect class="left" x="4" y="13" width="24" height="38" rx="3"/>)"
        R"(<rect class="left" x="36" y="13" width="24" height="38" rx="3"/>)"
        R"(<rect class="accent-round" x="25" y="7" width="14" height="10" rx="2.5"/>)"
        R"(<rect class="round" x="25" y="20" width="14" height="10" rx="2.5"/>)"
        R"(<rect class="accent-round" x="25" y="33" width="14" height="10" rx="2.5"/>)"
        R"(<rect class="round" x="25" y="46" width="14" height="10" rx="2.5"/>)");
    d.inputs = placement(true);
    d.inputs.push_back(length("length", "Length", 30, 5, 1000, "Length along the hinge axis."));
    d.inputs.push_back(length("leafWidth", "Leaf width", 15, 2, 1000, "Width of each leaf from the axis."));
    d.inputs.push_back(length("leafThickness", "Leaf thickness", 2.5, 0.6, 50, "Thickness of the leaves."));
    d.inputs.push_back(length("knuckleDiameter", "Knuckle diameter", 6, 1, 100, "Outer diameter of the knuckles."));
    d.inputs.push_back(integer("knuckles", "Knuckles", 5, 3, 51, "Number of knuckles (odd)."));
    d.inputs.push_back(length("pinDiameter", "Pin diameter", 3, 0.8, 100, "Diameter of the captive pin."));
    d.inputs.push_back(clearance());
    d.arrows = {arrow("length", "face-center:face", "x"), arrow("leafWidth", "face-center:face", "y")};
    return d;
}

}  // namespace modeler::generators
