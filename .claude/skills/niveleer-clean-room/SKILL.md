---
name: niveleer-clean-room
description: "Use before implementing or naming any Niveleer feature, writing UI text, docs or a commit message, adding a dependency, icon, font, image or test data, or studying another program for ideas. Covers the clean-room policy: no commercial CAD as a reference, no vendor names or trademarks, no GPL code, the orientation-cube patent, LGPL dynamic linking, asset attribution and the sign-off line."
---

# Clean room

Niveleer repeats what CAD programs do as closely as the law allows, and never how a
particular product does it. Functionality is not protected by copyright (Kazakhstan,
art. 8 of the copyright law; EU, *SAS Institute v WPL*; USA, 17 U.S.C. §102(b)). Code,
icons, texts and UI artwork are. The full policy is in `docs/LEGAL.md`; this skill is the
checklist to apply while working.

## Sources

- **Never** use a commercial CAD product as a reference: do not open, run, screenshot,
  record, decompile or inspect its files or traffic to build Niveleer. Their terms of use
  forbid using the product to replicate its functionality. This includes asking how
  "product X" does something and copying the answer.
- **Allowed:** CAD and geometry textbooks, standards (STEP, STL, 3MF, OBJ, IGES), the
  OpenCascade documentation, open-source projects whose licences allow it.
- **Open-source CAD under MIT or Apache** (for example SolidCraft) may be studied for
  ideas and workflows. Do not copy its code verbatim, its names, branding, icons or texts.
- **GPL and LGPL code is never copied** into this MIT codebase. Reading it for ideas is fine.

## Names and words

- No third-party trademarks in identifiers, UI texts, icons, docs, commit messages or
  examples. Describe features with generic CAD terms: extrude, fillet, timeline,
  counterbore.
- Slicer names (PrusaSlicer, OrcaSlicer, Cura, ...) may appear **only** to identify a
  compatible program, as in "Open in <slicer>" or a detected-slicer list. Never as a
  comparison or endorsement.
- The product is **Niveleer**. Old internal names (`modeler::`, `MODELER_*`) stay in code
  for compatibility; do not use "Modeler" in new user-visible text.
- README and docs may call Niveleer an alternative for users of commercial CAD only
  without naming a product.

## UI devices with patents

- **No clickable orientation cube** (cube faces, edges or corners to click). Vendor
  patents cover it (for example US 7,782,319 and US 8,132,123). Niveleer uses the axis
  navigator (coloured axis balls) and a views menu.
- Before building a distinctive device or algorithm strongly tied to one vendor,
  stop and tell the user: it needs a patent search first.

## Assets and dependencies

- Icons are drawn in code (`app/src/icons.cpp`, `app/src/interface_icons.cpp`) and are
  MIT. A new icon is drawn the same way, or is CC0 or MIT with its source and licence in
  `THIRD_PARTY_LICENSES.md`.
- A new dependency needs a licence compatible with MIT distribution and an entry in
  `THIRD_PARTY_LICENSES.md`. Qt and OpenCascade (LGPL) stay **dynamically linked**: never
  switch them to static, and keep the release packages shipping them as separate
  libraries.
- Open designs followed by a generator (such as Gridfinity, MIT) are credited under
  "Open designs followed" in `THIRD_PARTY_LICENSES.md`.
- Test data and examples are made by the project (the teapot demos) or carry a licence
  that allows redistribution.

## Interoperability

Exchange only through open formats: STEP, IGES, STL, 3MF, OBJ, DXF. Reading or writing a
vendor's proprietary native format is out of scope.

## Commits

Every commit is signed off (`git commit -s`, Developer Certificate of Origin).

## When unsure

Stop and ask the user before writing the code. A feature built from a forbidden source
has to be thrown away, and rewriting it costs more than asking.
