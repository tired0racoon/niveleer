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

### Stage A – from the design to the slicer

- **Print workspace.** A second layout of the same bodies, saved with the design and
  updated when the design changes. Click a face to lay a body on it, or let Niveleer pick
  the largest flat face or the orientation with the fewest overhangs.
- **Arrange** the bodies on the bed of the chosen printer, over several plates if needed.
- **3MF with several objects:** opened by Cura, PrusaSlicer, OrcaSlicer and Bambu Studio
  with every part in place, named and coloured. Core 3MF first, then the slicer extensions
  for per-object settings.
- **ZIP of STL files**, each part already lying on the bed, for older slicers.
- **Open in slicer:** find the installed slicers (Cura, PrusaSlicer, OrcaSlicer, Bambu
  Studio, Creality Print, SuperSlicer), save the plate as 3MF and open it there. The last
  slicer used becomes the default button.
- **Printer and material profiles:** bed size, nozzle, layer height, material, shrinkage.
- **Filament estimate:** volume, mass, length and cost from the material profile.

### Stage B – print check and repair

The analyzer paints the problems on the model as a heat map and lists them. Clicking an
item shows the spot, and *Fix* applies the repair as an ordinary history step.

| Check | Repair |
|---|---|
| Walls thinner than two nozzle widths | Thicken the faces (offset) |
| Overhangs beyond 45° | Chamfer instead of a bottom fillet, suggest a better orientation |
| Horizontal round holes | Teardrop hole that prints without supports |
| Sharp bottom edge ("elephant foot") | 0.4–0.6 mm chamfer along the bed contour |
| Details and text thinner than the nozzle | Warning, enlarge |
| Small bed contact, tall thin part | Suggest another orientation or brim ears |
| Part larger than the bed | Rotate, or split it (stage D) |
| Moving parts printed in place | Check the minimum clearance |
| Load across the layers | Suggest an orientation for strength |

### Stage C – plugin SDK v4 and printing generators

**SDK v4** lets a plugin add history features, analyzer checks, export mesh processors,
slicer integrations, and commands and panels. The core keeps what the path to the slicer
needs: the print workspace, 3MF and ZIP, profiles, tolerance calibration and the analyzer
framework. Everything else ships as plugins, built-in or from the community, and can be
switched off.

A design that uses a feature from a missing plugin still opens. The cached geometry is
shown, that feature cannot be edited, and Niveleer names the plugin it needs.

**Tolerance calibration.** Generate a test piece with clearances from 0.1 to 0.5 mm, print
it once and mark the one that fits. From then on every hole, thread and snap fit uses that
clearance.

**Generators**, each a command with a live preview and drag arrows on the picked face:
- fasteners: printable metric threads, holes for heat-set inserts (M2–M5), nut traps
  (including side slots), counterbored and countersunk bolt holes with clearance;
- joints: snap fits, dovetails, press-fit pins, living hinges, print-in-place hinges;
- other: magnet and bearing pockets, box with lid, vent grilles and honeycomb, knurling,
  gears, embossed and engraved text;
- open systems such as Gridfinity (license checked before implementation).

### Stage D – surface and workflow

- **Surface textures** (plugin): knurl, leather, wood, honeycomb, Voronoi, fabric, stone,
  hammered metal, or a user image as a height map. Drag a texture onto a face like a render
  material and set its depth with an arrow. The texture is a property of the face and is
  applied only to the mesh (preview and export), so the exact geometry stays light. The bed
  face stays smooth, the depth is at least half a nozzle width, and overhangs are limited.
  Only textured faces are subdivided.
- **Colours and materials per body and face**, written to 3MF for multi-colour printers.
- **Remixing downloaded STL files:** fast booleans directly on meshes (the Manifold library,
  Apache-2.0) to add holes, cut and reinforce.
- **Splitting large parts** with a plane, with pins or dovetails for gluing.
- **Lithophanes and reliefs** from a picture.
- **Customizable designs:** the parameters become sliders in a simple window, so people who
  do not use CAD can resize a shared design.

### Stage E – interface polish

We study open-source CAD programs for good ideas. We take single, common solutions, not
another program's overall layout, tab set or look.

- **Grouped toolbar:** commands sit in captioned groups (Create, Modify, Pattern, Constraints).
  Related commands share one button with a ▾ menu. Tabs follow our focus: Model, Sketch,
  Print, View.
- **Command search:** a search field with a hotkey. It finds any command by name, in both
  languages, and runs it on the current selection.
- **Sketch options panel:** while a sketch is open, a panel lists check boxes for showing
  constraints, dimensions and points, plus snapping and construction mode (X). It also has
  big Finish and Cancel buttons, Look At, and a section view that cuts the model at the
  sketch plane.
- **Cursor coordinates** in sketch mode, in the document units.
- **Browser:** an eye toggle on every row (bodies, sketches, planes), the sketch being edited
  highlighted, and a filter field.
- **A clear exit from a mode:** a prominent Finish button on the toolbar while a sketch or
  an operation is active.

### Later

- Resin printing: hollowing, drain holes.
- Scripting (Python bindings for the SDK) and an MCP server for AI agents.
- Simple drawings with dimensions.
- Releases: Windows installer, Linux packages, macOS builds, then signed builds.
