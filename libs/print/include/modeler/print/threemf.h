// 3MF packages with several objects (3MF core specification 1.x): one object
// per part with its name and colour, build items with transforms, optionally
// one colour per triangle from a palette. Optional slicer metadata files carry
// the object names and plates for programs that read them; slicers that do
// not know them ignore them.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/print/geometry.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace modeler::print {

struct ThreeMfObject {
    std::string name;
    Mesh mesh;                     // object coordinates
    Matrix4 transform = identityMatrix();  // object -> build (bed) coordinates
    std::string color;             // "#RRGGBB" or "#RRGGBBAA"; empty = none
    // Multi-colour: a palette and one palette index per triangle (both empty
    // for a single colour). Indices outside the palette fall back to `color`.
    std::vector<std::string> palette;
    std::vector<std::uint32_t> triangleColors;
    int plate = 0;                 // 0-based
    std::string sourceId;          // body id, written as metadata
};

struct ThreeMfOptions {
    std::string title;             // model title metadata
    std::string application = "Niveleer";
    // Write Metadata/Slic3r_PE_model.config (object and part names, read by
    // PrusaSlicer and SuperSlicer) and Metadata/model_settings.config (names
    // and plates, read by OrcaSlicer and Bambu Studio).
    bool slicerMetadata = true;
    // Plates in one file: each plate's build items are moved by
    // plateOffset * (column, -row) on a grid of ceil(sqrt(plates)) columns,
    // which is how slicers with several plates place them side by side.
    // Zero keeps every plate at the origin (they then overlap).
    double plateOffsetX = 0, plateOffsetY = 0;
    // Write the transformed mesh into the object and an identity build
    // transform, for programs that ignore build transforms.
    bool bakeTransforms = false;
};

// Writes one 3MF file with all objects. Returns an error text, empty on success.
std::string writeThreeMf(const std::filesystem::path& path, const std::vector<ThreeMfObject>& objects,
                         const ThreeMfOptions& options = {});
// The package files (name, content) without writing them.
std::vector<std::pair<std::string, std::string>> threeMfPackage(const std::vector<ThreeMfObject>& objects,
                                                                const ThreeMfOptions& options = {});

// ----- Reading (for tests and for checking exports) -----

struct ThreeMfReadObject {
    int id = 0;
    std::string name;
    std::size_t vertexCount = 0, triangleCount = 0;
    Mesh mesh;                      // object coordinates
    std::string color;              // "#RRGGBB[AA]" from the object's material, empty if none
    std::vector<std::string> triangleColors;  // per triangle when triangles carry their own colour
};
struct ThreeMfReadItem {
    int objectId = 0;
    Matrix4 transform = identityMatrix();
};
struct ThreeMfReadResult {
    std::string unit;
    std::vector<ThreeMfReadObject> objects;
    std::vector<ThreeMfReadItem> items;
    std::vector<std::string> files;  // package entries
    std::string metadataPrusa, metadataOrca;  // raw slicer config files, if present
};
// Throws std::runtime_error on a broken package.
ThreeMfReadResult readThreeMf(const std::filesystem::path& path);

// True when `text` is well-formed XML (balanced, properly nested tags, one root).
bool xmlWellFormed(const std::string& text, std::string* error = nullptr);

}  // namespace modeler::print
