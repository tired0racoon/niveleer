---
name: niveleer-mouse-first
description: "Use when adding or changing any Niveleer command, tool, sketch tool, panel or parameter. Two required rules of the interface: everything can be done with the mouse (drag first, typing second), and every command uses the current selection (context). Covers drag arrows, picking, prefilled parameters, the selection's context menu and how to check both rules."
---

# Everything with the mouse, everything in context

These are the two rules the interface is built on. A change that breaks either one is
not finished, even when it works through typed values.

## Rule 1: everything can be done with the mouse

The model is sketched visually first; typing an exact value is the second way, never the
only one.

- **Every size has a drag.** A length, radius, distance, offset, angle or count gets an
  arrow or grip in the view that changes it while dragging, with a live preview and a
  label showing the value. Design the drag and its preview first, then the field.
  - Built-in commands: add the arrow in `MainWindow::updateHandles()`
    (`app/src/main_window_handles.cpp`) with `add(key, origin, direction, value, min, ...)`
    for lengths and `addAngle(...)` for angles.
  - A straight arrow means a length, an arc means a turn (`addAngle`), a square a move
    in a plane: never one for the other. A drag must stay finite from every view: an
    arrow that points at the viewer goes by the screen, and the grabbed point of a
    pulled body stays under the mouse.
  - While the mouse moves, shift what is shown; compute when the button is released
    (`MainWindow::dragMove`).
  - Commands described as data (generators, plugins): list the arrows in the
    descriptor's `arrows` (`{input, anchor, direction}`); the generic code draws them.
- **Shapes drawn with the mouse show their sizes**: a rectangle gets its width and height
  dimensions, a circle its diameter, and they can be edited in place.
- **Placing is clicking.** A position is set by clicking on a face or edge and dragging on
  it, not only by typing X, Y, Z.
- **Every choice is clickable**: segmented buttons for a few options, not a typed code.
- **Fields stay useful for the mouse too**: a slider, − and + buttons, the mouse wheel
  over the field (`CommandPanel::makeLengthEditor`).

## Rule 2: everything has context

A command uses what is already selected. Do not ask the user to pick again what they
have just picked.

- A plane or flat face selected, then **Sketch**: the sketch starts on it at once.
- Edges, a face or a corner selected, then **Fillet** or **Chamfer**: applied there
  immediately, with a radius arrow to drag.
- A flat face selected, then **Hole**: drilled at its centre, into the body.
- Profiles selected, then **Extrude**: those profiles, joined to the body they lie on.
- Bodies selected, then **Move**, **Mirror** or a pattern: those bodies, with the pivot at
  their centre.

How to do it:

- Read the selection with `selectionContext()` (`app/src/main_window_selection.cpp`) and
  prefill the parameters before `startCommand`. See `createFeature`,
  `createEdgeFeature` and `createPrimitive` for the pattern.
- Accept every picking mode a user would expect: for a fillet, an edge, a whole face, a
  corner point or two curves.
- When the selection already answers a pick field, skip that pick step and go to the
  first field that still needs a pick.
- Offer the command for the selection in `actionsForSelection()`, so the selection's
  menu and the toolbar suggest it.

## Checklist before finishing

- [ ] Every numeric parameter has a drag with a live preview and a value label.
- [ ] The command works without typing a single value.
- [ ] What is selected when the command starts is used, and no pick is asked twice.
- [ ] The command appears in `actionsForSelection()` for the selections it applies to.
- [ ] A smoke step (`app/src/smoke_test.cpp` or an interface package's smoke file) starts
      the command from a selection and drags its arrow
      (`viewport_->handleScreenAxis(key, grab, dir)` and then `drag(...)`).
- [ ] The visual-guidance rules hold too: see the `niveleer-visual-guidance` skill.
