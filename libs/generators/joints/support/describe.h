// Short builders for command descriptors, shared by the generator libraries.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/command_descriptor.h"

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace modeler::generators::describe {

using features::CommandArrow;
using features::CommandInput;
using features::InputChoice;
using features::InputKind;

// "3", "0.25": the shortest form of a default value.
inline std::string number(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

inline CommandInput length(std::string key, std::string label, double def, double min, double max,
                           std::string tooltip) {
    CommandInput in;
    in.key = std::move(key);
    in.label = std::move(label);
    in.kind = InputKind::Length;
    in.defaultValue = number(def) + " mm";
    in.min = min;
    in.max = max;
    in.tooltip = std::move(tooltip);
    return in;
}

inline CommandInput angle(std::string key, std::string label, double defDeg, double min, double max,
                          std::string tooltip) {
    CommandInput in = length(std::move(key), std::move(label), defDeg, min, max, std::move(tooltip));
    in.kind = InputKind::Angle;
    in.defaultValue = number(defDeg) + " deg";
    return in;
}

inline CommandInput integer(std::string key, std::string label, int def, int min, int max, std::string tooltip) {
    CommandInput in;
    in.key = std::move(key);
    in.label = std::move(label);
    in.kind = InputKind::Integer;
    in.defaultValue = def;
    in.min = min;
    in.max = max;
    in.tooltip = std::move(tooltip);
    return in;
}

inline CommandInput choice(std::string key, std::string label, std::string def, std::vector<InputChoice> choices,
                           std::string tooltip) {
    CommandInput in;
    in.key = std::move(key);
    in.label = std::move(label);
    in.kind = InputKind::Choice;
    in.defaultValue = std::move(def);
    in.choices = std::move(choices);
    in.tooltip = std::move(tooltip);
    return in;
}

inline CommandInput flag(std::string key, std::string label, bool def, std::string tooltip) {
    CommandInput in;
    in.key = std::move(key);
    in.label = std::move(label);
    in.kind = InputKind::Flag;
    in.defaultValue = def;
    in.tooltip = std::move(tooltip);
    return in;
}

inline CommandInput text(std::string key, std::string label, std::string def, std::string tooltip) {
    CommandInput in;
    in.key = std::move(key);
    in.label = std::move(label);
    in.kind = InputKind::Text;
    in.defaultValue = std::move(def);
    in.tooltip = std::move(tooltip);
    return in;
}

inline CommandInput pick(std::string key, std::string label, InputKind kind, bool optional, std::string tooltip) {
    CommandInput in;
    in.key = std::move(key);
    in.label = std::move(label);
    in.kind = kind;
    in.optional = optional;
    in.tooltip = std::move(tooltip);
    return in;
}

// The face to place on and the optional point on it.
inline std::vector<CommandInput> placement(bool faceOptional = false) {
    return {pick("face", "Face", InputKind::Face, faceOptional, "The flat face the feature is placed on."),
            pick("position", "Position", InputKind::Point, true, "Point on the face; the face centre when empty."),
            angle("rotation", "Rotation", 0, -360, 360, "Turns the feature about the face normal.")};
}

inline CommandInput clearance() {
    CommandInput in = length("clearance", "Clearance", 0.2, 0, 2,
                             "Gap between mating parts; empty uses the document fit clearance.");
    in.defaultValue = nullptr;  // the document fit clearance
    in.optional = true;
    return in;
}

inline CommandInput visibleWhen(CommandInput in, std::string key, std::string value) {
    in.visibleWhenKey = std::move(key);
    in.visibleWhenValue = std::move(value);
    return in;
}

inline CommandArrow arrow(std::string input, std::string anchor = "face-center:face", std::string direction = "normal") {
    return {std::move(input), std::move(anchor), std::move(direction)};
}

// Wraps a 64x64 icon body in an <svg> element. The classes of the shapes give the
// colours (docs/plugin-sdk.md, "Icons").
inline std::string icon(const std::string& body) {
    return "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 64 64\" fill=\"none\" stroke=\"currentColor\" "
           "stroke-width=\"2.5\" stroke-linecap=\"round\" stroke-linejoin=\"round\">" +
           body + "</svg>";
}

}  // namespace modeler::generators::describe
