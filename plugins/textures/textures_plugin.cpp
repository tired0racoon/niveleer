// Built-in plugin: Mesh tools and textures. Its features and commands come from
// libs/mesh; switching the plugin off removes the commands, and designs
// that use its features show their saved geometry ("Needs plugin").
// SPDX-License-Identifier: MIT
#include "../generator_plugin.h"

#include "modeler/mesh/features.h"

namespace {

using namespace modeler;

features::FeatureRegistry& types() {
    static features::FeatureRegistry registry = [] {
        features::FeatureRegistry r;
        mesh::registerMeshFeatures(r);
        return r;
    }();
    return registry;
}

bool initialize(sdk::IPluginHost* host) { return plugins::registerPackage(host, types(), mesh::meshCommands()); }

void shutdown() {}

const sdk::PluginInfo g_info{sdk::kSdkVersion, "org.modeler.textures", "Mesh tools and textures", "1.0.0", "MIT", &initialize, &shutdown,
                             "Mesh booleans, lithophanes and reliefs from pictures, splitting large parts with connectors, surface textures and colours.",
                             MODELER_SDK_TOOLCHAIN};

}  // namespace

MODELER_PLUGIN_EXPORT const modeler::sdk::PluginInfo* modeler_plugin_entry(std::uint32_t hostSdkVersion) {
    return hostSdkVersion >= 4 ? &g_info : nullptr;
}
