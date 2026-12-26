// SPDX-License-Identifier: MIT
#include "packages.h"

#include "modeler/analysis/repair.h"

#ifndef _WIN32
#  include "modeler/generators/joints.h"
#  include "modeler/generators/shapes.h"
#  include "modeler/mesh/features.h"
#  if __has_include("modeler/generators/fasteners.h")
#    include "modeler/generators/fasteners.h"
#    define MODELER_HAS_FASTENERS 1
#  endif
#endif

namespace modeler::app {

#ifndef _WIN32
// Linux and macOS: the generator plugins are compiled against the headers and
// resolve the libraries from the program (modeler_enable_native_plugins). This
// table makes the linker keep the libraries, and the OpenCascade code they
// use, in the program. Never called.
struct NativePluginLibraries {
    void (*registerFeatures[4])(features::FeatureRegistry&);
    std::vector<features::CommandDescriptor> (*commands[4])();
};
extern const NativePluginLibraries kNativePluginLibraries;
const NativePluginLibraries kNativePluginLibraries{
    {&generators::registerJointFeatures, &generators::registerShapeFeatures, &mesh::registerMeshFeatures,
#  ifdef MODELER_HAS_FASTENERS
     &generators::registerFastenerFeatures
#  else
     nullptr
#  endif
    },
    {&generators::jointCommands, &generators::shapeCommands, &mesh::meshCommands,
#  ifdef MODELER_HAS_FASTENERS
     &generators::fastenerCommands
#  else
     nullptr
#  endif
    }};
#endif

void registerPackageFeatures(features::FeatureRegistry& registry) { analysis::registerAnalysisFeatures(registry); }

std::vector<features::CommandDescriptor> packageCommands() { return analysis::analysisCommands(); }

}  // namespace modeler::app
