// Loads plugins (shared libraries exporting modeler_plugin_entry), switches
// them on and off, installs and removes them, and exposes what they register.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/command_descriptor.h"
#include "modeler/kernel/kernel.h"

#include <modeler/sdk/plugin.h>

#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace modeler::features {
class FeatureRegistry;
}

namespace modeler::pluginhost {

struct PluginRecord {
    std::string id, name, version, license, description;
    std::uint32_t sdkVersion = 0;
    std::filesystem::path path;
    bool builtIn = false;  // shipped with Modeler: can be switched off, not removed
    bool enabled = true;   // the user's choice
    bool loaded = false;   // initialized: what it registered is available
    std::string error;     // why an enabled plugin is not loaded
    std::vector<sdk::IExporter*> exporters;
    std::vector<sdk::IImporter*> importers;
    std::vector<sdk::IRenderer*> renderers;
    // SDK 4
    std::string toolchain;     // PluginInfo::toolchain, empty when the plugin gives none
    std::string featureError;  // why its history features were refused (wrong toolchain, ...)
    std::vector<sdk::IMeshProcessor*> meshProcessors;
    std::vector<sdk::ISlicerIntegration*> slicers;
    std::vector<sdk::IAnalysisCheck*> checks;
    std::vector<features::CommandDescriptor> commands;  // copies of what it registered
    std::vector<const features::FeatureType*> features;  // owned by the plugin
};

struct PluginLoadError {
    std::filesystem::path path;
    std::string message;
};

using LogSink = std::function<void(sdk::LogLevel, const std::string&)>;

class PluginManager {
public:
    explicit PluginManager(LogSink log = {});
    ~PluginManager();  // shuts down and unloads all plugins (reverse load order)
    PluginManager(const PluginManager&) = delete;
    PluginManager& operator=(const PluginManager&) = delete;

    // Plugins with these ids are read (name, version) but not started.
    void setDisabled(const std::set<std::string>& ids) { disabled_ = ids; }
    std::set<std::string> disabled() const;

    // Loads every shared library in `dir` (non-recursive). Failures are collected
    // in errors(); a broken plugin never stops the others from loading.
    void loadDirectory(const std::filesystem::path& dir, bool builtIn = true);
    bool load(const std::filesystem::path& file, bool builtIn = false);

    // Starts or stops a loaded plugin while the host runs. False (and `error`)
    // when it cannot start; its library stays loaded either way.
    bool setEnabled(const std::string& id, bool enabled, std::string* error = nullptr);
    // Copies a plugin library into `dir` and loads it. Returns its id, or
    // nothing with `error` set (the copy is removed again).
    std::optional<std::string> install(const std::filesystem::path& file, const std::filesystem::path& dir,
                                       std::string& error);
    // Stops, unloads and deletes a plugin that is not built in.
    bool uninstall(const std::string& id, std::string& error);

    const std::vector<PluginRecord>& plugins() const { return records_; }
    const PluginRecord* plugin(const std::string& id) const;
    const std::vector<PluginLoadError>& errors() const { return errors_; }

    std::vector<sdk::IExporter*> exporters() const;
    // Finds an exporter by id ("org.modeler.stl") or file extension ("stl").
    sdk::IExporter* findExporter(const std::string& idOrExtension) const;
    std::vector<sdk::IImporter*> importers() const;
    sdk::IImporter* findImporter(const std::string& idOrExtension) const;
    std::vector<sdk::IRenderer*> renderers() const;
    sdk::IRenderer* findRenderer(const std::string& id) const;

    // ----- SDK 4 -----
    std::vector<sdk::IMeshProcessor*> meshProcessors() const;
    sdk::IMeshProcessor* findMeshProcessor(const std::string& id) const;
    std::vector<sdk::ISlicerIntegration*> slicers() const;
    sdk::ISlicerIntegration* findSlicer(const std::string& id) const;
    std::vector<sdk::IAnalysisCheck*> checks() const;
    sdk::IAnalysisCheck* findCheck(const std::string& id) const;
    // Commands of the started plugins, in load order.
    std::vector<features::CommandDescriptor> commands() const;
    // History feature types of the started plugins (owned by the plugins).
    std::vector<const features::FeatureType*> featureTypes() const;
    // Id of the started plugin that registered this feature type or command;
    // empty when none did.
    std::string pluginForFeatureType(const std::string& type) const;
    std::string pluginForCommand(const std::string& commandId) const;
    // MODELER_SDK_TOOLCHAIN as this host was built: plugins with history features
    // must give the same tag in PluginInfo::toolchain.
    static const char* hostToolchain();

    // Keeps a feature registry and a command registry (either may be null) in
    // step with the plugins: the features and commands of every started plugin
    // are added now, added whenever a plugin starts and removed when it stops or
    // is uninstalled, and all removed again by detach() or the destructor. The
    // registries must outlive the manager or the next attach()/detach(). After a
    // plugin was switched on or off, recompute open models
    // (features::Model::recomputeTypesChanged).
    void attach(features::FeatureRegistry* features, features::CommandRegistry* commands);
    void detach();
    // One-off application of one started plugin's features and commands to a
    // registry, and its undo. A type or command id that is already there and
    // not from this plugin is left alone (and reported). Returns how many items
    // were added / removed.
    std::size_t applyPlugin(const std::string& id, features::FeatureRegistry* features,
                            features::CommandRegistry* commands) const;
    std::size_t unapplyPlugin(const std::string& id, features::FeatureRegistry* features,
                              features::CommandRegistry* commands) const;

    struct Impl;

private:
    bool start(PluginRecord& rec);
    void stop(PluginRecord& rec);
    PluginRecord* find(const std::string& id);
    std::size_t apply(const PluginRecord& rec, features::FeatureRegistry* features,
                      features::CommandRegistry* commands) const;
    std::size_t unapply(const PluginRecord& rec, features::FeatureRegistry* features,
                        features::CommandRegistry* commands) const;

    std::unique_ptr<Impl> impl_;
    std::vector<PluginRecord> records_;
    std::vector<PluginLoadError> errors_;
    std::set<std::string> disabled_;
    bool skipNonPlugins_ = false;
};

struct ExportMessage {
    sdk::LogLevel level;
    std::string text;
};

// Runs an exporter over the given bodies. Returns false on failure; messages
// reported by the exporter are appended to `messages`.
bool exportBodies(sdk::IExporter& exporter, const std::vector<kernel::Body>& bodies, const std::string& documentName,
                  const std::filesystem::path& path, const std::string& optionsJson,
                  std::vector<ExportMessage>& messages);

// ----- Mesh processors (SDK 4) -----

struct MeshProcessing {
    sdk::IMeshProcessor* processor = nullptr;
    std::string optionsJson = "{}";
};

// Runs a mesh processor on a mesh in place. False (and the mesh unchanged) when
// the processor declined, failed or returned an invalid mesh.
bool processMesh(sdk::IMeshProcessor& processor, kernel::Mesh& mesh, const std::string& optionsJson,
                 std::vector<ExportMessage>& messages);

// exportBodies, with every mesh the exporter asks for passed through the
// processors in order (textures, decimation, ... before export).
bool exportBodies(sdk::IExporter& exporter, const std::vector<kernel::Body>& bodies, const std::string& documentName,
                  const std::filesystem::path& path, const std::string& optionsJson,
                  const std::vector<MeshProcessing>& processing, std::vector<ExportMessage>& messages);

// ----- Slicer integrations (SDK 4) -----

// The usual install folders on this platform (program folders, the user's
// applications, Flatpak exports, ...), those that exist.
std::vector<std::filesystem::path> defaultSlicerSearchRoots();
std::vector<std::filesystem::path> findSlicerInstallations(sdk::ISlicerIntegration& slicer,
                                                           const std::vector<std::filesystem::path>& roots);
// argv that opens `file` with the installation `executable`; empty on failure.
std::vector<std::string> slicerCommandLine(sdk::ISlicerIntegration& slicer, const std::filesystem::path& executable,
                                           const std::filesystem::path& file);

// ----- Analysis checks (SDK 4) -----

// Runs a check over meshes. Each issue is a JSON object (see sdk::IIssueSink);
// "mesh" indices refer to `meshes`. False when the check failed to run.
bool runCheck(sdk::IAnalysisCheck& check, const std::vector<kernel::Mesh>& meshes, const std::string& settingsJson,
              std::vector<nlohmann::json>& issues, std::vector<ExportMessage>& messages);

struct ImportedBody {
    std::string name;
    std::string brep;  // OpenCascade BRep text
};

// Runs an importer. Bodies it produced are appended to `bodies`.
bool importFile(sdk::IImporter& importer, const std::filesystem::path& path, const std::string& optionsJson,
                std::vector<ImportedBody>& bodies, std::vector<ExportMessage>& messages);

// ----- Rendering -----

struct RenderJob {
    // The bodies to draw. Rendering on another thread: give kernel::detachedCopy
    // copies, made on the thread that owns the model.
    std::vector<kernel::Body> bodies;
    std::vector<sdk::RenderMaterial> materials;     // one per body
    sdk::RenderCamera camera;
    int width = 1280, height = 720;
    std::string optionsJson = "{}";
    double deflection = 0.02;                       // mm, tessellation for the render
};

// Called with each finished pass: RGBA8 rows from the top (width*height*4).
using RenderProgress = std::function<void(const std::uint8_t* rgba, int passesDone, int passesTotal)>;

// Runs a renderer. Blocks; `cancel` stops it early.
bool renderBodies(sdk::IRenderer& renderer, const RenderJob& job, const RenderProgress& progress,
                  const std::atomic<bool>& cancel, std::vector<ExportMessage>& messages);

}  // namespace modeler::pluginhost
