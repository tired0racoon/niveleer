// Test fixture: an SDK 4 plugin built with the host's toolchain. It adds two
// history features, a command, a mesh processor, a slicer integration and an
// analysis check.
// SPDX-License-Identifier: MIT
#include <modeler/sdk/native.h>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>

using namespace modeler;

namespace {

// A cube: params "size" (length), "corner" ([x, y, z]).
class BlockFeature final : public features::FeatureType {
public:
    std::string type() const override { return "test.sdk4.block"; }
    std::string displayName() const override { return "Test Block"; }
    void execute(features::FeatureContext& ctx) const override {
        const double s = ctx.length("size");
        if (s <= 0) throw features::FeatureError("Size must be positive");
        ctx.state().add(kernel::makeBox(ctx.featureId(), ctx.point("corner"), s, s, s));
    }
};

// Replaces body "body" by a box with the same id that is "grow" longer in x
// than its bounding box: a plugin feature that changes an existing body.
class StretchFeature final : public features::FeatureType {
public:
    std::string type() const override { return "test.sdk4.stretch"; }
    std::string displayName() const override { return "Test Stretch"; }
    void execute(features::FeatureContext& ctx) const override {
        kernel::Body& b = ctx.body("body");
        const double grow = ctx.length("grow");
        kernel::Body out = kernel::makeBox(b.id, {0, 0, 0}, 10 + grow, 10, 10);
        out.name = b.name;
        ctx.state().replace(out);
    }
};

const char* kBlockCommand = R"({
  "id": "test.sdk4.block",
  "name": "Test Block",
  "description": "Adds a cube.",
  "group": "Test",
  "tab": "Model",
  "featureType": "test.sdk4.block",
  "inputs": [
    {"key": "size", "label": "Size", "kind": "length", "default": "6 mm", "min": 0.1, "max": 500},
    {"key": "corner", "label": "Corner", "kind": "point", "default": null, "optional": true}
  ],
  "arrows": [{"input": "size", "anchor": "origin", "direction": "z"}],
  "fixedParams": {"variant": "plain"}
})";

// Scales every vertex by options "factor"; options {"break": true} returns a
// broken mesh (the host must refuse it).
class ScaleProcessor final : public sdk::IMeshProcessor {
public:
    const char* id() const override { return "test.sdk4.scale"; }
    const char* displayName() const override { return "Test Scale"; }
    const char* defaultOptions() const override { return R"({"factor": 2})"; }
    bool process(const sdk::MeshView& in, sdk::IMeshBuffer& out, const char* optionsJson,
                 sdk::IReporter& reporter) override {
        const auto o = nlohmann::json::parse(optionsJson ? optionsJson : "{}", nullptr, false);
        if (o.is_discarded()) {
            reporter.report(sdk::LogLevel::Error, "options are not JSON");
            return false;
        }
        if (o.value("break", false)) {
            out.indices()[0] = static_cast<std::uint32_t>(in.vertexCount + 100);
            return true;
        }
        const float f = o.value("factor", 2.0f);
        float* p = out.positions();
        for (std::size_t i = 0; i < out.vertexCount() * 3; ++i) p[i] *= f;
        reporter.report(sdk::LogLevel::Info, "scaled");
        return true;
    }
};

// Finds "fakeslicer.exe" one level below the search roots.
class FakeSlicer final : public sdk::ISlicerIntegration {
public:
    const char* id() const override { return "test.sdk4.slicer"; }
    const char* displayName() const override { return "Fake Slicer"; }
    const char* fileExtensions() const override { return "3mf;stl"; }
    void findInstallations(const char* const* roots, std::size_t count, sdk::IStringList& found) override {
        namespace fs = std::filesystem;
        for (std::size_t i = 0; i < count; ++i) {
            std::error_code ec;
            const fs::path root(std::u8string(reinterpret_cast<const char8_t*>(roots[i])));
            for (const auto& e : fs::directory_iterator(root, ec)) {
                const fs::path exe = e.path() / "fakeslicer.exe";
                if (fs::is_regular_file(exe, ec)) {
                    const auto u8 = exe.u8string();
                    found.add(std::string(reinterpret_cast<const char*>(u8.data()), u8.size()).c_str());
                }
            }
        }
    }
    bool buildCommandLine(const char* exe, const char* file, sdk::IStringList& argv) override {
        if (!exe || !*exe) return false;
        argv.add(exe);
        argv.add("--load");
        argv.add(file);
        return true;
    }
};

// Reports one issue per mesh with its triangle count, and tries one malformed issue.
class CountCheck final : public sdk::IAnalysisCheck {
public:
    const char* id() const override { return "test.sdk4.count"; }
    const char* displayName() const override { return "Triangle Count"; }
    const char* description() const override { return "Reports the number of triangles of every mesh."; }
    const char* defaultSettings() const override { return R"({"limit": 0})"; }
    bool run(const sdk::MeshView* meshes, std::size_t count, const char* settingsJson, sdk::IIssueSink& issues,
             sdk::IReporter&) override {
        const auto s = nlohmann::json::parse(settingsJson ? settingsJson : "{}", nullptr, false);
        const std::size_t limit = s.is_object() ? s.value("limit", std::size_t{0}) : 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (meshes[i].triangleCount <= limit) continue;
            const nlohmann::json issue = {{"severity", "warning"},
                                          {"message", "Mesh has many triangles"},
                                          {"mesh", i},
                                          {"value", meshes[i].triangleCount},
                                          {"triangles", {0, 1}}};
            issues.report(issue.dump().c_str());
        }
        rejected = !issues.report("not json") && !issues.report(R"({"severity": "error"})");
        return true;
    }
    bool rejected = false;
};

BlockFeature g_block;
StretchFeature g_stretch;
ScaleProcessor g_scale;
FakeSlicer g_slicer;
CountCheck g_check;
int g_starts = 0;

bool initialize(sdk::IPluginHost* host) {
    if (host->sdkVersion() < 4) return false;
    ++g_starts;
    bool ok = host->registerFeature(&g_block) && host->registerFeature(&g_stretch);
    ok = host->registerCommand(kBlockCommand) && ok;
    ok = host->registerMeshProcessor(&g_scale) && ok;
    ok = host->registerSlicer(&g_slicer) && ok;
    ok = host->registerCheck(&g_check) && ok;
    return ok;
}

void shutdown() {}

const sdk::PluginInfo g_info{sdk::kSdkVersion,
                             "test.sdk4.native",
                             "SDK 4 test plugin",
                             "1.0.0",
                             "MIT",
                             &initialize,
                             &shutdown,
                             "Adds test features, a command, a mesh processor, a slicer and a check.",
                             MODELER_SDK_TOOLCHAIN};

}  // namespace

MODELER_PLUGIN_EXPORT const modeler::sdk::PluginInfo* modeler_plugin_entry(std::uint32_t hostSdkVersion) {
    return hostSdkVersion >= 4 ? &g_info : nullptr;
}
