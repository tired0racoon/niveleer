# Niveleer brand

**Niveleer** is the name of the application. It comes from the surveyor's level
(Russian *нивелир*): an instrument that reads true level against a datum. Every
change to a parametric model is measured against its history, so the name fits.

Write it as **Niveleer**: one word, capital N. The executables are `niveleer` and
`niveleer-cli`. Internally the code keeps the `modeler::` namespace, the `.mdl`
extension and the `modeler-document` format id, so older files and plugins still work.

## Mark

An isometric cube stands on a datum line. A level vial lies on its top face, with
the bubble resting between the two marks. The cube stands for the model, the vial
for precision. Under 32 px the datum, the glass and the marks are left out, so the
mark reads as a cube with an amber bubble.

All artwork is drawn in code in `app/src/brand.cpp`; no image editor and no
third-party art. To regenerate the files in `app/resources/`, run:

```powershell
niveleer --write-brand app\resources
```

This writes:
- `niveleer.ico`: 16–256 px, linked into the Windows executable by `niveleer.rc.in`.
- PNG files: 16–512 px.
- The splash screen.
- The lockups, for light and dark backgrounds.

Reconfigure CMake after the first generation so that the `.rc` file is picked up.

| File | Use |
|---|---|
| `niveleer-512.png` | stores, web, large tiles |
| `niveleer-lockup.png` | README and docs on light backgrounds |
| `niveleer-lockup-dark.png` | dark backgrounds |
| `niveleer-splash.png` | preview of the start-up screen (the app draws it live) |

## Palette

| Name | Hex | Use |
|---|---|---|
| Sky | `#2F9BF0` | tile gradient, top left |
| Deep | `#0B2A4A` | tile gradient, bottom right; dark backgrounds; wordmark on light |
| Accent | `#1E88E5` | UI accent (selection, active tools), vial glass |
| Bubble | `#F2A900` | the bubble and the "eer" of the wordmark; the only warm colour, use sparingly |
| Faces | `#FFFFFF` / `#D6E6F6` / `#9DC0E4` | cube faces: top / left / right |

## Wordmark

The wordmark is set in Segoe UI Semibold (the system font on Windows; other
platforms fall back to their UI font). "Nivel" is set in Deep, or in white on dark
backgrounds, and "eer" in Bubble. The double *e* echoes the two marks of the vial.

## Rules

- Do not combine the mark or the name with another vendor's logos or trademarks.
- Do not suggest an endorsement by, or a link to, any commercial CAD vendor (see [LEGAL.md](LEGAL.md)).
- Do not recolour the bubble. Amber is what tells Niveleer apart from a generic cube icon.
- The name was checked against software and trademark search results in December 2026. No identical mark was found. Similar names include "GNU Nivellus" (a surveying tool) and the US marks LEVELR and LEVELER, which belong to other classes. Have a lawyer check the name before a public release.
