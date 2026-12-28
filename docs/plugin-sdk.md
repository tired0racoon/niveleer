# Plugin SDK

A plugin is a shared library (`.dll` / `.so` / `.dylib`). Built-in plugins live in the
`plugins/` folder next to the Niveleer executable; plugins the user installs (Settings >
Plugins > Install from File) are copied to the user's own plugin folder
(`%APPDATA%/Niveleer/Niveleer/plugins` on Windows). The SDK is a single header,
`sdk/include/modeler/sdk/plugin.h`, with no third-party dependencies: plugins do not
need OpenCascade or Qt. The one exception is a plugin that adds history features: it
uses `sdk/include/modeler/sdk/native.h` and the C++ feature API (see
[History features](#history-features-sdk-4-native-c)).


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
- The host loads plugins built for SDK versions `kMinSdkVersion`..`kSdkVersion` (now 1..4)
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

## Mesh processors, slicers, checks and commands (SDK 4)

All four are plain C interfaces like the ones above. Check `host->sdkVersion() >= 4`
before calling their `register...` methods.

- **Mesh processors** (`IMeshProcessor`, `registerMeshProcessor`) change the mesh of a
  body before it is exported: surface textures, smoothing, decimation. `process(input,
  output, options, reporter)` gets the mesh as a `MeshView` and a host-owned
  `IMeshBuffer` that starts as a copy of it: a processor that only moves vertices edits
  `output.positions()` in place, one that changes the topology calls `output.resize()` and
  fills it. The host checks the result (indices in range, sizes consistent) and keeps the
  original mesh when the processor fails or returns something broken. `defaultOptions()`
  is a JSON object the host shows and edits. The exact geometry never changes.
  Host side: `pluginhost::processMesh`, and `exportBodies(..., processing, ...)`, which
  runs the given processors on every mesh an exporter asks for.
- **Slicer integrations** (`ISlicerIntegration`, `registerSlicer`) find an installed
  slicer, or another program that takes the exported file, and build the command line that
  opens a file in it. `findInstallations(roots, count, found)` gets the usual install
  folders of the platform (`pluginhost::defaultSlicerSearchRoots`) and adds the path of
  every executable it finds; `buildCommandLine(executable, file, argv)` adds the program
  and its arguments, one entry each, with no shell quoting. Slicers are named only to
  identify compatible programs.
- **Analysis checks** (`IAnalysisCheck`, `registerCheck`) look for printability or design
  problems on meshes. `run(meshes, count, settings, issues, reporter)` reports each issue
  as a JSON object through `IIssueSink::report`: `severity` (`info`, `warning`, `error`),
  `message` (required), and optionally `mesh` (index), `triangles`, `location`, `value`
  and a suggested `fix` (`{"featureType": ..., "params": {...}}`). Malformed issues are
  refused (`report` returns false). Host side: `pluginhost::runCheck`.
- **Commands** (`registerCommand(descriptorJson)`) describe a command as data: a
  `CommandDescriptor` (`libs/features/include/modeler/features/command_descriptor.h`)
  converted to JSON. The application builds the command panel, the live preview and the
  drag arrows from it. A command needs an `id` and a `name`; an id that is already taken
  is refused. The host copies the text.

```json
{
  "id": "com.example.gear",
  "name": "Gear",
  "group": "Shapes",
  "featureType": "com.example.gear",
  "inputs": [
    {"key": "teeth", "label": "Teeth", "kind": "integer", "default": 20, "min": 6, "max": 200},
    {"key": "module", "label": "Module", "kind": "length", "default": "1 mm"},
    {"key": "face", "label": "Face", "kind": "face", "default": null}
  ],
  "arrows": [{"input": "module", "anchor": "face-center:face", "direction": "normal"}]
}
```

### Where a command appears

A described command becomes a button on the toolbar and an entry in the menu of the same
name. `tab` "Print", "Show" or "View" puts it there; anything else puts it on the **Parts**
tab. `group` names the group: an existing one (Fasteners, Joints, Parts, Shapes, Mesh, on Print
also Check) or a new one, which appears after the built-in groups.

### Icons

`icon` is SVG source with `viewBox="0 0 64 64"` and lines about 2.5 wide. Give each shape a
`class` instead of colours, and the icon matches the built-in ones in the light and the dark
theme:

| Class | Meaning |
|---|---|
| `top`, `left`, `right` | faces of the material: lit, half lit, in shade |
| `round` | material shaded like a cylinder |
| `accent-top`, `accent-left`, `accent-right`, `accent-round` | the same for what the command makes |
| `hole`, `paper` | the inside of a hole; a sheet or a screen |
| `line`, `accent-line`, `cut-line` | lines without a fill: outline, accent, taken away |

Light comes from above and the left. Show the part in grey and what the command does to it in
the accent. A shape without a class follows its own `fill` and `stroke`, any colour of which becomes the
outline colour. Example:

```xml
<svg viewBox="0 0 64 64" stroke-width="2.5" stroke-linejoin="round">
  <path class="accent-top" d="M32 6 L56 20 L32 34 L8 20 Z"/>
  <path class="left" d="M8 20 L32 34 L32 60 L8 46 Z"/>
  <path class="right" d="M56 20 L32 34 L32 60 L56 46 Z"/>
</svg>
```

## History features (SDK 4, native C++)

A history feature computes every time the design recomputes, inside the host's model and on
its geometry objects. It is therefore written against the C++ feature API
(`modeler/features/model.h`: `FeatureType`, `FeatureContext`, `ModelState`), not the plain
C interfaces. Include `modeler/sdk/native.h` and register the type with
`host->registerFeature(&type)` (or `registerNativeFeature(host, &type, &command)`, which
also registers its command).

**Toolchain requirement.** C++ objects cross the boundary, so the plugin must be built with
the host's toolchain: the same compiler and major version, standard library, debug or
release runtime, and the same native API version (`MODELER_NATIVE_API_VERSION`). Put
`MODELER_SDK_TOOLCHAIN` in `PluginInfo::toolchain`, for example
`"msvc-19/msstl/release/api1"` or `"gcc-13/libstdc++/release/api1"`. The host compares it
with its own tag (`IPluginHost::hostToolchain()`). On a mismatch `registerFeature` returns
false without touching the object, the plugin manager shows why
(`PluginRecord::featureError`), and the plugin's other parts (exporters, mesh processors,
checks, commands) still load. Build such plugins with the SDK and OpenCascade version of
the Niveleer release they target.

With CMake inside this repository use `modeler_add_native_plugin(target sources...)`.
On Windows it links the feature library into the plugin and uses the host's OpenCascade
DLLs. On Linux and macOS the plugin is compiled against the headers only and uses the host
executable's own copy of the feature library and OpenCascade, so a host executable calls
`modeler_enable_native_plugins(target)` (which exports its symbols).

Rules for feature types:
- `type()` is a stable key, unique to the plugin, such as `"com.example.gear"`. It is stored
  in every design that uses the feature; never change it.
- `execute(ctx)` changes `ctx.state()` and throws `features::FeatureError` on failure; the
  state then stays as it was before the feature. Body ids start with `ctx.featureId()`.
- The object is owned by the plugin and lives until `shutdown()`. The host takes it out of
  its registry before it calls `shutdown()`, and adds it again when the plugin starts.

```cpp
#include <modeler/sdk/native.h>
using namespace modeler;

namespace {
class Plate final : public features::FeatureType {
public:
    std::string type() const override { return "com.example.plate"; }
    std::string displayName() const override { return "Plate"; }
    void execute(features::FeatureContext& ctx) const override {
        const double t = ctx.length("thickness");
        if (t <= 0) throw features::FeatureError("Thickness must be positive");
        ctx.state().add(kernel::makeBox(ctx.featureId(), {0, 0, 0}, ctx.length("width"), ctx.length("width"), t));
    }
};
Plate g_plate;

bool init(sdk::IPluginHost* host) {
    if (host->sdkVersion() < 4) return false;
    features::CommandDescriptor cmd;
    cmd.id = "com.example.plate";
    cmd.name = "Plate";
    cmd.group = "Shapes";
    cmd.featureType = "com.example.plate";
    cmd.inputs = {{"width", "Width", features::InputKind::Length, "40 mm"},
                  {"thickness", "Thickness", features::InputKind::Length, "3 mm"}};
    return sdk::registerNativeFeature(host, &g_plate, &cmd);
}
void shutdown() {}
const sdk::PluginInfo g_info{sdk::kSdkVersion, "com.example.plates", "Plates", "1.0.0", "MIT", &init, &shutdown,
                             "Adds a plate feature.", MODELER_SDK_TOOLCHAIN};
}  // namespace

MODELER_PLUGIN_EXPORT const modeler::sdk::PluginInfo* modeler_plugin_entry(std::uint32_t host) {
    return host >= 4 ? &g_info : nullptr;
}
```

### When the plugin is missing

Every feature record remembers the plugin of its type (`FeatureRecord::plugin`, saved as
`"plugin"` in `document.json`; empty for built-in features). The application creates
features with `features::addRegisteredFeature`, and the model fills the field on recompute
for any feature whose type a plugin provides. The model also keeps the result of every
plugin feature (the bodies it made or changed, with their face names) in the document's
geometry cache, and `.mdl` files store it in `cache/`.

When a design is opened without the plugin:
- with a cached result, the model shows it: the feature is a *warning* with the message
  *Needs plugin '&lt;id&gt;'*, `FeatureStatus::missingPlugin` names the plugin, the feature is
  not editable (`FeatureStatus::editable`, `Model::isEditable`), and the features after it
  compute as usual. If earlier features changed since the design was saved, the message
  says that the saved geometry does not follow them;
- without one (a plain `.json` copy, or a cache that cannot be read), the feature is an
  *error* naming the plugin, and the features after it compute from the state before it.

When the plugin comes back (installed, or switched on), the feature computes and can be
edited again: call `Model::recomputeTypesChanged()` after switching plugins.

### Lifetime of what a plugin registers

| Object | Owner | Host keeps it | Removed |
|---|---|---|---|
| exporters, importers, renderers, mesh processors, slicers, checks | plugin | pointer | when the plugin stops |
| commands | host (copy of the JSON) | `CommandDescriptor` | from the attached `CommandRegistry` when the plugin stops |
| feature types | plugin | pointer, in the attached `FeatureRegistry` | from the registry before `shutdown()` |

`PluginManager::attach(&featureRegistry, &commandRegistry)` keeps the application's
registries in step with the plugins; `applyPlugin`/`unapplyPlugin` do the same once for
any registry. `pluginForFeatureType(type)` and `pluginForCommand(id)` say which plugin
registered something.

Reference: `tests/sdk4` (a plugin with two features, a command, a mesh processor, a slicer
and a check; a plugin with a foreign toolchain; an SDK 3 plugin).

## The plugin manager

Settings > Plugins lists every plugin with what it adds. Ticking switches a plugin on
or off at once (the choice is remembered); built-in plugins can be switched off but not
removed; installed plugins can be removed, which deletes their file. A design that uses a
removed plugin's features still opens, see [When the plugin is missing](#when-the-plugin-is-missing).

## Roadmap

SDK v1: exporters. SDK v2: importers and exact geometry. SDK v3: renderers and plugin
descriptions. SDK v4: mesh processors, slicer integrations, analysis checks, commands as
data and history features (native C++). Planned: UI panels (`registerPanel`), then Python
bindings over the same interfaces.
