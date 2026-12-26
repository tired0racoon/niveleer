// Joint generators for printed parts. Each is a history feature placed on a
// picked flat face (see the parameter lists below) and a command descriptor
// the application turns into a panel with drag arrows.
//
// Common placement params: body, face ("<bodyId>|<faceName>"), position
// ([x, y, z], default the face centre), rotation (deg about the face normal),
// clearance (default: the document fit clearance, see features::fitClearance).
//
// Feature types:
//   snap_fit             cantilever hook on a face; optional catch cut in a second body
//   dovetail             rail + groove between two bodies, or a body split in two
//   press_pin            pin holes across a split between two bodies plus separate pins
//   living_hinge         thin flexible section (optionally slotted) in a plate, or
//                        joining two plates
//   print_in_place_hinge knuckle hinge printed assembled, as two bodies
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/command_descriptor.h"
#include "modeler/features/model.h"

#include <vector>

namespace modeler::generators {

void registerJointFeatures(features::FeatureRegistry& registry);
std::vector<features::CommandDescriptor> jointCommands();

// Largest deflection (mm) a straight cantilever of this length and root
// thickness takes at the given strain: the beam formula y = 2/3 * e * L^2 / t.
// Using the root thickness keeps the estimate on the safe side for a tapered
// beam. The snap fit warns when the hook depth needs more than this.
double snapHookDeflection(double length, double rootThickness, double strain);

}  // namespace modeler::generators
