// Test fixture: an SDK 4 plugin that claims another toolchain. The host must
// refuse its history feature and still load its plain C parts.
// SPDX-License-Identifier: MIT
#include <modeler/sdk/native.h>

using namespace modeler;

namespace {

class OtherFeature final : public features::FeatureType {
public:
    std::string type() const override { return "test.sdk4.other"; }
    std::string displayName() const override { return "Other"; }
    void execute(features::FeatureContext&) const override {}
};

class IdentityProcessor final : public sdk::IMeshProcessor {
public:
    const char* id() const override { return "test.sdk4.identity"; }
    const char* displayName() const override { return "Identity"; }
    const char* defaultOptions() const override { return "{}"; }
    bool process(const sdk::MeshView&, sdk::IMeshBuffer&, const char*, sdk::IReporter&) override { return true; }
};

OtherFeature g_feature;
IdentityProcessor g_processor;
bool g_featureAccepted = true;

bool initialize(sdk::IPluginHost* host) {
    g_featureAccepted = host->registerFeature(&g_feature);
    host->registerCommand(R"({"id": "test.sdk4.other", "name": "Other", "featureType": "test.sdk4.other"})");
    return host->registerMeshProcessor(&g_processor);  // the plugin starts without its feature
}

void shutdown() {}

const sdk::PluginInfo g_info{sdk::kSdkVersion, "test.sdk4.mismatch", "Toolchain mismatch", "1.0.0", "MIT",
                             &initialize, &shutdown, "Built with another compiler.",
                             "othercc-1/otherlib/release/api1"};

}  // namespace

MODELER_PLUGIN_EXPORT const modeler::sdk::PluginInfo* modeler_plugin_entry(std::uint32_t) { return &g_info; }
