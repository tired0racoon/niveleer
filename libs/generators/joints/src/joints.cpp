// Registration of the joint generators.
// SPDX-License-Identifier: MIT
#include "modeler/generators/joints.h"

#include "joints_internal.h"

namespace modeler::generators {

void registerJointFeatures(features::FeatureRegistry& registry) {
    registry.add(makeSnapFitFeature());
    registry.add(makeDovetailFeature());
    registry.add(makePressPinFeature());
    registry.add(makeLivingHingeFeature());
    registry.add(makePrintInPlaceHingeFeature());
}

std::vector<features::CommandDescriptor> jointCommands() {
    return {snapFitCommand(), dovetailCommand(), pressPinCommand(), livingHingeCommand(), printInPlaceHingeCommand()};
}

double snapHookDeflection(double length, double rootThickness, double strain) {
    if (rootThickness <= 0) return 0;
    return 2.0 / 3.0 * strain * length * length / rootThickness;
}

}  // namespace modeler::generators
