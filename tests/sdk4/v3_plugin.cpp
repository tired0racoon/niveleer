// Test fixture: a plugin written for SDK 3 (an exporter). SDK 4 hosts load it
// as before and never read the SDK 4 fields of its PluginInfo.
// SPDX-License-Identifier: MIT
#include <modeler/sdk/plugin.h>

using namespace modeler::sdk;

namespace {

class NullExporter final : public IExporter {
public:
    const char* id() const override { return "test.v3.null"; }
    const char* displayName() const override { return "Null"; }
    const char* fileExtensions() const override { return "null3"; }
    bool exportFile(const char*, IExportContext&, const char*, IReporter&) override { return true; }
};

NullExporter g_exporter;
bool initialize(IPluginHost* host) { return host->sdkVersion() >= 3 && host->registerExporter(&g_exporter); }
void shutdown() {}

// The layout an SDK 3 plugin was built with ends at `description`.
const PluginInfo g_info{3, "test.v3", "SDK 3 test plugin", "1.0.0", "MIT", &initialize, &shutdown,
                        "Written for SDK 3.", nullptr};

}  // namespace

MODELER_PLUGIN_EXPORT const PluginInfo* modeler_plugin_entry(std::uint32_t hostSdkVersion) {
    return hostSdkVersion >= 3 ? &g_info : nullptr;
}
