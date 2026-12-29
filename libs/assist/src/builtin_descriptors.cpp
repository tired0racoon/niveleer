// Descriptors of the built-in feature types, so that an assistant learns their
// parameters the same way it learns those of generators and plugins. They
// follow the parameter names the features read (libs/features/src); the test
// "every registered type is described" keeps the list complete.
// SPDX-License-Identifier: MIT
#include "modeler/assist/assist.h"

namespace modeler::assist {

namespace {

using features::CommandDescriptor;
using features::CommandInput;
using features::InputKind;

CommandInput in(std::string key, InputKind kind, Json def, std::string tooltip) {
    CommandInput i;
    i.key = std::move(key);
    i.label = i.key;
    i.kind = kind;
    i.defaultValue = std::move(def);
    i.tooltip = std::move(tooltip);
    return i;
}
CommandInput len(std::string key, const char* def, std::string tip) { return in(std::move(key), InputKind::Length, def, std::move(tip)); }
CommandInput ang(std::string key, const char* def, std::string tip) { return in(std::move(key), InputKind::Angle, def, std::move(tip)); }
CommandInput opt(CommandInput i) {
    i.optional = true;
    return i;
}
CommandInput many(CommandInput i) {
    i.multiple = true;
    return i;
}
CommandInput choice(std::string key, std::vector<std::string> values, std::string def, std::string tip) {
    CommandInput i = in(std::move(key), InputKind::Choice, def, std::move(tip));
    for (auto& v : values) i.choices.push_back({v, v});
    return i;
}
CommandInput point(std::string key, std::string tip, Json def = Json::array({0, 0, 0})) {
    return in(std::move(key), InputKind::Point, std::move(def), std::move(tip));
}
CommandInput vector(std::string key, Json def, std::string tip) {
    return in(std::move(key), InputKind::Point, std::move(def), "Direction [x, y, z], plain numbers. " + tip);
}
CommandInput refs(std::string key, InputKind kind, std::string tip) {
    return many(in(std::move(key), kind, Json(), std::move(tip)));
}
CommandInput ref(std::string key, InputKind kind, std::string tip) { return in(std::move(key), kind, Json(), std::move(tip)); }
CommandInput text(std::string key, Json def, std::string tip) { return in(std::move(key), InputKind::Text, std::move(def), std::move(tip)); }
CommandInput flag(std::string key, bool def, std::string tip) { return in(std::move(key), InputKind::Flag, def, std::move(tip)); }
CommandInput integer(std::string key, int def, std::string tip) { return in(std::move(key), InputKind::Integer, def, std::move(tip)); }

// operation + targets of the features that make a solid (see applyResult).
void addOperation(CommandDescriptor& d) {
    d.inputs.push_back(choice("operation", {"new", "join", "cut", "intersect"}, "new",
                              "new: a new body; join/cut/intersect: combined with the targets"));
    d.inputs.push_back(opt(refs("targets", InputKind::Body,
                                "Bodies to join/cut/intersect; empty: the bodies the new solid touches or overlaps")));
}

CommandDescriptor make(std::string type, std::string name, std::string group, std::string description,
                       std::vector<CommandInput> inputs) {
    CommandDescriptor d;
    d.id = "builtin." + type;
    d.featureType = std::move(type);
    d.name = std::move(name);
    d.group = std::move(group);
    d.description = std::move(description);
    d.inputs = std::move(inputs);
    return d;
}

std::vector<CommandDescriptor> build() {
    std::vector<CommandDescriptor> v;
    const char* profileTip = "Closed regions: \"<sketchId>|<profileKey>\" (see inspect) or \"<bodyId>|<face>\" of a flat face";
    const char* curveTip = "Curves: \"<sketchId>|<curveId>\" or \"<bodyId>|<edge>\"";

    // ----- Primitives -----
    v.push_back(make("box", "Box", "Primitives", "Axis-aligned box from a corner.",
                     {point("corner", "Corner with the smallest x, y, z"), len("width", "20 mm", "Size along X"),
                      len("depth", "20 mm", "Size along Y"), len("height", "20 mm", "Size along Z")}));
    v.push_back(make("cylinder", "Cylinder", "Primitives", "Cylinder standing on the centre of its base.",
                     {point("center", "Centre of the base"), vector("axis", Json::array({0, 0, 1}), "Up direction"),
                      len("radius", "10 mm", "Radius"), len("height", "20 mm", "Height along the axis")}));
    v.push_back(make("sphere", "Sphere", "Primitives", "Sphere.",
                     {point("center", "Centre"), len("radius", "10 mm", "Radius")}));
    v.push_back(make("cone", "Cone", "Primitives", "Cone or truncated cone standing on its base.",
                     {point("center", "Centre of the base"), vector("axis", Json::array({0, 0, 1}), "Up direction"),
                      len("radius", "10 mm", "Base radius"), len("topRadius", "0 mm", "Top radius (0: a point)"),
                      len("height", "20 mm", "Height")}));
    v.push_back(make("torus", "Torus", "Primitives", "Ring.",
                     {point("center", "Centre"), vector("axis", Json::array({0, 0, 1}), "Axis of the ring"),
                      len("radius", "20 mm", "Distance from the centre to the middle of the tube"),
                      len("tubeRadius", "5 mm", "Radius of the tube")}));

    // ----- Construction -----
    v.push_back(make("construction_plane", "Plane", "Construction",
                     "A plane for sketches and mirrors: from a plane, a flat face (offset, tilted), across an edge or a round face.",
                     {text("plane", "XY", "XY, XZ, YZ, a plane id, \"<body>|<face>\" or an edge/curve reference"),
                      opt(len("offset", "0 mm", "Shift along the normal")), opt(ang("angle", "0 deg", "Tilt about the hinge")),
                      opt(choice("hinge", {"x", "y"}, "x", "Axis of the base plane the tilt turns about")),
                      opt(in("position", InputKind::Number, 0.0, "0..1 along the curve, when plane is a curve"))}));
    v.push_back(make("construction_axis", "Axis", "Construction", "An axis for revolves and circular patterns.",
                     {text("ref", "Z", "X, Y, Z, an axis id, a straight sketch line, a straight/circular edge or a round face"),
                      opt(text("ref2", "", "A second plane: the axis is where plane `ref` and `ref2` meet"))}));
    v.push_back(make("construction_point", "Point", "Construction", "A point for holes and placements.",
                     {opt(text("ref", "", "A point id, sketch curve, edge or face (its centre); empty: position")),
                      point("position", "Position when ref is empty"),
                      opt(point("translate", "Moves the point from there"))}));

    // ----- Sketch and solids from sketches -----
    v.push_back(make("sketch", "Sketch", "Sketch",
                     "2D curves on a plane with constraints and dimensions; closed regions become profiles.",
                     {text("plane", "XY", "XY, XZ, YZ, a plane id or \"<body>|<face>\" of a flat face"),
                      opt(len("offset", "0 mm", "Shift along the plane normal")),
                      flag("aligned", true, "Sketch axes follow the world axes (true for new sketches)"),
                      text("sketch", Json::object(), "{points, curves, constraints}: see the guide")}));
    {
        auto d = make("extrude", "Extrude", "Solid", "Pushes profiles along their normal into a solid.",
                      {refs("profiles", InputKind::Face, profileTip), len("distance", "10 mm", "Distance; negative goes the other way"),
                       choice("extent", {"one", "symmetric", "two", "to"}, "one",
                              "one side, symmetric about the sketch, two distances, or up to a face/body"),
                       opt(len("distance2", "5 mm", "Second side (extent two)")),
                       opt(ang("taper", "0 deg", "Draft of the side walls")),
                       opt(text("toObject", "", "Extent to: \"<body>|<face>\" or a body id"))});
        addOperation(d);
        v.push_back(std::move(d));
    }
    {
        auto d = make("revolve", "Revolve", "Solid", "Turns profiles about an axis.",
                      {refs("profiles", InputKind::Face, profileTip),
                       text("axis", "Y", "X, Y, Z, an axis id, a sketch line \"<sketch>|<line>\" or a straight edge"),
                       opt(ang("angle", "360 deg", "Angle"))});
        addOperation(d);
        v.push_back(std::move(d));
    }
    {
        auto d = make("sweep", "Sweep", "Solid", "Moves profiles along a path.",
                      {refs("profiles", InputKind::Face, profileTip), refs("path", InputKind::Edge, curveTip)});
        addOperation(d);
        v.push_back(std::move(d));
    }
    {
        auto d = make("loft", "Loft", "Solid", "A solid through profiles in order.",
                      {refs("profiles", InputKind::Face, "Sections in order; same form as extrude profiles"),
                       opt(flag("ruled", false, "Straight between sections"))});
        addOperation(d);
        v.push_back(std::move(d));
    }
    {
        auto d = make("hole", "Hole", "Solid", "Drills a hole (simple, counterbore, countersink) into the bodies it reaches.",
                      {point("center", "Point on the surface where the hole starts"),
                       opt(text("centerRef", "", "Instead of center: a point id, a circular edge, a face (its centre)")),
                       vector("direction", Json::array({0, 0, -1}), "Drilling direction (into the material)"),
                       len("diameter", "5 mm", "Diameter"), len("depth", "10 mm", "Depth"),
                       choice("holeType", {"simple", "counterbore", "countersink"}, "simple", "Kind"),
                       opt(len("cbDiameter", "9 mm", "Counterbore diameter")), opt(len("cbDepth", "3 mm", "Counterbore depth")),
                       opt(len("csDiameter", "9 mm", "Countersink diameter")), opt(ang("csAngle", "90 deg", "Countersink angle"))});
        d.inputs.push_back(choice("operation", {"cut"}, "cut", "Always cut"));
        d.inputs.push_back(opt(refs("targets", InputKind::Body, "Bodies to drill; empty: those the hole overlaps")));
        v.push_back(std::move(d));
    }

    // ----- Changing bodies -----
    v.push_back(make("combine", "Combine", "Modify", "Join, cut or intersect bodies.",
                     {ref("target", InputKind::Body, "Body that keeps its id"), refs("tools", InputKind::Body, "Other bodies"),
                      choice("operation", {"join", "cut", "intersect"}, "join", "Operation"),
                      opt(flag("keepTools", false, "Keep the tool bodies"))}));
    v.push_back(make("split_body", "Split Body", "Modify", "Cuts a body in pieces with a plane or another body.",
                     {ref("target", InputKind::Body, "Body to split"), opt(ref("tool", InputKind::Body, "Cutting body; empty: the plane")),
                      point("origin", "A point of the cutting plane"), vector("normal", Json::array({0, 0, 1}), "Plane normal")}));
    v.push_back(make("fillet", "Fillet", "Modify", "Rounds edges.",
                     {refs("edges", InputKind::Edge, "\"<body>|<edge>\" references or an @edges selector"),
                      len("radius", "2 mm", "Radius")}));
    v.push_back(make("chamfer", "Chamfer", "Modify", "Bevels edges.",
                     {refs("edges", InputKind::Edge, "\"<body>|<edge>\" references or an @edges selector"),
                      len("distance", "1 mm", "Distance from the edge")}));
    v.push_back(make("shell", "Shell", "Modify", "Hollows a body, leaving walls; the picked faces are opened.",
                     {refs("faces", InputKind::Face, "Faces to remove (\"<body>|<face>\"); empty with body: a closed hollow"),
                      opt(ref("body", InputKind::Body, "The body, when faces is empty")),
                      len("thickness", "2 mm", "Wall thickness")}));
    v.push_back(make("draft", "Draft", "Modify", "Tilts faces for moulding.",
                     {refs("faces", InputKind::Face, "Faces to tilt"), vector("pull", Json::array({0, 0, 1}), "Pull direction"),
                      point("neutral", "A point of the plane that stays put"), ang("angle", "3 deg", "Tilt")}));
    v.push_back(make("split_face", "Split Face", "Modify", "Divides faces with a plane, without cutting the body.",
                     {refs("faces", InputKind::Face, "Faces to split"), text("plane", "XY", "Plane reference"),
                      opt(len("offset", "0 mm", "Shift of the plane"))}));
    v.push_back(make("move", "Move", "Modify", "Moves and turns bodies (rotation first, then the shift).",
                     {refs("bodies", InputKind::Body, "Bodies"), point("translate", "Shift [dx, dy, dz]"),
                      opt(point("pivot", "Centre of the rotation")), opt(vector("axis", Json::array({0, 0, 1}), "Rotation axis")),
                      opt(ang("angle", "0 deg", "Rotation")), opt(flag("copy", false, "Move a copy, keep the original")),
                      opt(text("sketches", Json::array(), "Ids of sketches that go along, [\"f1\"]; the others stay"))}));
    v.push_back(make("mirror", "Mirror", "Pattern", "Mirrored copies of bodies.",
                     {refs("bodies", InputKind::Body, "Bodies"), text("plane", "YZ", "Mirror plane reference"),
                      opt(flag("join", false, "Join each copy with its original"))}));
    v.push_back(make("pattern_rect", "Rectangular Pattern", "Pattern", "Copies in rows and columns.",
                     {refs("bodies", InputKind::Body, "Bodies"), vector("direction", Json::array({1, 0, 0}), "First direction"),
                      integer("count", 3, "Instances along the first direction (with the original)"),
                      len("spacing", "10 mm", "Step along the first direction"),
                      opt(vector("direction2", Json::array({0, 1, 0}), "Second direction")),
                      opt(integer("count2", 1, "Instances along the second direction")),
                      opt(len("spacing2", "10 mm", "Step along the second direction")),
                      opt(flag("join", false, "Join the copies with the original"))}));
    v.push_back(make("pattern_circ", "Circular Pattern", "Pattern", "Copies around an axis.",
                     {refs("bodies", InputKind::Body, "Bodies"), text("axis", "Z", "Axis reference"),
                      integer("count", 6, "Instances with the original"), opt(ang("angle", "360 deg", "Total angle")),
                      opt(flag("join", false, "Join the copies with the original"))}));
    v.push_back(make("remove", "Remove", "Modify", "Takes bodies out of the model from here on.",
                     {refs("bodies", InputKind::Body, "Bodies")}));
    v.push_back(make("import", "Import", "Modify", "A body brought in from a file (made by importers, not by hand).",
                     {text("brep", "", "OpenCascade BREP text"), opt(text("name", "", "Body name"))}));

    // ----- Surfaces -----
    v.push_back(make("surface_extrude", "Surface Extrude", "Surface", "A sheet swept from curves.",
                     {refs("curves", InputKind::Edge, curveTip), len("distance", "10 mm", "Distance"),
                      opt(vector("direction", Json::array({0, 0, 1}), "Default: the sketch normal"))}));
    v.push_back(make("surface_revolve", "Surface Revolve", "Surface", "A sheet turned about an axis.",
                     {refs("curves", InputKind::Edge, curveTip), text("axis", "Z", "Axis reference"),
                      opt(ang("angle", "360 deg", "Angle"))}));
    v.push_back(make("surface_loft", "Surface Loft", "Surface", "A sheet through sections.",
                     {refs("sections", InputKind::Edge, "Curve refs; consecutive refs of one sketch or body form one section")}));
    v.push_back(make("patch", "Patch", "Surface", "A sheet that fills a closed loop of curves.",
                     {refs("boundary", InputKind::Edge, curveTip)}));
    v.push_back(make("stitch", "Stitch", "Surface", "Sews sheets into one (a solid when closed).",
                     {refs("bodies", InputKind::Body, "At least two sheets"), opt(len("tolerance", "0.01 mm", "Gap to close"))}));
    v.push_back(make("thicken", "Thicken", "Surface", "Gives a sheet a thickness.",
                     {ref("body", InputKind::Body, "Sheet"), len("thickness", "2 mm", "Thickness"),
                      opt(flag("both", false, "Half to each side"))}));
    v.push_back(make("offset_surface", "Offset Surface", "Surface", "A copy of sheets at a distance.",
                     {refs("bodies", InputKind::Body, "Sheets"), len("distance", "2 mm", "Distance")}));
    v.push_back(make("extend_surface", "Extend Surface", "Surface", "Grows a sheet past its edges.",
                     {ref("body", InputKind::Body, "Sheet"), len("distance", "5 mm", "Distance")}));
    v.push_back(make("trim_surface", "Trim Surface", "Surface", "Cuts a sheet with a solid or a plane.",
                     {ref("body", InputKind::Body, "Sheet"), opt(ref("tool", InputKind::Body, "Cutting solid; empty: plane")),
                      opt(choice("keep", {"outside", "inside"}, "outside", "With a tool: the part to keep")),
                      opt(text("plane", "XY", "Without a tool: the cutting plane")),
                      opt(flag("flip", false, "Keep the other side"))}));
    v.push_back(make("mesh_to_brep", "Mesh to B-rep", "Surface", "Turns mesh bodies into faces that features can use.",
                     {refs("bodies", InputKind::Body, "Mesh bodies")}));
    return v;
}

}  // namespace

const std::vector<CommandDescriptor>& builtinDescriptors() {
    static const std::vector<CommandDescriptor> all = build();
    return all;
}

}  // namespace modeler::assist
