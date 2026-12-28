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
    return "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 64 64\" fill=\"none\" stroke=\"currentColor\" "
           "stroke-width=\"2.5\" stroke-linecap=\"round\" stroke-linejoin=\"round\">" +
           body + "</svg>";
}

// Two overlapping triangle-faceted blobs, the overlap removed.
const char* kMeshBooleanIcon =
    R"(<path class="top" d="M5 28L24 17L25 38Z"/>)"
    R"(<path class="left" d="M24 17L44 29L25 38Z"/>)"
    R"(<path class="right" d="M44 29L42 50L25 38Z"/>)"
    R"(<path class="right" d="M42 50L20 58L25 38Z"/>)"
    R"(<path class="left" d="M20 58L6 46L25 38Z"/>)"
    R"(<path class="top" d="M6 46L5 28L25 38Z"/>)"
    R"(<path class="accent-top" d="M32 14L46 4L47 19Z"/>)"
    R"(<path class="accent-left" d="M46 4L60 12L47 19Z"/>)"
    R"(<path class="accent-right" d="M60 12L59 30L47 19Z"/>)"
    R"(<path class="accent-right" d="M59 30L44 34L47 19Z"/>)"
    R"(<path class="accent-left" d="M44 34L32 14L47 19Z"/>)";
// A framed picture with a sun and hills, light behind it.
const char* kLithophaneIcon =
    R"(<rect class="left" x="5" y="5" width="54" height="54" rx="4"/>)"
    R"(<rect class="paper" x="12" y="12" width="40" height="40"/>)"
    R"(<circle class="accent-top" cx="24" cy="23" r="5.5"/>)"
    R"(<path class="accent-left" d="M12 52V43L24 32L34 42L42 35L52 44V52Z"/>)";
// A raised mountain on a plate.
const char* kReliefIcon =
    R"(<path class="top" d="M3 40L32 54.5L61 40L32 25.5Z"/>)"
    R"(<path class="left" d="M3 40L32 54.5L32 60.5L3 46Z"/>)"
    R"(<path class="right" d="M32 54.5L61 40L61 46L32 60.5Z"/>)"
    R"(<path class="accent-left" d="M13 38L27 12L35 47Z"/>)"
    R"(<path class="accent-right" d="M27 12L35 47L41 34Z"/>)"
    R"(<path class="accent-left" d="M33 42L42 22L46 43Z"/>)"
    R"(<path class="accent-right" d="M42 22L46 43L53 37Z"/>)";
// A block cut in two with a pin across the cut.
const char* kSplitIcon =
    R"(<path class="top" d="M0 18L11 23.5L37 10.5L26 5Z"/>)"
    R"(<path class="left" d="M0 18L11 23.5L11 43.5L0 38Z"/>)"
    R"(<path class="right" d="M11 23.5L37 10.5L37 30.5L11 43.5Z"/>)"
    R"(<path class="accent-top" d="M16 29L28 35L33 32.5L21 26.5Z"/>)"
    R"(<path class="accent-left" d="M16 29L28 35L28 41L16 35Z"/>)"
    R"(<path class="accent-right" d="M28 35L33 32.5L33 38.5L28 41Z"/>)"
    R"(<path class="accent-top" d="M28 23L40 29L45 26.5L33 20.5Z"/>)"
    R"(<path class="accent-left" d="M28 23L40 29L40 35L28 29Z"/>)"
    R"(<path class="accent-right" d="M40 29L45 26.5L45 32.5L40 35Z"/>)"
    R"(<path class="top" d="M20 28L31 33.5L57 20.5L46 15Z"/>)"
    R"(<path class="left" d="M20 28L31 33.5L31 53.5L20 48Z"/>)"
    R"(<path class="right" d="M31 33.5L57 20.5L57 40.5L31 53.5Z"/>)";
// Diamond knurl on a square face.
const char* kTextureIcon =
    R"(<path class="top" d="M8 20L32 32L56 20L32 8Z"/>)"
    R"(<path class="left" d="M8 20L32 32L32 56L8 44Z"/>)"
    R"(<path class="right" d="M32 32L56 20L56 44L32 56Z"/>)"
    R"(<path class="accent-left" d="M25.2 12.4L31.8 15.7L38.4 12.4L31.8 9.1Z"/>)"
    R"(<path class="accent-left" d="M17.6 16.2L24.2 19.5L30.8 16.2L24.2 12.9Z"/>)"
    R"(<path class="accent-left" d="M10 20L16.6 23.3L23.2 20L16.6 16.7Z"/>)"
    R"(<path class="accent-left" d="M32.8 16.2L39.4 19.5L46 16.2L39.4 12.9Z"/>)"
    R"(<path class="accent-left" d="M25.2 20L31.8 23.3L38.4 20L31.8 16.7Z"/>)"
    R"(<path class="accent-left" d="M17.6 23.8L24.2 27.1L30.8 23.8L24.2 20.5Z"/>)"
    R"(<path class="accent-left" d="M40.4 20L47 23.3L53.6 20L47 16.7Z"/>)"
    R"(<path class="accent-left" d="M32.8 23.8L39.4 27.1L46 23.8L39.4 20.5Z"/>)"
    R"(<path class="accent-left" d="M25.2 27.6L31.8 30.9L38.4 27.6L31.8 24.3Z"/>)";
// A face with an eraser stroke.
const char* kTextureClearIcon =
    R"(<path class="top" d="M8 20L32 32L56 20L32 8Z"/>)"
    R"(<path class="left" d="M8 20L32 32L32 56L8 44Z"/>)"
    R"(<path class="right" d="M32 32L56 20L56 44L32 56Z"/>)"
    R"(<path class="accent-left" d="M25.2 12.4L31.8 15.7L38.4 12.4L31.8 9.1Z"/>)"
    R"(<path class="accent-left" d="M17.6 16.2L24.2 19.5L30.8 16.2L24.2 12.9Z"/>)"
    R"(<path class="cut-line" d="M36 36L56 56M56 36L36 56" stroke-width="6"/>)";
// A paint drop over a cube.
const char* kColorIcon =
    R"(<path class="line" d="M44 16H57V32H40" stroke-width="3.5"/>)"
    R"(<rect class="top" x="5" y="36" width="42" height="23"/>)"
    R"(<rect class="accent-left" x="5" y="36" width="29" height="23"/>)"
    R"(<rect class="accent-right" x="6" y="7" width="40" height="18" rx="5"/>)";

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
