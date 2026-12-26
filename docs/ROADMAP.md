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
- **Settings dialog:** projection and field of view, mouse feel, language.

## Next

The order is approximate. [teapot3.ru.md](teapot3.ru.md) (in Russian) analyses the gaps a
detailed teapot model revealed.

1. **Kernel robustness:** shell of bodies with attached parts, fillets on complex
   intersections, variable radius, tolerance checks after booleans.
2. **Parametrics:** live projection of another body's edges into a sketch, feature
   patterns, holes normal to curved faces, loft and sweep up to a body, thin-wall features.
3. **Sketch:** ellipse, text, more automatic constraints.
4. **View and presentation:** hide seams and smooth edges, curvature analysis, materials
   and mass, denoiser and textures in the render.
5. **Assemblies:** components, joints, interference check, exploded view.
6. **Drawings:** hidden-line views, dimensions, PDF and DXF export.
7. **Scripting:** Python bindings for the SDK and a console.
8. **Generator plugins:** gears, threads, springs; sheet metal; manufacturing preparation
   through external tools.
9. **Releases:** Windows installer, Linux and macOS builds.
