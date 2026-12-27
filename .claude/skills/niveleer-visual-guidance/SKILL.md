---
name: niveleer-visual-guidance
description: "Use when adding or changing a Niveleer command, parameter, generator or panel, so that building a model is understandable without reading a manual. Requires a schematic drawing beside every size field, a live preview, a hint with the mouse workflow, a picture-based icon and plain-language errors. Covers app/src/param_diagram.cpp, command hints, icons drawn in code and how to check them in screenshots."
---

# Graphics that explain the model

A user who has never opened a CAD program should understand what each command will do
and what each value means by looking, before reading any text. Every new command and
parameter brings its graphics with it, in the same change.

## What every command has

1. **A live preview** of the result in the view while the values change, with the
   changed part visible (a cut shows the removed material) and the error shown in the
   panel when the result fails.
2. **Drag arrows with value labels** for its sizes (see the `niveleer-mouse-first` skill).
3. **A drawing beside every size field.** It shows what the value measures:
   - the field's dimension in the accent colour;
   - the command's other dimensions faintly, for context;
   - proportions that follow the typed values (a counterbore's diameters, a pattern's
     count, a taper angle).

   Add it in `app/src/param_diagram.cpp`:
   - add the feature type and its keys to `table()`;
   - write a `paintX(Ctx&)` for the type and call it from `diagrams::paint`;
   - draw in the 100×64 units of the drawing with the helpers `c.body`, `c.linear`,
     `c.vertical`, `c.leader`, `c.angle` and `c.label`. Read the values with `c.num(key,
     fallback, min, max)` and `c.text(key)`, and keep the drawing readable at the
     extremes by clamping.
   - A small angle the user typed (0°) is drawn larger when its own field is shown, so
     the arc is visible.

   `CommandPanel::withDiagram` places it; built-in and generic forms both get it.
4. **A hint** at the top of the panel: what the command does and how to use it with the
   mouse ("Select a flat face before starting to drill at its centre..."). Built-in
   commands: the `CommandHints` table in `app/src/main_window.cpp`; descriptors: their
   `description`.
5. **An icon that pictures the result**, drawn in code (`app/src/icons.cpp`,
   `app/src/interface_icons.cpp`, or the descriptor's SVG path), readable at 16 px and
   in both themes. No icon copied from another product.
6. **Errors in plain words** that say what to change: "The radius (14 mm) does not fit:
   the face beside the edge is only 10 mm wide". Not a kernel message. Add the wording in
   `app/src/error_text.cpp`.

## Style

- Colours come from the theme (`theme::color(Role::...)`, or tokens such as `{accent}`
  in style sheets), never hard-coded, so the light and dark themes both work.
- Drawings are schematic: sections and side views, a few shapes, no text except short
  values ("×6", "z = 20", "360°").
- One look across the program: the same accent for "this is what you are changing", the
  same faint colour for context.

## Texts

Every new visible string goes through `tr()` or `QCoreApplication::translate` and gets
its Russian translation in `app/i18n/*_ru.ts` in the same change
(`scripts/ts_missing.pl` lists what is missing).

## How to check

- Run the smoke test with screenshots and look at them:
  `MODELER_SMOKE_SHOTS=<dir> build/windows-msvc/bin/niveleer.exe --smoke-test`.
  - It writes `param-diagrams.png`, a sheet of every drawing, and `hole-diagrams.png`.
  - Add a `shotWidget(panel_, "...")` for a new command's panel.
- Check both themes: run again with `NIVELEER_THEME=dark`.
- Read the drawing at its real size (92×58 px). If the highlighted dimension is not the
  first thing the eye finds, simplify the drawing.
