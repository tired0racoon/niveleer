---
name: niveleer-visual-guidance
description: "Use when adding or changing any part of the Niveleer interface: a command, parameter, generator, panel, dialog, settings page or toolbar group. The picture says it first, the text confirms it. Requires picture cards for choices, a state card for connections and devices, and a schematic drawing beside every size field, a live preview, a hint with the mouse workflow, a picture-based icon and plain-language errors. Covers app/src/panel_kit.h, app/src/param_diagram.cpp, command hints, icons drawn in code and how to check them in screenshots."
---

# Graphics that explain the model

A user who has never opened a CAD program should understand what each command will do
and what each value means by looking, before reading any text. Every new command and
parameter brings its graphics with it, in the same change.

## What every command has

1. **A live preview** of the result in the view while the values change, with the
   changed part visible, and the error shown in the panel and at the top of the view when
   the result fails. `Viewport::setPreview` (`app/src/viewport_preview.cpp`) draws it:
   the bodies as they will be, new faces blue, removed material red, the parts of a cut in
   different colours. Say how in `MainWindow::previewLook`, add the plane or axis the
   command uses in `showCommandGuides` (`app/src/main_window_preview.cpp`), and add the
   command to `smokePreviews`, which puts every preview on one sheet (`previews.png`).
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

## Panels, dialogs and settings: the picture first

The same rule holds outside commands. In any window the user should recognise every
parameter and every operation by looking, and read only to confirm.

- **Build from `app/src/panel_kit.h`**, never from bare forms:
  - `ui::FigureField` for a value: a drawing of what it measures, caption, editor;
  - `ui::ChoiceCards` for a choice of up to about six: a picture per option instead of a
    combo box or radio buttons;
  - `ui::StatusCard` for a connection, program or device: icon, name, coloured state, one
    button. The user sees what works and what to press, not a command line to copy;
  - `ui::sectionTitle`, `ui::note`, `ui::makePrimary` (one per panel), `ui::column`.
- **Fields are as wide as their content**: numbers `kNumberWidth`, a form at most
  `kColumnWidth`, however wide the panel. A panel works from 300 px without cutting text.
- **Text is short**: one sentence at the top at most. Explanations go to the tooltip.
  Technical strings (paths, JSON, commands) stay behind "More" or a Copy button.
- **One icon style**: solid two-tone shapes. The grey part is the material, the accent
  shows what the command does. No thin line icons for commands.
- **One place per command**: tabs and menus follow the stages Model, Parts, Print, Show,
  View. A command does not appear twice on the same screen.
- **Panels** are added through `DockLayout` (`app/src/dock_layout.h`), so they dock, split,
  tab, float and are remembered.
- **An empty panel says what to do next**, with the button that does it.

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
  `scripts/smoke.sh both <dir>` (or one part: `scripts/smoke.sh both <dir> interface`).
  - It writes `param-diagrams.png`, a sheet of every drawing, and `hole-diagrams.png`.
  - Add a `shotWidget(panel_, "...")` for a new command's panel.
- Check both themes, the Russian texts, and a panel 300 px wide.
- Read the drawing at its real size (92×58 px). If the highlighted dimension is not the
  first thing the eye finds, simplify the drawing.
