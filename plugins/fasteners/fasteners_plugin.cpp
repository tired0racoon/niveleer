// Built-in plugin: Fasteners and fits. Its features and commands come from
// libs/generators/fasteners; switching the plugin off removes the commands, and designs
// that use its features show their saved geometry ("Needs plugin").
// SPDX-License-Identifier: MIT
#include "../generator_plugin.h"

#include "modeler/generators/fasteners.h"

namespace {

using namespace modeler;

features::FeatureRegistry& types() {
    static features::FeatureRegistry registry = [] {
        features::FeatureRegistry r;
        generators::registerFastenerFeatures(r);
        return r;
    }();
    return registry;
}

bool initialize(sdk::IPluginHost* host) { return plugins::registerPackage(host, types(), generators::fastenerCommands()); }

void shutdown() {}

const sdk::PluginInfo g_info{sdk::kSdkVersion, "org.modeler.fasteners", "Fasteners and fits", "1.0.0", "MIT", &initialize, &shutdown,
                             "Printable metric threads, heat-set insert holes, nut traps, bolt holes and a tolerance test piece; every fit follows the calibrated clearance.",
                             MODELER_SDK_TOOLCHAIN};

}  // namespace

MODELER_PLUGIN_EXPORT const modeler::sdk::PluginInfo* modeler_plugin_entry(std::uint32_t hostSdkVersion) {
    return hostSdkVersion >= 4 ? &g_info : nullptr;
}
