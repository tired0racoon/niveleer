// The feature catalogue and the guide an assistant reads once per session.
// SPDX-License-Identifier: MIT
#include "modeler/assist/assist.h"

#include <map>
#include <set>
#include <stdexcept>

namespace modeler::assist {

namespace {

// Descriptor per feature type: built-ins first, then generators and plugins.
std::map<std::string, const features::CommandDescriptor*> byType(const std::vector<features::CommandDescriptor>& extra) {
    std::map<std::string, const features::CommandDescriptor*> out;
    for (const auto& d : builtinDescriptors()) out.emplace(d.featureType, &d);
    for (const auto& d : extra)
        if (!d.featureType.empty()) out.emplace(d.featureType, &d);
    return out;
}

Json describe(const features::CommandDescriptor& d) {
    Json inputs = Json::array();
    for (const auto& i : d.inputs) {
        Json j = {{"key", i.key}, {"kind", features::toString(i.kind)}};
        if (!i.defaultValue.is_null()) j["default"] = i.defaultValue;
        if (i.multiple) j["list"] = true;
        if (i.optional) j["optional"] = true;
        if (i.min) j["min"] = *i.min;
        if (i.max) j["max"] = *i.max;
        if (!i.choices.empty()) {
            j["choices"] = Json::array();
            for (const auto& c : i.choices) j["choices"].push_back(c.value);
        }
        if (!i.visibleWhenKey.empty()) j["when"] = i.visibleWhenKey + "=" + i.visibleWhenValue;
        if (!i.tooltip.empty()) j["about"] = i.tooltip;
        else if (i.label != i.key) j["about"] = i.label;
        inputs.push_back(std::move(j));
    }
    Json out = {{"type", d.featureType}, {"name", d.name}, {"group", d.group}, {"about", d.description}, {"params", inputs}};
    if (!d.fixedParams.empty()) out["fixedParams"] = d.fixedParams;
    return out;
}

}  // namespace

Json catalog(const features::FeatureRegistry& registry, const std::vector<features::CommandDescriptor>& extra,
             const std::string& type) {
    const auto described = byType(extra);
    if (!type.empty()) {
        auto it = described.find(type);
        if (it == described.end() || !registry.find(type)) {
            if (registry.find(type)) return {{"type", type}, {"about", "No description of its parameters is available"}};
            throw std::runtime_error("Unknown feature type '" + type + "'. Call types without a type to list them.");
        }
        return describe(*it->second);
    }
    Json list = Json::array();
    for (const auto& t : registry.types()) {
        auto it = described.find(t);
        if (it == described.end()) {
            list.push_back({{"type", t}});
            continue;
        }
        list.push_back({{"type", t}, {"group", it->second->group}, {"about", it->second->description}});
    }
    return list;
}

std::vector<std::string> undescribedTypes(const features::FeatureRegistry& registry,
                                          const std::vector<features::CommandDescriptor>& extra) {
    const auto described = byType(extra);
    std::vector<std::string> out;
    for (const auto& t : registry.types())
        if (!described.count(t)) out.push_back(t);
    return out;
}

const std::string& guide() {
    static const std::string text = R"GUIDE(# Building models in Niveleer

A design is a timeline of features. Each feature has a type, params and an id
("f3"). Geometry is recomputed from the timeline; you edit the timeline, never
the geometry. Units: mm and deg. Lengths are expressions: "20 mm", "width/2",
"2*wall + 1 mm" (document parameters by name); plain numbers are mm.

## Loop
1. `inspect` - timeline health, bodies (id, name, volume, box, looks), sketch
   profiles; {"feature": "f2"} adds its params, "all" those of every feature.
2. `types` - feature types; `types` with a type - its params.
3. `apply` - one batch of edits (all or nothing). Read the report: every
   feature you touched must be "ok". On error nothing was changed: fix and retry.
4. `render` - look at the result (view "sheet" shows four views). Check it.
Prefer one apply with many ops over many small calls.

## References
- Body: its id, e.g. "f1", or in selectors and property ops its name ("Lid"); a feature that makes several bodies: "f5.b1", ...
  ("f5.*" = all of them, in body lists).
- Face / edge: "<bodyId>|<name>", e.g. "f1|f1:zmax", "f1|f1:xmax|f1:ymax".
  Names stay stable across edits; get them from inspect {"body": "f1"} or
  use a selector.
- Planes: "XY", "XZ" (front, normal -Y), "YZ" (right, normal +X), a
  construction plane id, or "<body>|<face>" of a flat face.
- Axes: "X", "Y", "Z", an axis id, "<sketch>|<line>", or a straight/round edge.
- Profiles (closed regions of a sketch): "<sketchId>|<key>"; the key lists
  the bounding curves ("c1" for a circle, "l1,l2,l3,l4" for a rectangle,
  "c1,l1,l2,l3,l4" for a rectangle with a circular hole). inspect lists them.

## Selectors (resolved on the geometry when the op runs)
- "@profiles(sk)", "@profiles(sk, largest|smallest|<curveId>)"
- "@faces(b, +z)" flat faces facing +Z; also all, plane, cylinder, round
- "@face(b, +z)" the outermost flat face facing +Z (the top), one reference
- "@edges(b, z)" straight edges along Z; also x, y, line, circle, all;
  "@edges(b, +z)" the edges of the top face
- "@selection", "@selection(edges)" what the user picked (open window only)
A selector may stand for a whole list param or be one item of a list.

## apply
{"ops": [ ... ]}, ops run in order:
- {"op": "add", "type": "box", "name": "Plate", "as": "plate", "params": {...}}
  "as" gives an alias; later ops write "${plate}" for its id, also inside
  strings: "${plate}|f1:zmax". Missing params take their defaults.
- {"op": "edit", "feature": "f3" | "${alias}" | "Plate", "params": {...}} merges params
- {"op": "remove" | "suppress" | "unsuppress", "feature": ...}
- {"op": "rename", "feature": ..., "name": "..."}
- {"op": "move", "feature": ..., "index": 0}
- {"op": "marker", "index": 3} roll back the timeline (features after it are off)
- {"op": "sketch", "feature": "f2", "set": {"k5": "30 mm", "p1": [0, 5], "c1": 4},
  "add": {"points": [], "curves": [], "constraints": []}, "remove": ["l3"]}
  changes dimensions (by constraint id), points, radii without sending the sketch
- {"op": "parameter", "name": "wall", "expression": "2 mm", "comment": "..."}
- {"op": "rename_parameter", "name": "wall", "to": "thickness"} with all its uses
- {"op": "remove_parameter", "name": "wall"}
Options: "dryRun": true (report only), "keepErrors": true (keep failing edits).

## Properties of what exists (ops of the same apply; mix them freely)
"body" takes an id, "${alias}", a name, a list or "all". null clears a value.
- {"op": "body", "body": "f1", "name": "Lid", "color": "#c0392b", "material": "steel", "visible": true}
  color: the 3D view and 3MF; material (or {"preset", "color"}): render pictures,
  in the material's own colour unless one is given in the same op;
  "name": null gives the automatic name back; "look": null clears all looks
- {"op": "visibility", "only": "f1"} or "hide" / "show": [...] or "all"
- {"op": "face", "faces": "@face(f1, +z)", "color": "#fff", "texture": {"pattern": "knurl",
  "scale": 2, "depth": 0.6, "rotation": 0, "invert": false}} (pattern "image" needs "image": path)
- {"op": "print", "printer": "generic-256", "material": "generic-petg", "process": "fine-0.12", "spacing": 5}
- {"op": "place", "body": "f1", "plate": 2, "rest": "auto-flat" | "auto-overhang" | "as-designed",
  "rotation": 90, "x": 60, "y": 60, "pinned": true, "excluded": false}; "face": "@face(f1, -z)" lies on that face
- {"op": "arrange", "unpin": true} spreads the parts over the plates
- {"op": "render", "scene": "desk", "light": "soft", "lightTurn": 30, "brightness": 0.5, "quality": "best",
  "floor": true, "references": true, "side": "@face(f1, -z)", "turn": 15, "shift": [0, 0]}
- {"op": "publish", "title": "...", "summary": "...", "description": "...", "tags": [...], "addTags": [...],
  "category": "tools", "license": "CC-BY-4.0", "print": {"infill": 20}, "variants": {"L": {"width": "80 mm"}}}
- {"op": "check_settings", "minWall": 1.2, "checks": {"overhangs": {"enabled": false}}}
- {"op": "customize", "parameter": "width", "min": 20, "max": 90, "step": 5, "label": "Width"} ("on": false removes)
Wrong names are answered with the valid ones. `report` reads: "print" (plates,
mass, filament; "choices": true lists profiles), "check" (printability problems,
some with an "op" that fixes them), "render", "publish" (listing and its problems).

"Name the bodies": inspect, look at `render` (labels are body ids), then
{"ops": [{"op": "body", "body": "f1", "name": "Base"}, {"op": "body", "body": "f3", "name": "Lid"}]}

## Sketch params
{"plane": "XY", "aligned": true, "sketch": {
  "points": [{"id": "p1", "x": 0, "y": 0}, ...],
  "curves": [{"id": "l1", "type": "line", "a": "p1", "b": "p2"},
             {"id": "c1", "type": "circle", "c": "p5", "r": 4},
             {"id": "a1", "type": "arc", "c": "p6", "a": "p7", "b": "p8"},  (counter-clockwise a->b)
             {"id": "s1", "type": "spline", "pts": ["p1", "p2", "p3"]}],
  "constraints": [{"id": "k1", "type": "horizontal", "refs": ["l1"]},
                  {"id": "k2", "type": "length", "refs": ["l1"], "value": "width"}]}}
Coordinates are in the sketch plane (mm). Lines that share points close a
region. Constraints are optional: exact coordinates are enough; add dimensions
("length", "radius", "diameter", "distance", "hdistance", "vdistance", "angle")
when a size should follow a parameter. Geometric: coincident, horizontal,
vertical, parallel, perpendicular, tangent, equal, concentric, fix, midpoint,
pointOnCurve, symmetric.

## Example: a plate with a hole and rounded corners
{"ops": [
 {"op": "parameter", "name": "t", "expression": "4 mm"},
 {"op": "add", "type": "box", "as": "plate",
  "params": {"width": "60 mm", "depth": "40 mm", "height": "t"}},
 {"op": "add", "type": "hole", "params": {"center": ["30 mm", "20 mm", "t"],
  "diameter": "6 mm", "depth": "t + 1 mm"}},
 {"op": "add", "type": "fillet", "params": {"edges": "@edges(${plate}, z)", "radius": "3 mm"}}]}

## Good practice
- Put sizes the user may change into parameters.
- Make holes and cuts with operation "cut" on the feature, not separate bodies.
- After fillets and shells, check `render` and the volumes in the report.
- In the open window, edits are undoable steps; tell the user what you changed.
)GUIDE";
    return text;
}

}  // namespace modeler::assist

namespace modeler::assist {

std::string skillMarkdown(const std::string& cli) {
    const std::string q = cli.find(' ') != std::string::npos ? "\"" + cli + "\"" : cli;
    std::string s = R"(---
name: niveleer-modeling
description: Use when the user asks to create, change, check or export a 3D model, part or design in Niveleer (parametric CAD for 3D printing), to name, colour, hide, arrange for printing or describe its bodies, or mentions a .mdl design. Drives niveleer-cli: batch edits, reports and pictures, on a design file or on the design open in the Niveleer window.
---

# Niveleer modeling

Run niveleer-cli with the Bash tool. "live" in place of a file works on the
design open in the Niveleer window: the user sees each change and can undo it,
and "@selection" refers to what they picked.

    CLI=)" + q + R"(
    $CLI inspect live                      # what is open, health, bodies, profiles
    $CLI inspect live --options '{"body":"f1"}'   # faces and edges of one body
    $CLI inspect live --options '{"feature":"f2"}' # params of one feature
    $CLI report live print                 # plates and filament; also check, render, publish
    $CLI types / $CLI types fillet         # feature types / params of one type
    $CLI apply live ops.json --options '{"png":"check.png","render":"sheet"}'
    $CLI render live view.png --options '{"view":"iso"}'
    $CLI live screenshot shot.png          # the view as the user sees it
    $CLI live select --options '{"refs":["f1|f1:zmax"]}'   # point at something
    $CLI live view --options '{"view":"iso","mode":"print"}'   # turn the camera, model/print/render
    $CLI new part.mdl; $CLI apply part.mdl ops.json        # work on a file instead
    $CLI export part.mdl part.stl

Every command prints JSON. apply is all or nothing: on an error nothing changed;
read "error" and "failedOp", fix the op and run it again. After an apply, look
at the picture (Read the png) before saying the model is right.
Write ops to a file in a temporary folder rather than inline, to avoid quoting
trouble in the shell.

apply also changes what exists: names, colours, materials and visibility of
bodies, face textures, the print layout, render scene and publishing texts (see
"Properties of what exists"). So "name the bodies" is one apply with "body" ops.

)";
    return s + guide();
}

}  // namespace modeler::assist
