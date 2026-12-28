// Adds the purchased parts (screws, nuts, washers, inserts, bearings,
// profiles, stepper motors, linear rails) to niveleer-cli, so documents that
// use them compute and `commands` lists their descriptors.
// SPDX-License-Identifier: MIT
#include "cli_command.h"
#include "modeler/generators/parts.h"

namespace {

const modeler::cli::FeatureRegistrar registerParts{&modeler::generators::parts::registerPartFeatures};
const modeler::cli::DescriptorRegistrar partDescriptors{&modeler::generators::parts::partCommands};

}  // namespace
