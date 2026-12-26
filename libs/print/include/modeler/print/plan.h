// The print plan: the layout applied to the design's bodies. Every body gets
// its orientation, its place on a plate, its mesh as it lies on the bed and
// its filament estimate; parts without a place are arranged. The plan is what
// the print workspace draws and what the exports write.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/document.h"
#include "modeler/kernel/kernel.h"
#include "modeler/print/arrange.h"
#include "modeler/print/estimate.h"
#include "modeler/print/geometry.h"
#include "modeler/print/layout.h"
#include "modeler/print/orientation.h"
#include "modeler/print/profiles.h"

#include <filesystem>
#include <string>
#include <vector>

namespace modeler::features {
class Model;
}

namespace modeler::print {

struct PlanOptions {
    // Sample count and score weights; the overhang angle comes from the layout.
    OrientationOptions orientation;
    // Mesh of the parts on the bed and in the exports.
    kernel::TessellationOptions tessellation{0.01, 0.5, false};
    // Re-pack every part that is not pinned (Arrange). Otherwise only parts
    // without a place are put in free spots and the others stay.
    bool rearrange = false;
    bool allowRotation = true;   // the arrangement may turn parts by 90 degrees
    bool centerOnPlate = true;   // see ArrangeOptions
};

struct PlannedBody {
    std::string id, name;
    bool solid = true;      // false: a surface or an empty body; it is skipped
    bool excluded = false;  // excluded by the user; not arranged or exported
    bool placed = false;    // has a plate and a position
    bool fitsBed = true;    // lies inside the bed and below its height
    int plate = 0;
    RestMode rest = RestMode::AutoFlat;  // as stored in the layout
    Orientation orientation;             // resolved rest orientation and its score
    Matrix4 transform = identityMatrix(); // design coordinates -> bed coordinates
    Mesh mesh;                            // on the bed (bed coordinates)
    std::vector<Vec2> footprint;          // on the bed
    std::string color;                    // "#RRGGBB"
    // Optional multi-colour data for the 3MF writer (palette + index per
    // triangle of `mesh`); empty for a single colour.
    std::vector<std::string> palette;
    std::vector<std::uint32_t> triangleColors;
    Estimate estimate;
    std::vector<std::string> warnings;
};

struct PrintPlan {
    PrinterProfile printer;
    MaterialProfile material;
    ProcessProfile process;
    PrintLayout layout;  // the input layout, synced, with new places and turns filled in
    SyncReport sync;
    std::vector<PlannedBody> bodies;  // in the design's body order
    int plateCount = 1;
    std::vector<Estimate> plateEstimates;  // per plate, placed and included parts
    Estimate total;
    std::vector<std::string> warnings;     // all warnings, prefixed with the part name
    std::vector<std::string> notPlaced;    // body ids without a place

    const PlannedBody* find(const std::string& bodyId) const;
    std::vector<const PlannedBody*> onPlate(int plate) const;  // placed, included parts
};

// Builds the plan. `render` is the document's "render" extras (body colours
// in render.materials[bodyId].color); colours fall back to the material.
PrintPlan buildPlan(const std::vector<kernel::Body>& bodies, const PrintLayout& layout, const ProfileLibrary& profiles,
                    const PlanOptions& options = {}, const core::Json& render = {});
// Reads the layout and colours from the model's document. The caller stores
// plan.layout back with writeLayout() when it wants to keep new places.
PrintPlan planDocument(const features::Model& model, const ProfileLibrary& profiles, const PlanOptions& options = {});

// ----- Exports -----

struct PlanExportOptions {
    int plate = -1;               // -1: every plate; otherwise only this plate (0-based)
    // 3MF: one file per plate, named "<stem>-plateN.3mf", instead of all
    // plates side by side in one file.
    bool separateFiles = false;
    bool slicerMetadata = true;   // see ThreeMfOptions
    // 3MF: keep the design-space mesh and put the whole placement in the build
    // transform. By default the mesh is written in its print orientation and
    // the build transform only moves it into place, so a slicer that drops
    // transforms still gets the part lying the right way.
    bool designCoordinates = false;
    // Scale the parts by the material's shrinkage (around their bed contact).
    bool compensateShrinkage = false;
    std::string title;
};

struct PlanExportResult {
    std::vector<std::filesystem::path> files;
    std::size_t objectCount = 0;
    std::string error;
    bool ok() const { return error.empty(); }
};

PlanExportResult exportThreeMf(const PrintPlan& plan, const std::filesystem::path& path,
                               const PlanExportOptions& options = {});
PlanExportResult exportStlZip(const PrintPlan& plan, const std::filesystem::path& path,
                              const PlanExportOptions& options = {});

// The inverse of a rigid transform (rotation + translation).
Matrix4 inverseRigid(const Matrix4& m);

}  // namespace modeler::print
