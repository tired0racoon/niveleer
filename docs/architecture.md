# Architecture

The core libraries never depend on the Qt GUI. Built-in features register through the
same `FeatureRegistry` that plugins use.

```
app (Qt) ──► features ──► sketch ──► core
   │            │                     ▲
   │            └──► kernel (OCCT) ◄──┤
   │                    ▲             │
   ├──► io (.mdl, projects) ──► core, kernel
   └──► pluginhost ──► sdk ◄── plugins (.dll/.so)
```

| Library | Role |
|---|---|
| `libs/core` | Document, parameters and expressions, feature timeline, undo |
| `libs/kernel` | Geometry facade over Open CASCADE: bodies, booleans, modelling, surfaces, tessellation, mass properties |
| `libs/sketch` | Sketch entities, constraints, solver, profile detection |
| `libs/features` | Built-in features and the recompute model with its result cache |
| `libs/io` | The `.mdl` format and project folders |
| `libs/pluginhost` | Loads, starts, stops, installs and removes plugins |
| `libs/print` | Printer and material profiles, print layout (orientation, arrangement over plates), filament estimate, 3MF and STL ZIP writers, slicer detection |
| `libs/analysis` | Print checks on the B-rep and its mesh, and the repair features they suggest |
| `libs/mesh` | Triangle meshes with face ids, booleans through Manifold, surface textures, colours, lithophanes, split connectors |
| `libs/generators/*` | Fasteners, joints and shapes for printing: feature types plus command descriptors |
| `sdk/` | Public plugin headers: plain C types and abstract interfaces |

The generator libraries reach the application through the built-in plugins
`plugins/fasteners`, `joints`, `shapes` and `textures`, so each can be switched off. The
command-line tool links them directly.

## 3D printing data

- **Print layout** lives in the document extras under `print`: the printer and material
  profile ids and, for each body, its plate, rest face (a stable face name or an automatic
  mode), rotation around Z, position and an exclude flag. The layout is recomputed from
  this data whenever the design changes; a new body gets an automatic orientation and a
  free spot.
- **Profiles** are JSON files: built-in presets in `resources/print`, user profiles in the
  application data folder.
- **Textures and colours** are stored per face in the extras `textures` and `colors`. They
  change only the preview and export meshes; the B-rep stays exact.
- **Commands as data**: a `CommandDescriptor` (`libs/features/.../command_descriptor.h`)
  lists a command's inputs, picks and drag arrows. The application builds the command
  panel, the live preview and the arrows from it, so generators and analyzer fixes need
  no hand-written UI.
- **Fit clearance**: every fit reads the feature's `clearance`, else the document
  parameter `fit_clearance`, else 0.2 mm per side. The tolerance test piece sets it.

## Window

- **Commands** are actions in `MainWindow::actions_`. One table, `commandLayout()` in
  `app/src/command_layout.cpp`, gives each its tab and group; the toolbar tabs, the menu bar
  and the place shown by the command search are all made from it. Tabs follow the stages of
  the work: Model, Parts, (Sketch), Print, Show, View. A tab too wide for the window turns
  large buttons into rows and then whole groups into menus, from the right (`ribbon.cpp`).
- **Command icons** are solids in two tones drawn in code: grey material, the accent where the
  command acts, red only for what is taken away. An icon has the key of its action
  (`icons.cpp`, `icons_sketch.cpp`, `icons_print.cpp`, shapes in `icon_kit.h`); descriptor
  commands bring SVG. The self-test saves contact sheets (`icons-*.png`).
- **Panels** dock through `DockLayout` (`app/src/dock_layout.h`, Qt Advanced Docking
  System). The 3D view is the centre; every panel can go to any side, split it, share tabs
  or float. The arrangement is saved when the window closes; *View > Panels > Reset the
  Layout* brings back the standard one. Raise `kLayoutVersion` when a panel is added.
- **Building blocks** of panels and dialogs are in `app/src/panel_kit.h`.
- **Self-test**: `scripts/smoke.sh both <dir>` runs the window through its paces in parts,
  side by side, and saves pictures.

## Document model

- **Feature**: `{ id, type, params (JSON), references (stable names), suppressed }`. It
  executes into bodies and a topology history.
- **Timeline**: an ordered list of features plus a rollback marker. Editing a feature
  makes it and everything after it dirty. Recompute runs from the first dirty feature up
  to the marker, on the UI thread.
- **Result cache**: each result is keyed by a chain of hashes (the feature's parameters
  plus the keys of everything before it). Editing a late feature reuses every earlier
  result, and going back to a version opened before costs nothing. The command preview
  shares the cache.
- **Parameters**: named expressions with units (`width = 40 mm`, `h = width / 2`).
- **Undo/Redo**: a command stack over document snapshots. The feature tree JSON is small,
  and the cache restores the geometry.

## Topological naming

A reference to a face or edge is stored as a name. The name comes from how the element was
created: the feature id, a role such as "extrude side from sketch edge e3", and its
modification history taken from Open CASCADE's `BRepTools_History`. After a recompute the
name is resolved again. If it no longer matches, the feature takes the nearest name and
shows a warning in the timeline; *Accept Changed References* stores the new names.

## Plugins

See `sdk/include/modeler/sdk/plugin.h` and [plugin-sdk.md](plugin-sdk.md). A plugin
exports `modeler_plugin_entry` and returns a `PluginInfo` for a matching SDK version
(the host loads SDK 1 to 4). It then registers what it adds through `IPluginHost`:
exporters, importers and renderers; since SDK 4 also mesh processors (run on export
meshes), slicer integrations, analysis checks and commands (a `CommandDescriptor` as
JSON). Only C types and abstract interfaces cross the boundary. Exporters receive
tessellated meshes from the host, so they do not need to link Open CASCADE.

History features are the exception (SDK 4, `sdk/include/modeler/sdk/native.h`): a plugin
hands over a `features::FeatureType`, a C++ object that runs inside the model on the host's
geometry. The host accepts it only when the plugin's toolchain tag (`PluginInfo::toolchain`:
compiler and major version, standard library, debug or release runtime, native API
version) equals its own; otherwise the plugin loads without its features and the plugin
manager says why.

`pluginhost::PluginManager` keeps what each plugin registered. `attach()` binds the
application's `FeatureRegistry` and `CommandRegistry`: a plugin's feature types and
commands are added when it starts and removed when it is switched off or removed, so a
plugin that is switched off leaves nothing behind in the application: its commands leave
the menus and the toolbar. The render mode, for example, needs the `render` plugin.

A feature record remembers the plugin of its type (`FeatureRecord::plugin`). The model
keeps the result of every plugin feature in the document's geometry cache, and the
`.mdl` file stores it (`cache/<feature-id>.json` with the body list, `cache/<feature-id>.<n>.brep`
with the bodies the feature made or changed). When a design is opened without the plugin,
the model replays the cached result, marks the feature *Needs plugin '<id>'* (a warning,
`FeatureStatus::missingPlugin`, not editable) and computes the features after it as usual.
Without a cached result the feature is an error and the later features compute from the
state before it.

## Native format `.mdl`

A ZIP archive with:
- `document.json`: parameters, feature timeline, metadata, format version, and extra
  per-design data such as render settings;
- `cache/<feature-id>.brep`: an optional geometry cache, safe to delete.

## Projects

A project is a folder with a `project.json` and `designs/<id>/`. Each design keeps numbered
versions (`v0001.mdl` with a `v0001.png` thumbnail) and a `design.json` with names and
comments. Removed designs move to `.trash`. Version files added by hand are picked up.

## Application

- **Viewport**: Open CASCADE AIS/V3d in a native Qt widget. Navigation comes from
  `AIS_ViewController`, with turntable or free orbit and a configurable field of view.
  Grips and arrows are drawn as overlay objects, and sketches are edited in place.
- **Render mode**: the same view switches to Open CASCADE path tracing on the GPU. It has
  a procedural environment map, a sun light, PBR materials per body and a floor with
  shadows. Passes accumulate while the camera stands still; any camera or size change
  starts them again. Overlay layers (navigator, labels) are drawn without tracing, on top.
- **Workspaces**: the Print tab shows the print layout in the same view, with beds drawn
  under the parts; analysis heat maps and textures are overlay objects coloured per
  triangle.
- **Themes**: `app/src/theme.*` sets light or dark palettes and resolves colour tokens in
  style sheets; icons are drawn per theme.
- **Settings**: application-wide preferences live in `QSettings` (organization and
  application "Niveleer"). Per-design data lives in the document. Self-tests and demos use
  a separate, fresh settings scope.
- **Self-test**: `niveleer --smoke-test` drives the real UI with simulated mouse input
  and checks the results.
