// Commands described as data. A generator, an analyzer fix or a plugin feature
// describes its command once; the application builds the command panel, the
// live preview and the drag arrows from the description, so no hand-written UI
// is needed. Descriptors are plain values and convert to and from JSON, which
// is also how plugins hand them over (SDK v4 registerCommand).
//
// The command creates one feature of `featureType`. Every input writes one key
// of the feature's params:
//   Length / Angle  -> expression string, e.g. "3 mm", "45 deg", "width/2"
//   Integer / Number-> number
//   Choice          -> string, one of `choices[].value`
//   Flag            -> bool
//   Text            -> string
//   Face / Edge     -> list of "<bodyId>|<name>" references (or one string when
//                      `multiple` is false)
//   Body            -> list of body ids (or one id when `multiple` is false)
//   Point           -> [x, y, z] of lengths (picked on the model)
//   Plane           -> plane reference, see features::resolvePlane
// The panel fills inputs from the current selection when the command starts
// (rule: every command uses the current selection).
// SPDX-License-Identifier: MIT
#pragma once

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <vector>

namespace modeler::features {

enum class InputKind { Length, Angle, Integer, Number, Choice, Flag, Text, Face, Edge, Body, Point, Plane };

struct InputChoice {
    std::string value;  // stored in params
    std::string label;  // English; the UI translates
};

struct CommandInput {
    std::string key;    // params key
    std::string label;  // English
    InputKind kind = InputKind::Length;
    nlohmann::json defaultValue;  // null = no default (selection inputs)
    std::optional<double> min, max;  // in mm / deg / plain number
    std::vector<InputChoice> choices;  // Choice only
    bool multiple = false;  // Face / Edge / Body: several picks
    bool optional = false;  // may stay empty
    // Shown only when another input has a value, e.g. {"mode", "custom"}.
    std::string visibleWhenKey;
    std::string visibleWhenValue;
    std::string tooltip;  // English, one sentence
};

// A drag arrow in the view bound to a Length or Angle input. The arrow starts
// at the anchor and points along the direction; dragging it changes the value.
struct CommandArrow {
    std::string input;  // key of a Length / Angle input
    // Where the arrow sits: "face-center:<faceInputKey>", "face-normal:<faceInputKey>",
    // "point:<pointInputKey>", or "origin".
    std::string anchor = "origin";
    // "normal" (of the anchor face), "x", "y", "z", or "radial".
    std::string direction = "normal";
};

struct CommandDescriptor {
    std::string id;           // unique, e.g. "fasteners.insert_hole"
    std::string name;         // English, e.g. "Heat-Set Insert Hole"
    std::string description;  // English, one or two sentences
    std::string group;        // toolbar group, e.g. "Fasteners", "Joints", "Shapes", "Print"
    std::string tab = "Model";  // toolbar tab: Print, Show or View; any other goes to Parts
    std::string icon;         // SVG source (see "Icons" in docs/plugin-sdk.md), may be empty
    std::string featureType;  // the feature it creates
    std::vector<CommandInput> inputs;
    std::vector<CommandArrow> arrows;
    // Fixed params copied into every feature, e.g. {"standard": "metric"}.
    nlohmann::json fixedParams = nlohmann::json::object();
};

// ----- JSON -----

inline const char* toString(InputKind k) {
    switch (k) {
        case InputKind::Length: return "length";
        case InputKind::Angle: return "angle";
        case InputKind::Integer: return "integer";
        case InputKind::Number: return "number";
        case InputKind::Choice: return "choice";
        case InputKind::Flag: return "flag";
        case InputKind::Text: return "text";
        case InputKind::Face: return "face";
        case InputKind::Edge: return "edge";
        case InputKind::Body: return "body";
        case InputKind::Point: return "point";
        case InputKind::Plane: return "plane";
    }
    return "length";
}

inline InputKind inputKindFromString(const std::string& s) {
    static const std::pair<const char*, InputKind> kinds[] = {
        {"length", InputKind::Length}, {"angle", InputKind::Angle}, {"integer", InputKind::Integer},
        {"number", InputKind::Number}, {"choice", InputKind::Choice}, {"flag", InputKind::Flag},
        {"text", InputKind::Text},     {"face", InputKind::Face},   {"edge", InputKind::Edge},
        {"body", InputKind::Body},     {"point", InputKind::Point}, {"plane", InputKind::Plane}};
    for (const auto& [name, kind] : kinds)
        if (s == name) return kind;
    return InputKind::Length;
}

inline nlohmann::json toJson(const CommandDescriptor& d) {
    nlohmann::json inputs = nlohmann::json::array();
    for (const auto& in : d.inputs) {
        nlohmann::json j = {{"key", in.key}, {"label", in.label}, {"kind", toString(in.kind)},
                            {"default", in.defaultValue}, {"multiple", in.multiple}, {"optional", in.optional}};
        if (in.min) j["min"] = *in.min;
        if (in.max) j["max"] = *in.max;
        if (!in.choices.empty()) {
            j["choices"] = nlohmann::json::array();
            for (const auto& c : in.choices) j["choices"].push_back({{"value", c.value}, {"label", c.label}});
        }
        if (!in.visibleWhenKey.empty()) j["visibleWhen"] = {{"key", in.visibleWhenKey}, {"value", in.visibleWhenValue}};
        if (!in.tooltip.empty()) j["tooltip"] = in.tooltip;
        inputs.push_back(std::move(j));
    }
    nlohmann::json arrows = nlohmann::json::array();
    for (const auto& a : d.arrows) arrows.push_back({{"input", a.input}, {"anchor", a.anchor}, {"direction", a.direction}});
    return {{"id", d.id},       {"name", d.name},       {"description", d.description},
            {"group", d.group}, {"tab", d.tab},         {"icon", d.icon},
            {"featureType", d.featureType},            {"inputs", inputs},
            {"arrows", arrows}, {"fixedParams", d.fixedParams}};
}

inline CommandDescriptor commandFromJson(const nlohmann::json& j) {
    CommandDescriptor d;
    d.id = j.value("id", "");
    d.name = j.value("name", "");
    d.description = j.value("description", "");
    d.group = j.value("group", "");
    d.tab = j.value("tab", "Model");
    d.icon = j.value("icon", "");
    d.featureType = j.value("featureType", "");
    d.fixedParams = j.value("fixedParams", nlohmann::json::object());
    for (const auto& ji : j.value("inputs", nlohmann::json::array())) {
        CommandInput in;
        in.key = ji.value("key", "");
        in.label = ji.value("label", "");
        in.kind = inputKindFromString(ji.value("kind", "length"));
        in.defaultValue = ji.value("default", nlohmann::json());
        if (ji.contains("min")) in.min = ji["min"].get<double>();
        if (ji.contains("max")) in.max = ji["max"].get<double>();
        for (const auto& c : ji.value("choices", nlohmann::json::array()))
            in.choices.push_back({c.value("value", ""), c.value("label", "")});
        in.multiple = ji.value("multiple", false);
        in.optional = ji.value("optional", false);
        if (ji.contains("visibleWhen")) {
            in.visibleWhenKey = ji["visibleWhen"].value("key", "");
            in.visibleWhenValue = ji["visibleWhen"].value("value", "");
        }
        in.tooltip = ji.value("tooltip", "");
        d.inputs.push_back(std::move(in));
    }
    for (const auto& ja : j.value("arrows", nlohmann::json::array()))
        d.arrows.push_back({ja.value("input", ""), ja.value("anchor", "origin"), ja.value("direction", "normal")});
    return d;
}

// Built-in and plugin commands, in registration order.
class CommandRegistry {
public:
    void add(CommandDescriptor d) {
        for (auto& existing : commands_)
            if (existing.id == d.id) {
                existing = std::move(d);
                return;
            }
        commands_.push_back(std::move(d));
    }
    void remove(const std::string& id) {
        std::erase_if(commands_, [&](const CommandDescriptor& c) { return c.id == id; });
    }
    const CommandDescriptor* find(const std::string& id) const {
        for (const auto& c : commands_)
            if (c.id == id) return &c;
        return nullptr;
    }
    const std::vector<CommandDescriptor>& all() const { return commands_; }

private:
    std::vector<CommandDescriptor> commands_;
};

}  // namespace modeler::features
