# Legal policy (clean-room development)

> This document is a project policy, not legal advice. Before a public release the
> project should be reviewed by an IP lawyer for the jurisdictions it ships in.

Niveleer is an independent, open-source parametric CAD application. It implements
features that are common to the whole CAD category (sketches, constraints, extrude,
fillet, boolean operations, a feature history, export to open formats). It is not
affiliated with, endorsed by, or derived from any commercial CAD product.

## Why this is allowed

Copyright protects expression (source code, images, text, specific UI artwork), not
ideas, methods, processes or functionality:

- Kazakhstan: Law "On Copyright and Related Rights", art. 8; Supreme Court normative
  resolution No. 11 of 25.12.2007 (ideas, methods, processes, concepts and principles
  are not objects of copyright).
- EU: CJEU, *SAS Institute v World Programming* (C-406/10) — functionality, programming
  languages and data file formats are not protected.
- USA: 17 U.S.C. §102(b).

## Rules for every contributor

1. **No commercial CAD as a reference while implementing.** Several vendors' terms of
   use forbid using their products to reverse engineer or replicate their
   functionality. Do not open, run, screenshot, record, decompile, inspect the network
   traffic or file formats of a commercial CAD product in order to build Niveleer.
2. **Allowed sources:** general CAD/geometry literature and textbooks, standards
   (ISO 10303 / STEP, STL, 3MF, OBJ), OpenCascade documentation, and open-source CAD
   projects whose licenses permit it. Code under GPL/LGPL must **not** be copied into
   this MIT codebase; reading it for ideas is fine.
3. **No third-party trademarks** in names, identifiers, UI texts, icons or marketing.
   Describe features with generic CAD terms.
4. **Own visual identity:** own icons (or CC0/MIT-licensed ones with attribution in
   `THIRD_PARTY_LICENSES.md`), own layout, own wording. The current icon set is drawn
   in code by the project (`app/src/icons.cpp`) and is MIT-licensed like the rest.
5. **Patents:** before implementing a distinctive UI device or algorithm that is
   strongly associated with a particular vendor, open an issue labelled `legal-review`
   and do a patent search. Known example: a clickable 3D orientation cube is covered
   by vendor patents (e.g. US 7,782,319, US 8,132,123); Niveleer uses an axis navigator
   (coloured axis balls, no cube and no cube faces/edges/corners) and a views menu
   instead until the relevant patents are confirmed expired.
6. **Interoperability** only through open formats (STEP, STL, 3MF, OBJ, IGES).
   Proprietary native formats are out of scope.
7. Every commit carries a `Signed-off-by:` line (Developer Certificate of Origin),
   certifying the contributor has the right to submit it.

If in doubt, ask in an issue before writing code.
