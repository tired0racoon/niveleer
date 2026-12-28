# Publishing on model catalogues

Niveleer prepares everything a 3D model catalogue's upload form asks for, as a folder
(and optionally a ZIP) per site. The upload itself is done by hand through the site's
own form: Niveleer has no network code, no accounts and no automatic uploads.

Library: `libs/publish` (`Modeler::publish`). In the app: File > Publish. Command line: `niveleer-cli publish ...`.

## What goes into a package

```
pkg/
  files/
    <title>.3mf              every printable part on its plate, with object names
    <title>.step             for changes in any CAD program (needs the STEP exporter)
    stl/<part>.stl           one STL per printable body, lying in its print orientation
    variants/<name>/...      the same for each variant (S, M, L ...)
  images/01-cover-....png    pictures in upload order, cover first, then photos and views
  media/<title>-turntable.gif  the turntable animation (GIF or video), where the site takes it
  listing.md                 the form's fields in the site's order, ready to paste
  listing.json               the same as data
  README.md                  print card: size, volume, filament, rough time, settings,
                             parts list, assembly notes, credits
  LICENSE.txt                licence summary, link to the full text, third-party credits
  bom.md, bom.csv            hardware to buy and parts to print
  report.json                what the check found
```

Which model formats are written depends on the site (`files.include` in its target file):
MyMiniFactory gets STL only, the others 3MF, STL and STEP.

When the caller gives no picture of the model, four studio views are drawn in software
(iso cover, front, top, right) at the site's preferred size. Real photos of the print are
added with the kind `photo`; MakerWorld needs at least three, MyMiniFactory recommends one.

The turntable animation (image kinds `turntable-gif` and `turntable-video`) goes to `media/`
only when the site's `images.gif` / `images.video` allows it and it is within
`images.maxMediaMB`; otherwise it is left out with a warning (`media.not-allowed`,
`media.too-big`). Today only the generic ZIP takes a video; Printables, Thingiverse and
Cults3D take a GIF. `listing.md` lists the media files after the pictures.

`PackageOptions::progress(done, total, step, detail)` is called before each step (3MF, each
STL, STEP, each variant, pictures, media, texts, ZIP); returning `false` stops the build,
and the result has `cancelled = true` with the files written so far left in the folder.

## Listing metadata

Stored in the document (extra `"publish"`), so it travels with the `.mdl` file:
title, summary, Markdown description, tags, a generic category (and a site category per
target), licence, author, print settings (material, layer height, perimeters, infill,
supports and where, nozzle, printer, orientation, notes), variants (a name and parameter
values), photo paths, assembly notes, AI-assisted flag, paid flag and price.

Empty fields get defaults from the design: the title from the file name, a summary with
the size, a description skeleton, CC-BY-4.0, and print settings from the print layout's
profiles.

Variants recompute the design with other parameter values, so one listing can carry
S, M and L sizes.

## Licences and provenance

The licence list: CC0-1.0, CC-BY-4.0, CC-BY-SA-4.0, CC-BY-NC-4.0, CC-BY-NC-SA-4.0,
CC-BY-ND-4.0, CC-BY-NC-ND-4.0, CC-BY-3.0, GPL-3.0, CERN-OHL-S/W/P-2.0, MIT and "all rights
reserved" (standard digital file licence). Each has four flags: commercial use, derivatives,
share-alike, attribution.

Parts that came from somewhere else are recorded in the document extra `"provenance"`:
the feature or body, the source (a known source id or free text), title, URL, author,
licence and how the design uses it:

- `modified`: its geometry is in the published model and was changed (default);
- `included`: its geometry is in the published model unchanged;
- `reference`: it was only used to fit or measure; its body is left out of the files.

Known sources carry the terms that usually apply: GrabCAD community library (personal use,
no redistribution), Misumi CAD data (no modification or redistribution), component
manufacturer downloads, KiCad 3D models (CC-BY-SA-4.0 with the design exception), the
FreeCAD parts library (CC-BY-3.0), catalogue remixes (the original author's licence) and
own work or geometry drawn from a standard.

The checker reports:

| Case | Result |
|---|---|
| No or unknown listing licence | error |
| Non-commercial part in a paid listing | error |
| Non-commercial part, listing licence allows commercial use | error |
| No-derivatives or no-modification part, modified | error |
| Share-alike part, modified, different licence | error (CC-BY-SA-4.0 may go to GPL-3.0) |
| Share-alike part included unchanged | warning |
| Source without redistribution, in the files | error; the body is left out anyway |
| Unknown terms | warning |
| Attribution needed | info; README and LICENSE credit it |

This is a helper, not legal advice.

Every finding (`Issue`) has a stable `code` and its values in `args`; the library's
`message` stays in English (CLI, `report.json`). `issueCodes()` lists every code with the
meaning of its values; the app translates each code itself (`publish_i18n.cpp`), and the
self-test fails when a code has no translation.

## Catalogue targets

`resources/publish/targets/*.json`, compiled into the library: `printables`, `makerworld`,
`thingiverse`, `cults3d`, `myminifactory` and `generic`. Each file names the site, its
upload page, the form's fields in order with their limits, the licences the site offers and
their labels there, image rules (count, size, aspect, cover, real photos, renders, AI
images), file rules (formats, size per file, 3MF print profile) and notes.

The data was collected on 2026-12-28 from public help pages and secondary sources (field
`checked`). Rules marked `uncertain` only give warnings. Site rules change: check the form
and update the file. A folder of target files can add or replace targets
(`loadTargets(dir)`).

A target may carry translations of its texts for the app in `i18n.<language>`: `fields.<key>`
(the label on the site's form), `rules[]` and `notes[]` (same order as the English lists),
`licenseNote`, `paidNote`, `filesNote`, `maxFileNote`. Missing entries fall back to English.

Known limits:

- MakerWorld wants a 3MF *project with a slicer print profile*. The package's 3MF has
  plates and object names but no profile: open it in the slicer, slice once, save the
  project and upload that file.
- Cults3D asks for the price and licence on the second page of the form.
- MyMiniFactory takes files up to 100 MB each (500 MB with a premium account); paid
  objects are reviewed by hand.

## Parts list

Hardware comes from the features: an insert hole needs a heat-set insert of its size, a
nut trap a hex nut (ISO 4032), a bolt hole a screw (socket head for a counterbore,
countersunk for a countersink; the length is left to choose). Printed thread bolts and rods
are printed, not bought. Standard parts placed as bodies (screws, nuts, bearings, profiles,
motors, rails) are described by the parts package and are left out of the printed files. A
part whose size is left on "auto" (dropped into a hole) is listed with the size that fits the
hole, read from the computed model (`buildBom(model)`, `hardwareBom(model)`).

## In the app

**File > Publish...** (also on the Model and Print tabs) opens the publication panel on the right.
Everything in it is kept in the document (extras `publish` and `publish-app`), and each edit is one undo
step ("Edit listing").

- **Site**: Printables, MakerWorld, Cults3D, Thingiverse, MyMiniFactory or any site (generic ZIP), with a
  summary of that site's rules (files, pictures, real photos, print profile, free or paid).
- **Listing**: title and summary with the site's length limits, a Markdown description with
  **Draft from the Model** (size, parts, hardware from the parts list, variants; in English), tags with
  one-click suggestions, category, licence with what it lets others do (share, remix, sell, share-alike,
  credit) and its name on the site, print settings, variants (a name and parameters picked from the
  design's list, each with its own value), assembly notes, AI-assisted and paid flags.
- **Pictures**: **Make Renders** renders the cover in a demo scene (studio, desk, workbench, kitchen table,
  living-room wall, garage wall) plus studio views and the print orientation (see
  [rendering.md](rendering.md)), optionally a turntable video. Photos of the print are added with
  **Add Print Photos...**. The pictures are reordered by dragging; **Make Cover** puts one first. The
  site's picture rules are checked live ("3 real photos needed (now 0)"). The turntable GIF or video is
  listed below the pictures with whether the site takes it.
- **Sources**: the imported parts with their source and licence; double-click one to say where it is from.
- **Check & Build**: the live check (errors, warnings, information, each with a **Fix** button that goes to
  the field or tab) and **Build Package**, which builds the package on a background thread from a copy of
  the design (the window stays usable) into the chosen folder, optionally with a ZIP. A progress bar shows each
  step ("STL: lid.stl", "Variant L", "ZIP"); **Stop** ends the build after the current step.

After a build, **Upload Helper...** shows the site's upload page button, the steps, every listing field in
the site's order with a **Copy** button, and the package files: drag them from the list onto the browser's
upload form, or open the folder. Niveleer only opens the page in your browser; it never uploads.

The file list hands the dragged files over as local file URLs (`text/uri-list`), which Qt also offers to
Windows as a file drop (`CF_HDROP`), so several files can be dragged at once. The self-test checks both
through the clipboard; the real drag is checked by hand:

1. Build a package for a site and open **Upload Helper...**.
2. Select several files in the list (Ctrl or Shift click) and drag them onto the desktop or an Explorer
   window: copies of all of them must appear.
3. Open the site's upload page in the browser (**Open the Upload Page**) and drag the same files onto its
   drop zone: all of them must be accepted as uploads, not opened as a page.
4. Repeat with one picture and one model file, and in another browser.

**After an import** (STEP, STL, 3MF, ...) a small dialog asks where the part comes from: a known source or
free text, address, author, licence and how the design uses it (changed, used as is, only for fitting). It
writes the provenance entries (one per imported body) that the licence check reads. **Skip** leaves it
for later, and "Do not ask after imports" switches it off (setting `publish/askSource`). The dialog is
never shown in scripted runs or the self-test.

## Command line

```
niveleer-cli publish targets
niveleer-cli publish licenses
niveleer-cli publish info  bracket.mdl
niveleer-cli publish set   bracket.mdl license=CC-BY-4.0 "tags=bracket, wall" print.material=PETG \
                                       print.infill=25 "variant.Wide=width=60 mm" author=Me
niveleer-cli publish provenance bracket.mdl add source=kicad "title=USB-C socket" bodyId=f7 usage=reference
niveleer-cli publish check bracket.mdl --target makerworld --images photos/
niveleer-cli publish build bracket.mdl --target printables --out out/printables --zip
```

In `--images`, file names containing `cover`, `photo`, `orientation` or `turntable` get
that kind; the others are views. `--no-renders` skips the studio views. Output is JSON
(`--format pretty` indents it). `check` and `build` exit with 2 when the report has errors (`build` still
writes every file, so the package can be looked at); 3 means the package could not be written.

## Library entry points

```cpp
#include "modeler/publish/publish.h"
using namespace modeler::publish;

Listing l = withDefaults(readListing(doc), model, path);   // fill the panel
setField(l, "print.infill", "25");                           // or edit the struct
writeListing(doc, l);                                        // store (inside an undo step)

CheckReport r = checkListing(model, l, *findBuiltinTarget("makerworld"), images);

PackageOptions o;
o.targetId = "printables";
o.outDir = "out/printables";
o.documentPath = path;
o.images = {{"render/cover.png", "cover"}, {"photo1.jpg", "photo"}};
o.stepWriter = ...;          // the STEP exporter of the formats plugin
o.zip = true;
PackageResult p = buildPackage(model, o);

std::string d = draftDescription(model, l);                  // the panel's "Draft from the Model"
std::vector<ListingBlock> fields =                           // the upload helper's fields,
    listingBlocks(p.listing, *findBuiltinTarget("printables")); // in the site's order
```
