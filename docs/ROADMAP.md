# Niveleer roadmap

English · [Русский](ROADMAP.ru.md)

Niveleer is a desktop parametric CAD application. You go from a sketch to constraints,
then to solid and surface features in an editable history, then to export for
manufacturing and 3D printing. This page lists what is done and what comes next. The
code structure is in [architecture.md](architecture.md), and the development rules are
in [LEGAL.md](LEGAL.md).

## Principles

- **Mouse first.** Dragging comes first and typing second. Every operation is shown in
  the view and can be corrected with the mouse.
- **Everything has a context.** A command works on the current selection. A right click
  offers the commands that fit what is selected.
- **The history is the model.** You can open and change any step, and the model rebuilds.
  References to faces and edges survive the rebuild.
- **The core does not depend on the UI.** Built-in features register the same way plugins do.
- **Clean room.** Features are described in generic CAD terms. No third-party code, icons
  or trademarks are used, and no commercial CAD product serves as a reference.

## Done

**M0 – Infrastructure.** CMake presets, dependencies through vcpkg, Catch2, CI on Windows
and Linux, MIT license, clean-room policy.

**M1 – Headless core.** Document, parameters with expressions and units, feature history
(rollback marker, suppress, reorder), recompute, undo and redo, the `.mdl` format, plugin
SDK and loader, and the `niveleer-cli` tool.

**M2 – User interface.** Main window and a view with an axis navigator (instead of an
orientation cube). Selection of bodies, faces and edges with filters. Browser, history
strip, command panel with live preview, parameters, plugin manager, English and Russian UI.

**M3 – Sketches.**
- Tools: line, rectangle, circle, arc, spline, point, fillet and construction geometry.
- Projection of body edges and faces into the sketch.
- Constraints and dimensions.
- Solver: Levenberg–Marquardt on Eigen. It counts degrees of freedom by SVD and highlights
  conflicting constraints.
- Trim, extend and offset.
- Automatic constraints while drawing.

**M4 – Solid features.**
- Extrude, including up to an object and with taper.
- Revolve, sweep, loft, shell, draft, hole, mirror, patterns, move and copy, split face.
- Construction planes, axes and points.
- Fillet, chamfer, shell and draft work on several bodies at once.

**M5 – History robustness.**
- Results are cached by a chain of hashes, so editing a late feature does not recompute
  the early ones.
- When an edit earlier in the history renames a face, the feature takes the nearest match
  and shows a warning. *Accept Changed References* stores the new names.
- `examples/regression` holds regression models with reference volumes.

**M6 – Surfaces and meshes.** Ten surface commands; STL, OBJ and PLY import; Mesh to B-rep.

**After M6:**
- **Plugins (SDK v3):** the built-in `formats` plugin (STEP, IGES, BREP, STL, 3MF, OBJ, PLY,
  glTF) and the `render` plugin. The plugin manager switches plugins on and off, installs
  and removes them while the app runs. A plugin that is off removes its commands from the UI.
- **Brand:** the mark, icon and splash screen are drawn in code ([branding.md](branding.md)).
- **Projects:** a folder of designs, each with numbered versions and thumbnails. Opening a
  version is fast because the recompute cache is reused.
- **Render in the view:** path tracing on the graphics card, PBR materials that you drag
  onto a body or apply to several selected bodies, light presets, a floor with shadows,
  pictures up to 4K.
- **Settings dialog:** projection and field of view, mouse feel, language, light or dark theme.

**3D printing, stages A–E** (plan and package split: [DEVPLAN.md](DEVPLAN.md)):
- **From the design to the slicer.** A Print tab with its own layout of the same bodies,
  saved with the design. Lay a body on a clicked face, on its largest flat face or with
  the fewest overhangs. Arrange over several plates. Multi-object 3MF with names, colours
  and per-object slicer metadata; ZIP of STL files lying on the bed. *Open in slicer* finds
  Cura, PrusaSlicer, OrcaSlicer, Bambu Studio, Creality Print and SuperSlicer. Printer and
  material profiles; filament volume, mass, length and cost.
- **Print check and repair.** Nine checks (thin walls, overhangs, horizontal holes, bottom
  edge, small details, stability, oversize, clearance, layer strength) shown as a heat map
  and a list. *Fix* adds a teardrop hole, thickened faces or a bed chamfer as a history step.
- **SDK v4.** Plugins add history features, commands described as data, analyzer checks,
  mesh processors and slicer integrations. A design that needs a missing plugin opens from
  its cached geometry and names the plugin.
- **Generators** as built-in plugins, each a command with a live preview and drag arrows:
  metric threads, heat-set insert holes, nut traps, bolt holes, a tolerance test piece and a
  document fit clearance; snap fits, dovetails, press-fit pins, living and print-in-place
  hinges; magnet and bearing pockets, box with lid, vent grilles, knurling, gears, text,
  Gridfinity bins and baseplates.
- **Surface and workflow.** Surface textures on chosen faces (mesh only), colours per body
  and face in 3MF, mesh booleans with Manifold, splitting a large part with connectors,
  lithophanes and reliefs, a *Customize* window with parameter sliders.
- **Interface.** Tabbed toolbar by stage of the work (Model, Parts, Sketch, Print, Show, View)
  with captioned groups and ▾ menus, the same order in the menu bar, command search (Ctrl+K),
  a sketch options panel with Finish and Cancel,
  cursor coordinates, an eye toggle and a filter in the browser, light and dark themes.

## Focus: 3D printing

Niveleer is a CAD for people who print what they design: FDM printers first, resin
later. Every feature is judged by one question: does it get a good part off the
printer with less effort? That means:

- A design and its print layout are two views of the same bodies. The design keeps the
  lid on the teapot; the print plate lays both parts flat and apart.
- The program knows the printer, the nozzle and the material, and uses them in every
  check and every generator.
- Fits work the first time: holes, threads and snap fits use the clearance this user's
  printer actually needs.
- From the design to the slicer takes a couple of clicks.

Out of scope: sheet metal, weldments, CAM for milling, full engineering drawings.
Assemblies stay limited to interference and clearance checks, without kinematics.

## Next

- Refinements from use: more printer presets, more slicer metadata, more checks.
- Publishing panel in the app on top of `libs/publish` (packages for model catalogues: [publishing.md](publishing.md); the library and CLI are done).

### Later

- Resin printing: hollowing, drain holes.
- Scripting (Python bindings for the SDK). (AI assistants through niveleer-cli and MCP are done: [ai.md](ai.md).)
- Simple drawings with dimensions.
- Releases: Windows installer, Linux packages, macOS builds, then signed builds.
