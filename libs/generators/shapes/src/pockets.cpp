// Magnet and bearing pockets cut into a picked flat face.
//
// magnet_pocket params: face, position, points (more pockets), rotation,
//   shape ("round" | "square"), diameter (or side), depth (magnet height),
//   fit ("press" | "slip"), interference, pry (flag: a slot to lever the
//   magnet out, along the face x axis turned by `rotation`), clearance
//
// bearing_pocket params: face, position, points, bearing (a table name or
//   "custom"), outerDiameter / width (custom), fit, interference, depth
//   (default the bearing width), shaftHole (flag: a through hole that clears
//   the inner race), clearance
//
// Fits: the calibrated clearance gives a fit that slides; a press fit takes
// the interference off it (radially).
// SPDX-License-Identifier: MIT
#include "shapes_internal.h"

#include "describe.h"
#include "modeler/features/fit.h"
#include "modeler/generators/shapes.h"
#include "support.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace modeler::generators {

const std::vector<BearingSize>& bearingTable() {
    // Catalogue sizes (bore, outer diameter, width; flange diameter and width).
    static const std::vector<BearingSize> table = {
        {"608", 8, 22, 7},        {"623", 3, 10, 4},        {"624", 4, 13, 5},       {"625", 5, 16, 5},
        {"626", 6, 19, 6},        {"627", 7, 22, 7},        {"629", 9, 26, 8},       {"683", 3, 7, 3},
        {"688", 8, 16, 5},        {"6000", 10, 26, 8},      {"6001", 12, 28, 8},     {"6002", 15, 32, 9},
        {"6003", 17, 35, 10},     {"6800", 10, 19, 5},      {"6801", 12, 21, 5},     {"MR63", 3, 6, 2.5},
        {"MR74", 4, 7, 2.5},      {"MR85", 5, 8, 2.5},      {"MR105", 5, 10, 4},     {"MR115", 5, 11, 4},
        {"MR128", 8, 12, 3.5},    {"F623", 3, 10, 4, 11.5, 1}, {"F624", 4, 13, 5, 15, 1}, {"F625", 5, 16, 5, 18, 1},
        {"F688", 8, 16, 5, 18, 1.1}, {"LM8UU", 8, 15, 24},  {"LM10UU", 10, 19, 29},  {"LM12UU", 12, 21, 30}};
    return table;
}

const BearingSize* findBearing(const std::string& name) {
    for (const auto& b : bearingTable())
        if (b.name == name) return &b;
    return nullptr;
}

namespace {

using namespace support;
using features::FeatureContext;
using features::FeatureError;

double fitRadius(FeatureContext& ctx, double nominalRadius) {
    const double c = features::fitClearance(ctx);
    const std::string fit = choiceIn(ctx, "fit", "press", {"press", "slip"}, "Fit");
    const double interference = lengthIn(ctx, "interference", 0.1, 0, 1, "Interference");
    const double r = nominalRadius + (fit == "slip" ? c : c - interference);
    if (r < nominalRadius - 0.3) throw FeatureError("The interference is too large for this clearance");
    return r;
}

std::vector<Vec3> centresOf(FeatureContext& ctx, const Placement& place) {
    std::vector<Vec3> out;
    for (const Vec3& p : pointsIn(ctx, "points")) out.push_back(toLocal(place.frame, p));
    if (out.empty()) out.push_back({0, 0, 0});
    return out;
}

void warnIfThrough(FeatureContext& ctx, const Placement& place, double depth) {
    const kernel::Body& body = *ctx.state().find(place.bodyId);
    const Vec3 n = place.frame.normal;
    const double t = thicknessAlong(body.shape, fromLocal(place.frame, {0, 0, -1e-4}), {-n.x, -n.y, -n.z});
    if (t > 0 && depth >= t - 1e-6) ctx.warn("The pocket goes right through the part (" + mm(t) + " mm thick)");
    else if (t > 0 && t - depth < 0.6) ctx.warn("Only " + mm(t - depth) + " mm is left under the pocket");
}

RoleFn pocketRoles(const std::string& prefix) {
    return [prefix](const TopoDS_Face& f) {
        const gp_Vec n = localNormal(f);
        if (n.Magnitude() > 0.5 && std::abs(n.Z()) > 0.99) return prefix + ".floor";
        return prefix + ".wall";
    };
}

class MagnetPocketFeature final : public features::FeatureType {
public:
    std::string type() const override { return "magnet_pocket"; }
    std::string displayName() const override { return "Magnet Pocket"; }
    void execute(FeatureContext& ctx) const override {
        const Placement place = placeOnFace(ctx);
        const std::string shape = choiceIn(ctx, "shape", "round", {"round", "square"}, "Shape");
        const double d = lengthIn(ctx, "diameter", 6, 0.5, 200, shape == "round" ? "Magnet diameter" : "Magnet side");
        const double h = lengthIn(ctx, "depth", 2, 0.2, 100, "Magnet height");
        const double c = features::fitClearance(ctx);
        const double r = fitRadius(ctx, d / 2);
        const double depth = h + c;  // the magnet sits just below the face
        const bool pry = ctx.flag("pry", false);
        const double pryWidth = lengthIn(ctx, "pryWidth", 1.5, 0.5, 10, "Pry slot width");

        std::vector<TopoDS_Shape> tools;
        for (const Vec3& p : centresOf(ctx, place)) {
            if (shape == "round")
                tools.push_back(cylinder(gp_Pnt(p.x, p.y, -depth), gp_Dir(0, 0, 1), r, depth + 1e-3));
            else
                tools.push_back(box(p.x - r, p.y - r, -depth, p.x + r, p.y + r, 1e-3));
            if (pry)
                tools.push_back(box(p.x, p.y - pryWidth / 2, -depth, p.x + r + 2, p.y + pryWidth / 2, 1e-3));
        }
        warnIfThrough(ctx, place, depth);
        const std::string fid = ctx.featureId();
        cutFrom(ctx, place.bodyId,
                placedBody(fid, "", fuse(tools, "Magnet pocket"), toWorld(place.frame), fid, pocketRoles("magnet")));
    }
};

class BearingPocketFeature final : public features::FeatureType {
public:
    std::string type() const override { return "bearing_pocket"; }
    std::string displayName() const override { return "Bearing Pocket"; }
    void execute(FeatureContext& ctx) const override {
        const Placement place = placeOnFace(ctx);
        const std::string name = ctx.string("bearing", "608");
        BearingSize b;
        if (name == "custom") {
            b.outer = lengthIn(ctx, "outerDiameter", 22, 1, 500, "Outer diameter");
            b.width = lengthIn(ctx, "width", 7, 0.5, 200, "Bearing width");
            b.bore = lengthIn(ctx, "boreDiameter", b.outer / 3, 0.5, b.outer - 0.5, "Bore diameter");
        } else {
            const BearingSize* found = findBearing(name);
            if (!found) throw FeatureError("Unknown bearing '" + name + "'");
            b = *found;
        }
        const double c = features::fitClearance(ctx);
        const double r = fitRadius(ctx, b.outer / 2);
        const double depth = lengthIn(ctx, "depth", b.width, 0.2, 500, "Pocket depth");
        const bool shaftHole = ctx.flag("shaftHole", true);

        std::vector<TopoDS_Shape> tools;
        const kernel::Body& body = *ctx.state().find(place.bodyId);
        const Vec3 n = place.frame.normal;
        const double thick = thicknessAlong(body.shape, fromLocal(place.frame, {0, 0, -1e-4}), {-n.x, -n.y, -n.z});
        for (const Vec3& p : centresOf(ctx, place)) {
            tools.push_back(cylinder(gp_Pnt(p.x, p.y, -depth), gp_Dir(0, 0, 1), r, depth + 1e-3));
            if (b.flangeDiameter > 0)
                tools.push_back(cylinder(gp_Pnt(p.x, p.y, -b.flangeWidth - c), gp_Dir(0, 0, 1),
                                         b.flangeDiameter / 2 + c, b.flangeWidth + c + 1e-3));
            if (shaftHole) {
                // Clears the inner race: halfway between the bore and the outer ring.
                const double hole = (b.bore + b.outer) / 4;
                const double through = std::max(thick, depth) + 1;
                tools.push_back(cylinder(gp_Pnt(p.x, p.y, -through), gp_Dir(0, 0, 1), hole, through));
            }
        }
        if (!shaftHole) warnIfThrough(ctx, place, depth);
        const std::string fid = ctx.featureId();
        cutFrom(ctx, place.bodyId,
                placedBody(fid, "", fuse(tools, "Bearing pocket"), toWorld(place.frame), fid, pocketRoles("bearing")));
    }
};

}  // namespace

std::unique_ptr<features::FeatureType> makeMagnetPocketFeature() { return std::make_unique<MagnetPocketFeature>(); }
std::unique_ptr<features::FeatureType> makeBearingPocketFeature() { return std::make_unique<BearingPocketFeature>(); }

features::CommandDescriptor magnetPocketCommand() {
    using namespace describe;
    features::CommandDescriptor d;
    d.id = "shapes.magnet_pocket";
    d.name = "Magnet Pocket";
    d.description = "A pocket that holds a round or square magnet flush with the face.";
    d.group = "Shapes";
    d.featureType = "magnet_pocket";
    d.icon = icon(
        R"(<path class="top" d="M8 35L32 47L56 35L32 23Z"/>)"
        R"(<path class="left" d="M8 35L32 47L32 61L8 49Z"/>)"
        R"(<path class="right" d="M32 47L56 35L56 49L32 61Z"/>)"
        R"(<ellipse class="hole" cx="32" cy="35" rx="13" ry="6.5"/>)"
        R"(<path class="accent-left" d="M18 3V15A14 14 0 0 0 46 15V3H37V15A5 5 0 0 1 27 15V3Z"/>)"
        R"(<rect class="top" x="18" y="3" width="9" height="7"/>)"
        R"(<rect class="top" x="37" y="3" width="9" height="7"/>)");
    d.inputs = placement();
    d.inputs.push_back(pick("points", "More pockets", features::InputKind::Point, true, "Further pocket centres."));
    d.inputs.back().multiple = true;
    d.inputs.push_back(choice("shape", "Shape", "round", {{"round", "Round"}, {"square", "Square"}}, "Magnet shape."));
    d.inputs.push_back(length("diameter", "Diameter", 6, 0.5, 200, "Magnet diameter (side of a square magnet)."));
    d.inputs.push_back(length("depth", "Height", 2, 0.2, 100, "Magnet height; the pocket adds the clearance."));
    d.inputs.push_back(choice("fit", "Fit", "press", {{"press", "Press fit"}, {"slip", "Slip fit (glue)"}},
                              "Press holds the magnet; slip leaves room for glue."));
    d.inputs.push_back(visibleWhen(length("interference", "Interference", 0.1, 0, 1,
                                          "How much tighter than the calibrated clearance a press fit is."),
                                   "fit", "press"));
    d.inputs.push_back(flag("pry", "Pry slot", false, "A slot to lever the magnet out."));
    d.inputs.push_back(visibleWhen(length("pryWidth", "Slot width", 1.5, 0.5, 10, "Width of the pry slot."), "pry", "true"));
    d.inputs.push_back(clearance());
    d.arrows = {arrow("depth", "face-center:face", "normal"), arrow("diameter", "face-center:face", "radial")};
    return d;
}

features::CommandDescriptor bearingPocketCommand() {
    using namespace describe;
    features::CommandDescriptor d;
    d.id = "shapes.bearing_pocket";
    d.name = "Bearing Pocket";
    d.description = "A press-fit pocket for a ball or linear bearing, with a hole that clears the inner race.";
    d.group = "Shapes";
    d.featureType = "bearing_pocket";
    d.icon = icon(
        R"(<path class="top" d="M8 35L32 47L56 35L32 23Z"/>)"
        R"(<path class="left" d="M8 35L32 47L32 61L8 49Z"/>)"
        R"(<path class="right" d="M32 47L56 35L56 49L32 61Z"/>)"
        R"(<ellipse class="hole" cx="32" cy="35" rx="17" ry="8"/>)"
        R"(<path class="accent-round" d="M14 13V19A18 8.5 0 0 0 50 19V13Z"/>)"
        R"(<ellipse class="accent-top" cx="32" cy="13" rx="18" ry="8.5"/>)"
        R"(<ellipse class="hole" cx="32" cy="13" rx="8" ry="3.7"/>)");
    d.inputs = placement();
    d.inputs.push_back(pick("points", "More pockets", features::InputKind::Point, true, "Further pocket centres."));
    d.inputs.back().multiple = true;
    std::vector<InputChoice> sizes;
    for (const auto& b : bearingTable()) {
        char label[96];
        std::snprintf(label, sizeof label, "%s (%gx%gx%g)", b.name.c_str(), b.bore, b.outer, b.width);
        sizes.push_back({b.name, label});
    }
    sizes.push_back({"custom", "Custom"});
    d.inputs.push_back(choice("bearing", "Bearing", "608", sizes, "Bearing size: bore x outer diameter x width."));
    d.inputs.push_back(visibleWhen(length("outerDiameter", "Outer diameter", 22, 1, 500, "Outer ring diameter."),
                                   "bearing", "custom"));
    d.inputs.push_back(visibleWhen(length("width", "Width", 7, 0.5, 200, "Bearing width."), "bearing", "custom"));
    d.inputs.push_back(visibleWhen(length("boreDiameter", "Bore", 8, 0.5, 500, "Bore diameter."), "bearing", "custom"));
    CommandInput depth = length("depth", "Depth", 7, 0.2, 500, "Pocket depth; the bearing width when empty.");
    depth.defaultValue = nullptr;
    depth.optional = true;
    d.inputs.push_back(depth);
    d.inputs.push_back(choice("fit", "Fit", "press", {{"press", "Press fit"}, {"slip", "Slip fit"}},
                              "Press holds the bearing; slip lets it slide in."));
    d.inputs.push_back(visibleWhen(length("interference", "Interference", 0.1, 0, 1,
                                          "How much tighter than the calibrated clearance a press fit is."),
                                   "fit", "press"));
    d.inputs.push_back(flag("shaftHole", "Shaft hole", true, "A through hole that clears the inner race."));
    d.inputs.push_back(clearance());
    d.arrows = {arrow("depth", "face-center:face", "normal")};
    return d;
}

}  // namespace modeler::generators
