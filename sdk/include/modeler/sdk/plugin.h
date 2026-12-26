// Niveleer plugin SDK, version 3. Version 2 added importers and exact B-rep
// geometry, version 3 renderers and a plugin description. The host still loads
// plugins built for versions 1 and 2.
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
//    be called again after shutdown().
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

namespace modeler::sdk {

inline constexpr std::uint32_t kSdkVersion = 3;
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
    // Later SDK versions add: registerFeature, registerCommand, registerPanel.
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
};

}  // namespace modeler::sdk

// Every plugin exports exactly this symbol. Return nullptr to decline loading
// (for example when hostSdkVersion is not supported).
using modeler_plugin_entry_fn = const modeler::sdk::PluginInfo* (*)(std::uint32_t hostSdkVersion);
#define MODELER_PLUGIN_ENTRY_SYMBOL "modeler_plugin_entry"
