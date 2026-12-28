// Edits of properties of existing objects: body names and visibility, sketch
// dimensions, parameters renamed with their uses, Customize marks. Looks,
// print, render and publishing come from extensions (extension.h).
// SPDX-License-Identifier: MIT
#include "detail.h"

#include "modeler/core/expression.h"
#include "modeler/sketch/sketch.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <stdexcept>

namespace modeler::assist {

// ----- Helpers for op handlers -----

std::string joined(const std::vector<std::string>& items) {
    std::string s;
    for (const auto& i : items) s += (s.empty() ? "" : ", ") + i;
    return s;
}

void checkKeys(const Json& op, const std::string& what, const std::vector<std::string>& known) {
    for (auto it = op.begin(); it != op.end(); ++it)
        if (it.key() != "op" && std::find(known.begin(), known.end(), it.key()) == known.end())
            throw std::runtime_error(what + " has no \"" + it.key() + "\" (it takes: " + joined(known) + ")");
}

double numberIn(const Json& op, const std::string& key, double min, double max) {
    const Json& v = op.at(key);
    auto range = [&] { return "\"" + key + "\" must be a number from " + Json(min).dump() + " to " + Json(max).dump(); };
    if (!v.is_number()) throw std::runtime_error(range() + ", not " + v.dump());
    const double d = v.get<double>();
    if (!(d >= min && d <= max)) throw std::runtime_error(range() + ", not " + v.dump());
    return d;
}

bool flagIn(const Json& op, const std::string& key) {
    if (!op.at(key).is_boolean()) throw std::runtime_error("\"" + key + "\" must be true or false, not " + op.at(key).dump());
    return op.at(key).get<bool>();
}

std::string textIn(const Json& op, const std::string& key) {
    if (!op.at(key).is_string()) throw std::runtime_error("\"" + key + "\" must be text, not " + op.at(key).dump());
    return op.at(key).get<std::string>();
}

std::vector<std::string> OpContext::bodiesOf(const Json& op) {
    if (op.contains("body")) return bodies(op["body"]);
    if (op.contains("bodies")) return bodies(op["bodies"]);
    throw std::runtime_error("The op needs \"body\": an id, a name, a list of them or \"all\". Bodies: " +
                             detail::bodyList(model().current()));
}

HiddenState readHidden(const core::Document& doc) {
    HiddenState h;
    const Json j = doc.extra("hidden");
    if (!j.is_object()) return h;
    if (const auto it = j.find("ids"); it != j.end() && it->is_array())
        for (const auto& id : *it)
            if (id.is_string()) h.ids.insert(id.get<std::string>());
    if (const auto it = j.find("step"); it != j.end() && it->is_number_integer()) h.step = it->get<int>();
    return h;
}

void writeHidden(core::Document& doc, const HiddenState& h) {
    doc.setExtra("hidden", h.ids.empty() && h.step == 0 ? Json() : Json{{"ids", h.ids}, {"step", h.step}});
}

namespace detail {

namespace {

std::string trimmed(const std::string& s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

std::vector<std::string> refList(const Json& refs, const std::string& key) {
    std::vector<std::string> out;
    if (refs.is_string()) out.push_back(refs.get<std::string>());
    else if (refs.is_array() && std::all_of(refs.begin(), refs.end(), [](const Json& r) { return r.is_string(); }))
        out = refs.get<std::vector<std::string>>();
    else throw std::runtime_error("\"" + key + "\" must be a reference or a list of references, not " + refs.dump());
    return out;
}

// Bodies, and sketches and construction by id or name.
std::vector<std::string> objects(const Json& refs, const std::string& key, OpContext& ctx) {
    std::vector<std::string> out;
    const auto& st = ctx.model().current();
    for (const auto& r : refList(refs, key)) {
        bool found = false;
        auto take = [&](const auto& list) {
            for (const auto& o : list)
                if (!found && (o.id == r || o.name == r)) {
                    out.push_back(o.id);
                    found = true;
                }
        };
        if (bodiesFor(st, r).empty()) take(st.sketches), take(st.planes), take(st.axes), take(st.points);
        if (!found)
            for (auto& id : ctx.bodies(r)) out.push_back(std::move(id));
    }
    return out;
}

std::string named(const std::vector<std::string>& ids, OpContext& ctx) {
    if (ids.size() != 1) return std::to_string(ids.size()) + " objects";
    const kernel::Body* b = ctx.model().body(ids.front());
    return b ? b->name : ids.front();
}

}  // namespace

std::string runBody(const Json& op, OpContext& ctx, std::set<std::string>& hidden,
                    const std::vector<const Extension*>& extensions) {
    std::vector<std::string> known = {"body", "bodies", "name", "visible"};
    for (const Extension* e : extensions)
        for (const auto& k : e->bodyKeys()) known.push_back(k);
    checkKeys(op, "\"body\"", known);
    const auto ids = ctx.bodiesOf(op);
    const std::string before = named(ids, ctx);
    std::vector<std::string> did;
    if (op.contains("name")) {
        const std::string name = op["name"].is_null() ? std::string() : trimmed(textIn(op, "name"));
        // One name for several bodies: numbered, so each can still be told apart.
        for (std::size_t i = 0; i < ids.size(); ++i)
            ctx.document().setBodyName(ids[i], name.empty() || ids.size() == 1 ? name : name + " " + std::to_string(i + 1));
        did.push_back(name.empty() ? "reset the name of " + before : "name " + before + " \"" + name + "\"");
    }
    if (op.contains("visible")) {
        const bool on = flagIn(op, "visible");
        for (const auto& id : ids) on ? void(hidden.erase(id)) : void(hidden.insert(id));
        did.push_back((on ? "show " : "hide ") + before);
    }
    for (const Extension* e : extensions)
        for (const auto& k : e->bodyKeys())
            if (op.contains(k)) did.push_back(e->runBodyKey(k, op, ids, ctx) + " " + before);
    if (did.empty()) throw std::runtime_error("\"body\" changes nothing: give one of " + joined({known.begin() + 2, known.end()}));
    return joined(did);
}

std::string runVisibility(const Json& op, OpContext& ctx, std::set<std::string>& hidden) {
    checkKeys(op, "\"visibility\"", {"show", "hide", "only"});
    std::vector<std::string> did;
    if (op.contains("only")) {
        const auto ids = ctx.bodies(op["only"]);
        for (const auto& b : ctx.model().bodies()) hidden.insert(b.id);
        for (const auto& id : ids) hidden.erase(id);
        did.push_back("show only " + named(ids, ctx));
    }
    if (op.contains("show")) {
        const auto ids = objects(op["show"], "show", ctx);
        for (const auto& id : ids) hidden.erase(id);
        did.push_back("show " + named(ids, ctx));
    }
    if (op.contains("hide")) {
        const auto ids = objects(op["hide"], "hide", ctx);
        hidden.insert(ids.begin(), ids.end());
        did.push_back("hide " + named(ids, ctx));
    }
    if (did.empty()) throw std::runtime_error("\"visibility\" needs \"show\", \"hide\" or \"only\": bodies, or \"all\"");
    return joined(did);
}

std::string runSketch(const Json& op, const std::string& id, OpContext& ctx) {
    checkKeys(op, "\"sketch\"", {"feature", "set", "add", "remove"});
    const core::FeatureRecord* r = ctx.document().feature(id);
    if (r->type != "sketch") throw std::runtime_error(r->name + " (" + id + ") is not a sketch but a " + r->type);
    Json params = r->params;
    Json s = params.value("sketch", Json::object());
    static const char* const lists[] = {"points", "curves", "constraints"};
    for (const char* l : lists)
        if (!s.contains(l) || !s[l].is_array()) s[l] = Json::array();
    auto find = [&](const std::string& item) -> Json* {
        for (const char* l : lists)
            for (auto& j : s[l])
                if (j.value("id", "") == item) return &j;
        return nullptr;
    };
    auto contents = [&] {
        std::string dims, rest;
        for (const auto& k : s["constraints"])
            if (k.contains("value") && !k["value"].is_null() && k["value"] != "")
                dims += (dims.empty() ? "" : "; ") + k.value("id", "") + " " + k.value("type", "") + " " +
                        joined(k.value("refs", std::vector<std::string>{})) + " = " +
                        (k["value"].is_string() ? k["value"].get<std::string>() : k["value"].dump());
        for (const char* l : {"points", "curves"})
            for (const auto& j : s[l]) rest += (rest.empty() ? "" : ", ") + j.value("id", "");
        return "Dimensions: " + (dims.empty() ? "none" : dims) + ". Points and curves: " + rest;
    };

    bool any = false;
    if (op.contains("remove")) {
        any = true;
        sketch::Sketch sk = sketch::Sketch::fromJson(s);
        for (const auto& item : refList(op["remove"], "remove")) {
            const bool constraint = std::any_of(sk.constraints.begin(), sk.constraints.end(),
                                                [&](const auto& k) { return k.id == item; });
            if (constraint) sk.removeConstraint(item);
            else if (sk.point(item) || sk.curve(item)) sk.remove(item);  // with what depends on it
            else if (!find(item)) throw std::runtime_error("The sketch has no '" + item + "'. " + contents());
        }
        sk.removeOrphanPoints();
        s = sk.toJson();
        for (const char* l : lists)
            if (!s.contains(l)) s[l] = Json::array();
    }
    if (op.contains("add")) {
        any = true;
        if (!op["add"].is_object()) throw std::runtime_error("\"add\" must be {\"points\": [...], \"curves\": [...], \"constraints\": [...]}");
        checkKeys(op["add"], "\"add\" of a sketch", {"points", "curves", "constraints"});
        for (auto it = op["add"].begin(); it != op["add"].end(); ++it) {
            if (!it.value().is_array()) throw std::runtime_error("\"" + it.key() + "\" must be a list");
            for (const auto& j : it.value()) {
                const std::string item = j.is_object() ? j.value("id", "") : "";
                if (item.empty()) throw std::runtime_error("Each new item of a sketch needs an \"id\"");
                if (find(item)) throw std::runtime_error("The sketch already has '" + item + "'; choose another id or use \"set\"");
                s[it.key()].push_back(j);
            }
        }
    }
    if (op.contains("set")) {
        any = true;
        if (!op["set"].is_object()) throw std::runtime_error("\"set\" must be {\"<id>\": value}, e.g. {\"k1\": \"30 mm\"}");
        for (auto it = op["set"].begin(); it != op["set"].end(); ++it) {
            Json* item = find(it.key());
            if (!item) throw std::runtime_error("The sketch has no '" + it.key() + "'. " + contents());
            const Json& v = it.value();
            if (v.is_object()) {
                item->update(v);
            } else if (v.is_array() && v.size() == 2 && item->contains("x") && !item->contains("type")) {
                (*item)["x"] = v[0], (*item)["y"] = v[1];
            } else if (item->value("type", "") == "circle" && v.is_number()) {
                (*item)["r"] = v;
            } else if ((v.is_string() || v.is_number()) && item->contains("value")) {
                (*item)["value"] = v.is_number() ? Json(v.dump()) : v;
            } else {
                throw std::runtime_error("'" + it.key() + "' cannot be set to " + v.dump() +
                                         ": give a dimension its value, a point [x, y], a circle its radius, or an object of fields. " +
                                         contents());
            }
        }
    }
    if (!any) throw std::runtime_error("\"sketch\" needs \"set\", \"add\" or \"remove\". " + contents());
    sketch::Sketch::fromJson(s);  // throws on broken references
    params["sketch"] = s;
    const std::string name = r->name;
    ctx.document().setFeatureParams(id, params);
    return "edit " + name;
}

// ----- Parameters -----

namespace {

// `text` with the parameter renamed; unchanged when it is no expression or does not use it.
std::string renamedIn(const std::string& text, const std::string& from, const std::string& to) {
    try {
        const auto symbols = core::Expression::parse(text).symbols();
        if (std::find(symbols.begin(), symbols.end(), from) == symbols.end()) return text;
    } catch (const core::ExpressionError&) {
        return text;
    }
    auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80; };
    std::string out;
    for (std::size_t i = 0; i < text.size();) {
        if (!word(text[i])) {
            out += text[i++];
            continue;
        }
        std::size_t j = i;
        while (j < text.size() && word(text[j])) ++j;
        const std::string token = text.substr(i, j - i);
        out += token == from ? to : token;
        i = j;
    }
    return out;
}

}  // namespace

std::string runRenameParameter(const Json& op, OpContext& ctx,
                               const std::function<const features::CommandDescriptor*(const std::string&)>& descriptor) {
    checkKeys(op, "\"rename_parameter\"", {"name", "to"});
    if (!op.contains("name") || !op.contains("to")) throw std::runtime_error("\"rename_parameter\" needs \"name\" and \"to\"");
    const std::string from = textIn(op, "name"), to = trimmed(textIn(op, "to"));
    core::Document& doc = ctx.document();
    if (!doc.parameters().find(from)) {
        std::vector<std::string> names;
        for (const auto& p : doc.parameters().all()) names.push_back(p.name);
        throw std::runtime_error("There is no parameter '" + from + "'. Parameters: " + (names.empty() ? "none" : joined(names)));
    }
    if (from == to) return "keep " + from;
    if (!core::isValidIdentifier(to)) throw std::runtime_error("'" + to + "' cannot be a parameter name (letters, digits and _, not a unit or a function)");
    if (doc.parameters().find(to)) throw std::runtime_error("There is already a parameter '" + to + "'");

    // The table again, in the same order.
    core::ParameterTable table;
    for (core::Parameter p : doc.parameters().all()) {
        p.expression = renamedIn(p.expression, from, to);
        if (p.name == from) p.name = to;
        table.set(p);
    }
    doc.parameters() = table;
    doc.setParameter(table.all().front());  // marks everything for recompute

    std::function<void(Json&)> rename = [&](Json& v) {
        if (v.is_string()) v = renamedIn(v.get<std::string>(), from, to);
        else if (v.is_array())
            for (auto& x : v) rename(x);
    };
    std::vector<std::pair<std::string, Json>> edits;
    for (const auto& r : doc.features()) {
        Json params = r.params;
        const features::CommandDescriptor* d = descriptor(r.type);
        for (auto it = params.begin(); it != params.end(); ++it) {
            if (it.key() == "sketch" && it.value().is_object()) {
                if (auto k = it.value().find("constraints"); k != it.value().end() && k->is_array())
                    for (auto& c : *k)
                        if (c.is_object() && c.contains("value")) rename(c["value"]);
                continue;
            }
            bool expression = true;  // references, choices and texts are not
            if (d)
                for (const auto& in : d->inputs)
                    if (in.key == it.key())
                        expression = in.kind == features::InputKind::Length || in.kind == features::InputKind::Angle ||
                                     in.kind == features::InputKind::Integer || in.kind == features::InputKind::Number ||
                                     in.kind == features::InputKind::Point;
            if (expression) rename(it.value());
        }
        if (params != r.params) edits.emplace_back(r.id, std::move(params));
    }
    for (const auto& [id, params] : edits) doc.setFeatureParams(id, params);

    if (Json marks = doc.extra("customize"); marks.is_object() && marks.contains(from)) {
        marks[to] = marks[from];
        marks.erase(from);
        doc.setExtra("customize", marks);
    }
    if (Json listing = doc.extra("publish"); listing.is_object() && listing.contains("variants") && listing["variants"].is_array()) {
        for (auto& v : listing["variants"]) {
            if (!v.is_object() || !v.contains("parameters") || !v["parameters"].is_object()) continue;
            Json next = Json::object();
            for (auto it = v["parameters"].begin(); it != v["parameters"].end(); ++it) {
                Json value = it.value();
                rename(value);
                next[it.key() == from ? to : it.key()] = value;
            }
            v["parameters"] = next;
        }
        if (listing != doc.extra("publish")) doc.setExtra("publish", listing);
    }
    return "rename " + from + " to " + to;
}

std::string runCustomize(const Json& op, OpContext& ctx) {
    checkKeys(op, "\"customize\"", {"parameter", "on", "min", "max", "step", "label"});
    core::Document& doc = ctx.document();
    const std::string name = op.contains("parameter") ? textIn(op, "parameter") : std::string();
    if (!doc.parameters().find(name)) {
        std::vector<std::string> names;
        for (const auto& p : doc.parameters().all()) names.push_back(p.name);
        throw std::runtime_error("\"customize\" needs \"parameter\": one of " + (names.empty() ? "(the design has none)" : joined(names)));
    }
    Json marks = doc.extra("customize");
    if (!marks.is_object()) marks = Json::object();
    if (op.contains("on") && !flagIn(op, "on")) {
        marks.erase(name);
        doc.setExtra("customize", marks.empty() ? Json() : marks);
        return "take " + name + " out of Customize";
    }
    Json m = marks.contains(name) && marks[name].is_object() ? marks[name] : Json::object();
    for (const char* k : {"min", "max"})
        if (op.contains(k)) m[k] = numberIn(op, k, -1e6, 1e6);
    if (op.contains("step")) m["step"] = numberIn(op, "step", 1e-6, 1e6);
    if (op.contains("label")) m["label"] = textIn(op, "label");
    if (m.contains("min") != m.contains("max")) throw std::runtime_error("Give both \"min\" and \"max\"");
    if (m.contains("min") && !(m["min"].get<double>() < m["max"].get<double>())) throw std::runtime_error("\"min\" must be below \"max\"");
    marks[name] = m;
    doc.setExtra("customize", marks);
    return "customize " + name;
}

}  // namespace detail

}  // namespace modeler::assist
