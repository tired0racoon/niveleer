// The printing packages built into the application: the analyzer repairs.
// Their feature types join the registry and their commands the command
// registry, the same way plugin features and commands do (SDK v4).
//
// The generators, mesh tools and textures are built-in plugins
// (plugins/fasteners, joints, shapes, textures), so the user can switch each
// of them off.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/command_descriptor.h"
#include "modeler/features/model.h"

#include <vector>

namespace modeler::app {

void registerPackageFeatures(features::FeatureRegistry& registry);
std::vector<features::CommandDescriptor> packageCommands();

}  // namespace modeler::app
