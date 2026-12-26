// Test fixture: a plugin that claims an unsupported SDK version.
// SPDX-License-Identifier: MIT
#include <modeler/sdk/plugin.h>

namespace {
bool init(modeler::sdk::IPluginHost*) { return true; }
void done() {}
const modeler::sdk::PluginInfo kInfo{999, "test.bad-version", "Bad version", "0.0.0", "MIT", &init, &done};
}  // namespace

MODELER_PLUGIN_EXPORT const modeler::sdk::PluginInfo* modeler_plugin_entry(std::uint32_t) { return &kInfo; }
