// Built-in plugin: Shapes. Its features and commands come from
// libs/generators/shapes; switching the plugin off removes the commands, and designs
// that use its features show their saved geometry ("Needs plugin").
// SPDX-License-Identifier: MIT
#include "../generator_plugin.h"

#include "modeler/generators/shapes.h"

namespace {

using namespace modeler;

features::FeatureRegistry& types() {
    static features::FeatureRegistry registry = [] {
        features::FeatureRegistry r;
        generators::registerShapeFeatures(r);
        return r;
    }();
    return registry;
}

bool initialize(sdk::IPluginHost* host) { return plugins::registerPackage(host, types(), generators::shapeCommands()); }

void shutdown() {}

const sdk::PluginInfo g_info{sdk::kSdkVersion, "org.modeler.shapes", "Shapes", "1.0.0", "MIT", &initialize, &shutdown,
                             "Magnet and bearing pockets, boxes with lids, vent grilles, knurling, gears, raised or engraved text and Gridfinity bins.",
                             MODELER_SDK_TOOLCHAIN};

}  // namespace

MODELER_PLUGIN_EXPORT const modeler::sdk::PluginInfo* modeler_plugin_entry(std::uint32_t hostSdkVersion) {
    return hostSdkVersion >= 4 ? &g_info : nullptr;
}
