// SPDX-License-Identifier: MIT
#include "modeler/pluginhost/plugin_manager.h"

#include <algorithm>
#include <cctype>
#include <sstream>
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

    void forget(PluginRecord& rec) {
        auto drop = [](auto& all, auto& mine) {
            std::erase_if(all, [&](auto* e) { return std::find(mine.begin(), mine.end(), e) != mine.end(); });
            mine.clear();
        };
        drop(allExporters, rec.exporters);
        drop(allImporters, rec.importers);
        drop(allRenderers, rec.renderers);
    }
};

PluginManager::PluginManager(LogSink log) : impl_(std::make_unique<Impl>()) { impl_->log_ = std::move(log); }

PluginManager::~PluginManager() {
    for (auto it = impl_->loadOrder.rbegin(); it != impl_->loadOrder.rend(); ++it) {
        if (PluginRecord* r = find(*it); r && r->loaded) stop(*r);
        if (auto lib = impl_->libs.find(*it); lib != impl_->libs.end()) closeLib(lib->second.handle);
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
    return true;
}

void PluginManager::stop(PluginRecord& rec) {
    if (!rec.loaded) return;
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

// ----- Export -----

namespace {

class ExportContext final : public sdk::IExportContext {
public:
    ExportContext(const std::vector<kernel::Body>& bodies, std::string docName)
        : bodies_(bodies), docName_(std::move(docName)) {}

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
    ExportContext ctx(bodies, documentName);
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

}  // namespace modeler::pluginhost
