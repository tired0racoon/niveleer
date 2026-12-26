// SPDX-License-Identifier: MIT
#include "packages.h"

#include "modeler/analysis/repair.h"
#include "modeler/generators/joints.h"
#include "modeler/generators/shapes.h"
#include "modeler/mesh/features.h"
#if __has_include("modeler/generators/fasteners.h")
#  include "modeler/generators/fasteners.h"
#  define MODELER_HAS_FASTENERS 1
#endif

namespace modeler::app {

void registerPackageFeatures(features::FeatureRegistry& registry) {
    analysis::registerAnalysisFeatures(registry);
    mesh::registerMeshFeatures(registry);
    generators::registerJointFeatures(registry);
    generators::registerShapeFeatures(registry);
#ifdef MODELER_HAS_FASTENERS
    generators::registerFastenerFeatures(registry);
#endif
}

std::vector<features::CommandDescriptor> packageCommands() {
    std::vector<features::CommandDescriptor> all;
    auto add = [&](std::vector<features::CommandDescriptor> list) {
        for (auto& c : list) all.push_back(std::move(c));
    };
#ifdef MODELER_HAS_FASTENERS
    add(generators::fastenerCommands());
#endif
    add(generators::jointCommands());
    add(generators::shapeCommands());
    add(mesh::meshCommands());
    add(analysis::analysisCommands());
    return all;
}

}  // namespace modeler::app
