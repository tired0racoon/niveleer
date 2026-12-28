// Alignment pins across a split: a blind hole on each side of the split face
// and a separate pin body for every point, chamfered at both ends.
//
// params: face (the split face on the first body; holes go into it), body2
//         (the body on the other side; optional), position / points (pin
//         centres on the face; default the face centre), diameter, depth
//         (into the first body), depth2 (into the second body, default =
//         depth), fit ("slip" | "press"), interference (press: how much
//         tighter than the calibrated clearance, radial), chamfer, clearance
//
// The calibrated clearance gives a fit that slides. The pin keeps its nominal
// diameter; the holes grow by the clearance (slip) or by the clearance minus
// the interference (press). The pin is shorter than the two holes by the
// clearance at each end, so it never bottoms out.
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

class PressPinFeature final : public features::FeatureType {
public:
    std::string type() const override { return "press_pin"; }
    std::string displayName() const override { return "Press-Fit Pin"; }
    void execute(FeatureContext& ctx) const override {
        const Placement place = placeOnFace(ctx);
        const double d = lengthIn(ctx, "diameter", 4, 0.8, 50, "Pin diameter");
        const double depth1 = lengthIn(ctx, "depth", 6, 0.5, 500, "Hole depth");
        const double depth2 = lengthIn(ctx, "depth2", depth1, 0.5, 500, "Second hole depth");
        const std::string fit = choiceIn(ctx, "fit", "press", {"press", "slip"}, "Fit");
        const double c = features::fitClearance(ctx);
        const double interference = lengthIn(ctx, "interference", 0.1, 0, 1, "Interference");
        const double chamfer = lengthIn(ctx, "chamfer", std::min(0.5, 0.15 * d), 0, d / 3, "Chamfer");
        const std::string fid = ctx.featureId();

        const double holeR = d / 2 + (fit == "slip" ? c : c - interference);
        if (holeR < d / 2 - 0.3) throw FeatureError("The interference is too large for this clearance");
        const double pinLen = depth1 + depth2 - 2 * c;
        if (pinLen <= 2 * chamfer + 0.2) throw FeatureError("The holes are too shallow for a pin");

        std::vector<Vec3> centres = pointsIn(ctx, "points");
        if (centres.empty()) centres.push_back(place.frame.origin);

        const std::string second = ctx.string("body2", "");
        if (!second.empty() && second == place.bodyId) throw FeatureError("The second body must differ from the first");
        if (!second.empty() && !ctx.state().find(second)) throw FeatureError("Body '" + second + "' no longer exists");

        std::vector<TopoDS_Shape> holes1, holes2, pins;
        // The pin: an (r, z) outline with chamfers at both ends, revolved.
        const double r = d / 2;
        const TopoDS_Shape pin = revolveZ({{0, 0},
                                           {r - chamfer, 0},
                                           {r, chamfer},
                                           {r, pinLen - chamfer},
                                           {r - chamfer, pinLen},
                                           {0, pinLen}});
        for (const Vec3& world : centres) {
            const Vec3 l = toLocal(place.frame, world);
            const gp_Pnt at(l.x, l.y, 0);
            holes1.push_back(cylinder(gp_Pnt(at.X(), at.Y(), -depth1), gp_Dir(0, 0, 1), holeR, depth1 + 1e-3));
            holes2.push_back(cylinder(gp_Pnt(at.X(), at.Y(), -1e-3), gp_Dir(0, 0, 1), holeR, depth2 + 1e-3));
            gp_Trsf t;
            t.SetTranslation(gp_Vec(at.X(), at.Y(), -depth1 + c));
            pins.push_back(moved(pin, t));
        }
        const gp_Trsf world = toWorld(place.frame);
        auto roles = [](const std::string& prefix) {
            return [prefix](const TopoDS_Face& f) {
                const gp_Vec n = localNormal(f);
                if (n.Magnitude() < 0.5) return prefix + ".wall";
                return prefix + (std::abs(n.Z()) > 0.99 ? ".floor" : ".wall");
            };
        };
        cutFrom(ctx, place.bodyId, placedBody(fid, "", compound(holes1), world, fid, roles("pinhole")));
        if (!second.empty())
            cutFrom(ctx, second, placedBody(fid, "", compound(holes2), world, fid, roles("pinhole2")));

        for (std::size_t i = 0; i < pins.size(); ++i) {
            const std::string id = fid + ".pin" + std::to_string(i + 1);
            const std::string name = pins.size() == 1 ? "Pin" : "Pin " + std::to_string(i + 1);
            addNew(ctx, placedBody(id, name, pins[i], world, fid, [](const TopoDS_Face& f) {
                const FaceInfo info = faceInfo(f);
                if (info.planar) return std::string("pin.end");
                return std::string(info.cylindrical ? "pin.side" : "pin.chamfer");
            }));
        }
    }
};

}  // namespace

std::unique_ptr<features::FeatureType> makePressPinFeature() { return std::make_unique<PressPinFeature>(); }

features::CommandDescriptor pressPinCommand() {
    using namespace describe;
    features::CommandDescriptor d;
    d.id = "joints.press_pin";
    d.name = "Press-Fit Pin";
    d.description = "Holes on both sides of a split and separate chamfered pins that align and hold the parts.";
    d.group = "Joints";
    d.featureType = "press_pin";
    d.icon = icon(
        R"(<path class="top" d="M8 35L32 47L56 35L32 23Z"/>)"
        R"(<path class="left" d="M8 35L32 47L32 61L8 49Z"/>)"
        R"(<path class="right" d="M32 47L56 35L56 49L32 61Z"/>)"
        R"(<ellipse class="hole" cx="32" cy="35" rx="10" ry="5"/>)"
        R"(<path class="accent-round" d="M23 10V27L26 32A6 3 0 0 0 38 32L41 27V10Z"/>)"
        R"(<ellipse class="accent-top" cx="32" cy="10" rx="9" ry="4.5"/>)");
    d.inputs = placement();
    d.inputs.push_back(pick("points", "More pins", features::InputKind::Point, true,
                            "Pin centres on the face; the position is used when empty."));
    d.inputs.back().multiple = true;
    d.inputs.push_back(pick("body2", "Second body", features::InputKind::Body, true,
                            "The part on the other side of the split face."));
    d.inputs.push_back(length("diameter", "Diameter", 4, 0.8, 50, "Pin diameter."));
    d.inputs.push_back(length("depth", "Depth", 6, 0.5, 500, "Hole depth in the first part."));
    d.inputs.push_back(length("depth2", "Depth 2", 6, 0.5, 500, "Hole depth in the second part."));
    d.inputs.push_back(choice("fit", "Fit", "press", {{"press", "Press fit"}, {"slip", "Slip fit"}},
                              "Press holds the pin tight; slip lets it slide."));
    d.inputs.push_back(visibleWhen(length("interference", "Interference", 0.1, 0, 1,
                                          "How much tighter than the calibrated clearance a press fit is."),
                                   "fit", "press"));
    d.inputs.push_back(length("chamfer", "Chamfer", 0.5, 0, 10, "Chamfer on both pin ends."));
    d.inputs.push_back(clearance());
    d.arrows = {arrow("depth", "face-center:face", "normal"), arrow("diameter", "face-center:face", "radial")};
    return d;
}

}  // namespace modeler::generators
