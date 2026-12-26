// Arrangement of parts on one or more plates.
//
// Each part is described by its footprint: the convex hull of the oriented
// part seen from above, centred on its bounding box. Positions are the centre
// of that bounding box in bed coordinates (origin at the front-left corner of
// the bed's bounding rectangle). The result is deterministic.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/print/geometry.h"
#include "modeler/print/profiles.h"

#include <string>
#include <vector>

namespace modeler::print {

struct ArrangeItem {
    std::string id;
    std::vector<Vec2> footprint;  // convex hull around (0,0) = centre of its bounding box
    // Fixed items (pinned, or already placed when only new parts are being
    // added) stay where they are and are obstacles for the others.
    bool fixed = false;
    int plate = 0;       // fixed items only
    Vec2 position;       // fixed items only
    bool allowRotation = true;
};

struct ArrangeOptions {
    double spacing = 5;           // gap between parts, mm
    double margin = 3;            // free border along the bed edge, mm
    bool allowRotation = true;    // try 0, 90, 180 and 270 degrees
    bool centerOnPlate = true;    // centre the group of parts on a rectangular plate without fixed parts
    int firstPlate = 0;           // new parts go to this plate or later ones
};

struct ArrangedItem {
    std::string id;
    bool placed = false;
    int plate = 0;
    Vec2 position;
    double rotation = 0;  // degrees added to the part's rotation (0, 90, 180 or 270)
    std::string reason;   // why it was not placed
};

struct ArrangeResult {
    std::vector<ArrangedItem> items;  // same order as the input
    int plateCount = 0;               // plates used (fixed items included)
    std::vector<std::string> notPlaced;
};

ArrangeResult arrange(const std::vector<ArrangeItem>& items, const PrinterProfile& printer,
                      const ArrangeOptions& options = {});

// The footprint turned by a multiple of 90 degrees (other angles are exact
// too, but the hull is then recomputed).
std::vector<Vec2> rotateFootprint(const std::vector<Vec2>& footprint, double degrees);
// The footprint moved to `position`.
std::vector<Vec2> placeFootprint(const std::vector<Vec2>& footprint, const Vec2& position);
// Footprint of an oriented mesh: hull of its XY projection, and the centre of
// its bounding box (the hull returned is relative to that centre).
std::vector<Vec2> centredFootprint(const Mesh& orientedMesh, Vec2* centre = nullptr);

// True when the placed footprint lies on the bed, keeping `margin` from its edge.
bool insideBed(const std::vector<Vec2>& placedFootprint, const PrinterProfile& printer, double margin = 0);
// True when the part is too large for the bed in any of the four quarter turns.
bool largerThanBed(const std::vector<Vec2>& footprint, const PrinterProfile& printer, double margin = 0);

}  // namespace modeler::print
