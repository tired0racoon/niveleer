// Feature types and commands of the joint generators, one pair per source file.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/command_descriptor.h"
#include "modeler/features/model.h"

#include <memory>

namespace modeler::generators {

std::unique_ptr<features::FeatureType> makeSnapFitFeature();
features::CommandDescriptor snapFitCommand();

std::unique_ptr<features::FeatureType> makeDovetailFeature();
features::CommandDescriptor dovetailCommand();

std::unique_ptr<features::FeatureType> makePressPinFeature();
features::CommandDescriptor pressPinCommand();

std::unique_ptr<features::FeatureType> makeLivingHingeFeature();
features::CommandDescriptor livingHingeCommand();

std::unique_ptr<features::FeatureType> makePrintInPlaceHingeFeature();
features::CommandDescriptor printInPlaceHingeCommand();

}  // namespace modeler::generators
