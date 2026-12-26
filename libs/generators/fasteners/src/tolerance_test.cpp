// The `tolerance_test` feature: a calibration piece for the fit clearance.
//
// A plate with one station per clearance (start, start + step, ... stop). In
// the "pegs" style each station is a round hole of pegDiameter + 2 * c with a
// peg of pegDiameter standing in it, printed in place: after printing, the
// pegs that come out freely show which clearance the printer needs. In the
// "slots" style the stations are rectangular slots with sliders, for sliding
// fits. With layout "separate" the pegs or sliders stand in a row in front of
// the plate instead, to be tried in the holes one by one.
//
// Stations are marked on the plate so they can be told apart after printing,
// without text: below each hole, a notch counts five and a dot counts one
// (station 7 = one notch and two dots). A bevelled corner marks station 1.
//
// Bodies: the plate keeps the feature id, pegs are "<featureId>.b1" ...
// SPDX-License-Identifier: MIT
#include "hole_features.h"
#include "modeler/generators/fasteners.h"
#include "placement.h"

#include <gp_Ax1.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <stdexcept>

namespace modeler::generators::detail {

namespace {

using features::FeatureContext;
using features::FeatureError;

constexpr double kEdge = 3.0;          // plate margin
constexpr double kMarkDepth = 0.6;     // dots and notches
constexpr double kMarkPitch = 1.5;     // spacing of marks
constexpr double kDotDiameter = 0.9;
constexpr double kNotchWidth = 0.7, kNotchLength = 2.4;

class ToleranceTestFeature final : public features::FeatureType {
public:
    std::string type() const override { return "tolerance_test"; }
    std::string displayName() const override { return "Tolerance Test"; }
    void execute(FeatureContext& ctx) const override {
        const std::string style = ctx.string("style", "pegs");
        if (style != "pegs" && style != "slots") throw FeatureError("Unknown test style '" + style + "' (use pegs or slots)");
        const std::string layout = ctx.string("layout", "in_place");
        if (layout != "in_place" && layout != "separate")
            throw FeatureError("Unknown layout '" + layout + "' (use in_place or separate)");
        const double start = lengthIn(ctx, "start", 0.1, 0.0, 2.0, "The first clearance");
        const double stop = lengthIn(ctx, "stop", 0.5, 0.0, 2.0, "The last clearance");
        const double step = lengthIn(ctx, "step", 0.05, 0.005, 1.0, "The clearance step");
        std::vector<double> clearances;
        try {
            clearances = testClearances(start, stop, step);
        } catch (const std::invalid_argument& e) {
            throw FeatureError(e.what());
        }
        if (clearances.size() > 20) throw FeatureError("Too many stations (at most 20); use a larger step");
        const double cMax = clearances.back();
        const int n = static_cast<int>(clearances.size());

        const double size = lengthIn(ctx, "pegDiameter", style == "pegs" ? 5.0 : 4.0, 1.0, 30.0,
                                     style == "pegs" ? "The peg diameter" : "The slider width");
        const double slotLength = lengthIn(ctx, "slotLength", 10.0, 2.0, 60.0, "The slot length");
        const double thickness = lengthIn(ctx, "plateThickness", 4.0, 1.0, 30.0, "The plate thickness");
        const double pegHeight = lengthIn(ctx, "pegHeight", thickness + 3.0, 0.5, 100.0, "The peg height");

        // Station layout along X; holes in a row, marks in a row behind them.
        const double holeY = style == "pegs" ? size + 2 * cMax : slotLength + 2 * cMax;  // hole extent along Y
        const double holeX = size + 2 * cMax;                                              // and along X
        const int maxMarks = n / 5 + 4;
        const double pitch = std::max({holeX + 3.0, maxMarks * kMarkPitch + 1.5, 7.0});
        const double plateX = n * pitch + 2 * kEdge;
        const double yHole = kEdge + holeY / 2;
        const double yMark = kEdge + holeY + 1.0 + kNotchLength / 2;
        const double plateY = yMark + kNotchLength / 2 + kEdge;

        const std::string fid = ctx.featureId();
        kernel::Body plate = kernel::makeBox(fid, {0, 0, 0}, plateX, plateY, thickness);
        std::vector<kernel::Body> tools;
        std::vector<kernel::Body> parts;
        for (int i = 0; i < n; ++i) {
            const double c = clearances[static_cast<std::size_t>(i)];
            const double x = kEdge + pitch * (i + 0.5);
            const std::string tag = std::to_string(i + 1);
            // The hole (through the plate) and its peg or slider.
            if (style == "pegs") {
                tools.push_back(kernel::makeCylinder(fid + ".hole" + tag, {x, yHole, -1}, {0, 0, 1}, size / 2 + c, thickness + 2));
            } else {
                const double w = size + 2 * c, l = slotLength + 2 * c;
                tools.push_back(kernel::makeBox(fid + ".slot" + tag, {x - w / 2, yHole - l / 2, -1}, w, l, thickness + 2));
            }
            const double py = layout == "in_place" ? yHole : -(holeY / 2 + 2.0);
            kernel::Body part = style == "pegs"
                                    ? kernel::makeCylinder(fid + ".b" + tag, {x, py, 0}, {0, 0, 1}, size / 2, pegHeight)
                                    : kernel::makeBox(fid + ".b" + tag, {x - size / 2, py - slotLength / 2, 0}, size,
                                                      slotLength, pegHeight);
            parts.push_back(std::move(part));

            // Tally marks: notches of five, then dots.
            const int notches = (i + 1) / 5, dots = (i + 1) % 5;
            const int marks = notches + dots;
            double mx = x - (marks - 1) * kMarkPitch / 2;
            for (int k = 0; k < notches; ++k, mx += kMarkPitch)
                tools.push_back(kernel::makeBox(fid + ".notch" + tag + "_" + std::to_string(k + 1),
                                                {mx - kNotchWidth / 2, yMark - kNotchLength / 2, thickness - kMarkDepth},
                                                kNotchWidth, kNotchLength, kMarkDepth + 1));
            for (int k = 0; k < dots; ++k, mx += kMarkPitch)
                tools.push_back(kernel::makeCylinder(fid + ".dot" + tag + "_" + std::to_string(k + 1),
                                                     {mx, yMark, thickness - kMarkDepth}, {0, 0, 1}, kDotDiameter / 2,
                                                     kMarkDepth + 1));
        }
        // Station 1: a bevelled corner (a box turned 45 degrees about Z).
        {
            kernel::Body corner = kernel::makeBox(fid + ".corner", {-2.0, -2.0, -1}, 4.0, 4.0, thickness + 2);
            gp_Trsf rot;
            rot.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), std::numbers::pi / 4);
            tools.push_back(kernel::transformed(corner, rot));
        }
        try {
            plate = kernel::boolean(kernel::BooleanOp::Cut, plate, tools, fid);
        } catch (const kernel::KernelError& e) {
            throw FeatureError(std::string("Could not build the test plate: ") + e.what());
        }

        // Place it: at `position` on XY, or on a picked face.
        gp_Ax3 target;
        if (ctx.has("face") && !ctx.string("face").empty()) {
            const FacePlacement at = facePlacement(ctx);
            target = gp_Ax3(at.frame.Location(), at.frame.Direction().Reversed(), at.frame.XDirection());
        } else {
            const kernel::Vec3 p = ctx.point("position", {0, 0, 0});
            target = rotated(gp_Ax3(gp_Pnt(p.x, p.y, p.z), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)),
                             ctx.has("rotation") ? ctx.angle("rotation") : 0.0);
        }
        gp_Trsf place;
        place.SetTransformation(target, gp_Ax3());  // local coordinates in `target` to world
        features::ModelState& st = ctx.state();
        st.add(kernel::transformed(plate, place));
        for (auto& p : parts) st.add(kernel::transformed(p, place));
    }
};

}  // namespace

void registerToleranceTestFeature(features::FeatureRegistry& registry) {
    registry.add(std::make_unique<ToleranceTestFeature>());
}

}  // namespace modeler::generators::detail
