# Third-party components

Niveleer is MIT-licensed. It uses the following components, which keep their own
licenses. LGPL components are linked dynamically, so users can replace them.

## Linked into Niveleer

| Component | License | Use |
|---|---|---|
| Open CASCADE Technology | LGPL-2.1 with the OCCT exception | Geometry kernel, tessellation, visualization, path tracing, STEP/IGES |
| Qt 6 (qtbase) | LGPL-3.0 | Desktop UI |
| Eigen | MPL-2.0 | Linear algebra for the sketch solver |
| nlohmann/json | MIT | Document serialization |
| libzip | BSD-3-Clause | The `.mdl` archive format |
| Qt Advanced Docking System | LGPL-2.1 | Panels that dock, split, tab and float; linked dynamically |
| Manifold | Apache-2.0 | Booleans on meshes (`libs/mesh`) |
| libvterm 0.3.3 (Paul Evans) | MIT | Terminal emulation in the terminal widget; vendored unchanged from the official release in `third_party/libvterm` (licence in `third_party/libvterm/LICENSE`) |

## Shipped as dependencies of the above

| Component | License |
|---|---|
| zlib | zlib License |
| bzip2 | bzip2 License (BSD-style) |
| libpng | libpng License |
| FreeType | FreeType License (FTL) |
| Brotli | MIT |
| PCRE2 | BSD-3-Clause |
| double-conversion | BSD-3-Clause |
| md4c | MIT |

## Build and test only (not distributed)

| Component | License |
|---|---|
| Catch2 | BSL-1.0 |
| vcpkg | MIT |

## Open designs followed

| Design | License | Use |
|---|---|---|
| Gridfinity (Zack Freedman) | MIT | Bin and baseplate generator (`libs/generators/shapes`), built from the published dimensions; no code or models are copied |

The application icon, the brand mark and every UI icon are drawn in code by the project
(`app/src/brand.cpp`, `app/src/icons.cpp`) and are MIT-licensed like the rest of Niveleer.
