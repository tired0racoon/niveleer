// Lithophanes and reliefs from a grey image.
//
// Lithophane: a plate whose thickness follows the image, so it shows the
// picture when lit from behind (dark = thick). Flat, it lies on the XY plane
// with the picture seen from +Z; curved, it is bent round the Z axis (the
// picture upright, seen from outside) like a lamp shade.
// Relief: a base plate with the image as heights on top (white = high).
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/mesh/heightmap.h"
#include "modeler/mesh/trimesh.h"

namespace modeler::mesh {

struct LithophaneOptions {
    double width = 100;        // mm, of the picture (without the frame)
    double minThickness = 0.8;  // mm, where the image is white
    double maxThickness = 3.0;  // mm, where it is black
    bool negative = false;     // white thick, black thin
    double border = 3;         // mm, frame around the picture at full thickness; 0 = none
    double resolution = 0.4;   // mm between samples
    bool curved = false;
    double arcAngleDeg = 120;  // curved: angle the picture spans around the axis
    std::size_t maxSamples = 200000;  // samples of the picture; the resolution is coarsened beyond
};

struct ReliefOptions {
    double width = 100;          // mm
    double baseThickness = 2;    // mm, plate under the relief
    double height = 2;           // mm, from black to white
    bool invert = false;         // black high, white low
    double border = 0;           // mm, flat rim at base height
    double resolution = 0.4;     // mm
    std::size_t maxSamples = 200000;
};

struct HeightFieldResult {
    TriMesh mesh;  // closed and oriented outward
    std::vector<std::string> warnings;
    int columns = 0, rows = 0;  // samples used
};

// Throws MeshError for an empty image or settings that make no sense.
HeightFieldResult lithophaneMesh(const HeightMap& image, const LithophaneOptions& options);
HeightFieldResult reliefMesh(const HeightMap& image, const ReliefOptions& options);

}  // namespace modeler::mesh
