// Registration of the shape generators.
// SPDX-License-Identifier: MIT
#include "modeler/generators/shapes.h"

#include "shapes_internal.h"

namespace modeler::generators {

void registerShapeFeatures(features::FeatureRegistry& registry) {
    registry.add(makeMagnetPocketFeature());
    registry.add(makeBearingPocketFeature());
    registry.add(makeBoxWithLidFeature());
    registry.add(makeVentGrilleFeature());
    registry.add(makeKnurlFeature());
    registry.add(makeGearFeature());
    registry.add(makeTextFeature());
    registry.add(makeGridfinityBinFeature());
    registry.add(makeGridfinityBaseplateFeature());
}

std::vector<features::CommandDescriptor> shapeCommands() {
    return {magnetPocketCommand(), bearingPocketCommand(), boxWithLidCommand(),         ventGrilleCommand(),
            knurlCommand(),        gearCommand(),          textCommand(),               gridfinityBinCommand(),
            gridfinityBaseplateCommand()};
}

}  // namespace modeler::generators
