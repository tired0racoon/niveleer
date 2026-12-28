// Bins and baseplates for the Gridfinity storage system.
//
// Gridfinity is an open, MIT-licensed system created by Zack Freedman. The
// dimensions below are its public dimensions, as documented by the community
// (gridfinity.xyz, the Gridfinity Rebuilt project, MIT): no code or model
// files were copied.
//   grid 42 mm, height unit 7 mm, bins 0.5 mm smaller than the grid;
//   bin corner radius 3.75 mm; baseplate corner radius 4 mm;
//   bin foot, from the bottom: 0.8 mm at 45 deg, 1.8 mm straight, 2.15 mm at
//   45 deg (4.75 mm high, 2.95 mm inset at the bottom);
//   baseplate opening, from the bottom: 0.7 mm at 45 deg, 1.8 mm straight,
//   2.15 mm at 45 deg (4.65 mm deep);
//   stacking lip, from its bottom: 0.7 mm at 45 deg, 1.8 mm straight, 1.9 mm
//   at 45 deg (4.4 mm high, 2.6 mm inset at the bottom);
//   magnet holes 6.5 mm x 2.4 mm, screw holes 3 mm, both 13 mm from the cell
//   centre along x and y (8 mm from the bin side).
// A bin of h units is 7 h mm tall from the bottom of its feet to the top of
// its walls; the stacking lip stands on top of that.
//
// gridfinity_bin params: face (optional), position, rotation, unitsX, unitsY,
//   heightUnits, divisionsX, divisionsY, lip (flag), magnets (flag), screws
//   (flag), wall
// gridfinity_baseplate params: face (optional), position, rotation, unitsX,
//   unitsY, magnets (flag: adds a floor with magnet holes)
// SPDX-License-Identifier: MIT
#include "shapes_internal.h"

#include "describe.h"
#include "modeler/generators/shapes.h"
#include "support.h"

#include <algorithm>
#include <cmath>

namespace modeler::generators {

namespace {

using namespace support;
using features::FeatureContext;
using features::FeatureError;
using namespace gridfinity;

constexpr double kBinRadius = 3.75;
constexpr double kPlateRadius = 4.0;
constexpr double kMagnetDiameter = 6.5, kMagnetDepth = 2.4;
constexpr double kScrewDiameter = 3.0, kScrewDepth = 6.0;
constexpr double kHoleOffset = 13.0;
constexpr double kPlateDepth = 4.65;

struct Section {
    double inset, z;
};

// Ruled loft through rounded rectangles of a w x d outline shrunk by `inset`
// at each height; corner radius r - inset (kept above 0.3 mm).
TopoDS_Shape steppedLoft(double w, double d, double r, const std::vector<Section>& sections, double cx = 0,
                         double cy = 0) {
    std::vector<TopoDS_Wire> wires;
    for (const auto& s : sections)
        wires.push_back(roundedRectWire(w - 2 * s.inset, d - 2 * s.inset, std::max(r - s.inset, 0.3), s.z, cx, cy));
    return loft(wires, true);
}

std::vector<gp_Pnt2d> cellCentres(int nx, int ny) {
    std::vector<gp_Pnt2d> out;
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < ny; ++j) out.emplace_back((i - (nx - 1) / 2.0) * kPitch, (j - (ny - 1) / 2.0) * kPitch);
    return out;
}

std::vector<TopoDS_Shape> cornerHoles(const std::vector<gp_Pnt2d>& cells, double diameter, double z0, double depth) {
    std::vector<TopoDS_Shape> out;
    for (const auto& c : cells)
        for (double sx : {-1.0, 1.0})
            for (double sy : {-1.0, 1.0})
                out.push_back(cylinder(gp_Pnt(c.X() + sx * kHoleOffset, c.Y() + sy * kHoleOffset, z0), gp_Dir(0, 0, 1),
                                       diameter / 2, depth));
    return out;
}

class GridfinityBinFeature final : public features::FeatureType {
public:
    std::string type() const override { return "gridfinity_bin"; }
    std::string displayName() const override { return "Gridfinity Bin"; }
    void execute(FeatureContext& ctx) const override {
        const Placement place = placeOnFace(ctx, false);
        const int nx = intIn(ctx, "unitsX", 1, 1, 12, "Units along x");
        const int ny = intIn(ctx, "unitsY", 1, 1, 12, "Units along y");
        const int nh = intIn(ctx, "heightUnits", 3, 2, 30, "Height units");
        const int dx = intIn(ctx, "divisionsX", 1, 1, 20, "Divisions along x");
        const int dy = intIn(ctx, "divisionsY", 1, 1, 20, "Divisions along y");
        const bool lip = ctx.flag("lip", true);
        const bool magnets = ctx.flag("magnets", false);
        const bool screws = ctx.flag("screws", false);
        const double wall = lengthIn(ctx, "wall", 1.2, 0.8, 2.5, "Wall");

        const double W = nx * kPitch - kBinGap, D = ny * kPitch - kBinGap;
        const double top = nh * kHeightUnit;  // top of the walls
        const double floorZ = kHeightUnit;
        const auto cells = cellCentres(nx, ny);

        // Feet, one per cell, and the block above them.
        std::vector<TopoDS_Shape> parts;
        const double foot = kPitch - kBinGap;
        for (const auto& c : cells)
            parts.push_back(steppedLoft(foot, foot, kBinRadius, {{2.95, 0}, {2.15, 0.8}, {2.15, 2.6}, {0, kBaseHeight}},
                                        c.X(), c.Y()));
        parts.push_back(prismZ(faceOf(roundedRectWire(W, D, kBinRadius, kBaseHeight)), top + (lip ? kLipHeight : 0) - kBaseHeight));
        TopoDS_Shape bin = fuse(parts, "Gridfinity bin");

        // The inside: straight walls, then the stacking lip profile with a 45 deg support under it.
        TopoDS_Shape cavity;
        if (lip) {
            const double z0 = top;
            cavity = steppedLoft(W, D, kBinRadius,
                                 {{wall, floorZ},
                                  {wall, z0 - (2.6 - wall)},
                                  {2.6, z0},
                                  {1.9, z0 + 0.7},
                                  {1.9, z0 + 2.5},
                                  {0.5, z0 + 3.9},
                                  {0.5, z0 + kLipHeight + 1}});
        } else {
            cavity = prismZ(faceOf(roundedRectWire(W - 2 * wall, D - 2 * wall, kBinRadius - wall, floorZ)), top - floorZ + 1);
        }
        bin = cut(bin, {cavity}, "Gridfinity bin");

        // Dividers up to the top of the walls.
        std::vector<TopoDS_Shape> dividers;
        const double wi = W - 2 * wall, di = D - 2 * wall;
        for (int k = 1; k < dx; ++k) {
            const double x = -wi / 2 + k * wi / dx;
            dividers.push_back(box(x - wall / 2, -D / 2 + wall / 2, floorZ - 0.01, x + wall / 2, D / 2 - wall / 2, top));
        }
        for (int k = 1; k < dy; ++k) {
            const double y = -di / 2 + k * di / dy;
            dividers.push_back(box(-W / 2 + wall / 2, y - wall / 2, floorZ - 0.01, W / 2 - wall / 2, y + wall / 2, top));
        }
        if (!dividers.empty()) {
            dividers.insert(dividers.begin(), bin);
            bin = fuse(dividers, "Gridfinity dividers");
        }
        std::vector<TopoDS_Shape> holes;
        if (magnets) {
            const auto m = cornerHoles(cells, kMagnetDiameter, -0.01, kMagnetDepth + 0.01);
            holes.insert(holes.end(), m.begin(), m.end());
        }
        if (screws) {
            const auto s = cornerHoles(cells, kScrewDiameter, -0.01, kScrewDepth + 0.01);
            holes.insert(holes.end(), s.begin(), s.end());
        }
        bin = unified(cut(bin, holes, "Gridfinity holes"));
        if (solidCount(bin) != 1) throw FeatureError("The bin came apart");
        const std::string fid = ctx.featureId();
        addNew(ctx, placedBody(fid, "Gridfinity bin", bin, toWorld(place.frame), fid, rolesInFrame(Frame{}, "bin")));
    }
};

class GridfinityBaseplateFeature final : public features::FeatureType {
public:
    std::string type() const override { return "gridfinity_baseplate"; }
    std::string displayName() const override { return "Gridfinity Baseplate"; }
    void execute(FeatureContext& ctx) const override {
        const Placement place = placeOnFace(ctx, false);
        const int nx = intIn(ctx, "unitsX", 3, 1, 20, "Units along x");
        const int ny = intIn(ctx, "unitsY", 3, 1, 20, "Units along y");
        const bool magnets = ctx.flag("magnets", false);
        const double floor = magnets ? kMagnetDepth + 0.8 : 0.0;
        const double zTop = floor + kPlateDepth;
        const auto cells = cellCentres(nx, ny);

        TopoDS_Shape plate = prismZ(faceOf(roundedRectWire(nx * kPitch, ny * kPitch, kPlateRadius)), zTop);
        // Each opening: the bin foot's mirror image, 0.05 mm inside the cell
        // so neighbouring openings leave a thin ridge rather than touching.
        const double e = 0.05;
        std::vector<TopoDS_Shape> openings;
        for (const auto& c : cells) {
            std::vector<Section> s = {{e - 0.5, zTop + 0.5}, {2.15, zTop - 2.15}, {2.15, zTop - 3.95}, {2.85, zTop - kPlateDepth}};
            if (!magnets) s.push_back({2.85, -1});
            else s.back().z = floor;
            openings.push_back(steppedLoft(kPitch, kPitch, kPlateRadius, s, c.X(), c.Y()));
        }
        if (magnets) {
            const auto m = cornerHoles(cells, kMagnetDiameter, floor - kMagnetDepth, kMagnetDepth + 0.01);
            openings.insert(openings.end(), m.begin(), m.end());
        }
        plate = unified(cut(plate, openings, "Gridfinity baseplate"));
        if (solidCount(plate) != 1) throw FeatureError("The baseplate came apart");
        const std::string fid = ctx.featureId();
        addNew(ctx, placedBody(fid, "Gridfinity baseplate", plate, toWorld(place.frame), fid,
                               rolesInFrame(Frame{}, "baseplate")));
    }
};

}  // namespace

std::unique_ptr<features::FeatureType> makeGridfinityBinFeature() { return std::make_unique<GridfinityBinFeature>(); }
std::unique_ptr<features::FeatureType> makeGridfinityBaseplateFeature() {
    return std::make_unique<GridfinityBaseplateFeature>();
}

features::CommandDescriptor gridfinityBinCommand() {
    using namespace describe;
    features::CommandDescriptor d;
    d.id = "shapes.gridfinity_bin";
    d.name = "Gridfinity Bin";
    d.description = "A storage bin for the open Gridfinity system: 42 mm grid, 7 mm height units, stacking lip.";
    d.group = "Shapes";
    d.featureType = "gridfinity_bin";
    d.icon = icon(
        R"(<path class="accent-top" d="M22 53L32 58L42 53L32 48Z"/>)"
        R"(<path class="accent-left" d="M22 53L32 58L32 65L22 60Z"/>)"
        R"(<path class="accent-right" d="M32 58L42 53L42 60L32 65Z"/>)"
        R"(<path class="accent-top" d="M10 47L20 52L30 47L20 42Z"/>)"
        R"(<path class="accent-left" d="M10 47L20 52L20 59L10 54Z"/>)"
        R"(<path class="accent-right" d="M20 52L30 47L30 54L20 59Z"/>)"
        R"(<path class="accent-top" d="M34 47L44 52L54 47L44 42Z"/>)"
        R"(<path class="accent-left" d="M34 47L44 52L44 59L34 54Z"/>)"
        R"(<path class="accent-right" d="M44 52L54 47L54 54L44 59Z"/>)"
        R"(<path class="hole" d="M6 31L32 44L58 31L32 18Z"/>)"
        R"(<path class="left" d="M6 31L32 44L32 60L6 47Z"/>)"
        R"(<path class="right" d="M32 44L58 31L58 47L32 60Z"/>)"
        R"(<path class="top" d="M17.5 36.8L20.5 38.3L46.5 25.3L43.5 23.8Z"/>)");
    d.inputs = placement(true);
    d.inputs.push_back(integer("unitsX", "Units X", 1, 1, 12, "Size along x in 42 mm grid units."));
    d.inputs.push_back(integer("unitsY", "Units Y", 1, 1, 12, "Size along y in 42 mm grid units."));
    d.inputs.push_back(integer("heightUnits", "Height units", 3, 2, 30, "Height in 7 mm units, without the lip."));
    d.inputs.push_back(integer("divisionsX", "Divisions X", 1, 1, 20, "Compartments along x."));
    d.inputs.push_back(integer("divisionsY", "Divisions Y", 1, 1, 20, "Compartments along y."));
    d.inputs.push_back(flag("lip", "Stacking lip", true, "A lip on top so bins stack."));
    d.inputs.push_back(flag("magnets", "Magnet holes", false, "6.5 x 2.4 mm magnet holes under each cell."));
    d.inputs.push_back(flag("screws", "Screw holes", false, "3 mm screw holes under each cell."));
    d.inputs.push_back(length("wall", "Wall", 1.2, 0.8, 2.5, "Wall and divider thickness."));
    return d;
}

features::CommandDescriptor gridfinityBaseplateCommand() {
    using namespace describe;
    features::CommandDescriptor d;
    d.id = "shapes.gridfinity_baseplate";
    d.name = "Gridfinity Baseplate";
    d.description = "A baseplate for the open Gridfinity system that bins click into.";
    d.group = "Shapes";
    d.featureType = "gridfinity_baseplate";
    d.icon = icon(
        R"(<path class="top" d="M2 38L32 53L62 38L32 23Z"/>)"
        R"(<path class="left" d="M2 38L32 53L32 59L2 44Z"/>)"
        R"(<path class="right" d="M32 53L62 38L62 44L32 59Z"/>)"
        R"(<path class="accent-left" d="M21 31.5L32 37L43 31.5L32 26Z"/>)"
        R"(<path class="accent-left" d="M34 38L45 43.5L56 38L45 32.5Z"/>)"
        R"(<path class="accent-left" d="M8 38L19 43.5L30 38L19 32.5Z"/>)"
        R"(<path class="accent-left" d="M21 44.5L32 50L43 44.5L32 39Z"/>)");
    d.inputs = placement(true);
    d.inputs.push_back(integer("unitsX", "Units X", 3, 1, 20, "Size along x in 42 mm grid units."));
    d.inputs.push_back(integer("unitsY", "Units Y", 3, 1, 20, "Size along y in 42 mm grid units."));
    d.inputs.push_back(flag("magnets", "Magnet holes", false, "A floor with 6.5 x 2.4 mm magnet holes."));
    return d;
}

}  // namespace modeler::generators
