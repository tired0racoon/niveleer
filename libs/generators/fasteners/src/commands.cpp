// Command descriptors of the fastener features: the application builds the
// panels, previews and drag arrows from them.
// SPDX-License-Identifier: MIT
#include "modeler/generators/fasteners.h"

namespace modeler::generators {

namespace {

using features::CommandArrow;
using features::CommandDescriptor;
using features::CommandInput;
using features::InputChoice;
using features::InputKind;
using nlohmann::json;

// Icons: solid drawings on a 64x64 grid; the classes give the colours (docs/plugin-sdk.md, "Icons").
const char* kSvgHead =
    R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64" fill="none" stroke="currentColor" )"
    R"(stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round">)";

std::string icon(const char* body) { return std::string(kSvgHead) + body + "</svg>"; }

CommandInput input(std::string key, std::string label, InputKind kind, json def, std::string tooltip) {
    CommandInput in;
    in.key = std::move(key);
    in.label = std::move(label);
    in.kind = kind;
    in.defaultValue = std::move(def);
    in.tooltip = std::move(tooltip);
    return in;
}

CommandInput optionalInput(std::string key, std::string label, InputKind kind, std::string tooltip) {
    CommandInput in = input(std::move(key), std::move(label), kind, nullptr, std::move(tooltip));
    in.optional = true;
    return in;
}

CommandInput range(CommandInput in, double min, double max) {
    in.min = min;
    in.max = max;
    return in;
}

CommandInput visibleWhen(CommandInput in, std::string key, std::string value) {
    in.visibleWhenKey = std::move(key);
    in.visibleWhenValue = std::move(value);
    return in;
}

CommandInput choice(std::string key, std::string label, std::vector<InputChoice> choices, std::string def,
                    std::string tooltip) {
    CommandInput in = input(std::move(key), std::move(label), InputKind::Choice, def, std::move(tooltip));
    in.choices = std::move(choices);
    return in;
}

std::vector<InputChoice> metricChoices(bool withAuto) {
    std::vector<InputChoice> out;
    if (withAuto) out.push_back({"auto", "Auto"});
    for (const auto& s : metricSizes()) out.push_back({s.name, s.name});
    return out;
}

// The placement inputs shared by the hole features.
void addPlacement(CommandDescriptor& d, bool withRotation) {
    CommandInput face = input("face", "Face", InputKind::Face, nullptr, "The flat face the feature sits on.");
    d.inputs.push_back(face);
    CommandInput body = optionalInput("body", "Body", InputKind::Body, "The body to cut; by default the body of the face.");
    d.inputs.push_back(body);
    d.inputs.push_back(optionalInput("position", "Position", InputKind::Point,
                                     "The point on the face; by default its centre."));
    if (withRotation)
        d.inputs.push_back(range(input("rotation", "Rotation", InputKind::Angle, "0 deg",
                                       "Turns the feature about the face normal."),
                                 -360, 360));
}

CommandInput clearanceInput() {
    return range(optionalInput("clearance", "Clearance", InputKind::Length,
                               "Gap per side; by default the document fit clearance (fit_clearance)."),
                 0, 2);
}

CommandDescriptor threadCommand() {
    CommandDescriptor d;
    d.id = "fasteners.thread";
    d.name = "Thread";
    d.description = "Printable ISO metric thread: on a shaft or in a hole, a tapped hole, a threaded rod or a bolt.";
    d.group = "Fasteners";
    d.featureType = "thread";
    d.icon = icon(
        R"(<path class="round" d="M19 11V53A13 5.5 0 0 0 45 53V11Z"/>)"
        R"(<ellipse class="top" cx="32" cy="11" rx="13" ry="5.5"/>)"
        R"(<path class="accent-left" d="M18 17Q32 28 46 14V19Q32 33 18 22Z"/>)"
        R"(<path class="accent-left" d="M18 27Q32 38 46 24V29Q32 43 18 32Z"/>)"
        R"(<path class="accent-left" d="M18 37Q32 48 46 34V39Q32 53 18 42Z"/>)"
        R"(<path class="accent-left" d="M18 47Q32 58 46 44V49Q32 63 18 52Z"/>)");
    d.inputs.push_back(choice("mode", "Type",
                              {{"external", "On a shaft"},
                               {"internal", "In a hole"},
                               {"tapped", "Tapped hole"},
                               {"rod", "Threaded rod"},
                               {"bolt", "Bolt"}},
                              "external", "What to make: a thread on a picked face, a tapped hole, or a part."));
    d.inputs.push_back(input("face", "Face", InputKind::Face, nullptr,
                             "A cylindrical face (shaft or hole), or a flat face for a tapped hole, a stud or a bolt."));
    d.inputs.back().optional = true;
    d.inputs.push_back(optionalInput("body", "Body", InputKind::Body, "The body to thread; by default the body of the face."));
    d.inputs.push_back(optionalInput("position", "Position", InputKind::Point,
                                     "Where a tapped hole, rod or bolt goes; by default the face centre or the origin."));
    d.inputs.push_back(choice("size", "Size", metricChoices(true), "auto",
                              "Metric size; Auto matches the picked cylinder."));
    d.inputs.push_back(choice("series", "Pitch", {{"coarse", "Coarse"}, {"fine", "Fine"}}, "coarse",
                              "ISO coarse or fine pitch series."));
    d.inputs.push_back(range(optionalInput("pitch", "Custom pitch", InputKind::Length, "Overrides the pitch series."), 0.2, 10));
    d.inputs.push_back(range(optionalInput("length", "Length", InputKind::Length,
                                           "Thread length; by default the whole face, 20 mm for rods and bolts."),
                             0.2, 1000));
    d.inputs.push_back(visibleWhen(range(optionalInput("depth", "Depth", InputKind::Length,
                                                       "Depth of the tapped hole; 0 goes through. Default: twice the diameter."),
                                         0, 1000),
                                   "mode", "tapped"));
    d.inputs.push_back(visibleWhen(choice("head", "Head", {{"hex", "Hex"}, {"socket", "Socket"}}, "hex",
                                          "Head of the bolt (ISO 4017 hex or ISO 4762 socket)."),
                                   "mode", "bolt"));
    d.inputs.push_back(visibleWhen(range(optionalInput("threadLength", "Thread length", InputKind::Length,
                                                       "Threaded part of the bolt; by default all of it."),
                                         0.2, 1000),
                                   "mode", "bolt"));
    d.inputs.push_back(choice("hand", "Hand", {{"right", "Right-hand"}, {"left", "Left-hand"}}, "right",
                              "Direction of the helix."));
    d.inputs.push_back(input("chamfer", "Lead-in chamfer", InputKind::Flag, true, "A 45 degree chamfer at open ends."));
    d.inputs.push_back(input("reverse", "Start at the other end", InputKind::Flag, false,
                             "Starts a thread on a picked face from its other end."));
    d.inputs.push_back(clearanceInput());
    d.arrows.push_back({"length", "face-normal:face", "normal"});
    d.arrows.push_back({"depth", "face-normal:face", "normal"});
    return d;
}

CommandDescriptor insertCommand() {
    CommandDescriptor d;
    d.id = "fasteners.insert_hole";
    d.name = "Heat-Set Insert Hole";
    d.description = "A hole sized for a brass heat-set insert, with an entry chamfer and an optional relief for melt overflow.";
    d.group = "Fasteners";
    d.featureType = "insert_hole";
    d.icon = icon(
        R"(<path class="top" d="M8 35L32 47L56 35L32 23Z"/>)"
        R"(<path class="left" d="M8 35L32 47L32 61L8 49Z"/>)"
        R"(<path class="right" d="M32 47L56 35L56 49L32 61Z"/>)"
        R"(<ellipse class="hole" cx="32" cy="35" rx="12" ry="6"/>)"
        R"(<path class="accent-round" d="M22 9V27A10 4.5 0 0 0 42 27V9Z"/>)"
        R"(<ellipse class="accent-top" cx="32" cy="9" rx="10" ry="4.5"/>)"
        R"(<ellipse class="hole" cx="32" cy="9" rx="4.5" ry="2"/>)"
        R"(<path class="line" d="M26 15L26 30" stroke-width="1.6"/>)"
        R"(<path class="line" d="M32 15L32 31" stroke-width="1.6"/>)"
        R"(<path class="line" d="M38 15L38 30" stroke-width="1.6"/>)");
    addPlacement(d, false);
    std::vector<InputChoice> sizes;
    for (const auto& s : insertSizes()) sizes.push_back({s.name, s.name});
    sizes.push_back({"custom", "Custom"});
    d.inputs.push_back(choice("size", "Size", sizes, "M3", "Insert thread size; Custom takes your own diameter and depth."));
    d.inputs.push_back(visibleWhen(range(input("diameter", "Diameter", InputKind::Length, "4 mm", "Hole diameter."), 0.5, 50),
                                   "size", "custom"));
    d.inputs.push_back(range(optionalInput("depth", "Depth", InputKind::Length, "Hole depth; by default from the insert table."),
                             0.3, 200));
    d.inputs.push_back(visibleWhen(range(optionalInput("reliefDiameter", "Relief diameter", InputKind::Length,
                                                       "Diameter of the relief below a custom hole."),
                                         0.2, 50),
                                   "size", "custom"));
    d.inputs.push_back(range(input("chamfer", "Entry chamfer", InputKind::Length, "0.5 mm", "45 degree chamfer at the entry."), 0, 5));
    d.inputs.push_back(input("relief", "Melt relief", InputKind::Flag, false,
                             "A narrower hole below the insert for overflowing plastic and the screw tip."));
    d.inputs.push_back(visibleWhen(range(input("reliefDepth", "Relief depth", InputKind::Length, "2 mm", "Depth of the relief."), 0.1, 100),
                                   "relief", "true"));
    d.inputs.push_back(clearanceInput());
    d.arrows.push_back({"depth", "face-normal:face", "normal"});
    return d;
}

CommandDescriptor nutTrapCommand() {
    CommandDescriptor d;
    d.id = "fasteners.nut_trap";
    d.name = "Nut Trap";
    d.description = "A hexagonal pocket for an ISO 4032 nut with the bolt hole through it, or a side slot the nut slides into.";
    d.group = "Fasteners";
    d.featureType = "nut_trap";
    d.icon = icon(
        R"(<path class="top" d="M8 35L32 47L56 35L32 23Z"/>)"
        R"(<path class="left" d="M8 35L32 47L32 61L8 49Z"/>)"
        R"(<path class="right" d="M32 47L56 35L56 49L32 61Z"/>)"
        R"(<path class="hole" d="M18 35L25 41.5L39 41.5L46 35L39 28.5L25 28.5Z"/>)"
        R"(<path class="accent-left" d="M17 11L24.5 18L24.5 27L17 20Z"/>)"
        R"(<path class="accent-left" d="M24.5 18L39.5 18L39.5 27L24.5 27Z"/>)"
        R"(<path class="accent-right" d="M39.5 18L47 11L47 20L39.5 27Z"/>)"
        R"(<path class="accent-top" d="M17 11L24.5 18L39.5 18L47 11L39.5 4L24.5 4Z"/>)"
        R"(<ellipse class="hole" cx="32" cy="11" rx="6" ry="3"/>)");
    addPlacement(d, true);
    d.inputs.back().tooltip = "Turns the hexagon; for a side slot, the direction the slot runs out.";
    d.inputs.push_back(choice("size", "Size", metricChoices(false), "M3", "Bolt and nut size."));
    d.inputs.push_back(choice("style", "Style", {{"pocket", "Pocket"}, {"slot", "Side slot"}}, "pocket",
                              "A pocket open at the face, or a buried pocket with a slot to slide the nut in."));
    d.inputs.push_back(range(optionalInput("depth", "Nut depth", InputKind::Length,
                                           "Distance from the face to the nut; default 0 for a pocket, 2 mm for a slot."),
                             0, 1000));
    d.inputs.push_back(range(optionalInput("nutHeight", "Pocket height", InputKind::Length,
                                           "Height of the pocket; by default the nut height plus clearance."),
                             0.2, 100));
    d.inputs.push_back(input("boltHole", "Bolt hole", InputKind::Flag, true, "Adds the clearance hole for the bolt."));
    d.inputs.push_back(visibleWhen(range(input("holeDepth", "Bolt hole depth", InputKind::Length, "0 mm",
                                               "Depth of the bolt hole; 0 goes through."),
                                         0, 1000),
                                   "boltHole", "true"));
    d.inputs.push_back(range(input("sacrificialLayer", "Sacrificial layer", InputKind::Length, "0 mm",
                                   "A thin layer over the bolt hole so the pocket roof prints as a bridge; drill it out. 0 = none."),
                             0, 5));
    d.inputs.push_back(choice("layerSide", "Layer side", {{"far", "Far from the face"}, {"near", "Near the face"}}, "far",
                              "Which side of the pocket gets the sacrificial layer (the side printed as a bridge)."));
    d.inputs.push_back(clearanceInput());
    d.arrows.push_back({"depth", "face-normal:face", "normal"});
    return d;
}

CommandDescriptor boltHoleCommand() {
    CommandDescriptor d;
    d.id = "fasteners.bolt_hole";
    d.name = "Bolt Hole";
    d.description = "A clearance hole for a metric bolt (ISO 273), with a counterbore for a socket head or a 90 degree countersink.";
    d.group = "Fasteners";
    d.featureType = "bolt_hole";
    d.icon = icon(
        R"(<path class="top" d="M5 21L17 10L60 10L48 21Z"/>)"
        R"(<path class="right" d="M48 21L60 10L60 48L48 59Z"/>)"
        R"(<rect class="left" x="5" y="21" width="43" height="38"/>)"
        R"(<path class="accent-top" d="M14 21H39V34H32.5V59H20.5V34H14Z"/>)"
        R"(<path class="accent-left" d="M14 21C16 14 37 14 39 21Z"/>)");
    addPlacement(d, false);
    d.inputs.push_back(choice("size", "Size", metricChoices(false), "M3", "Bolt size."));
    d.inputs.push_back(choice("fit", "Fit",
                              {{"fit", "Calibrated"}, {"fine", "Fine (ISO 273)"}, {"normal", "Normal (ISO 273)"}, {"coarse", "Coarse (ISO 273)"}},
                              "fit", "Calibrated: bolt diameter plus the fit clearance; or an ISO 273 series."));
    d.inputs.push_back(choice("head", "Head", {{"none", "None"}, {"counterbore", "Counterbore"}, {"countersink", "Countersink"}},
                              "counterbore", "Recess for a socket head (ISO 4762) or a countersunk head (ISO 10642)."));
    d.inputs.push_back(range(input("depth", "Depth", InputKind::Length, "0 mm", "Hole depth; 0 goes through."), 0, 1000));
    d.inputs.push_back(range(optionalInput("diameter", "Diameter", InputKind::Length, "Overrides the hole diameter."), 0.3, 100));
    d.inputs.push_back(visibleWhen(range(optionalInput("cbDiameter", "Counterbore diameter", InputKind::Length,
                                                       "By default the head diameter plus clearance."),
                                         0.5, 200),
                                   "head", "counterbore"));
    d.inputs.push_back(visibleWhen(range(optionalInput("cbDepth", "Counterbore depth", InputKind::Length,
                                                       "By default the head height plus clearance."),
                                         0.1, 200),
                                   "head", "counterbore"));
    d.inputs.push_back(visibleWhen(range(optionalInput("csDiameter", "Countersink diameter", InputKind::Length,
                                                       "By default the head diameter plus clearance."),
                                         0.5, 200),
                                   "head", "countersink"));
    d.inputs.push_back(clearanceInput());
    d.arrows.push_back({"depth", "face-normal:face", "normal"});
    return d;
}

CommandDescriptor toleranceCommand() {
    CommandDescriptor d;
    d.id = "print.tolerance_test";
    d.name = "Tolerance Test";
    d.description =
        "A calibration plate with pegs printed in holes of growing clearance. Print it, find the smallest gap that "
        "moves freely and store it as the fit clearance.";
    d.group = "Print";
    d.featureType = "tolerance_test";
    d.icon = icon(
        R"(<path class="top" d="M2 35L36 52L62 39L28 22Z"/>)"
        R"(<path class="left" d="M2 35L36 52L36 59L2 42Z"/>)"
        R"(<path class="right" d="M36 52L62 39L62 46L36 59Z"/>)"
        R"(<path class="accent-round" d="M17.5 25.5V31.5A3.5 1.8 0 0 0 24.5 31.5V25.5Z"/>)"
        R"(<ellipse class="accent-top" cx="21" cy="25.5" rx="3.5" ry="1.8"/>)"
        R"(<path class="accent-round" d="M27.1 27V37A4.9 2.5 0 0 0 36.9 37V27Z"/>)"
        R"(<ellipse class="accent-top" cx="32" cy="27" rx="4.9" ry="2.5"/>)"
        R"(<path class="accent-round" d="M36.8 28.5V42.5A6.2 3.2 0 0 0 49.2 42.5V28.5Z"/>)"
        R"(<ellipse class="accent-top" cx="43" cy="28.5" rx="6.2" ry="3.2"/>)");
    d.inputs.push_back(choice("style", "Style", {{"pegs", "Pegs in holes"}, {"slots", "Sliders in slots"}}, "pegs",
                              "Round pegs for holes and pins, or sliders for sliding fits."));
    d.inputs.push_back(choice("layout", "Layout", {{"in_place", "Printed in place"}, {"separate", "Separate pegs"}}, "in_place",
                              "Pegs standing in their holes, or in a row beside the plate."));
    d.inputs.push_back(range(input("start", "First clearance", InputKind::Length, "0.1 mm", "Gap per side of station 1."), 0, 2));
    d.inputs.push_back(range(input("stop", "Last clearance", InputKind::Length, "0.5 mm", "Gap per side of the last station."), 0, 2));
    d.inputs.push_back(range(input("step", "Step", InputKind::Length, "0.05 mm", "Clearance added per station."), 0.005, 1));
    d.inputs.push_back(range(input("pegDiameter", "Peg size", InputKind::Length, "5 mm", "Peg diameter or slider width."), 1, 30));
    d.inputs.push_back(visibleWhen(range(input("slotLength", "Slot length", InputKind::Length, "10 mm", "Length of the sliders."), 2, 60),
                                   "style", "slots"));
    d.inputs.push_back(range(input("plateThickness", "Plate thickness", InputKind::Length, "4 mm", "Thickness of the plate."), 1, 30));
    d.inputs.push_back(range(optionalInput("pegHeight", "Peg height", InputKind::Length,
                                           "Height of the pegs; by default 3 mm above the plate."),
                             0.5, 100));
    d.inputs.push_back(input("position", "Position", InputKind::Point, json::array({"0 mm", "0 mm", "0 mm"}),
                             "Corner of the plate on the XY plane."));
    d.inputs.push_back(optionalInput("face", "Face", InputKind::Face, "A flat face to stand the plate on instead."));
    d.inputs.push_back(range(input("rotation", "Rotation", InputKind::Angle, "0 deg", "Turns the plate about its normal."), -360, 360));
    d.arrows.push_back({"pegDiameter", "point:position", "radial"});
    d.arrows.push_back({"plateThickness", "point:position", "z"});
    return d;
}

}  // namespace

std::vector<features::CommandDescriptor> fastenerCommands() {
    return {threadCommand(), insertCommand(), nutTrapCommand(), boltHoleCommand(), toleranceCommand()};
}

}  // namespace modeler::generators
