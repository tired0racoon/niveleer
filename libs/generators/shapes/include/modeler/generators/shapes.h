// Shape generators for printed parts. Each is a history feature and a command
// descriptor the application turns into a panel with drag arrows.
//
// Placement on a face uses the common params: face ("<bodyId>|<faceName>"),
// position ([x, y, z], default the face centre), rotation (deg about the face
// normal), clearance (default: the document fit clearance).
//
// Feature types:
//   magnet_pocket        round or square magnet pockets, optional pry slot
//   bearing_pocket       pocket for a ball or linear bearing from a size table
//   box_with_lid         parametric box and lid (slide, press-fit lip, snap): two bodies
//   vent_grille          slot or honeycomb pattern cut through a face region
//   knurl                straight or diamond knurling on a round face
//   gear                 involute spur, helical or herringbone gear
//   text                 embossed, engraved or separate text in the built-in font
//   gridfinity_bin       bin for the Gridfinity storage system
//   gridfinity_baseplate baseplate for the Gridfinity storage system
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/command_descriptor.h"
#include "modeler/features/model.h"

#include <string>
#include <vector>

namespace modeler::generators {

void registerShapeFeatures(features::FeatureRegistry& registry);
std::vector<features::CommandDescriptor> shapeCommands();

// ----- Bearings -----

struct BearingSize {
    std::string name;  // e.g. "608", "MR85", "F625", "LM8UU"
    double bore = 0, outer = 0, width = 0;
    double flangeDiameter = 0, flangeWidth = 0;  // flanged bearings only
};
const std::vector<BearingSize>& bearingTable();
const BearingSize* findBearing(const std::string& name);

// ----- Gears -----

struct GearDimensions {
    double pitch = 0;  // pitch diameter m * z
    double tip = 0;    // tip (outside) diameter m * (z + 2)
    double root = 0;   // root diameter m * (z - 2.5)
    double base = 0;   // base circle diameter pitch * cos(pressure angle)
};
GearDimensions gearDimensions(double module, int teeth, double pressureAngleRad);

// ----- Text -----

// True when the built-in font has a glyph for the code point (lowercase
// letters use the capitals at a smaller size).
bool fontHasGlyph(char32_t codePoint);
// Code points of a UTF-8 string (invalid bytes become U+FFFD).
std::u32string decodeUtf8(const std::string& text);

// ----- Gridfinity -----
// Dimensions of the open Gridfinity system (MIT licence, created by Zack
// Freedman): 42 mm grid, 7 mm height units, bins 0.5 mm smaller than the grid.
namespace gridfinity {
inline constexpr double kPitch = 42.0;
inline constexpr double kHeightUnit = 7.0;
inline constexpr double kBinGap = 0.5;
inline constexpr double kBaseHeight = 4.75;
inline constexpr double kLipHeight = 4.4;
}  // namespace gridfinity

}  // namespace modeler::generators
