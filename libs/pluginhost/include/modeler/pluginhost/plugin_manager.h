// Loads plugins (shared libraries exporting modeler_plugin_entry), switches
// them on and off, installs and removes them, and exposes what they register.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/kernel/kernel.h"

#include <modeler/sdk/plugin.h>

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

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

    struct Impl;

private:
    bool start(PluginRecord& rec);
    void stop(PluginRecord& rec);
    PluginRecord* find(const std::string& id);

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
