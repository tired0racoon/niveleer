// Vent grille: a pattern of openings cut through a flat face, kept a margin
// away from the face boundary (and from holes in the face).
//
// Patterns: "slots" (parallel slots; slotLength 0 runs them across the whole
// region, clipped to it), "hex" (honeycomb), "round" (round holes on a
// honeycomb grid).
//
// params: face, position (pattern origin; default the face centre), rotation
//         and angle (both turn the pattern), pattern, margin, cellSize (slot
//         width, hexagon across flats, or hole diameter), bar (material
//         between openings), slotLength, depth (empty = through the wall
//         under the position), partialCells (keep openings cut by the
//         margin; slots that run across are always clipped)
// SPDX-License-Identifier: MIT
#include "shapes_internal.h"

#include "describe.h"
#include "support.h"

#include <BRepAlgoAPI_Common.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepOffsetAPI_MakeOffset.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <cmath>

namespace modeler::generators {

namespace {

using namespace support;
using features::FeatureContext;
using features::FeatureError;

// The face moved into the local frame and shrunk by the margin.
TopoDS_Shape regionOf(const TopoDS_Face& worldFace, const Frame& frame, double margin) {
    TopoDS_Face local = TopoDS::Face(moved(worldFace, toWorld(frame).Inverted()));
    if (margin < 1e-6) return local;
    try {
        BRepOffsetAPI_MakeOffset off(local, GeomAbs_Arc);
        off.Perform(-margin);
        if (!off.IsDone()) throw FeatureError("The margin is too large for this face");
        std::vector<TopoDS_Face> faces;
        for (TopExp_Explorer ex(off.Shape(), TopAbs_WIRE); ex.More(); ex.Next()) {
            BRepBuilderAPI_MakeFace mk(TopoDS::Wire(ex.Current()), true);
            if (mk.IsDone()) faces.push_back(mk.Face());
        }
        if (faces.empty()) throw FeatureError("The margin leaves nothing of this face");
        std::sort(faces.begin(), faces.end(), [](const TopoDS_Face& a, const TopoDS_Face& b) {
            return areaOf(a) > areaOf(b);
        });
        std::vector<TopoDS_Shape> holes(faces.begin() + 1, faces.end());
        TopoDS_Shape region = cut(faces.front(), holes, "Grille margin");
        if (areaOf(region) < 1e-6) throw FeatureError("The margin leaves nothing of this face");
        return region;
    } catch (const Standard_Failure&) {
        throw FeatureError("The margin is too large for this face");
    }
}

bool inside(const TopoDS_Shape& region, double x, double y) {
    for (TopExp_Explorer ex(region, TopAbs_FACE); ex.More(); ex.Next()) {
        BRepClass_FaceClassifier cls(TopoDS::Face(ex.Current()), gp_Pnt(x, y, 0), 1e-6);
        if (cls.State() == TopAbs_IN) return true;
    }
    return false;
}

struct Cell {
    std::vector<gp_Pnt2d> polygon;  // empty for round holes
    gp_Pnt2d centre;
    double radius = 0;  // round holes
};

class VentGrilleFeature final : public features::FeatureType {
public:
    std::string type() const override { return "vent_grille"; }
    std::string displayName() const override { return "Vent Grille"; }
    void execute(FeatureContext& ctx) const override {
        Placement place = placeOnFace(ctx);
        const std::string pattern = choiceIn(ctx, "pattern", "hex", {"slots", "hex", "round"}, "Pattern");
        const double margin = lengthIn(ctx, "margin", 3, 0, 1000, "Margin");
        const double s = lengthIn(ctx, "cellSize", pattern == "slots" ? 2.0 : 5.0, 0.4, 500, "Cell size");
        const double bar = lengthIn(ctx, "bar", 1.5, 0.3, 500, "Bar width");
        const double slotLength = lengthIn(ctx, "slotLength", 0, 0, 5000, "Slot length");
        const bool partial = ctx.flag("partialCells", false);
        if (ctx.has("angle")) place.frame = rotatedAboutNormal(place.frame, ctx.angle("angle"));

        const kernel::Body& body = *ctx.state().find(place.bodyId);
        const Vec3 n = place.frame.normal;
        double depth = ctx.has("depth") ? lengthIn(ctx, "depth", 1, 0.1, 5000, "Depth") : 0.0;
        if (depth <= 0) {
            const double t = thicknessAlong(body.shape, fromLocal(place.frame, {0, 0, -1e-4}), {-n.x, -n.y, -n.z});
            if (t <= 0) throw FeatureError("The grille position is not over the part");
            depth = t + 0.05;
        }

        const TopoDS_Shape region = regionOf(placementFace(ctx, place), place.frame, margin);
        const auto [lo, hi] = localBounds(region, Frame{});
        const double pitch = s + bar;

        std::vector<Cell> cells;
        std::vector<TopoDS_Shape> faces;
        bool clip = partial;
        if (pattern == "slots") {
            if (slotLength <= 0) {
                clip = true;  // strips across the whole region, clipped to it
                const double y0 = std::floor((lo.Y()) / pitch) * pitch;
                for (double y = y0; y <= hi.Y(); y += pitch)
                    faces.push_back(polygonFace({{lo.X() - 1, y - s / 2}, {hi.X() + 1, y - s / 2},
                                                 {hi.X() + 1, y + s / 2}, {lo.X() - 1, y + s / 2}}));
            } else {
                if (slotLength < s) throw FeatureError("Slots must be longer than they are wide");
                const double period = slotLength + bar;
                int row = 0;
                for (double y = std::floor(lo.Y() / pitch) * pitch; y <= hi.Y(); y += pitch, ++row) {
                    const double shift = (row % 2) ? period / 2 : 0.0;
                    for (double x = std::floor(lo.X() / period) * period - period + shift; x <= hi.X() + period;
                         x += period) {
                        Cell c;
                        c.centre = gp_Pnt2d(x, y);
                        const double hx = slotLength / 2, hy = s / 2;
                        c.polygon = {{x - hx, y - hy}, {x + hx, y - hy}, {x + hx, y + hy}, {x - hx, y + hy}};
                        cells.push_back(c);
                    }
                }
            }
        } else {
            // Honeycomb grid: columns pitch * sqrt(3)/2 apart, every other one shifted by half a pitch.
            const double dx = pitch * std::sqrt(3.0) / 2;
            const int i0 = static_cast<int>(std::floor(lo.X() / dx)) - 1, i1 = static_cast<int>(std::ceil(hi.X() / dx)) + 1;
            const int j0 = static_cast<int>(std::floor(lo.Y() / pitch)) - 1, j1 = static_cast<int>(std::ceil(hi.Y() / pitch)) + 1;
            const double R = s / std::sqrt(3.0);  // hexagon corner radius
            for (int i = i0; i <= i1; ++i)
                for (int j = j0; j <= j1; ++j) {
                    Cell c;
                    const double x = i * dx, y = j * pitch + ((i % 2 != 0) ? pitch / 2 : 0.0);
                    c.centre = gp_Pnt2d(x, y);
                    if (pattern == "round") {
                        c.radius = s / 2;
                    } else {
                        for (int k = 0; k < 6; ++k)
                            c.polygon.emplace_back(x + R * std::cos(k * kPi / 3), y + R * std::sin(k * kPi / 3));
                    }
                    cells.push_back(c);
                }
        }
        if (cells.size() > 40000) throw FeatureError("The pattern has too many openings: make the cells larger");

        for (const Cell& c : cells) {
            bool keep = true;
            if (!clip) {
                std::vector<gp_Pnt2d> samples = c.polygon;
                samples.push_back(c.centre);
                if (c.radius > 0)
                    for (int k = 0; k < 8; ++k)
                        samples.emplace_back(c.centre.X() + c.radius * std::cos(k * kPi / 4),
                                             c.centre.Y() + c.radius * std::sin(k * kPi / 4));
                // Midpoints of the polygon sides too.
                for (std::size_t k = 0; k < c.polygon.size(); ++k) {
                    const auto& a = c.polygon[k];
                    const auto& b = c.polygon[(k + 1) % c.polygon.size()];
                    samples.emplace_back((a.X() + b.X()) / 2, (a.Y() + b.Y()) / 2);
                }
                for (const auto& p : samples) keep = keep && inside(region, p.X(), p.Y());
            } else {
                keep = c.centre.X() > lo.X() - s && c.centre.X() < hi.X() + s && c.centre.Y() > lo.Y() - s &&
                       c.centre.Y() < hi.Y() + s;
            }
            if (!keep) continue;
            if (pattern == "slots" && !c.polygon.empty()) {
                const double len = c.polygon[1].X() - c.polygon[0].X();
                faces.push_back(faceOf(roundedRectWire(len, s, s / 2 - 1e-4, 0, c.centre.X(), c.centre.Y())));
            } else {
                faces.push_back(c.radius > 0 ? circleFace(c.centre.X(), c.centre.Y(), c.radius) : polygonFace(c.polygon));
            }
        }
        if (faces.empty()) throw FeatureError("No opening fits inside the margin: make the cells smaller or the margin narrower");
        if (faces.size() > 2000)
            ctx.warn("The grille has " + std::to_string(faces.size()) + " openings; recompute will be slow");

        TopoDS_Shape openings = compound(faces);
        if (clip) {
            openings = common(openings, region, "Grille clip");
            if (areaOf(openings) < 1e-6) throw FeatureError("No opening falls inside the margin");
        }
        // Up from just above the face, down through the wall.
        gp_Trsf lift;
        lift.SetTranslation(gp_Vec(0, 0, 0.01));
        const TopoDS_Shape tool = prismZ(moved(openings, lift), -(depth + 0.01));
        const std::string fid = ctx.featureId();
        cutFrom(ctx, place.bodyId, placedBody(fid, "", tool, toWorld(place.frame), fid, [](const TopoDS_Face& f) {
                    const gp_Vec nn = localNormal(f);
                    if (nn.Magnitude() > 0.5 && std::abs(nn.Z()) > 0.99) return std::string("vent.floor");
                    return std::string("vent.wall");
                }));
    }
};

}  // namespace

std::unique_ptr<features::FeatureType> makeVentGrilleFeature() { return std::make_unique<VentGrilleFeature>(); }

features::CommandDescriptor ventGrilleCommand() {
    using namespace describe;
    features::CommandDescriptor d;
    d.id = "shapes.vent_grille";
    d.name = "Vent Grille";
    d.description = "Slots, a honeycomb or round holes cut through a face, a margin away from its edges.";
    d.group = "Shapes";
    d.featureType = "vent_grille";
    d.icon = icon(
        R"(<rect class="top" x="5" y="5" width="54" height="54" rx="6"/>)"
        R"(<rect class="accent-left" x="14" y="14" width="36" height="8" rx="4"/>)"
        R"(<rect class="accent-left" x="14" y="28" width="36" height="8" rx="4"/>)"
        R"(<rect class="accent-left" x="14" y="42" width="36" height="8" rx="4"/>)");
    d.inputs = placement();
    d.inputs.push_back(choice("pattern", "Pattern", "hex", {{"hex", "Honeycomb"}, {"slots", "Slots"}, {"round", "Round holes"}},
                              "Shape of the openings."));
    d.inputs.push_back(length("margin", "Margin", 3, 0, 1000, "Solid border kept along the face edges."));
    d.inputs.push_back(length("cellSize", "Cell size", 5, 0.4, 500, "Slot width, hexagon across flats or hole diameter."));
    d.inputs.push_back(length("bar", "Bar width", 1.5, 0.3, 500, "Material left between openings."));
    d.inputs.push_back(angle("angle", "Angle", 0, -360, 360, "Turns the pattern."));
    d.inputs.push_back(visibleWhen(length("slotLength", "Slot length", 0, 0, 5000,
                                          "Length of each slot; 0 runs the slots across the whole face."),
                                   "pattern", "slots"));
    CommandInput depth = length("depth", "Depth", 2, 0.1, 5000, "Cut depth; through the wall when empty.");
    depth.defaultValue = nullptr;
    depth.optional = true;
    d.inputs.push_back(depth);
    d.inputs.push_back(flag("partialCells", "Partial openings", false, "Keep openings cut short by the margin."));
    d.arrows = {arrow("margin", "face-center:face", "x"), arrow("cellSize", "face-center:face", "y")};
    return d;
}

}  // namespace modeler::generators
