// SPDX-License-Identifier: MIT
#include "hole_features.h"
#include "modeler/generators/fasteners.h"

namespace modeler::generators {

void registerFastenerFeatures(features::FeatureRegistry& registry) {
    detail::registerThreadFeature(registry);
    detail::registerHoleFeatures(registry);
    detail::registerToleranceTestFeature(registry);
}

}  // namespace modeler::generators
