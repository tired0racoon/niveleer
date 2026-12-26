// Feature types and commands of the shape generators.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/command_descriptor.h"
#include "modeler/features/model.h"

#include <memory>

namespace modeler::generators {

std::unique_ptr<features::FeatureType> makeMagnetPocketFeature();
features::CommandDescriptor magnetPocketCommand();
std::unique_ptr<features::FeatureType> makeBearingPocketFeature();
features::CommandDescriptor bearingPocketCommand();

std::unique_ptr<features::FeatureType> makeBoxWithLidFeature();
features::CommandDescriptor boxWithLidCommand();

std::unique_ptr<features::FeatureType> makeVentGrilleFeature();
features::CommandDescriptor ventGrilleCommand();

std::unique_ptr<features::FeatureType> makeKnurlFeature();
features::CommandDescriptor knurlCommand();

std::unique_ptr<features::FeatureType> makeGearFeature();
features::CommandDescriptor gearCommand();

std::unique_ptr<features::FeatureType> makeTextFeature();
features::CommandDescriptor textCommand();

std::unique_ptr<features::FeatureType> makeGridfinityBinFeature();
features::CommandDescriptor gridfinityBinCommand();
std::unique_ptr<features::FeatureType> makeGridfinityBaseplateFeature();
features::CommandDescriptor gridfinityBaseplateCommand();

}  // namespace modeler::generators
