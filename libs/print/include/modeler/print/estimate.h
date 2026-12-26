// Filament estimate: how much material a part takes, from its mesh and the
// profiles. The printed volume is an approximation of what a slicer would
// make: a shell (walls on the sides, top and bottom layers on the flat parts)
// plus the infill share of the inside.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/print/geometry.h"
#include "modeler/print/profiles.h"

namespace modeler::print {

struct Estimate {
    double solidVolume = 0;    // mm^3, the part itself
    double shellVolume = 0;    // mm^3, walls and top/bottom layers
    double infillVolume = 0;   // mm^3
    double printedVolume = 0;  // mm^3, shell + infill
    double mass = 0;           // g
    double filamentLength = 0; // mm
    double cost = 0;           // in the material's currency

    Estimate& operator+=(const Estimate& o);
};

// `mesh` should be the part as it lies on the bed (the orientation decides
// which faces get walls and which get top/bottom layers).
Estimate estimateMesh(const Mesh& orientedMesh, const PrinterProfile& printer, const MaterialProfile& material,
                      const ProcessProfile& process);
// Mass, filament length and cost of a printed volume.
void fillFromVolume(Estimate& e, const MaterialProfile& material);

}  // namespace modeler::print
