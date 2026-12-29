# Rendering

Niveleer's render mode turns the 3D view into a photo-like picture: OpenCascade's
path tracer runs on the graphics card and refines the picture pass by pass while the
view is still. The render panel (**Render** on the toolbar) dresses the model with
materials, sets the light, places the model in a demo scene and saves pictures.
Everything the panel sets is kept in the design (`render` in the document's extra
data), so the next render looks the same.

The passes do not wait for the monitor: while the render mode is on, vertical sync is
off, and each turn of the event loop traces as many passes as fit in about 12 ms
(`Viewport::renderTick`). A fast card therefore finishes sooner, and the window keeps
answering to the mouse. Leaving the render mode turns the sync back on.

Code: `app/src/viewport_render.cpp` (the view side), `app/src/render_panel.cpp` (the
panel), `app/src/render_scenes.cpp` (scenes), `app/src/render_set.cpp` (publication
pictures).

## Colours come from the model

The render has materials but no colours of its own. Plastic, paint, ceramic, rubber and
glass take the colour of the body, and of single faces, from the model (`colors` in the
extra data); a body without a colour gets the material's usual one. Metals keep their own
colour. The print view and the 3MF export use the same colours. Designs saved with a
colour in the render settings are converted when they are opened: the body takes that
colour if it has none; a tint on a metal is dropped.

## Scenes: the part at its true size

A printed part is easier to judge when you can see how big it is. The panel's
**Scene** row puts the model into a small room built in millimetres:

| Scene | Where the model goes | Size references |
|---|---|---|
| Studio | on a soft round floor (no scene) | none |
| Office desk | on a 1400 × 700 mm desk top, 740 mm above the floor | pencil, mug |
| Garage workbench | on a butcher-block bench top, 900 mm, pegboard behind | 300 mm steel rule, screwdriver |
| Kitchen table | on a plank table top, 760 mm | mug, pencil |
| Living-room wall | on a painted wall, centre 1450 mm above the floor | light switch |
| Garage wall | on plywood sheathing, centre 1300 mm | wall socket |

- Every scene object is made from shapes in code (boxes, cylinders, cones, a torus),
  at its real size: the pencil is 7 mm across the flats, the mug 82 mm wide and 95 mm
  tall, the rule 300 mm with millimetre ticks, the switch plate 86 mm square. No image
  textures are used: wood is strips of slightly different colours, pegboard holes are
  dark discs one inch apart. Nothing is downloaded or copied, so there is nothing to
  attribute.
- Scene objects are display only: they are never picked, never selected and never
  enter the document. Leaving the render mode removes them and puts the camera back.
- **Size references** switches the pencil, mug, rule, screwdriver, switch and socket
  on or off. They are laid out beside the model and kept on the table.
- Choosing a scene also chooses a light that suits it (studio light for the desk,
  workbench and garage wall, soft light for the kitchen and living room); the light
  buttons still change it afterwards.

### Placing the model

- All visible bodies move together as one rigid group (a lid stays on its pot).
- **On a table**, without a choice, the design keeps its own orientation (Z up) and is
  dropped onto the table by its lowest point whenever it stands that way: the centre
  of mass (by volume) lies over the support, the convex hull of the points touching the
  table. Curved bases count through their ring of contact points, and a round bottom
  right under the centre of mass balances. Otherwise the group rests on the stable face
  of its convex hull with the most support for the lowest centre of mass
  (`render_pose.cpp`).
- **On a wall**, without a choice, the design's back (+Y) or front (-Y) goes against the
  wall when it is flat there; otherwise the largest flat face of the hull (a plaque
  modelled lying down hangs by its back); a round thing stays upright with its back
  to the wall.
- **Pick Bottom Face** / **Pick Back Face**, then click a flat face of the model: that
  face goes down onto the table (or against the wall). Esc cancels.
- **Drag the model** in the view to move it over the table or up and down the wall;
  **Shift+drag** turns it. The **Turn model** slider does the same as Shift+drag.
  **Reset** goes back to the automatic side, not turned, in the middle.
- The camera is aimed so the model fills about half of the picture, with the
  references beside it; orbiting and zooming work as usual afterwards.
- Textured faces move with the model and go back with it.
- Leaving the render mode brings back the user's last orbit, carried back to where
  the model is in the design; with no orbit since the automatic framing, the camera
  from before the render mode.
- **Light**: a small top view beside the Turn slider shows the camera below, the model
  in the middle and the sun on a ring; drag the sun to turn the light.

## Publication pictures (render set)

`renderSet()` (`app/src/render_set.h`) makes the pictures a model catalogue asks for,
in one go:

| Kind | File | What |
|---|---|---|
| `cover` | `<name>-cover.png` | the model in its scene |
| `view-iso`, `view-front`, `view-top`, `view-back` | `<name>-iso.png`, ... | product shots on a seamless sweep |
| `turntable-video` | `<name>-turntable.mp4` | one turn around the model (Media Foundation H.264) |
| `turntable-gif` | `<name>-turntable.gif` | the turn as an animated GIF, 800 px wide (`gifWidth`), for catalogues without video |
| `turntable-frame` | `<name>-turntable/frame-000.png`, ... | the turn as PNG frames, when no MP4 encoder is available (or on request) |
| `orientation` | `<name>-orientation.png` | the model as printed, overhangs steeper than 45° from vertical in red |

- Sizes: 4:3 1920 × 1440 (default), 1:1 1600 × 1600, 16:9 1920 × 1080
  (`renderSetSizes()`).
- A small **3D render** mark sits in the bottom-right corner (`label`), because
  catalogues ask that renders are not mistaken for photos of a print.
- The studio views use a product look of their own: a key light from the camera's left,
  a soft fill and a rim light from behind, a soft contact shadow, and a seamless sweep
  backdrop that turns with the camera. The backdrop tone is picked against the part's
  colour: slate behind white and light grey parts, light grey behind dark ones (which
  also get a brighter exposure), mid grey otherwise. The user's own render-mode
  environments are not changed.
- Light parts in the living-room and desk scenes get a muted blue-grey wall instead
  of the white one, so a white part does not vanish into it.
- Quick sets with few passes trace more samples in each pass, so they are noisy but
  correctly exposed rather than dark.
- The studio views stand the model on the side picked for a table scene; with a wall
  scene the model stays as designed. The print-orientation picture uses the picked
  bottom side of a table scene, otherwise the automatic one.
- The design's render settings are not changed by a render set; the view is put back
  afterwards.
- **Edge lines** (off by default; the render panel's checkbox, `edgeLines`, or
  `--edge-lines`): thin dark lines over the studio views where faces meet at an angle,
  plus outlines of curved faces, cut where the model hides them. Outlines of large
  smooth bodies may come out in pieces.
- The GIF has one palette for the whole turn (median cut), ordered dithering that
  stays put between frames, and stores only what changed from frame to frame
  (`gif_writer.cpp`): about 30 KB a frame at 800 × 600.

Command line:

```
niveleer --render-set <design> <outDir> [scene] [passes] [material] [--edge-lines]
```

`scene` is `desk`, `workbench`, `kitchen`, `living-wall`, `garage-wall` or `studio`
(default: the scene saved in the design). `passes` makes a quick set (for example `64`:
64 passes per still, a short turntable). `material` is a preset with an optional
colour for the bodies (`plastic:#f2f2f2`; metals keep their own), applied to every body as with `--render`. The command prints one line per file:
`<kind><TAB><path>`.

The single-picture command stays as before:

```
niveleer --render <design> <picture.png> [passes] [material]
```

## Checking

The smoke test (`niveleer --smoke-test`) places a box in every scene, checks that it
stands on the table top or touches the wall, renders a small picture and a quick
render set. With `MODELER_SMOKE_SHOTS=<dir>` it saves the pictures (`render-scene-*.png`).
