// Command descriptors of the mesh library (groups "Mesh" and "Textures").
// Icons are original 24x24 line drawings.
// SPDX-License-Identifier: MIT
#include "modeler/mesh/features.h"
#include "modeler/mesh/texture.h"

namespace modeler::mesh {

using features::CommandArrow;
using features::CommandDescriptor;
using features::CommandInput;
using features::InputKind;

namespace {

std::string svg(const std::string& body) {
    return "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" "
           "stroke-width=\"1.6\" stroke-linecap=\"round\" stroke-linejoin=\"round\">" +
           body + "</svg>";
}

// Two overlapping triangle-faceted blobs, the overlap removed.
const char* kMeshBooleanIcon =
    "<path d=\"M3 15 L8 6 L14 9 L13 17 Z\"/><path d=\"M10 11 L17 7 L21 14 L15 19 Z\" stroke-dasharray=\"2 1.5\"/>"
    "<path d=\"M8 6 L13 17 M3 15 L14 9\"/>";
// A framed picture with a sun and hills, light behind it.
const char* kLithophaneIcon =
    "<rect x=\"4\" y=\"4\" width=\"16\" height=\"16\" rx=\"1\"/><circle cx=\"9\" cy=\"9\" r=\"2\"/>"
    "<path d=\"M5 18 L10 13 L13 16 L16 12 L19 16\"/><path d=\"M2 7 V17\" stroke-dasharray=\"1 2\"/>";
// A raised mountain on a plate.
const char* kReliefIcon = "<path d=\"M2 19 H22 V21 H2 Z\"/><path d=\"M4 19 L9 10 L12 14 L15 8 L20 19\"/>";
// A block cut in two with a pin across the cut.
const char* kSplitIcon =
    "<path d=\"M3 6 H10 V18 H3 Z\"/><path d=\"M14 6 H21 V18 H14 Z\"/><path d=\"M8 12 H16\" stroke-width=\"2.6\"/>"
    "<path d=\"M12 3 V21\" stroke-dasharray=\"2 2\"/>";
// Diamond knurl on a square face.
const char* kTextureIcon =
    "<rect x=\"3\" y=\"3\" width=\"18\" height=\"18\" rx=\"1\"/><path d=\"M3 9 L9 3 M3 15 L15 3 M3 21 L21 3 M9 21 L21 9 "
    "M15 21 L21 15\"/><path d=\"M3 15 L9 21 M3 9 L15 21 M3 3 L21 21 M9 3 L21 15 M15 3 L21 9\"/>";
// A face with an eraser stroke.
const char* kTextureClearIcon =
    "<rect x=\"3\" y=\"3\" width=\"18\" height=\"18\" rx=\"1\"/><path d=\"M3 9 L9 3 M3 15 L15 3\"/>"
    "<path d=\"M10 20 L20 10 M13 21 L21 13\" stroke-width=\"2.4\"/>";
// A paint drop over a cube.
const char* kColorIcon =
    "<path d=\"M4 9 L12 5 L20 9 L12 13 Z\"/><path d=\"M4 9 V16 L12 20 V13\"/><path d=\"M20 9 V12\"/>"
    "<path d=\"M18 14 C18 14 21 17 21 18.5 A3 3 0 0 1 15 18.5 C15 17 18 14 18 14 Z\"/>";

CommandInput length(const std::string& key, const std::string& label, const std::string& def, double min,
                    const std::string& tip) {
    CommandInput in;
    in.key = key;
    in.label = label;
    in.kind = InputKind::Length;
    in.defaultValue = def;
    in.min = min;
    in.tooltip = tip;
    return in;
}

CommandInput input(const std::string& key, const std::string& label, InputKind kind, nlohmann::json def,
                   const std::string& tip, bool multiple = false, bool optional = false) {
    CommandInput in;
    in.key = key;
    in.label = label;
    in.kind = kind;
    in.defaultValue = std::move(def);
    in.tooltip = tip;
    in.multiple = multiple;
    in.optional = optional;
    return in;
}

CommandInput visibleWhen(CommandInput in, const std::string& key, const std::string& value) {
    in.visibleWhenKey = key;
    in.visibleWhenValue = value;
    return in;
}

std::vector<CommandInput> imageInputs() {
    return {input("image", "Image", InputKind::Text, "",
                  "A PGM or BMP file next to the document; the application can also embed PNG and JPEG as imageData")};
}

}  // namespace

std::vector<CommandDescriptor> meshCommands() {
    std::vector<CommandDescriptor> out;

    {
        CommandDescriptor d;
        d.id = "mesh.boolean";
        d.name = "Mesh Combine";
        d.description = "Joins, cuts or intersects bodies as triangle meshes. Fast and robust for imported STL models.";
        d.group = "Mesh";
        d.icon = svg(kMeshBooleanIcon);
        d.featureType = "mesh_boolean";
        CommandInput op = input("operation", "Operation", InputKind::Choice, "join", "What to do with the tools");
        op.choices = {{"join", "Join"}, {"cut", "Cut"}, {"intersect", "Intersect"}};
        d.inputs = {input("target", "Target", InputKind::Body, nullptr, "The body that keeps the result"),
                    input("tools", "Tools", InputKind::Body, nullptr, "Bodies combined into the target", true),
                    op,
                    input("keepTools", "Keep tools", InputKind::Flag, false, "Keep the tool bodies after the operation"),
                    length("deflection", "Mesh accuracy", "0.02 mm", 0.001,
                           "Largest gap between curved faces and their triangles")};
        out.push_back(std::move(d));
    }
    {
        CommandDescriptor d;
        d.id = "mesh.lithophane";
        d.name = "Lithophane";
        d.description = "A plate whose thickness follows a picture, so it shows the picture when lit from behind.";
        d.group = "Mesh";
        d.icon = svg(kLithophaneIcon);
        d.featureType = "lithophane";
        d.inputs = imageInputs();
        CommandInput shape = input("shape", "Shape", InputKind::Choice, "flat", "Flat plate or bent round an axis");
        shape.choices = {{"flat", "Flat"}, {"curved", "Curved"}};
        CommandInput arc = input("arcAngle", "Arc angle", InputKind::Angle, "120 deg", "How far the curved plate goes round");
        arc.min = 1;
        arc.max = 359;
        const std::vector<CommandInput> rest{
            length("width", "Width", "100 mm", 5, "Width of the picture"),
            shape,
            visibleWhen(arc, "shape", "curved"),
            length("minThickness", "Thinnest", "0.8 mm", 0.2, "Thickness where the picture is white"),
            length("maxThickness", "Thickest", "3 mm", 0.4, "Thickness where the picture is black"),
            input("negative", "Negative", InputKind::Flag, false, "White parts thick, black parts thin"),
            length("border", "Frame", "3 mm", 0, "Width of the frame around the picture; 0 for none"),
            length("resolution", "Detail", "0.5 mm", 0.1, "Distance between height samples"),
            input("origin", "Position", InputKind::Point, nlohmann::json::array({0, 0, 0}), "Corner of the plate", false, true)};
        d.inputs.insert(d.inputs.end(), rest.begin(), rest.end());
        d.arrows = {{"width", "origin", "x"}};
        out.push_back(std::move(d));
    }
    {
        CommandDescriptor d;
        d.id = "mesh.relief";
        d.name = "Relief";
        d.description = "A plate with a picture raised on it: white high, black low.";
        d.group = "Mesh";
        d.icon = svg(kReliefIcon);
        d.featureType = "relief";
        d.inputs = imageInputs();
        const std::vector<CommandInput> rest{
            length("width", "Width", "100 mm", 5, "Width of the picture"),
            length("baseThickness", "Base", "2 mm", 0.2, "Thickness of the plate under the relief"),
            length("height", "Height", "2 mm", 0.1, "Height from black to white"),
            input("invert", "Invert", InputKind::Flag, false, "Black high, white low"),
            length("border", "Rim", "0 mm", 0, "Flat rim around the picture"),
            length("resolution", "Detail", "0.5 mm", 0.1, "Distance between height samples"),
            input("origin", "Position", InputKind::Point, nlohmann::json::array({0, 0, 0}), "Corner of the plate", false, true)};
        d.inputs.insert(d.inputs.end(), rest.begin(), rest.end());
        d.arrows = {{"height", "origin", "z"}};
        out.push_back(std::move(d));
    }
    {
        CommandDescriptor d;
        d.id = "mesh.split_connectors";
        d.name = "Split with Connectors";
        d.description = "Cuts a part that is too large for the printer in two, with pins or a dovetail key to join the halves.";
        d.group = "Mesh";
        d.icon = svg(kSplitIcon);
        d.featureType = "split_connectors";
        CommandInput kind = input("connector", "Connector", InputKind::Choice, "pins", "How the halves line up");
        kind.choices = {{"pins", "Pins"}, {"dovetail", "Dovetail key"}, {"none", "None"}};
        CommandInput count = input("count", "Pins", InputKind::Integer, 0, "Pins per cut face; 0 chooses");
        count.min = 0;
        count.max = 12;
        CommandInput clearance = length("clearance", "Clearance", "0.2 mm", 0,
                                        "Gap per side between connector and hole; empty uses the document fit clearance");
        clearance.optional = true;
        clearance.defaultValue = nullptr;
        d.inputs = {input("target", "Body", InputKind::Body, nullptr, "The part to split"),
                    input("plane", "Plane", InputKind::Plane, "XY", "Where to cut"),
                    length("offset", "Offset", "0 mm", -1e6, "Moves the cut along the plane normal"),
                    kind,
                    visibleWhen(count, "connector", "pins"),
                    visibleWhen(length("pinDiameter", "Pin diameter", "5 mm", 1, "Diameter of the pins"), "connector", "pins"),
                    visibleWhen(length("pinDepth", "Pin depth", "6 mm", 1, "How deep each pin goes into each half"), "connector", "pins"),
                    visibleWhen(length("keyWidth", "Key width", "8 mm", 2, "Width of the key at the cut"), "connector", "dovetail"),
                    visibleWhen(length("keyDepth", "Key depth", "5 mm", 1.5, "How deep the key goes into each half"), "connector", "dovetail"),
                    clearance};
        d.inputs[2].min.reset();
        d.arrows = {{"offset", "origin", "normal"}};
        out.push_back(std::move(d));
    }
    // ----- Textures: action commands, they write document extras -----
    {
        CommandDescriptor d;
        d.id = "textures.apply";
        d.name = "Surface Texture";
        d.description = "Presses a pattern into the picked faces of the printed mesh. The model itself stays exact.";
        d.group = "Textures";
        d.icon = svg(kTextureIcon);
        d.featureType = "";
        d.fixedParams = {{"action", "texture"}};
        CommandInput pattern = input("pattern", "Pattern", InputKind::Choice, "knurl", "The texture to apply");
        for (Pattern p : allPatterns()) {
            std::string label = toString(p);
            label[0] = static_cast<char>(label[0] - 'a' + 'A');
            pattern.choices.push_back({toString(p), label});
        }
        CommandInput seed = input("seed", "Variation", InputKind::Integer, 1, "Another random variation of the pattern");
        seed.min = 0;
        CommandInput rotation = input("rotation", "Rotation", InputKind::Angle, "0 deg", "Turns the pattern on the face");
        d.inputs = {input("faces", "Faces", InputKind::Face, nullptr, "Faces that get the texture", true),
                    pattern,
                    length("scale", "Size", "2 mm", 0.2, "Size of one feature of the pattern"),
                    length("depth", "Depth", "0.6 mm", 0.05, "How deep the pattern goes; at least half the nozzle"),
                    rotation,
                    seed,
                    input("invert", "Invert", InputKind::Flag, false, "Swap raised and sunk parts"),
                    visibleWhen(input("image", "Image", InputKind::Text, "", "Grey image used as height map"), "pattern", "image")};
        d.arrows = {{"depth", "face-normal:faces", "normal"}};
        out.push_back(std::move(d));
    }
    {
        CommandDescriptor d;
        d.id = "textures.clear";
        d.name = "Remove Texture";
        d.description = "Removes the surface texture from the picked faces.";
        d.group = "Textures";
        d.icon = svg(kTextureClearIcon);
        d.fixedParams = {{"action", "texture-clear"}};
        d.inputs = {input("faces", "Faces", InputKind::Face, nullptr, "Faces to make smooth again", true)};
        out.push_back(std::move(d));
    }
    {
        CommandDescriptor d;
        d.id = "textures.color";
        d.name = "Colour";
        d.description = "Colours the picked faces or bodies; the colours go to 3MF and coloured STL files.";
        d.group = "Textures";
        d.icon = svg(kColorIcon);
        d.fixedParams = {{"action", "color"}};
        d.inputs = {input("faces", "Faces", InputKind::Face, nullptr, "Faces to colour", true, true),
                    input("bodies", "Bodies", InputKind::Body, nullptr, "Whole bodies to colour", true, true),
                    input("color", "Colour", InputKind::Text, "#e07a1f", "#rrggbb; empty removes the colour")};
        out.push_back(std::move(d));
    }
    return out;
}

}  // namespace modeler::mesh
