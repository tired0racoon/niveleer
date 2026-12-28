<p align="center"><img src="app/resources/niveleer-lockup.png" alt="Niveleer" height="72"></p>

<p align="center">
  <b>Open-source parametric 3D CAD for 3D printing</b><br>
  English · <a href="README.ru.md">Русский</a>
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue.svg" alt="MIT License"></a>
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C.svg" alt="C++20">
  <img src="https://img.shields.io/badge/kernel-Open%20CASCADE-2F9BF0.svg" alt="Open CASCADE">
  <img src="https://img.shields.io/badge/UI-Qt%206-41CD52.svg" alt="Qt 6">
  <a href="https://boosty.to/tired0racoon/donate"><img src="https://img.shields.io/badge/Boosty-support%20the%20project-F15F2C.svg" alt="Support on Boosty"></a>
</p>

<p align="center"><img src="examples/teapot3/13-final.png" alt="Niveleer main window with a teapot model" width="860"></p>

Niveleer is a parametric CAD application. You draw a sketch, constrain it, turn it into
solids and surfaces, and every step stays in an editable history. Change a dimension at
the start and the whole model rebuilds. It runs on [Open CASCADE Technology](https://dev.opencascade.org/)
and Qt 6, and plugins extend it. Its focus is 3D printing: from the design to the slicer
in a few clicks, with parts that print well and fit the first time ([roadmap](docs/ROADMAP.md)).

The name comes from the surveyor's level (Russian *нивелир*), an instrument that reads true
level. A CAD model should stay just as exact, whatever you change in it.

> **Status: early development.** Builds for Windows (installer, portable ZIP), Linux (.deb, AppImage)
> and macOS (Apple Silicon, .dmg) are on the
> [releases page](https://github.com/tired0racoon/niveleer/releases).
> The file format and the plugin SDK may still change.

## Features

**Modelling**
- Feature history (timeline): roll back, edit any step, reorder, suppress. Results are
  cached, so editing a late step does not rebuild the early ones.
- Parameters with expressions and units: `wall = 2.5 mm`, `height = wall * 8`.
- Sketches on planes and flat faces: line, rectangle, circle, arc, spline, point, fillet;
  constraints and dimensions with a solver that shows free (blue) and fixed (black)
  geometry; trim, extend, offset, and projection of body edges.
- Solids: extrude (distance, symmetric, up to a face or body, taper), revolve, sweep, loft,
  fillet, chamfer, shell, draft, hole, split body and split face, join / cut / intersect,
  mirror, rectangular and circular patterns, move and copy, construction planes, axes and points.
- Surfaces: extrude, revolve and loft surfaces, patch, stitch, thicken, offset, extend and trim.
- Meshes: import STL / OBJ / PLY; Mesh to B-rep turns a closed mesh into a solid.
- Section view, and lengths, areas and volumes of the selection in the status bar.

**3D printing**
- **Print tab:** the same bodies laid out for printing, saved with the design. Click a face
  to lay a body on it, or let Niveleer pick the flattest face or the fewest overhangs.
  Arrange the parts over one or more plates of your printer.
- **To the slicer:** export the plate as a 3MF with every part named, coloured and in
  place, or as a ZIP of STL files lying on the bed. *Open in slicer* finds the installed
  slicer (Cura, PrusaSlicer, OrcaSlicer, Bambu Studio, Creality Print, SuperSlicer) and
  opens the plate in it. Printer and material profiles give the filament mass and cost.
- **Print check:** thin walls, overhangs, horizontal holes, the bottom edge, small details,
  stability, size, clearance and layer strength, painted on the model as a heat map. *Fix*
  adds a teardrop hole, a thicker wall or a bed chamfer as an ordinary history step.
- **Generators** with drag arrows: metric threads, heat-set insert holes, nut traps, bolt
  holes, snap fits, dovetails, pins, hinges, magnet and bearing pockets, boxes with lids,
  vent grilles, knurling, gears, text and Gridfinity bins. A printed tolerance test piece
  sets the clearance every fit uses.
- **Surface:** textures on chosen faces (knurl, leather, wood, honeycomb, an image), colours
  per body and face for multi-colour printers, lithophanes, booleans on downloaded STL
  files, and splitting a large part with connectors.
- **Customize:** the parameters of a design become sliders, so people without CAD
  experience can resize it.

**Working with it**
- Mouse first: most commands have arrows you drag in the view, and dragging the picked
  profile, edge or face changes the main value (extrude distance, fillet radius, shell
  thickness). Typing a value is always possible too.
- Every command uses the current selection, and right-clicking gives the commands that fit it.
- Live preview: the result is drawn in blue before you apply it.
- **Projects:** a folder holds several designs, each with all its saved versions and
  thumbnails. Ctrl+S saves the next version, and a double click opens any version.
- **Render (Ctrl+R):** the view becomes a photo-like picture, path traced on the
  graphics card and refined while you look. Drag materials (plastic, metals, glass,
  ceramic, rubber) onto bodies, pick a light setup, and save the picture at up to 4K.
  Surface textures are part of the picture and take the body's material.
- **Plugins:** the formats plugin imports and exports STEP, IGES, BREP, STL, 3MF, OBJ,
  PLY and glTF. A plugin manager switches plugins on and off while the app runs.
- Tabbed toolbar with captioned groups, command search (Ctrl+K), light and dark themes.
- English and Russian interface; settings for the field of view, mouse feel, language and theme.
- AI assistants (Claude Code or any MCP client) can build and change designs, also in the open
  window, where each edit is an undo step and the assistant sees your selection ([docs/ai.md](docs/ai.md)).
- Publishing packages for model catalogues: files, pictures, ready-to-paste listing text, print card,
  parts list and a licence check for borrowed parts; Show > Publish prepares it all, renders the pictures and opens
  an upload helper with Copy buttons and files to drag onto the site's form ([docs/publishing.md](docs/publishing.md)).

<p align="center">
  <img src="examples/teapot3/teapot3-textured-render.jpg" alt="Copper teapot with hammered and knurled textures, rendered" width="420">
  <img src="examples/teapot3/11-section.png" alt="Section view" width="420">
</p>

## Getting started

### Build on Windows

Requirements:
- Visual Studio 2022 or newer with the **Desktop development with C++** workload. It
  provides MSVC, CMake and Ninja.
- [vcpkg](https://github.com/microsoft/vcpkg), with `VCPKG_ROOT` pointing to it.
  `scripts\dev.bat` also finds a checkout in `%USERPROFILE%\vcpkg`.
- Git.

```powershell
git clone https://github.com/tired0racoon/niveleer.git
cd niveleer
scripts\dev.bat cmake --preset windows-msvc     # first run builds Open CASCADE and Qt: 1–3 hours
scripts\dev.bat cmake --build --preset windows-msvc
scripts\dev.bat ctest --preset windows-msvc
build\windows-msvc\bin\niveleer.exe
```

`scripts\dev.bat <command>` runs a command inside the MSVC environment, so you do not
need a developer prompt. The `windows-headless` and `linux-headless` presets build the
core, the command-line tool and the tests without Qt. CI runs them on every push.

### Windows installer

```powershell
winget install JRSoftware.InnoSetup    # once: Inno Setup 6
scripts\package.bat                    # -> build\windows-msvc\installer\Niveleer-<version>-setup.exe
```

The script builds Niveleer, installs it into `build\windows-msvc\stage` (a portable folder
with every DLL, the Qt plugins, the Microsoft C++ runtime, sample designs and the license
texts) and packs that folder with [Inno Setup](https://jrsoftware.org/isinfo.php). The
installer works for one user or for everyone, adds a Start menu entry, an optional
desktop icon and the `.mdl` file association, and speaks English and Russian. The script
is `packaging/windows/niveleer.iss.in`, and the install rules are in `packaging/CMakeLists.txt`.

Releases are built the same way on GitHub: pushing a tag `v<version>` (matching the
version in `CMakeLists.txt`) runs `.github/workflows/release.yml`, which attaches the
Windows, Linux and macOS packages to the release.

### Build on Linux and macOS

Linux (Ubuntu 24.04 or newer) needs GCC 13, CMake, Ninja, vcpkg and the X11 development
packages that Qt uses (see the `linux` job in `.github/workflows/release.yml` for the list).
macOS needs Xcode's command-line tools, CMake, Ninja and vcpkg; builds are for Apple Silicon.

```bash
cmake --preset linux-release      # or macos-release; the first run builds Qt and Open CASCADE
cmake --build --preset linux-release
ctest --preset linux-release
scripts/package-linux.sh --skip-build   # build/linux-release/dist: .deb, AppImage, .tar.gz
scripts/package-macos.sh --skip-build   # build/macos-release/dist: .dmg
```

The macOS app is signed ad hoc, without an Apple Developer ID: on first start, right-click
it and choose *Open* (or allow it in *System Settings > Privacy & Security*).

### First model in a minute

1. **Sketch** (K), then click the XY plane.
2. **Rectangle** (R): click two corners. Double-click a dimension to type an exact value.
3. **Finish Sketch** (Enter).
4. Click the blue region and **Extrude** (E). Drag the arrow, then press Enter.
5. Select an edge and **Fillet**. Drag the edge itself to change the radius.
6. Double-click any step in the history at the bottom to change it later.

### Mouse and keys

| Action | How |
|---|---|
| Orbit | right button, or Shift + middle button |
| Pan | middle button |
| Zoom | wheel (towards the cursor) |
| Select | click; Ctrl+click toggles, Shift+click adds, drag on empty space selects in a box |
| Commands for the selection | right click |
| Apply / cancel a command | Enter / Esc |
| Look along an axis | click a ball of the axis navigator (top right) |
| Fit all / home view | F / H |
| Save a version / render | Ctrl+S / Ctrl+R |
| Settings | Ctrl+, |

## AI assistants

Open **Settings → AI Assistant…** and click **Install the skill** (Claude Code) or copy the MCP
command. Then ask the assistant for a part, or select edges and ask it to round them. It edits the
open design as undoable steps, checks its work with pictures and never opens a network port.
Or skip the setup: the **AI** button beside the command search runs Claude Code, Codex or opencode in a tab inside the
window, already set up for the open design; **Ask About Selection** pastes what you picked.
Details and the edit format: [docs/ai.md](docs/ai.md).

```sh
niveleer-cli apply live '{"ops":[{"op":"add","type":"box","params":{"width":"40 mm"}}]}'
niveleer-cli render live view.png --options '{"view":"sheet"}'
```

## Command-line tool

```powershell
niveleer-cli info examples\plate.json             # rebuild and print the history and bodies
niveleer-cli export examples\plate.json plate.stl
niveleer-cli convert examples\plate.json plate.mdl
niveleer-cli plugins                              # loaded plugins and formats
niveleer-cli analyze design.mdl                   # print check, issues as text or JSON
niveleer-cli print-export design.mdl plate.3mf    # lay out and export the print plate (.3mf or .zip)
niveleer-cli print-estimate design.mdl            # filament volume, mass, length and cost
niveleer-cli slicers                              # installed slicers

niveleer --render design.mdl picture.png 512      # render a picture without the window
niveleer --smoke-test                             # GUI self-test, exit code = failures
niveleer --demo-teapot3 out                       # build the teapot step by step, record a video
niveleer --demo-print out                         # teapot laid out, checked and exported as 3MF and STL ZIP
```

The demos build the models in [examples/](examples): three teapots made in different ways.
They show what Niveleer can do and serve as a benchmark.

## Repository layout

| Path | Contents |
|---|---|
| `app/` | Qt desktop application |
| `libs/core` | Document, parameters, feature history, recompute, undo |
| `libs/kernel` | Geometry on top of Open CASCADE |
| `libs/sketch` | Sketch geometry and constraint solver |
| `libs/features` | Built-in modelling features |
| `libs/assist` | AI assistance: feature catalogue, batch edits, reports, pictures, MCP, live link |
| `libs/io` | `.mdl` file format and projects |
| `libs/print` | Print layout, profiles, 3MF and STL ZIP export, slicers |
| `libs/analysis` | Print checks and repair features |
| `libs/mesh` | Triangle meshes, mesh booleans, textures, lithophanes |
| `libs/generators` | Fasteners, joints and shapes for printing |
| `libs/pluginhost` | Plugin loading, switching and installation |
| `sdk/` | Public plugin API, versioned ([docs/plugin-sdk.md](docs/plugin-sdk.md)) |
| `plugins/` | Built-in plugins: `formats`, `render`, `fasteners`, `joints`, `shapes`, `textures` |
| `resources/print` | Built-in printer and material profiles |
| `tools/cli` | `niveleer-cli` |
| `packaging/` | Install rules and the Windows installer script |
| `tests/` | Unit, geometry and regression tests |
| `docs/` | [Architecture](docs/architecture.md), [roadmap](docs/ROADMAP.md), [brand](docs/branding.md), [legal policy](docs/LEGAL.md), [AI assistants](docs/ai.md) |

## Contributing

Contributions are welcome. Read [CONTRIBUTING.md](CONTRIBUTING.md) first. Niveleer is
developed under a clean-room policy ([docs/LEGAL.md](docs/LEGAL.md)): no commercial CAD
product is used as a reference, and no third-party code, icons or trademarks are copied.

## Support the project

Niveleer is free and stays free. If it is useful to you, you can support its development
on **[Boosty](https://boosty.to/tired0racoon/donate)**.

## License

MIT, see [LICENSE](LICENSE). Niveleer uses Open CASCADE Technology (LGPL 2.1 with an
exception) and Qt (LGPL 3), linked dynamically. Full list:
[THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md).

Niveleer is an independent project. It is not affiliated with or endorsed by any CAD vendor.
