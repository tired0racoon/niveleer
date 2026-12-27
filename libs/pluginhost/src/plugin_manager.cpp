// SPDX-License-Identifier: MIT
#include "modeler/pluginhost/plugin_manager.h"

#include "modeler/features/model.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>

#if defined(_WIN32)
#  include <windows.h>
#else
#  include <dlfcn.h>
#endif

namespace modeler::pluginhost {

namespace {

#if defined(_WIN32)
using LibHandle = HMODULE;
constexpr const char* kLibExt = ".dll";

LibHandle openLib(const std::filesystem::path& p, std::string& err) {
    // A corrupt DLL must not pop up a modal "Bad Image" system dialog: suppress
    // error boxes for this thread while loading.
    DWORD oldMode = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &oldMode);
    // Search the plugin's own folder for its dependencies.
    HMODULE h = LoadLibraryExW(p.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    const DWORD code = h ? 0 : GetLastError();
    SetThreadErrorMode(oldMode, nullptr);
    if (!h) err = "LoadLibrary failed with error " + std::to_string(code);
    return h;
}
// Reads the export table of a PE file without loading it, so dependency DLLs
// deployed next to plugins are never mapped (loading and unloading kernel
// libraries would leave their type registrations dangling).
bool exportsSymbol(const std::filesystem::path& p, const char* name) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::vector<char> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    auto read32 = [&](std::size_t off) -> std::uint32_t {
        if (off + 4 > data.size()) return 0;
        std::uint32_t v;
        std::memcpy(&v, data.data() + off, 4);
        return v;
    };
    auto read16 = [&](std::size_t off) -> std::uint16_t {
        if (off + 2 > data.size()) return 0;
        std::uint16_t v;
        std::memcpy(&v, data.data() + off, 2);
        return v;
    };
    if (data.size() < 0x40 || data[0] != 'M' || data[1] != 'Z') return true;  // let LoadLibrary report it
    const std::size_t nt = read32(0x3c);
    if (read32(nt) != 0x00004550) return true;  // "PE\0\0"
    const std::size_t fileHeader = nt + 4;
    const std::uint16_t sections = read16(fileHeader + 2);
    const std::uint16_t optSize = read16(fileHeader + 16);
    const std::size_t opt = fileHeader + 20;
    const std::uint16_t magic = read16(opt);
    const std::size_t dirOffset = opt + (magic == 0x20b ? 112 : 96);
    const std::uint32_t exportRva = read32(dirOffset);
    if (exportRva == 0) return false;
    const std::size_t sectionTable = opt + optSize;
    auto toOffset = [&](std::uint32_t rva) -> std::size_t {
        for (std::uint16_t i = 0; i < sections; ++i) {
            const std::size_t s = sectionTable + i * 40u;
            const std::uint32_t va = read32(s + 12), vsize = read32(s + 8), raw = read32(s + 20), rawSize = read32(s + 16);
            if (rva >= va && rva < va + std::max(vsize, rawSize)) return raw + (rva - va);
        }
        return 0;
    };
    const std::size_t exp = toOffset(exportRva);
    if (!exp) return false;
    const std::uint32_t count = read32(exp + 24);
    const std::size_t names = toOffset(read32(exp + 32));
    if (!names) return false;
    const std::size_t len = std::strlen(name);
    for (std::uint32_t i = 0; i < count && i < 100000; ++i) {
        const std::size_t s = toOffset(read32(names + i * 4u));
        if (s && s + len < data.size() && std::memcmp(data.data() + s, name, len + 1) == 0) return true;
    }
    return false;
}
void* symbol(LibHandle h, const char* name) { return reinterpret_cast<void*>(GetProcAddress(h, name)); }
void closeLib(LibHandle h) { FreeLibrary(h); }
#else
using LibHandle = void*;
#  if defined(__APPLE__)
constexpr const char* kLibExt = ".dylib";
#  else
constexpr const char* kLibExt = ".so";
#  endif

LibHandle openLib(const std::filesystem::path& p, std::string& err) {
    void* h = dlopen(p.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) err = dlerror();
    return h;
}
void* symbol(LibHandle h, const char* name) { return dlsym(h, name); }
void closeLib(LibHandle h) { dlclose(h); }
#endif

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string str(const char* s) { return s ? std::string(s) : std::string(); }

}  // namespace

struct LoadedLib {
    LibHandle handle;
    const sdk::PluginInfo* info;
};

struct PluginManager::Impl final : public sdk::IPluginHost {
    LogSink log_;
    std::map<std::string, LoadedLib> libs;  // by plugin id
    std::vector<std::string> loadOrder;
    PluginRecord* current = nullptr;  // plugin being initialized
    std::vector<sdk::IExporter*> allExporters;
    std::vector<sdk::IImporter*> allImporters;
    std::vector<sdk::IRenderer*> allRenderers;

    std::uint32_t sdkVersion() const override { return sdk::kSdkVersion; }

    void log(sdk::LogLevel level, const char* message) override {
        if (log_) log_(level, (current ? "[" + current->id + "] " : std::string()) + str(message));
    }

    template <class T>
    bool add(T* item, std::vector<T*>& all, std::vector<T*>& mine, const char* what) {
        if (!current || !item) return false;
        const std::string id = str(item->id());
        for (auto* e : all)
            if (str(e->id()) == id) {
                log(sdk::LogLevel::Warning, (std::string(what) + " id already registered: " + id).c_str());
                return false;
            }
        mine.push_back(item);
        all.push_back(item);
        return true;
    }

    bool registerExporter(sdk::IExporter* e) override { return add(e, allExporters, current->exporters, "Exporter"); }
    bool registerImporter(sdk::IImporter* e) override { return add(e, allImporters, current->importers, "Importer"); }
    bool registerRenderer(sdk::IRenderer* e) override { return add(e, allRenderers, current->renderers, "Renderer"); }

    // ----- SDK 4 -----
    std::vector<sdk::IMeshProcessor*> allMeshProcessors;
    std::vector<sdk::ISlicerIntegration*> allSlicers;
    std::vector<sdk::IAnalysisCheck*> allChecks;
    // Feature types and command ids of started plugins, with the plugin id.
    std::map<std::string, std::string> featureOwner, commandOwner;
    features::FeatureRegistry* attachedFeatures = nullptr;
    features::CommandRegistry* attachedCommands = nullptr;

    bool registerMeshProcessor(sdk::IMeshProcessor* p) override {
        return add(p, allMeshProcessors, current->meshProcessors, "Mesh processor");
    }
    bool registerSlicer(sdk::ISlicerIntegration* s) override { return add(s, allSlicers, current->slicers, "Slicer"); }
    bool registerCheck(sdk::IAnalysisCheck* c) override { return add(c, allChecks, current->checks, "Check"); }

    bool registerCommand(const char* descriptorJson) override {
        if (!current || !descriptorJson) return false;
        const nlohmann::json j = nlohmann::json::parse(descriptorJson, nullptr, false);
        if (j.is_discarded() || !j.is_object()) {
            log(sdk::LogLevel::Warning, "Command refused: the descriptor is not a JSON object");
            return false;
        }
        features::CommandDescriptor d;
        try {
            d = features::commandFromJson(j);
        } catch (const std::exception& e) {
            log(sdk::LogLevel::Warning, (std::string("Command refused: ") + e.what()).c_str());
            return false;
        }
        if (d.id.empty() || d.name.empty()) {
            log(sdk::LogLevel::Warning, "Command refused: it needs an id and a name");
            return false;
        }
        const bool takenByPlugin = commandOwner.count(d.id) > 0 ||
                                   std::any_of(current->commands.begin(), current->commands.end(),
                                               [&](const features::CommandDescriptor& c) { return c.id == d.id; });
        if (takenByPlugin || (attachedCommands && attachedCommands->find(d.id))) {
            log(sdk::LogLevel::Warning, ("Command id already registered: " + d.id).c_str());
            return false;
        }
        current->commands.push_back(std::move(d));
        return true;
    }

    bool registerFeature(features::FeatureType* type) override {
        if (!current || !type) return false;
        if (current->toolchain != MODELER_SDK_TOOLCHAIN) {
            // The object's layout and vtable cannot be trusted: do not even call it.
            if (current->featureError.empty()) {
                current->featureError =
                    "Its history features are not loaded: it was built with toolchain '" +
                    (current->toolchain.empty() ? std::string("(none given)") : current->toolchain) +
                    "', and this Niveleer needs '" + MODELER_SDK_TOOLCHAIN +
                    "'. Its other parts work; ask its author for a build for this version of Niveleer.";
                log(sdk::LogLevel::Warning, current->featureError.c_str());
            }
            return false;
        }
        std::string key;
        try {
            key = type->type();
        } catch (...) {
            key.clear();
        }
        if (key.empty()) {
            log(sdk::LogLevel::Warning, "Feature refused: its type key is empty");
            return false;
        }
        const bool mine = std::any_of(current->features.begin(), current->features.end(),
                                      [&](const features::FeatureType* t) { return t->type() == key; });
        const bool builtIn = attachedFeatures && attachedFeatures->find(key) && attachedFeatures->pluginOf(key).empty();
        if (mine || featureOwner.count(key) || builtIn) {
            log(sdk::LogLevel::Warning, ("Feature type already registered: " + key).c_str());
            return false;
        }
        current->features.push_back(type);
        return true;
    }

    const char* hostToolchain() const override { return MODELER_SDK_TOOLCHAIN; }

    // After a successful start: what the plugin registered becomes visible.
    void publish(const PluginRecord& rec) {
        for (const auto* t : rec.features) featureOwner[t->type()] = rec.id;
        for (const auto& c : rec.commands) commandOwner[c.id] = rec.id;
    }

    void forget(PluginRecord& rec) {
        auto drop = [](auto& all, auto& mine) {
            std::erase_if(all, [&](auto* e) { return std::find(mine.begin(), mine.end(), e) != mine.end(); });
            mine.clear();
        };
        drop(allExporters, rec.exporters);
        drop(allImporters, rec.importers);
        drop(allRenderers, rec.renderers);
        drop(allMeshProcessors, rec.meshProcessors);
        drop(allSlicers, rec.slicers);
        drop(allChecks, rec.checks);
        std::erase_if(featureOwner, [&](const auto& kv) { return kv.second == rec.id; });
        std::erase_if(commandOwner, [&](const auto& kv) { return kv.second == rec.id; });
        rec.features.clear();
        rec.commands.clear();
        rec.featureError.clear();
    }
};

PluginManager::PluginManager(LogSink log) : impl_(std::make_unique<Impl>()) { impl_->log_ = std::move(log); }

PluginManager::~PluginManager() {
    for (auto it = impl_->loadOrder.rbegin(); it != impl_->loadOrder.rend(); ++it) {
        if (PluginRecord* r = find(*it); r && r->loaded) {
            try {
                stop(*r);
            } catch (...) {  // a destructor must not throw
            }
        }
#if defined(_WIN32)
        // Windows keeps a loaded DLL's file locked: free it, so the file can be removed.
        if (auto lib = impl_->libs.find(*it); lib != impl_->libs.end()) closeLib(lib->second.handle);
#endif
        // Elsewhere the libraries stay loaded until the process ends: objects made by
        // plugin code (cached results, panels) may still be destroyed after the manager.
    }
}

std::set<std::string> PluginManager::disabled() const {
    std::set<std::string> out = disabled_;
    for (const auto& r : records_)
        if (r.enabled) out.erase(r.id);
        else out.insert(r.id);
    return out;
}

PluginRecord* PluginManager::find(const std::string& id) {
    for (auto& r : records_)
        if (r.id == id) return &r;
    return nullptr;
}

const PluginRecord* PluginManager::plugin(const std::string& id) const {
    for (const auto& r : records_)
        if (r.id == id) return &r;
    return nullptr;
}

void PluginManager::loadDirectory(const std::filesystem::path& dir, bool builtIn) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return;
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec))
        if (entry.is_regular_file() && lower(entry.path().extension().string()) == kLibExt) files.push_back(entry.path());
    std::sort(files.begin(), files.end());  // deterministic load order
    // Dependencies deployed next to plugins (the geometry kernel DLLs) load fine but
    // have no entry point: skip those quietly instead of reporting them.
    skipNonPlugins_ = true;
    for (const auto& f : files) load(f, builtIn);
    skipNonPlugins_ = false;
}

bool PluginManager::start(PluginRecord& rec) {
    const auto lib = impl_->libs.find(rec.id);
    if (lib == impl_->libs.end()) return false;
    const sdk::PluginInfo* info = lib->second.info;
    impl_->current = &rec;
    bool ok = false;
    try {
        ok = info->initialize && info->initialize(impl_.get());
    } catch (...) {
        ok = false;
    }
    impl_->current = nullptr;
    if (!ok) {
        // Drop anything it registered before failing.
        impl_->forget(rec);
        try {
            if (info->shutdown) info->shutdown();
        } catch (...) {
        }
        rec.loaded = false;
        rec.error = "initialization failed";
        return false;
    }
    rec.loaded = true;
    rec.error.clear();
    impl_->publish(rec);
    apply(rec, impl_->attachedFeatures, impl_->attachedCommands);
    return true;
}

void PluginManager::stop(PluginRecord& rec) {
    if (!rec.loaded) return;
    // The application lets go of its features and commands before the plugin
    // destroys them.
    unapply(rec, impl_->attachedFeatures, impl_->attachedCommands);
    impl_->forget(rec);
    if (auto lib = impl_->libs.find(rec.id); lib != impl_->libs.end() && lib->second.info->shutdown) {
        try {
            lib->second.info->shutdown();
        } catch (...) {
        }
    }
    rec.loaded = false;
}

bool PluginManager::load(const std::filesystem::path& file, bool builtIn) {
    auto fail = [&](const std::string& msg) {
        errors_.push_back({file, msg});
        if (impl_->log_) impl_->log_(sdk::LogLevel::Warning, "Plugin " + file.filename().string() + ": " + msg);
        return false;
    };

#if defined(_WIN32)
    if (skipNonPlugins_ && !exportsSymbol(file, MODELER_PLUGIN_ENTRY_SYMBOL)) return false;
#endif
    std::string err;
    LibHandle h = openLib(file, err);
    if (!h) return fail(err);

    auto entry = reinterpret_cast<modeler_plugin_entry_fn>(symbol(h, MODELER_PLUGIN_ENTRY_SYMBOL));
    if (!entry) {
        closeLib(h);
        if (skipNonPlugins_) return false;
        return fail("not a Niveleer plugin (no modeler_plugin_entry)");
    }
    const sdk::PluginInfo* info = nullptr;
    try {
        info = entry(sdk::kSdkVersion);
    } catch (...) {
        info = nullptr;
    }
    if (!info) {
        closeLib(h);
        return fail("plugin declined to load with SDK version " + std::to_string(sdk::kSdkVersion));
    }
    const std::uint32_t pluginSdk = info->sdkVersion;
    const std::string id = str(info->id);
    if (pluginSdk < sdk::kMinSdkVersion || pluginSdk > sdk::kSdkVersion) {
        closeLib(h);
        return fail("built for SDK version " + std::to_string(pluginSdk) + ", host provides " +
                    std::to_string(sdk::kSdkVersion));
    }
    if (id.empty()) {
        closeLib(h);
        return fail("plugin has no id");
    }
    if (find(id)) {
        closeLib(h);
        return fail("a plugin with id '" + id + "' is already loaded");
    }

    PluginRecord rec;
    rec.id = id;
    rec.name = str(info->name);
    rec.version = str(info->version);
    rec.license = str(info->license);
    if (pluginSdk >= 3) rec.description = str(info->description);  // older PluginInfo has no such field
    if (pluginSdk >= 4) rec.toolchain = str(info->toolchain);
    rec.sdkVersion = pluginSdk;
    rec.path = file;
    rec.builtIn = builtIn;
    rec.enabled = !disabled_.count(id);
    impl_->libs[id] = {h, info};
    impl_->loadOrder.push_back(id);
    records_.push_back(std::move(rec));
    // Disabled plugins stay loaded but are not started: switching one on later
    // needs no file access.
    if (records_.back().enabled && !start(records_.back())) return fail("initialization failed");
    return true;
}

bool PluginManager::setEnabled(const std::string& id, bool enabled, std::string* error) {
    PluginRecord* rec = find(id);
    if (!rec) {
        if (error) *error = "no plugin '" + id + "'";
        return false;
    }
    rec->enabled = enabled;
    if (enabled) disabled_.erase(id);
    else disabled_.insert(id);
    if (!enabled) {
        stop(*rec);
        rec->error.clear();
        return true;
    }
    if (rec->loaded) return true;
    if (!start(*rec)) {
        if (error) *error = rec->error;
        return false;
    }
    return true;
}

std::optional<std::string> PluginManager::install(const std::filesystem::path& file, const std::filesystem::path& dir,
                                                  std::string& error) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) {
        error = "file not found";
        return std::nullopt;
    }
    if (lower(file.extension().string()) != kLibExt) {
        error = std::string("a plugin is a ") + kLibExt + " file";
        return std::nullopt;
    }
#if defined(_WIN32)
    if (!exportsSymbol(file, MODELER_PLUGIN_ENTRY_SYMBOL)) {
        error = "not a Niveleer plugin (no modeler_plugin_entry)";
        return std::nullopt;
    }
#endif
    std::filesystem::create_directories(dir, ec);
    const std::filesystem::path target = dir / file.filename();
    if (std::filesystem::exists(target, ec)) {
        error = "a plugin file with this name is already installed";
        return std::nullopt;
    }
    if (!std::filesystem::copy_file(file, target, ec)) {
        error = "could not copy the file: " + ec.message();
        return std::nullopt;
    }
    const std::size_t before = errors_.size();
    if (!load(target, false)) {
        error = errors_.size() > before ? errors_.back().message : "could not load the plugin";
        // A plugin that loaded but did not start is kept: it is listed with its error.
        for (const auto& r : records_)
            if (r.path == target) return r.id;
        std::filesystem::remove(target, ec);
        return std::nullopt;
    }
    return records_.back().id;
}

bool PluginManager::uninstall(const std::string& id, std::string& error) {
    PluginRecord* rec = find(id);
    if (!rec) {
        error = "no plugin '" + id + "'";
        return false;
    }
    if (rec->builtIn) {
        error = "built-in plugins can be switched off, not removed";
        return false;
    }
    stop(*rec);
    const std::filesystem::path path = rec->path;
    if (auto lib = impl_->libs.find(id); lib != impl_->libs.end()) {
        closeLib(lib->second.handle);
        impl_->libs.erase(lib);
    }
    std::erase(impl_->loadOrder, id);
    std::erase_if(records_, [&](const PluginRecord& r) { return r.id == id; });
    disabled_.erase(id);
    std::error_code ec;
    std::filesystem::remove(path, ec);
    if (ec) {
        error = "the plugin is unloaded, but its file could not be deleted: " + ec.message();
        return false;
    }
    return true;
}

std::vector<sdk::IExporter*> PluginManager::exporters() const { return impl_->allExporters; }
std::vector<sdk::IImporter*> PluginManager::importers() const { return impl_->allImporters; }
std::vector<sdk::IRenderer*> PluginManager::renderers() const { return impl_->allRenderers; }

sdk::IRenderer* PluginManager::findRenderer(const std::string& id) const {
    for (auto* r : impl_->allRenderers)
        if (id.empty() || str(r->id()) == id) return r;
    return nullptr;
}

namespace {
template <class T>
T* findByIdOrExtension(const std::vector<T*>& all, const std::string& idOrExtension) {
    const std::string key = lower(idOrExtension);
    for (auto* e : all)
        if (lower(str(e->id())) == key) return e;
    for (auto* e : all) {
        std::stringstream exts(lower(str(e->fileExtensions())));
        std::string ext;
        while (std::getline(exts, ext, ';'))
            if (ext == key || "." + ext == key) return e;
    }
    return nullptr;
}
}  // namespace

sdk::IImporter* PluginManager::findImporter(const std::string& idOrExtension) const {
    return findByIdOrExtension(impl_->allImporters, idOrExtension);
}

sdk::IExporter* PluginManager::findExporter(const std::string& idOrExtension) const {
    return findByIdOrExtension(impl_->allExporters, idOrExtension);
}

// ----- SDK 4: registrations -----

std::vector<sdk::IMeshProcessor*> PluginManager::meshProcessors() const { return impl_->allMeshProcessors; }
std::vector<sdk::ISlicerIntegration*> PluginManager::slicers() const { return impl_->allSlicers; }
std::vector<sdk::IAnalysisCheck*> PluginManager::checks() const { return impl_->allChecks; }

namespace {
template <class T>
T* findById(const std::vector<T*>& all, const std::string& id) {
    for (auto* e : all)
        if (str(e->id()) == id) return e;
    return nullptr;
}
}  // namespace

sdk::IMeshProcessor* PluginManager::findMeshProcessor(const std::string& id) const {
    return findById(impl_->allMeshProcessors, id);
}
sdk::ISlicerIntegration* PluginManager::findSlicer(const std::string& id) const { return findById(impl_->allSlicers, id); }
sdk::IAnalysisCheck* PluginManager::findCheck(const std::string& id) const { return findById(impl_->allChecks, id); }

std::vector<features::CommandDescriptor> PluginManager::commands() const {
    std::vector<features::CommandDescriptor> out;
    for (const auto& id : impl_->loadOrder)
        if (const PluginRecord* r = plugin(id); r && r->loaded)
            out.insert(out.end(), r->commands.begin(), r->commands.end());
    return out;
}

std::vector<const features::FeatureType*> PluginManager::featureTypes() const {
    std::vector<const features::FeatureType*> out;
    for (const auto& id : impl_->loadOrder)
        if (const PluginRecord* r = plugin(id); r && r->loaded) out.insert(out.end(), r->features.begin(), r->features.end());
    return out;
}

std::string PluginManager::pluginForFeatureType(const std::string& type) const {
    const auto it = impl_->featureOwner.find(type);
    return it == impl_->featureOwner.end() ? std::string() : it->second;
}

std::string PluginManager::pluginForCommand(const std::string& commandId) const {
    const auto it = impl_->commandOwner.find(commandId);
    return it == impl_->commandOwner.end() ? std::string() : it->second;
}

const char* PluginManager::hostToolchain() { return MODELER_SDK_TOOLCHAIN; }

std::size_t PluginManager::apply(const PluginRecord& rec, features::FeatureRegistry* features,
                                 features::CommandRegistry* commands) const {
    std::size_t added = 0;
    auto warn = [&](const std::string& m) {
        if (impl_->log_) impl_->log_(sdk::LogLevel::Warning, "[" + rec.id + "] " + m);
    };
    if (features)
        for (const auto* t : rec.features) {
            const std::string key = t->type();
            if (const auto* existing = features->find(key); existing && existing != t && features->pluginOf(key) != rec.id) {
                warn("feature type '" + key + "' is already provided by " +
                     (features->pluginOf(key).empty() ? std::string("Niveleer") : "plugin '" + features->pluginOf(key) + "'"));
                continue;
            }
            features->addExternal(t, rec.id);
            ++added;
        }
    if (commands)
        for (const auto& c : rec.commands) {
            if (const auto* existing = commands->find(c.id); existing && features::toJson(*existing) != features::toJson(c)) {
                warn("command '" + c.id + "' is already registered");
                continue;
            }
            commands->add(c);
            ++added;
        }
    return added;
}

std::size_t PluginManager::unapply(const PluginRecord& rec, features::FeatureRegistry* features,
                                   features::CommandRegistry* commands) const {
    std::size_t removed = 0;
    if (features)
        for (const auto* t : rec.features) {
            const std::string key = t->type();
            if (features->find(key) == t && features->pluginOf(key) == rec.id && features->remove(key)) ++removed;
        }
    if (commands)
        for (const auto& c : rec.commands)
            if (const auto* existing = commands->find(c.id); existing && features::toJson(*existing) == features::toJson(c)) {
                commands->remove(c.id);
                ++removed;
            }
    return removed;
}

std::size_t PluginManager::applyPlugin(const std::string& id, features::FeatureRegistry* features,
                                       features::CommandRegistry* commands) const {
    const PluginRecord* rec = plugin(id);
    return rec && rec->loaded ? apply(*rec, features, commands) : 0;
}

std::size_t PluginManager::unapplyPlugin(const std::string& id, features::FeatureRegistry* features,
                                         features::CommandRegistry* commands) const {
    const PluginRecord* rec = plugin(id);
    return rec ? unapply(*rec, features, commands) : 0;
}

void PluginManager::attach(features::FeatureRegistry* features, features::CommandRegistry* commands) {
    detach();
    impl_->attachedFeatures = features;
    impl_->attachedCommands = commands;
    for (const auto& id : impl_->loadOrder)
        if (const PluginRecord* r = plugin(id); r && r->loaded) apply(*r, features, commands);
}

void PluginManager::detach() {
    for (auto it = impl_->loadOrder.rbegin(); it != impl_->loadOrder.rend(); ++it)
        if (const PluginRecord* r = plugin(*it); r && r->loaded)
            unapply(*r, impl_->attachedFeatures, impl_->attachedCommands);
    impl_->attachedFeatures = nullptr;
    impl_->attachedCommands = nullptr;
}

// ----- Export -----

namespace {

class ExportContext final : public sdk::IExportContext {
public:
    ExportContext(const std::vector<kernel::Body>& bodies, std::string docName,
                  const std::vector<MeshProcessing>* processing = nullptr, std::vector<ExportMessage>* messages = nullptr)
        : bodies_(bodies), docName_(std::move(docName)), processing_(processing), messages_(messages) {}

    std::size_t bodyCount() const override { return bodies_.size(); }
    const char* bodyName(std::size_t i) const override { return i < bodies_.size() ? bodies_[i].name.c_str() : ""; }
    bool bodyVisible(std::size_t i) const override { return i < bodies_.size() && bodies_[i].visible; }
    const char* documentName() const override { return docName_.c_str(); }

    const char* bodyBrep(std::size_t i) override {
        brep_.clear();
        if (i < bodies_.size()) {
            try {
                brep_ = kernel::toBrep(bodies_[i].shape);
            } catch (const std::exception&) {
                brep_.clear();
            }
        }
        return brep_.c_str();
    }

    bool tessellate(std::size_t i, const sdk::TessellationOptions& o, sdk::MeshView* out) override {
        if (i >= bodies_.size() || !out) return false;
        try {
            mesh_ = kernel::tessellate(bodies_[i], {o.linearDeflection, o.angularDeflection, o.relative});
        } catch (const std::exception&) {
            return false;
        }
        if (processing_ && messages_)
            for (const auto& p : *processing_)
                if (p.processor) processMesh(*p.processor, mesh_, p.optionsJson, *messages_);
        out->positions = mesh_.positions.data();
        out->vertexCount = mesh_.positions.size() / 3;
        out->normals = mesh_.normals.data();
        out->indices = mesh_.indices.data();
        out->triangleCount = mesh_.triangleCount();
        return true;
    }

private:
    const std::vector<kernel::Body>& bodies_;
    std::string docName_;
    const std::vector<MeshProcessing>* processing_ = nullptr;
    std::vector<ExportMessage>* messages_ = nullptr;
    kernel::Mesh mesh_;
    std::string brep_;
};

class Reporter final : public sdk::IReporter {
public:
    explicit Reporter(std::vector<ExportMessage>& out) : out_(out) {}
    void report(sdk::LogLevel level, const char* message) override { out_.push_back({level, str(message)}); }

private:
    std::vector<ExportMessage>& out_;
};

}  // namespace

bool exportBodies(sdk::IExporter& exporter, const std::vector<kernel::Body>& bodies, const std::string& documentName,
                  const std::filesystem::path& path, const std::string& optionsJson,
                  std::vector<ExportMessage>& messages) {
    return exportBodies(exporter, bodies, documentName, path, optionsJson, {}, messages);
}

bool exportBodies(sdk::IExporter& exporter, const std::vector<kernel::Body>& bodies, const std::string& documentName,
                  const std::filesystem::path& path, const std::string& optionsJson,
                  const std::vector<MeshProcessing>& processing, std::vector<ExportMessage>& messages) {
    ExportContext ctx(bodies, documentName, &processing, &messages);
    Reporter reporter(messages);
    const auto u8 = path.u8string();
    const std::string p(reinterpret_cast<const char*>(u8.data()), u8.size());
    try {
        return exporter.exportFile(p.c_str(), ctx, optionsJson.empty() ? "{}" : optionsJson.c_str(), reporter);
    } catch (...) {
        messages.push_back({sdk::LogLevel::Error, "Exporter crashed with an exception"});
        return false;
    }
}

namespace {
class ImportSink final : public sdk::IImportSink {
public:
    explicit ImportSink(std::vector<ImportedBody>& out) : out_(out) {}
    bool addBody(const char* name, const char* brepText) override {
        if (!brepText || !*brepText) return false;
        try {
            if (kernel::fromBrep(brepText).IsNull()) return false;
        } catch (const std::exception&) {
            return false;
        }
        out_.push_back({str(name), brepText});
        return true;
    }

private:
    std::vector<ImportedBody>& out_;
};
}  // namespace

bool importFile(sdk::IImporter& importer, const std::filesystem::path& path, const std::string& optionsJson,
                std::vector<ImportedBody>& bodies, std::vector<ExportMessage>& messages) {
    ImportSink sink(bodies);
    Reporter reporter(messages);
    const auto u8 = path.u8string();
    const std::string p(reinterpret_cast<const char*>(u8.data()), u8.size());
    try {
        return importer.importFile(p.c_str(), sink, optionsJson.empty() ? "{}" : optionsJson.c_str(), reporter);
    } catch (...) {
        messages.push_back({sdk::LogLevel::Error, "Importer crashed with an exception"});
        return false;
    }
}


// ----- Rendering -----

namespace {

class RenderScene final : public sdk::IRenderScene {
public:
    explicit RenderScene(const RenderJob& job) : job_(job) {}
    std::size_t bodyCount() const override { return job_.bodies.size(); }
    const char* bodyName(std::size_t i) const override { return i < job_.bodies.size() ? job_.bodies[i].name.c_str() : ""; }
    bool tessellate(std::size_t i, const sdk::TessellationOptions& o, sdk::MeshView* out) override {
        if (i >= job_.bodies.size() || !out) return false;
        try {
            mesh_ = kernel::tessellateFaces(job_.bodies[i], {o.linearDeflection, o.angularDeflection, o.relative});
        } catch (const std::exception&) {
            return false;
        }
        out->positions = mesh_.positions.data();
        out->vertexCount = mesh_.positions.size() / 3;
        out->normals = mesh_.normals.data();
        out->indices = mesh_.indices.data();
        out->triangleCount = mesh_.triangleCount();
        return true;
    }
    sdk::RenderMaterial material(std::size_t i) const override {
        return i < job_.materials.size() ? job_.materials[i] : sdk::RenderMaterial{};
    }
    sdk::RenderCamera camera() const override { return job_.camera; }

private:
    const RenderJob& job_;
    kernel::Mesh mesh_;
};

class RenderTarget final : public sdk::IRenderTarget {
public:
    RenderTarget(const RenderJob& job, const RenderProgress& progress, const std::atomic<bool>& cancel)
        : job_(job), progress_(progress), cancel_(cancel) {}
    int width() const override { return job_.width; }
    int height() const override { return job_.height; }
    void present(const std::uint8_t* rgba, int done, int total) override {
        if (progress_ && rgba) progress_(rgba, done, total);
    }
    bool cancelled() const override { return cancel_.load(); }

private:
    const RenderJob& job_;
    const RenderProgress& progress_;
    const std::atomic<bool>& cancel_;
};

}  // namespace

bool renderBodies(sdk::IRenderer& renderer, const RenderJob& job, const RenderProgress& progress,
                  const std::atomic<bool>& cancel, std::vector<ExportMessage>& messages) {
    if (job.width <= 0 || job.height <= 0 || job.bodies.empty()) {
        messages.push_back({sdk::LogLevel::Error, "Nothing to render"});
        return false;
    }
    RenderScene scene(job);
    RenderTarget target(job, progress, cancel);
    Reporter reporter(messages);
    try {
        return renderer.render(scene, target, job.optionsJson.empty() ? "{}" : job.optionsJson.c_str(), reporter);
    } catch (...) {
        messages.push_back({sdk::LogLevel::Error, "Renderer crashed with an exception"});
        return false;
    }
}

// ----- Mesh processors -----

namespace {

class MeshBuffer final : public sdk::IMeshBuffer {
public:
    explicit MeshBuffer(kernel::Mesh& mesh) : mesh_(mesh) {}
    bool resize(std::size_t vertexCount, std::size_t triangleCount, bool withNormals) override {
        try {
            mesh_.positions.resize(vertexCount * 3);
            if (withNormals) mesh_.normals.resize(vertexCount * 3);
            else mesh_.normals.clear();
            mesh_.indices.resize(triangleCount * 3);
        } catch (const std::exception&) {
            return false;
        }
        return true;
    }
    std::size_t vertexCount() const override { return mesh_.positions.size() / 3; }
    std::size_t triangleCount() const override { return mesh_.indices.size() / 3; }
    float* positions() override { return mesh_.positions.data(); }
    float* normals() override { return mesh_.normals.empty() ? nullptr : mesh_.normals.data(); }
    std::uint32_t* indices() override { return mesh_.indices.data(); }

private:
    kernel::Mesh& mesh_;
};

bool validMesh(const kernel::Mesh& m) {
    if (m.positions.size() % 3 || m.indices.size() % 3) return false;
    if (!m.normals.empty() && m.normals.size() != m.positions.size()) return false;
    const std::size_t n = m.positions.size() / 3;
    return std::all_of(m.indices.begin(), m.indices.end(), [&](std::uint32_t i) { return i < n; });
}

}  // namespace

bool processMesh(sdk::IMeshProcessor& processor, kernel::Mesh& mesh, const std::string& optionsJson,
                 std::vector<ExportMessage>& messages) {
    kernel::Mesh out = mesh;  // starts as a copy of the input
    sdk::MeshView in;
    in.positions = mesh.positions.data();
    in.vertexCount = mesh.positions.size() / 3;
    in.normals = mesh.normals.empty() ? nullptr : mesh.normals.data();
    in.indices = mesh.indices.data();
    in.triangleCount = mesh.triangleCount();
    MeshBuffer buffer(out);
    Reporter reporter(messages);
    bool ok = false;
    try {
        ok = processor.process(in, buffer, optionsJson.empty() ? "{}" : optionsJson.c_str(), reporter);
    } catch (...) {
        messages.push_back({sdk::LogLevel::Error, "Mesh processor " + str(processor.id()) + " crashed with an exception"});
        return false;
    }
    if (!ok) return false;
    if (!validMesh(out)) {
        messages.push_back({sdk::LogLevel::Error, "Mesh processor " + str(processor.id()) + " returned an invalid mesh"});
        return false;
    }
    mesh = std::move(out);
    return true;
}

// ----- Slicer integrations -----

namespace {

class StringList final : public sdk::IStringList {
public:
    void add(const char* s) override {
        if (s) items.emplace_back(s);
    }
    std::vector<std::string> items;
};

std::string u8(const std::filesystem::path& p) {
    const auto s = p.u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}

std::filesystem::path fromU8(const std::string& s) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

#if defined(_WIN32)
std::filesystem::path envPath(const wchar_t* name) {
    wchar_t buf[32768];
    const DWORD n = GetEnvironmentVariableW(name, buf, static_cast<DWORD>(std::size(buf)));
    return n > 0 && n < std::size(buf) ? std::filesystem::path(std::wstring(buf, n)) : std::filesystem::path();
}
#else
std::filesystem::path envPath(const char* name) {
    const char* v = std::getenv(name);
    return v && *v ? std::filesystem::path(v) : std::filesystem::path();
}
#endif

}  // namespace

std::vector<std::filesystem::path> defaultSlicerSearchRoots() {
    std::vector<std::filesystem::path> roots;
    auto addIf = [&](const std::filesystem::path& p) {
        std::error_code ec;
        if (!p.empty() && std::filesystem::is_directory(p, ec) &&
            std::find(roots.begin(), roots.end(), p) == roots.end())
            roots.push_back(p);
    };
#if defined(_WIN32)
    addIf(envPath(L"ProgramFiles"));
    addIf(envPath(L"ProgramFiles(x86)"));
    addIf(envPath(L"ProgramW6432"));
    if (const auto local = envPath(L"LOCALAPPDATA"); !local.empty()) addIf(local / "Programs");
#elif defined(__APPLE__)
    addIf("/Applications");
    if (const auto home = envPath("HOME"); !home.empty()) addIf(home / "Applications");
#else
    for (const char* p : {"/usr/bin", "/usr/local/bin", "/opt", "/var/lib/flatpak/exports/bin", "/snap/bin"}) addIf(p);
    if (const auto home = envPath("HOME"); !home.empty()) {
        addIf(home / "Applications");
        addIf(home / ".local/bin");
        addIf(home / ".local/share/flatpak/exports/bin");
    }
#endif
    return roots;
}

std::vector<std::filesystem::path> findSlicerInstallations(sdk::ISlicerIntegration& slicer,
                                                           const std::vector<std::filesystem::path>& roots) {
    std::vector<std::string> rootText;
    for (const auto& r : roots) rootText.push_back(u8(r));
    std::vector<const char*> ptrs;
    for (const auto& r : rootText) ptrs.push_back(r.c_str());
    StringList found;
    try {
        slicer.findInstallations(ptrs.data(), ptrs.size(), found);
    } catch (...) {
        return {};
    }
    std::vector<std::filesystem::path> out;
    for (const auto& f : found.items) {
        const auto p = fromU8(f);
        if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
    }
    return out;
}

std::vector<std::string> slicerCommandLine(sdk::ISlicerIntegration& slicer, const std::filesystem::path& executable,
                                           const std::filesystem::path& file) {
    StringList argv;
    try {
        if (!slicer.buildCommandLine(u8(executable).c_str(), u8(file).c_str(), argv)) return {};
    } catch (...) {
        return {};
    }
    return argv.items;
}

// ----- Analysis checks -----

namespace {

class IssueSink final : public sdk::IIssueSink {
public:
    IssueSink(std::vector<nlohmann::json>& out, std::size_t meshCount) : out_(out), meshCount_(meshCount) {}
    bool report(const char* issueJson) override {
        if (!issueJson) return false;
        nlohmann::json j = nlohmann::json::parse(issueJson, nullptr, false);
        if (j.is_discarded() || !j.is_object() || !j.contains("message") || !j["message"].is_string()) return false;
        const std::string sev = j.value("severity", std::string("warning"));
        if (sev != "info" && sev != "warning" && sev != "error") j["severity"] = "warning";
        else j["severity"] = sev;
        if (j.contains("mesh") && (!j["mesh"].is_number_unsigned() || j["mesh"].get<std::size_t>() >= meshCount_))
            j.erase("mesh");
        out_.push_back(std::move(j));
        return true;
    }

private:
    std::vector<nlohmann::json>& out_;
    std::size_t meshCount_;
};

}  // namespace

bool runCheck(sdk::IAnalysisCheck& check, const std::vector<kernel::Mesh>& meshes, const std::string& settingsJson,
              std::vector<nlohmann::json>& issues, std::vector<ExportMessage>& messages) {
    std::vector<sdk::MeshView> views;
    views.reserve(meshes.size());
    for (const auto& m : meshes) {
        sdk::MeshView v;
        v.positions = m.positions.data();
        v.vertexCount = m.positions.size() / 3;
        v.normals = m.normals.empty() ? nullptr : m.normals.data();
        v.indices = m.indices.data();
        v.triangleCount = m.triangleCount();
        views.push_back(v);
    }
    IssueSink sink(issues, meshes.size());
    Reporter reporter(messages);
    try {
        return check.run(views.data(), views.size(), settingsJson.empty() ? "{}" : settingsJson.c_str(), sink, reporter);
    } catch (...) {
        messages.push_back({sdk::LogLevel::Error, "Check " + str(check.id()) + " crashed with an exception"});
        return false;
    }
}

}  // namespace modeler::pluginhost
