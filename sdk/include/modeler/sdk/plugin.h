// Niveleer plugin SDK, version 4. Version 2 added importers and exact B-rep
// geometry, version 3 renderers and a plugin description, version 4 mesh
// processors, slicer integrations, analysis checks, commands described as JSON
// and history features (the native C++ path, see native.h). The host still
// loads plugins built for versions 1 to 3.
//
// ABI rules (the host and a plugin may be built with different compilers or
// standard-library versions):
//  - only plain C types, pointers and abstract interfaces cross the boundary;
//    no std::string / std::vector / exceptions;
//  - strings are UTF-8, NUL-terminated, owned by the side that returns them and
//    valid until the end of the call unless stated otherwise;
//  - objects a plugin registers are owned by the plugin and must stay alive until
//    its shutdown() is called; the host never deletes them;
//  - a plugin can be switched off and on while the host runs: initialize() may
//    be called again after shutdown(). Everything it registered is removed from
//    the application when it stops and added again when it starts;
//  - SDK 4 history features are the one exception to the plain-C rule: they are
//    C++ objects (features::FeatureType) and are accepted only from a plugin
//    built with the host's toolchain (PluginInfo::toolchain, see below).
//
// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>

#if defined(_WIN32)
#  define MODELER_PLUGIN_EXPORT extern "C" __declspec(dllexport)
#else
#  define MODELER_PLUGIN_EXPORT extern "C" __attribute__((visibility("default")))
#endif

// ----- Toolchain tag (SDK 4) -----
// Identifies the C++ ABI a module was built with: compiler and major version,
// standard library, debug or release runtime, and the version of the native
// feature API. History features (native.h) cross the boundary as C++ objects,
// so the host accepts them only from a plugin whose tag equals its own.
#define MODELER_SDK_STR_(x) #x
#define MODELER_SDK_STR(x) MODELER_SDK_STR_(x)

#define MODELER_NATIVE_API_VERSION 1  // bumped when FeatureType / FeatureContext change

#if defined(_MSC_VER)
// MSVC 2015 and later (and clang-cl) share one C++ ABI: compiler version 19.
#  if _MSC_VER >= 1900 && _MSC_VER < 2000
#    define MODELER_SDK_TC_COMPILER "msvc-19"
#  else
#    define MODELER_SDK_TC_COMPILER "msvc-" MODELER_SDK_STR(_MSC_VER)
#  endif
#elif defined(__clang__)
#  define MODELER_SDK_TC_COMPILER "clang-" MODELER_SDK_STR(__clang_major__)
#elif defined(__GNUC__)
#  define MODELER_SDK_TC_COMPILER "gcc-" MODELER_SDK_STR(__GNUC__)
#else
#  define MODELER_SDK_TC_COMPILER "unknown"
#endif

// <cstddef> above defines the standard library's own macros.
#if defined(_LIBCPP_VERSION)
#  define MODELER_SDK_TC_STDLIB "libc++"
#elif defined(_MSC_VER)
#  define MODELER_SDK_TC_STDLIB "msstl"
#elif defined(__GLIBCXX__)
#  if defined(_GLIBCXX_USE_CXX11_ABI) && _GLIBCXX_USE_CXX11_ABI == 0
#    define MODELER_SDK_TC_STDLIB "libstdc++-cow"
#  else
#    define MODELER_SDK_TC_STDLIB "libstdc++"
#  endif
#else
#  define MODELER_SDK_TC_STDLIB "unknown"
#endif

#if defined(_MSC_VER)
#  if defined(_DEBUG)
#    define MODELER_SDK_TC_CONFIG "debug"
#  else
#    define MODELER_SDK_TC_CONFIG "release"
#  endif
#elif defined(_GLIBCXX_DEBUG) || !defined(NDEBUG)
#  define MODELER_SDK_TC_CONFIG "debug"
#else
#  define MODELER_SDK_TC_CONFIG "release"
#endif

// For example "msvc-19/msstl/release/api1" or "gcc-13/libstdc++/release/api1".
#define MODELER_SDK_TOOLCHAIN                                                       \
    MODELER_SDK_TC_COMPILER "/" MODELER_SDK_TC_STDLIB "/" MODELER_SDK_TC_CONFIG "/api" \
        MODELER_SDK_STR(MODELER_NATIVE_API_VERSION)

namespace modeler::features {
class FeatureType;  // C++ API of history features: modeler/features/model.h, see native.h
}

namespace modeler::sdk {

inline constexpr std::uint32_t kSdkVersion = 4;
inline constexpr std::uint32_t kMinSdkVersion = 1;  // oldest plugin SDK the host loads

enum class LogLevel : std::uint32_t { Debug = 0, Info = 1, Warning = 2, Error = 3 };

// Triangle mesh of one body, in millimetres. Views memory owned by the host,
// valid until the next call on the same IExportContext.
struct MeshView {
    const float* positions = nullptr;     // xyz per vertex
    std::size_t vertexCount = 0;
    const float* normals = nullptr;       // xyz per vertex, may be null
    const std::uint32_t* indices = nullptr;  // 3 per triangle, counter-clockwise = outward
    std::size_t triangleCount = 0;
};

struct TessellationOptions {
    double linearDeflection = 0.01;   // mm, max chord deviation
    double angularDeflection = 0.5;   // radians
    bool relative = false;            // linearDeflection relative to body size
};

// Reports problems to the user. Messages are copied by the host.
class IReporter {
public:
    virtual void report(LogLevel level, const char* message) = 0;
protected:
    ~IReporter() = default;
};

// What an exporter can read from the document.
class IExportContext {
public:
    virtual std::size_t bodyCount() const = 0;
    virtual const char* bodyName(std::size_t index) const = 0;
    virtual bool bodyVisible(std::size_t index) const = 0;
    virtual bool tessellate(std::size_t index, const TessellationOptions& options, MeshView* out) = 0;
    virtual const char* documentName() const = 0;
    // SDK 2: exact geometry of a body as OpenCascade BRep text (millimetres). Host
    // owned, valid until the next call on this context; empty on failure.
    virtual const char* bodyBrep(std::size_t index) = 0;
protected:
    ~IExportContext() = default;
};

class IExporter {
public:
    virtual const char* id() const = 0;            // stable, e.g. "org.modeler.stl"
    virtual const char* displayName() const = 0;   // e.g. "STL (stereolithography)"
    virtual const char* fileExtensions() const = 0;  // e.g. "stl" or "stl;stla"
    // optionsJson: exporter-specific options as a JSON object, may be "{}".
    virtual bool exportFile(const char* utf8Path, IExportContext& context, const char* optionsJson,
                            IReporter& reporter) = 0;
protected:
    ~IExporter() = default;
};

// SDK 2: where an importer puts what it read.
class IImportSink {
public:
    // brepText: one body (solid, shell or compound) as OpenCascade BRep text, in
    // millimetres. Returns false if the host could not read it.
    virtual bool addBody(const char* name, const char* brepText) = 0;
protected:
    ~IImportSink() = default;
};

class IImporter {
public:
    virtual const char* id() const = 0;
    virtual const char* displayName() const = 0;
    virtual const char* fileExtensions() const = 0;  // e.g. "step;stp"
    virtual bool importFile(const char* utf8Path, IImportSink& sink, const char* optionsJson,
                            IReporter& reporter) = 0;
protected:
    ~IImporter() = default;
};

// ----- SDK 3: rendering -----

// A physically based material (metallic-roughness model, as in glTF 2.0).
struct RenderMaterial {
    float baseColor[3] = {0.8f, 0.8f, 0.8f};  // linear RGB, 0..1
    float metallic = 0.0f;                   // 0 dielectric .. 1 metal
    float roughness = 0.5f;                  // 0 mirror .. 1 matte
    float transmission = 0.0f;               // 0 opaque .. 1 clear glass
    float ior = 1.5f;                        // index of refraction (glass, coatings)
    float clearcoat = 0.0f;                  // 0 none .. 1 glossy lacquer over the base
};

struct RenderCamera {
    double eye[3] = {200, -200, 150};
    double target[3] = {0, 0, 0};
    double up[3] = {0, 0, 1};
    double fovY = 0.6;            // radians, vertical, perspective cameras
    bool orthographic = false;
    double orthoHeight = 100;     // mm, height of the view when orthographic
};

// What a renderer reads: the visible bodies, their materials and the camera.
class IRenderScene {
public:
    virtual std::size_t bodyCount() const = 0;
    virtual const char* bodyName(std::size_t index) const = 0;
    virtual bool tessellate(std::size_t index, const TessellationOptions& options, MeshView* out) = 0;
    virtual RenderMaterial material(std::size_t index) const = 0;
    virtual RenderCamera camera() const = 0;
protected:
    ~IRenderScene() = default;
};

// Where a renderer draws. May be called from any thread the renderer starts.
class IRenderTarget {
public:
    virtual int width() const = 0;
    virtual int height() const = 0;
    // A finished image so far: width*height RGBA, 8 bits per channel, sRGB,
    // rows from the top. Copied by the host before it returns.
    virtual void present(const std::uint8_t* rgba, int passesDone, int passesTotal) = 0;
    // True once the user stopped the render: return as soon as possible.
    virtual bool cancelled() const = 0;
protected:
    ~IRenderTarget() = default;
};

class IRenderer {
public:
    virtual const char* id() const = 0;           // e.g. "org.modeler.pathtracer"
    virtual const char* displayName() const = 0;
    // optionsJson: renderer-specific options as a JSON object, may be "{}".
    // Blocks until the image is done or cancelled.
    virtual bool render(IRenderScene& scene, IRenderTarget& target, const char* optionsJson, IReporter& reporter) = 0;
protected:
    ~IRenderer() = default;
};

// ----- SDK 4: mesh processors, slicers, analysis checks -----

// A mesh owned by the host that a mesh processor writes its result into.
// Pointers stay valid until the next resize() and until process() returns.
class IMeshBuffer {
public:
    // Sets the size; values are kept up to the smaller size, new ones are 0.
    // Normals are kept only when withNormals is true. False when the host cannot
    // allocate the memory.
    virtual bool resize(std::size_t vertexCount, std::size_t triangleCount, bool withNormals) = 0;
    virtual std::size_t vertexCount() const = 0;
    virtual std::size_t triangleCount() const = 0;
    virtual float* positions() = 0;        // xyz per vertex
    virtual float* normals() = 0;          // xyz per vertex, null without normals
    virtual std::uint32_t* indices() = 0;  // 3 per triangle, counter-clockwise = outward
protected:
    ~IMeshBuffer() = default;
};

// Changes the mesh of a body before it is exported (textures, smoothing,
// decimation, ...). The exact geometry is never changed.
class IMeshProcessor {
public:
    virtual const char* id() const = 0;  // stable, e.g. "com.example.decimate"
    virtual const char* displayName() const = 0;
    // Default options as a JSON object, shown and edited by the host; may be "{}".
    virtual const char* defaultOptions() const = 0;
    // `output` starts as a copy of `input`: a processor that only moves vertices
    // edits output.positions() in place; one that changes the topology resizes
    // `output` and fills it. Return false to leave the mesh unchanged.
    virtual bool process(const MeshView& input, IMeshBuffer& output, const char* optionsJson,
                         IReporter& reporter) = 0;
protected:
    ~IMeshProcessor() = default;
};

// A list of UTF-8 strings collected by the host. Strings are copied.
class IStringList {
public:
    virtual void add(const char* utf8) = 0;
protected:
    ~IStringList() = default;
};

// Finds an installed slicer (or another program that takes the exported file)
// and builds the command line that opens a file in it.
class ISlicerIntegration {
public:
    virtual const char* id() const = 0;              // e.g. "com.example.myslicer"
    virtual const char* displayName() const = 0;     // the program's name, as shown in "Open in"
    virtual const char* fileExtensions() const = 0;  // what it opens, e.g. "3mf;stl"
    // Looks for installations below the given folders (program folders, the
    // user's home, ...: the host passes the usual ones for the platform) and adds
    // the full path of every executable found to `found`.
    virtual void findInstallations(const char* const* searchRoots, std::size_t rootCount, IStringList& found) = 0;
    // Adds the program and its arguments (argv, one entry each, no shell quoting)
    // that open `filePath` with the installation at `executable`. False when it cannot.
    virtual bool buildCommandLine(const char* executable, const char* filePath, IStringList& argv) = 0;
protected:
    ~ISlicerIntegration() = default;
};

// Where an analysis check reports what it found.
class IIssueSink {
public:
    // One issue as a JSON object, copied by the host:
    //   "severity":  "info" | "warning" | "error"
    //   "message":   English, one sentence
    //   "mesh":      index into the meshes given to run()     (optional)
    //   "triangles": [indices of the triangles concerned]     (optional)
    //   "location":  [x, y, z] in millimetres                  (optional)
    //   "value":     the measured value, e.g. a wall thickness (optional)
    //   "fix":       {"featureType": "...", "params": {...}}    (optional)
    // Returns false when the text is not a JSON object with a message.
    virtual bool report(const char* issueJson) = 0;
protected:
    ~IIssueSink() = default;
};

// A printability or design check that works on meshes.
class IAnalysisCheck {
public:
    virtual const char* id() const = 0;  // e.g. "com.example.min-hole"
    virtual const char* displayName() const = 0;
    virtual const char* description() const = 0;  // one or two sentences, English
    // Default settings as a JSON object; may be "{}".
    virtual const char* defaultSettings() const = 0;
    // Meshes are valid during the call. False when the check could not run.
    virtual bool run(const MeshView* meshes, std::size_t meshCount, const char* settingsJson, IIssueSink& issues,
                     IReporter& reporter) = 0;
protected:
    ~IAnalysisCheck() = default;
};

// Services the host offers to a plugin during initialize().
class IPluginHost {
public:
    virtual std::uint32_t sdkVersion() const = 0;
    virtual void log(LogLevel level, const char* message) = 0;
    virtual bool registerExporter(IExporter* exporter) = 0;
    // SDK 2. Check sdkVersion() >= 2 before calling.
    virtual bool registerImporter(IImporter* importer) = 0;
    // SDK 3. Check sdkVersion() >= 3 before calling.
    virtual bool registerRenderer(IRenderer* renderer) = 0;
    // SDK 4. Check sdkVersion() >= 4 before calling any of these.
    virtual bool registerMeshProcessor(IMeshProcessor* processor) = 0;
    virtual bool registerSlicer(ISlicerIntegration* slicer) = 0;
    virtual bool registerCheck(IAnalysisCheck* check) = 0;
    // A command as CommandDescriptor JSON (modeler/features/command_descriptor.h),
    // copied by the host. False when it is not valid or its id is taken.
    virtual bool registerCommand(const char* descriptorJson) = 0;
    // A history feature type (the native C++ path, see native.h). Accepted only
    // when PluginInfo::toolchain equals hostToolchain(); otherwise false, and the
    // host tells the user why. Owned by the plugin, like every registered object.
    virtual bool registerFeature(features::FeatureType* type) = 0;
    // The host's MODELER_SDK_TOOLCHAIN.
    virtual const char* hostToolchain() const = 0;
    // Later SDK versions add: registerPanel.
protected:
    ~IPluginHost() = default;
};

struct PluginInfo {
    std::uint32_t sdkVersion;  // must equal the kSdkVersion the plugin was built with
    const char* id;            // reverse-DNS, e.g. "org.modeler.stl-export"
    const char* name;
    const char* version;       // semver
    const char* license;       // SPDX identifier
    bool (*initialize)(IPluginHost* host);
    void (*shutdown)();
    // SDK 3 (read only when sdkVersion >= 3): one or two sentences for the
    // plugin manager, in English.
    const char* description;
    // SDK 4 (read only when sdkVersion >= 4): MODELER_SDK_TOOLCHAIN for a plugin
    // that registers history features; may be null for one that does not.
    const char* toolchain = nullptr;
};

}  // namespace modeler::sdk

// Every plugin exports exactly this symbol. Return nullptr to decline loading
// (for example when hostSdkVersion is not supported).
using modeler_plugin_entry_fn = const modeler::sdk::PluginInfo* (*)(std::uint32_t hostSdkVersion);
#define MODELER_PLUGIN_ENTRY_SYMBOL "modeler_plugin_entry"
