// Holes for fasteners: heat-set insert holes, clearance bolt holes with
// counterbore or countersink, and nut traps (pocket or side slot).
//
// Each hole is one solid of revolution (bore, steps and chamfers in a single
// profile) cut into the target body, so the result is exact and the new faces
// get names from their role: "<featureId>:bore", ":chamfer", ":counterbore",
// ":seat", ":floor", ...
// SPDX-License-Identifier: MIT
#include "hole_features.h"

#include "modeler/features/fit.h"
#include "modeler/generators/fasteners.h"
#include "placement.h"
#include "thread_geometry.h"

#include <TopoDS.hxx>

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace modeler::generators::detail {

namespace {

using features::FeatureContext;
using features::FeatureError;

// Above the face, so the cut never leaves a skin.
constexpr double kLead = 0.5;

struct Named {
    double value;
    std::string role;
};

// Names hole faces: cylinders by radius, horizontal planes by depth, cones
// and anything else by fixed roles.
FaceRole holeRoles(const gp_Ax3& frame, std::vector<Named> radii, std::vector<Named> depths,
                   std::string coneRole = "chamfer", std::string wallRole = "wall") {
    return [=](const TopoDS_Face& f) -> std::string {
        const FaceInfo info = faceInfo(f, frame);
        switch (info.kind) {
            case FaceInfo::Kind::Cylinder: {
                const Named* best = nullptr;
                for (const auto& r : radii)
                    if (!best || std::abs(r.value - info.radius) < std::abs(best->value - info.radius)) best = &r;
                return best ? best->role : "bore";
            }
            case FaceInfo::Kind::Cone: return coneRole;
            case FaceInfo::Kind::Plane: {
                if (std::abs(info.normal.Z()) < 0.5) return wallRole;
                if (info.z < -kLead / 2) return "entry";
                const Named* best = nullptr;
                for (const auto& d : depths)
                    if (!best || std::abs(d.value - info.z) < std::abs(best->value - info.z)) best = &d;
                return best ? best->role : "floor";
            }
            default: return "surface";
        }
    };
}

std::string sizeName(const FeatureContext& ctx, const std::string& fallback) { return ctx.string("size", fallback); }

MetricSize requireMetric(const std::string& name) {
    auto s = findMetricSize(name);
    if (!s) throw FeatureError("Unknown metric size '" + name + "' (use M2 to M20)");
    return *s;
}

double depthOrThrough(FeatureContext& ctx, const std::string& key, double fallback, const kernel::Body& body,
                      const gp_Ax3& frame, bool* through) {
    const double d = ctx.has(key) ? ctx.length(key) : fallback;
    if (d < 0) throw FeatureError("The depth cannot be negative");
    *through = d <= 1e-9;
    return *through ? throughLength(body, frame) : d;
}

// ----- insert_hole -----

class InsertHoleFeature final : public features::FeatureType {
public:
    std::string type() const override { return "insert_hole"; }
    std::string displayName() const override { return "Heat-Set Insert Hole"; }
    void execute(FeatureContext& ctx) const override {
        const FacePlacement at = facePlacement(ctx);
        const double c = clearance(ctx);
        const std::string size = sizeName(ctx, "M3");

        double diameter = 0, depth = 0, screw = 0;
        if (size == "custom") {
            diameter = lengthIn(ctx, "diameter", 4.0, 0.5, 50, "The insert hole diameter");
            depth = lengthIn(ctx, "depth", 6.0, 0.3, 200, "The insert hole depth");
            screw = lengthIn(ctx, "reliefDiameter", std::max(0.3, diameter * 0.75), 0.2, diameter, "The relief diameter");
        } else {
            auto ins = findInsertSize(size);
            if (!ins) throw FeatureError("Unknown insert size '" + size + "' (use M2, M2.5, M3, M4, M5 or custom)");
            // The table is for the default clearance; a calibrated one moves the hole
            // by the same amount as any other hole.
            diameter = ins->holeDiameter + 2 * (c - features::kDefaultFitClearance);
            depth = ctx.has("depth") ? lengthIn(ctx, "depth", ins->holeDepth, 0.3, 200, "The insert hole depth")
                                     : ins->holeDepth;
            screw = requireMetric(size).diameter + 2 * c;
        }
        if (diameter <= 0.2) throw FeatureError("The clearance makes the insert hole too small");
        const double r = diameter / 2;
        const double chamfer = lengthIn(ctx, "chamfer", 0.5, 0.0, r, "The entry chamfer");
        const bool relief = ctx.flag("relief", false);
        const double reliefDepth = relief ? lengthIn(ctx, "reliefDepth", 2.0, 0.1, 100, "The relief depth") : 0.0;
        const double rr = std::min(screw / 2, r - 0.1);
        if (chamfer >= depth) throw FeatureError("The entry chamfer must be shallower than the hole");

        std::vector<std::pair<double, double>> rz;
        rz.emplace_back(0, -kLead);
        if (chamfer > 1e-9) {
            rz.emplace_back(r + chamfer + kLead, -kLead);
            rz.emplace_back(r, chamfer);
        } else {
            rz.emplace_back(r, -kLead);
        }
        rz.emplace_back(r, depth);
        if (relief && rr > 0.05) {
            rz.emplace_back(rr, depth);
            rz.emplace_back(rr, depth + reliefDepth);
            rz.emplace_back(0, depth + reliefDepth);
        } else {
            rz.emplace_back(0, depth);
        }
        const TopoDS_Shape tool = revolvePolygon(at.frame, rz);
        cutBody(ctx, at.bodyId,
                {namedBody(ctx.featureId(), ctx.featureId(), tool,
                           holeRoles(at.frame, {{r, "bore"}, {rr, "relief"}},
                                     {{depth, relief ? "step" : "floor"}, {depth + reliefDepth, "floor"}}))});
    }
};

// ----- bolt_hole -----

class BoltHoleFeature final : public features::FeatureType {
public:
    std::string type() const override { return "bolt_hole"; }
    std::string displayName() const override { return "Bolt Hole"; }
    void execute(FeatureContext& ctx) const override {
        const FacePlacement at = facePlacement(ctx);
        const double c = clearance(ctx);
        const MetricSize m = requireMetric(sizeName(ctx, "M3"));
        const kernel::Body& body = *ctx.state().find(at.bodyId);

        const std::string fit = ctx.string("fit", "fit");
        double d = 0;
        if (fit == "fit") d = m.diameter + 2 * c;
        else if (fit == "fine") d = m.holeFine;
        else if (fit == "normal") d = m.holeNormal;
        else if (fit == "coarse") d = m.holeCoarse;
        else throw FeatureError("Unknown fit '" + fit + "' (use fit, fine, normal or coarse)");
        if (ctx.has("diameter")) d = lengthIn(ctx, "diameter", d, 0.3, 100, "The hole diameter");
        const double r = d / 2;

        bool through = false;
        const double depth = depthOrThrough(ctx, "depth", 0.0, body, at.frame, &through);
        const std::string head = ctx.string("head", "counterbore");

        std::vector<std::pair<double, double>> rz{{0, -kLead}};
        std::vector<Named> radii{{r, "bore"}}, depths{{depth, "floor"}};
        std::string coneRole = "chamfer";
        if (head == "counterbore") {
            const double cbD = ctx.has("cbDiameter") ? lengthIn(ctx, "cbDiameter", 0, d + 0.1, 200, "The counterbore diameter")
                                                     : m.socketHeadDiameter + 2 * c;
            const double cbDepth = ctx.has("cbDepth") ? lengthIn(ctx, "cbDepth", 0, 0.1, 200, "The counterbore depth")
                                                      : m.socketHeadHeight + c;
            if (cbD <= d) throw FeatureError("The counterbore must be wider than the hole");
            if (cbDepth >= depth) throw FeatureError("The counterbore must be shallower than the hole");
            rz.emplace_back(cbD / 2, -kLead);
            rz.emplace_back(cbD / 2, cbDepth);
            rz.emplace_back(r, cbDepth);
            radii.push_back({cbD / 2, "counterbore"});
            depths.push_back({cbDepth, "seat"});
        } else if (head == "countersink") {
            const double csD = ctx.has("csDiameter") ? lengthIn(ctx, "csDiameter", 0, d + 0.1, 200, "The countersink diameter")
                                                     : m.countersunkHeadDiameter + 2 * c;
            if (csD <= d) throw FeatureError("The countersink must be wider than the hole");
            const double h = (csD - d) / 2;  // 90 degrees: as deep as it is wide per side
            if (h >= depth) throw FeatureError("The countersink is deeper than the hole");
            rz.emplace_back(csD / 2 + kLead, -kLead);
            rz.emplace_back(r, h);
            coneRole = "countersink";
        } else if (head == "none") {
            rz.emplace_back(r, -kLead);
        } else {
            throw FeatureError("Unknown head '" + head + "' (use none, counterbore or countersink)");
        }
        rz.emplace_back(r, depth);
        rz.emplace_back(0, depth);
        const TopoDS_Shape tool = revolvePolygon(at.frame, rz);
        cutBody(ctx, at.bodyId,
                {namedBody(ctx.featureId(), ctx.featureId(), tool, holeRoles(at.frame, radii, depths, coneRole))});
    }
};

// ----- nut_trap -----

class NutTrapFeature final : public features::FeatureType {
public:
    std::string type() const override { return "nut_trap"; }
    std::string displayName() const override { return "Nut Trap"; }
    void execute(FeatureContext& ctx) const override {
        const FacePlacement at = facePlacement(ctx);
        const double c = clearance(ctx);
        const MetricSize m = requireMetric(sizeName(ctx, "M3"));
        const kernel::Body& body = *ctx.state().find(at.bodyId);
        const std::string style = ctx.string("style", "pocket");
        if (style != "pocket" && style != "slot") throw FeatureError("Unknown nut trap style '" + style + "' (use pocket or slot)");

        const double s = m.nutAcrossFlats + 2 * c;
        const double height = ctx.has("nutHeight") ? lengthIn(ctx, "nutHeight", 0, 0.2, 100, "The pocket height")
                                                   : m.nutHeight + 2 * c;
        const double depth = lengthIn(ctx, "depth", style == "slot" ? 2.0 : 0.0, 0.0, 1000, "The nut depth");
        const double top = depth <= 1e-9 ? -kLead : depth;       // pocket starts here
        const double bottom = depth + height;                     // and ends here
        const double layer = lengthIn(ctx, "sacrificialLayer", 0.0, 0.0, 5.0, "The sacrificial layer");
        const std::string side = ctx.string("layerSide", "far");
        if (side != "far" && side != "near") throw FeatureError("Unknown layer side '" + side + "' (use far or near)");

        std::vector<kernel::Body> tools;

        // The pocket: a hexagon, or a hexagon that runs out of the body along X.
        std::vector<std::pair<double, double>> outline = hexagon(s);
        if (style == "slot") {
            const auto [lo, hi] = kernel::boundingBox(body);
            const double reach = std::hypot(hi.x - lo.x, hi.y - lo.y, hi.z - lo.z) + s + 1.0;
            if (reach > 1e5) throw FeatureError("The body is too large for a side slot");
            const double rc = s / std::sqrt(3.0);
            outline = {{-rc, 0}, {-rc / 2, -s / 2}, {reach, -s / 2}, {reach, s / 2}, {-rc / 2, s / 2}};
        }
        const TopoDS_Shape pocket = polygonPrism(at.frame, outline, top, bottom - top);
        tools.push_back(namedBody(ctx.featureId() + ".pocket", ctx.featureId(), pocket,
                                  holeRoles(at.frame, {}, {{top, "pocketTop"}, {bottom, "pocketFloor"}}, "chamfer",
                                            "pocketWall")));

        // The bolt hole through the nut, optionally closed by a thin layer that
        // makes the pocket roof a full bridge (drilled out after printing).
        if (ctx.flag("boltHole", true)) {
            const double rb = (ctx.has("holeDiameter") ? lengthIn(ctx, "holeDiameter", 0, 0.3, 100, "The bolt hole diameter")
                                                       : m.diameter + 2 * c) / 2;
            if (rb * 2 >= s) throw FeatureError("The bolt hole is wider than the nut");
            bool through = false;
            const double end = depthOrThrough(ctx, "holeDepth", 0.0, body, at.frame, &through);
            if (end <= bottom && !through) throw FeatureError("The bolt hole must go deeper than the nut pocket");
            std::vector<std::pair<double, double>> spans;  // [z0, z1] of bolt hole pieces
            if (layer > 1e-9 && side == "far") {
                if (depth > 1e-9) spans.emplace_back(-kLead, depth + 0.01);
                if (bottom + layer < end) spans.emplace_back(bottom + layer, end);
            } else if (layer > 1e-9 && side == "near") {
                if (depth <= layer) throw FeatureError("A near-side layer needs the nut deeper than the layer");
                spans.emplace_back(-kLead, depth - layer);
                spans.emplace_back(bottom - 0.01, end);
            } else {
                spans.emplace_back(-kLead, end);
            }
            int k = 0;
            for (const auto& [z0, z1] : spans) {
                if (z1 - z0 < 1e-6) continue;
                const TopoDS_Shape hole = revolvePolygon(at.frame, {{0, z0}, {rb, z0}, {rb, z1}, {0, z1}});
                tools.push_back(namedBody(ctx.featureId() + ".hole" + std::to_string(++k), ctx.featureId(), hole,
                                          holeRoles(at.frame, {{rb, "bore"}}, {{z0, "layer"}, {z1, "floor"}})));
            }
        }
        cutBody(ctx, at.bodyId, tools);
    }

};

}  // namespace

void registerHoleFeatures(features::FeatureRegistry& registry) {
    registry.add(std::make_unique<InsertHoleFeature>());
    registry.add(std::make_unique<BoltHoleFeature>());
    registry.add(std::make_unique<NutTrapFeature>());
}

}  // namespace modeler::generators::detail
