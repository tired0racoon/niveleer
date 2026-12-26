# Development plan for the 3D-printing roadmap

This plan breaks [ROADMAP.md](ROADMAP.md), stages A–E, into work packages. Each package
names the files it owns, what it depends on and how it is accepted. Packages in one wave
run in parallel, each on its own branch, and are merged at the end of the wave.

**Status (December 2026):** all three waves are merged into `main`: the libraries, the
application and the integration (`--demo-print`, docs, Linux and Windows checks).

## Decisions

These points were open in the roadmap and are settled here.

1. **Headless first.** Everything that can live without Qt lives in a library under
   `libs/` and has Catch2 tests and a `niveleer-cli` command. The application only adds
   panels, commands and drawing on top.
2. **Print layout is document data.** It is stored in the document extras under the key
   `print`:
   - the printer and material profile ids;
   - for each body id: its plate, the rest face (a stable face name or an automatic
     mode), the rotation around Z, its XY position, and whether it is excluded.

   When the design changes, the layout is recomputed from this data. A body that is new
   gets an automatic orientation and a free spot.
3. **Profiles are JSON files.** Built-in presets ship in `resources/print/`. User
   profiles live in the application data folder. The headless library takes the folder
   as an argument.
4. **Commands are described as data.** A `CommandDescriptor` (JSON-compatible) lists a
   command's id, name, group, icon, the feature type it creates, and its inputs. Inputs
   can be lengths, angles, integers, choices, flags, picked faces, edges or bodies, and
   drag arrows bound to length inputs. The application builds the command panel, the live
   preview and the arrows from the descriptor. Generators and analyzer fixes need no
   hand-written UI.
5. **Feature plugins use the C++ API.** SDK v4 keeps the plain C boundary for mesh
   processors, slicers and analyzer checks that work on meshes. Plugins that add history
   features link `modeler_features` and must be built with the same toolchain as the
   host. The host checks a toolchain tag in `PluginInfo` and refuses a mismatch with a
   clear message. Generators ship as built-in plugins (`plugins/fasteners`,
   `plugins/joints`, `plugins/shapes`, `plugins/textures`), so each can be switched off.
6. **Missing plugin.** A feature record remembers the plugin id that registered its
   type. When the type is missing, the model takes the feature's geometry from the
   `.mdl` cache and marks the feature *Needs plugin X*. The feature cannot be edited,
   but the features after it still compute. Without a cache, the feature shows an error.
7. **Textures and mesh work** use their own mesh library, `libs/mesh`, with Manifold
   (Apache-2.0, through vcpkg) for mesh booleans. Textures change only the export and
   preview mesh. The B-rep stays exact.
8. **Third-party names.** Slicers are named only to identify compatible programs, in the
   *Open in* menu and in the docs. The no-reference rule for commercial CAD still holds.
   Gridfinity is MIT-licensed and open, so it is implemented from its public dimensions.

## Wave 1: headless libraries (parallel)

| Package | Owns | Delivers | Accepted when |
|---|---|---|---|
| **P1 Print core** | `libs/print`, `resources/print`, the `print` CLI | Profiles (printer, nozzle, layer, material, shrinkage, cost). Orientation: rest on a given face, on the largest flat face, or with the least overhang (candidate normals plus sampled directions, scored on the mesh). Arrangement over several plates (footprint hulls, spacing, rotation by 90°). Filament estimate (volume, mass, length, cost). Multi-object 3MF (core spec, names, colours, build items with transforms; slicer metadata for per-object settings and plates). ZIP of STL files lying on the bed. Detection of installed slicers on Windows, Linux and macOS. | Tests: a box on a face, a teapot body with the least overhang, ten parts on two plates without overlaps, a 3MF that parses back with the right objects and transforms, a ZIP with the right files, an estimate within 1% of the volume. |
| **P2 Analyzer** | `libs/analysis`, new repair features in `libs/features` (`teardrop_hole`, `thicken_faces`, `bed_chamfer`) | A check interface and nine checks (see the roadmap table). Each check reports issues with severity, location and faces, a value per triangle for the heat map, and a suggested fix as a feature type with parameters. Thin walls by ray casting on the mesh with a BVH. Overhang by face normals against the build direction. Horizontal holes by cylindrical faces. Elephant foot by edges on the bed. Small details by local thickness. Stability by contact area against height. Oversize against the printer profile. Clearance between bodies by distance. Strength by load direction against the layers. The `analyze` CLI. | Tests: a 0.5 mm wall is flagged and a 2 mm one is not; a 60° overhang is flagged and 30° is not; a horizontal hole gets a teardrop fix, and the fixed model passes; a part larger than the bed is flagged. |
| **P3 Fasteners and fits** | `libs/generators/fasteners`, `libs/generators/common` | Features: printable metric thread (M2–M20, internal and external, with clearance), heat-set insert hole (M2–M5 table), nut trap (hex, side slot), counterbored and countersunk bolt holes, tolerance test piece (clearances 0.1–0.5 mm, labelled), a document *fit clearance* that every generator reads. A `CommandDescriptor` for each. | Tests: thread volume and pitch checked; an M3 insert hole has the table diameter; the test piece has the right number of pegs; changing the clearance resizes the holes. |
| **P4 Joints and shapes** | `libs/generators/joints`, `libs/generators/shapes` | Joints: snap fit (cantilever), dovetail, press-fit pin, living hinge, print-in-place hinge. Shapes: magnet and bearing pockets, box with lid, vent grille and honeycomb, knurling, involute gear, embossed and engraved text, Gridfinity bin and baseplate. A `CommandDescriptor` for each. | A test per generator: a valid solid, the expected volume or bounding box, the clearance applied. |
| **P5 Mesh** | `libs/mesh`, vcpkg `manifold` | B-rep and mesh conversion with face ids per triangle. Mesh booleans through Manifold. Surface textures as displacement of chosen faces only: knurl, leather, wood, honeycomb, Voronoi, fabric, stone, hammered, or an image height map. Adaptive subdivision of textured faces, the bed face kept smooth, a minimum depth from the nozzle, overhangs limited. Lithophane and relief from an image. Colours per body and face carried to the 3MF writer. | Tests: a textured cube stays closed and manifold; untextured faces keep their triangle count; a mesh boolean cut gives the expected volume; a lithophane has the image's size and thickness range. |
| **P6 SDK v4** | `sdk/`, `libs/pluginhost`, missing-plugin support in `libs/features` and `libs/io`, `docs/plugin-sdk.md` | `registerFeature` (C++ path with a toolchain tag), `registerCommand` (descriptor JSON), `registerCheck`, `registerMeshProcessor`, `registerSlicer`. The plugin id is stored on feature records. The cached-geometry fallback for missing types. The `CommandDescriptor` header and JSON schema, written first, so P3–P5 can use it. | Tests: a test plugin registers a feature, a design is saved, the plugin is removed, the design opens with cached bodies and *Needs plugin*; an older v3 plugin still loads. |

Shared rule: every package adds its tests to `tests/`, stays out of `app/`, and touches
the root `CMakeLists.txt` only to add its own subdirectory.

## Wave 2: application (parallel, separate areas of `app/`)

| Package | Owns | Delivers |
|---|---|---|
| **U1 Interface polish** (stage E) | `main_window*.cpp` layout, new `ribbon.*`, `command_search.*`, the browser | Tabbed toolbar (Model, Sketch, Print, View) with captioned groups and ▾ menus. Command search (Ctrl+K) in both languages. Sketch options panel with Finish, Cancel, Look At and section view. Cursor coordinates. Eye toggle and filter in the browser. A Finish button while a mode is active. |
| **U2 Print workspace** | new `print_workspace.*`, `printer_dialog.*`, `slicer_launch.*` | The Print tab and view: plates drawn as beds, a click on a face to lay the body on it, automatic orientation, arrange, plate switching, excluding a body, profiles dialog, filament estimate, *Export plate* (3MF, ZIP of STL), *Open in slicer* with the last used slicer as the default button. |
| **U3 Generic commands and analyzer** | new `descriptor_panel.*`, `analysis_panel.*`, `texture_panel.*`, `customize_dialog.*` | The command panel built from descriptors, with live preview and drag arrows; all generators appear in their groups. The analyzer panel: list, heat map on the model, click to show, *Fix* as a history step. Dragging textures onto faces. Colours per face. The *Customize* window with parameter sliders. Splitting a large part with connectors. The plugin shells for the generators. |

## Wave 3: integration

- Smoke-test steps for every new command and panel; demo `--demo-print` (a teapot laid
  out, checked, exported, opened in a slicer stub).
- Russian translations for all new strings.
- Docs: README, architecture, plugin SDK, roadmap moved to *Done*.
- CI green on Windows and Linux; Linux and Windows packages updated.

## Process

- Each package runs on its own git worktree and branch (`wave1/p1-print`, ...). Builds
  share one vcpkg installed folder, so a worktree does not restore its own copy of the
  dependencies.
- Wave 1 packages build with the `windows-headless` preset; wave 2 with `windows-msvc`.
- Merge order inside a wave: P6 (descriptor header) first, then the rest. Every merge must
  leave `ctest` green on Windows; Linux is checked in Docker before the wave is pushed.
