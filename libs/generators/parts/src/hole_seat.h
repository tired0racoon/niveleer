// Finds the round hole a part is dropped into: the user picks the hole's
// cylindrical wall (as `face`) or one of its round edges (as `hole`), and the
// part goes in coaxially at the right depth.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/model.h"

#include <nlohmann/json.hpp>

#include <optional>

namespace modeler::generators::parts {

struct HoleSeat {
    kernel::Frame top;        // on the axis at the hole's entry; normal out of the material
    double stepDepth = 0;     // from the entry down to the floor a head or nut rests on (counterbore)
    double minDiameter = 0;   // narrowest round wall (the shank or insert hole)
    double maxDiameter = 0;   // widest round wall (a counterbore or a bearing pocket)
    double maxDepth = 0;      // depth of the widest wall from the entry
    double depth = 0;         // whole depth of the hole from the entry
    bool countersink = false; // a cone opens the hole at the entry
};

// The hole named by params "face" (a round wall) or "hole" (a round edge);
// nullopt when neither names a round hole (a flat face, or nothing picked).
// Throws features::FeatureError for a round face that is not a hole.
std::optional<HoleSeat> findHole(const features::ModelState& state, const nlohmann::json& params);

// The size names that fit a hole, for the "auto" size of each part type
// (empty when the part type has no size that follows a hole).
std::string sizeForHole(const std::string& type, const HoleSeat& hole);

}  // namespace modeler::generators::parts
