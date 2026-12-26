// Built-in plugin: Joints. Its features and commands come from
// libs/generators/joints; switching the plugin off removes the commands, and designs
// that use its features show their saved geometry ("Needs plugin").
// SPDX-License-Identifier: MIT
#include "../generator_plugin.h"

#include "modeler/generators/joints.h"

namespace {

using namespace modeler;

features::FeatureRegistry& types() {
    static features::FeatureRegistry registry = [] {
        features::FeatureRegistry r;
        generators::registerJointFeatures(r);
        return r;
    }();
    return registry;
}

bool initialize(sdk::IPluginHost* host) { return plugins::registerPackage(host, types(), generators::jointCommands()); }

void shutdown() {}

const sdk::PluginInfo g_info{sdk::kSdkVersion, "org.modeler.joints", "Joints", "1.0.0", "MIT", &initialize, &shutdown,
                             "Snap fits, dovetails, press-fit pins, living hinges and print-in-place hinges for printed parts.",
                             MODELER_SDK_TOOLCHAIN};

}  // namespace

MODELER_PLUGIN_EXPORT const modeler::sdk::PluginInfo* modeler_plugin_entry(std::uint32_t hostSdkVersion) {
    return hostSdkVersion >= 4 ? &g_info : nullptr;
}
