// Adds the fastener features (thread, insert_hole, nut_trap, bolt_hole,
// tolerance_test) to niveleer-cli, so documents that use them compute.
// SPDX-License-Identifier: MIT
#include "cli_command.h"
#include "modeler/generators/fasteners.h"

namespace {

const modeler::cli::FeatureRegistrar registerFasteners{&modeler::generators::registerFastenerFeatures};
const modeler::cli::DescriptorRegistrar fastenerDescriptors{&modeler::generators::fastenerCommands};

}  // namespace
