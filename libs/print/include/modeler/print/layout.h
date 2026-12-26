// The print layout: a second arrangement of the design's bodies, saved with
// the document (extras key "print") and recomputed when the design changes.
//
//   {
//     "version": 1,
//     "printer": "generic-220", "material": "generic-pla", "process": "standard-0.20",
//     "defaultRest": "auto-flat", "spacing": 5, "margin": 3, "overhangAngle": 45,
//     "bodies": {
//       "f1":    { "plate": 0, "rest": "face", "face": "f1|f1:zmin", "rotation": 90,
//                  "x": 110, "y": 110, "placed": true, "pinned": false, "excluded": false },
//       "f5.b1": { "plate": 1, "rest": "auto-overhang", ... }
//     },
//     "stale": { ... entries of bodies that disappeared, kept in case they return ... }
//   }
//
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/document.h"
#include "modeler/kernel/kernel.h"

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <vector>

namespace modeler::print {

using Json = nlohmann::json;

inline constexpr const char* kLayoutExtraKey = "print";

enum class RestMode {
    AutoFlat,      // on the largest flat face that can carry the body
    AutoOverhang,  // the orientation with the least overhang
    Face,          // on a face the user picked
    AsDesigned,    // as modelled, lowest point on the bed
};

const char* toString(RestMode m);                       // "auto-flat", "auto-overhang", "face", "as-designed"
std::optional<RestMode> restModeFromString(const std::string& s);

struct BodyPlacement {
    std::string bodyId;
    int plate = 0;                       // 0-based plate index
    RestMode rest = RestMode::AutoFlat;
    std::string restFace;                // "<bodyId>|<faceName>" when rest == Face
    double rotationZ = 0;                // degrees, about the bed normal, after resting
    double x = 0, y = 0;                 // centre of the footprint's bounding box on the bed, mm
    bool placed = false;                 // x, y and plate are valid (false: needs a free spot)
    bool pinned = false;                 // the arrangement leaves it where it is
    bool excluded = false;               // not printed (not arranged, not exported)
    std::string color;                   // optional "#RRGGBB" overriding the render colour

    friend bool operator==(const BodyPlacement&, const BodyPlacement&) = default;
};

struct PrintLayout {
    std::string printerId, materialId, processId;  // empty: the library defaults
    RestMode defaultRest = RestMode::AutoFlat;     // for bodies that are new to the layout
    double spacing = 5;                            // gap between parts, mm
    double margin = 3;                             // free border along the bed edge, mm
    double overhangAngle = 45;                     // degrees from vertical that print without support
    std::vector<BodyPlacement> bodies;             // in the design's body order
    std::vector<BodyPlacement> stale;              // bodies that disappeared (most recent last)

    BodyPlacement* find(const std::string& bodyId);
    const BodyPlacement* find(const std::string& bodyId) const;
    int plateCount() const;  // 1 + the highest plate of a placed, included body (at least 1)

    friend bool operator==(const PrintLayout&, const PrintLayout&) = default;
};

// Splits "<bodyId>|<faceName>" (the face name itself may contain '|').
std::pair<std::string, std::string> splitFaceRef(const std::string& ref);
std::string makeFaceRef(const std::string& bodyId, const std::string& faceName);

Json toJson(const PrintLayout& layout);
// Never throws: unknown or malformed entries are skipped, missing values take
// the defaults.
PrintLayout layoutFromJson(const Json& j);

PrintLayout readLayout(const core::Document& doc);
void writeLayout(core::Document& doc, const PrintLayout& layout);

struct SyncReport {
    std::vector<std::string> added;    // bodies new to the layout (they need a free spot)
    std::vector<std::string> removed;  // entries of bodies that no longer exist (moved to stale)
    std::vector<std::string> restored; // bodies that came back and got their old entry
};

// Brings the layout in line with the design: entries of vanished bodies move
// to `stale` (up to 64 are kept), new bodies get an entry with the default rest
// mode and placed = false, a body that comes back gets its stale entry again.
// The entries follow the order of `bodies`. Surfaces (bodies without volume)
// get an entry too; the print plan skips them while they have no volume.
SyncReport syncLayout(PrintLayout& layout, const std::vector<kernel::Body>& bodies);

}  // namespace modeler::print
