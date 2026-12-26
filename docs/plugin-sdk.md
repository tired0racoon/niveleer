# Plugin SDK

A plugin is a shared library (`.dll` / `.so` / `.dylib`). Built-in plugins live in the
`plugins/` folder next to the Niveleer executable; plugins the user installs (Settings >
Plugins > Install from File) are copied to the user's own plugin folder
(`%APPDATA%/Niveleer/Niveleer/plugins` on Windows). The SDK is a single header,
`sdk/include/modeler/sdk/plugin.h`, with no third-party dependencies: plugins do not
need OpenCascade or Qt.

The SDK keeps the `modeler` prefix of the project's working name (`modeler::sdk`,
`modeler_plugin_entry`, `MODELER_PLUGIN_EXPORT`): renaming them would break every
existing plugin, so they stay as they are.

## Minimal plugin

```cpp
#include <modeler/sdk/plugin.h>
using namespace modeler::sdk;

namespace {
class MyExporter final : public IExporter {
public:
    const char* id() const override { return "com.example.xyz"; }
    const char* displayName() const override { return "XYZ point cloud"; }
    const char* fileExtensions() const override { return "xyz"; }
    bool exportFile(const char* path, IExportContext& ctx, const char* options, IReporter& rep) override {
        // ctx.bodyCount(), ctx.tessellate(i, {}, &mesh) ... write the file ...
        return true;
    }
};
MyExporter g_exporter;
bool init(IPluginHost* host) { return host->registerExporter(&g_exporter); }
void shutdown() {}
const PluginInfo g_info{kSdkVersion, "com.example.xyz-export", "XYZ Export", "1.0.0", "MIT", &init, &shutdown,
                        "Writes the model as an XYZ point cloud."};  // description: SDK 3
}  // namespace

MODELER_PLUGIN_EXPORT const PluginInfo* modeler_plugin_entry(std::uint32_t host) {
    return host >= kSdkVersion ? &g_info : nullptr;  // newer hosts load older plugins
}
```

With CMake inside this repository: `modeler_add_plugin(my_plugin my_plugin.cpp)`.

## Rules

- Only C types and the SDK interfaces cross the boundary; never pass `std::string`,
  containers or exceptions. Catch everything inside your callbacks.
- Strings are UTF-8. Paths given to exporters are UTF-8.
- Objects you register stay owned by you and must live until `shutdown()`.
- Meshes from `IExportContext::tessellate` are in millimetres, welded (watertight),
  counter-clockwise when seen from outside, and valid until the next `tessellate` call.
- The user can switch a plugin off and on while Niveleer runs: `shutdown()` is called,
  then `initialize()` again later. Keep no state that only the first `initialize()` sets up.
- The host loads plugins built for SDK versions `kMinSdkVersion`..`kSdkVersion` (now 1..3)
  and rejects the others. New interface methods are only ever appended, so an older
  plugin keeps working; check `IPluginHost::sdkVersion()` before calling a method
  that a newer SDK added (for example `registerImporter`, SDK 2).
- Libraries in `plugins/` that do not export `modeler_plugin_entry` (dependencies such
  as OpenCascade DLLs) are skipped without being loaded.

## Exact geometry and importers (SDK 2)

- `IExportContext::bodyBrep(i)` gives a body as OpenCascade BRep text (millimetres), for
  formats that keep exact geometry. A plugin that links OpenCascade reads it with
  `BRepTools::Read`.
- `IImporter::importFile(path, sink, options, reporter)` reads a file and calls
  `IImportSink::addBody(name, brepText)` once per body. Each body becomes an *Import*
  feature in the timeline, so later features can cut, shell or fillet it.
- Register with `host->registerImporter(&importer)` when `host->sdkVersion() >= 2`.

Reference implementation: `plugins/formats` (STEP, IGES, BREP; STL, 3MF, OBJ, PLY, glTF).

## Renderers (SDK 3)

- `IRenderer::render(scene, target, options, reporter)` draws the visible bodies.
  `IRenderScene` gives each body's mesh (every face with its own vertices and surface
  normals, so sharp edges stay sharp), its `RenderMaterial` (metallic-roughness, as in
  glTF 2.0, plus transmission for glass and a clear coat) and the camera of the view.
- Call `IRenderTarget::present(rgba, passesDone, passesTotal)` as the picture improves
  (8-bit sRGB RGBA, rows from the top) and return soon after `cancelled()` turns true.
  The host may call `render` on a worker thread (`pluginhost::renderBodies`); the
  renderer may start its own threads. The desktop app itself renders on the GPU and uses
  the `render` plugin as the switch for its render mode.
- Register with `host->registerRenderer(&renderer)` when `host->sdkVersion() >= 3`.
- `PluginInfo::description` (SDK 3) is shown in the plugin manager.

Reference implementation: `plugins/render` (a progressive CPU path tracer).

## The plugin manager

Settings > Plugins lists every plugin with what it adds. Ticking switches a plugin on
or off at once (the choice is remembered); built-in plugins can be switched off but not
removed; installed plugins can be removed, which deletes their file.

## Roadmap

SDK v1: exporters. SDK v2: importers and exact geometry. SDK v3: renderers and plugin
descriptions. Planned: custom features (`IFeature`), commands and UI panels, then Python
bindings over the same interfaces.
