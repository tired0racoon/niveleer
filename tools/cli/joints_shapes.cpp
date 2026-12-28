// niveleer-cli support for the joint and shape generators: their feature
// types load with every document, and `generators` prints their command
// descriptors as JSON.
// SPDX-License-Identifier: MIT
#include "cli_command.h"

#include "modeler/generators/joints.h"
#include "modeler/generators/shapes.h"

#include <iostream>

namespace {

int runGenerators(modeler::cli::CliContext&) {
    nlohmann::json out = nlohmann::json::array();
    for (const auto& c : modeler::generators::jointCommands()) out.push_back(modeler::features::toJson(c));
    for (const auto& c : modeler::generators::shapeCommands()) out.push_back(modeler::features::toJson(c));
    std::cout << out.dump(2) << "\n";
    return 0;
}

const modeler::cli::FeatureRegistrar joints{&modeler::generators::registerJointFeatures};
const modeler::cli::FeatureRegistrar shapes{&modeler::generators::registerShapeFeatures};
const modeler::cli::DescriptorRegistrar jointDescriptors{&modeler::generators::jointCommands};
const modeler::cli::DescriptorRegistrar shapeDescriptors{&modeler::generators::shapeCommands};
const modeler::cli::CliRegistrar commands{
    {"joint-shape-commands", "joint-shape-commands",
     &runGenerators, false}};

}  // namespace
