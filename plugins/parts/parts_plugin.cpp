// Built-in plugin: Parts. Its features and commands come from
// libs/generators/parts; switching the plugin off removes the commands, and designs
// that use its features show their saved geometry ("Needs plugin").
// SPDX-License-Identifier: MIT
#include "../generator_plugin.h"

#include "modeler/generators/parts.h"

namespace {

using namespace modeler;

features::FeatureRegistry& types() {
    static features::FeatureRegistry registry = [] {
        features::FeatureRegistry r;
        generators::parts::registerPartFeatures(r);
        return r;
    }();
    return registry;
}

bool initialize(sdk::IPluginHost* host) { return plugins::registerPackage(host, types(), generators::parts::partCommands()); }

void shutdown() {}

const sdk::PluginInfo g_info{sdk::kSdkVersion, "org.modeler.parts", "Parts", "1.0.0", "MIT", &initialize, &shutdown,
                             "Purchased standard parts as bodies: screws, nuts, washers, heat-set inserts, bearings, T-slot profiles, stepper motors and linear rails.",
                             MODELER_SDK_TOOLCHAIN};

}  // namespace

MODELER_PLUGIN_EXPORT const modeler::sdk::PluginInfo* modeler_plugin_entry(std::uint32_t hostSdkVersion) {
    return hostSdkVersion >= 4 ? &g_info : nullptr;
}
