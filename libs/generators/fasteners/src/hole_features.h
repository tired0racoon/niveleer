// Registration of the hole features (insert_hole, bolt_hole, nut_trap).
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/model.h"

namespace modeler::generators::detail {

void registerHoleFeatures(features::FeatureRegistry& registry);
void registerThreadFeature(features::FeatureRegistry& registry);
void registerToleranceTestFeature(features::FeatureRegistry& registry);

}  // namespace modeler::generators::detail
