// Batches of edits for an assistant: aliases, selectors, defaults, all or nothing.
// SPDX-License-Identifier: MIT
#include "detail.h"

#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace modeler::assist {

namespace {

using detail::bodiesFor;
using detail::EdgeInfo;
using detail::FaceInfo;

std::string trim(std::string s) {
    const auto a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return {};
    const auto b = s.find_last_not_of(" \t");
    return s.substr(a, b - a + 1);
}

struct Selector {
    std::string kind;
    std::vector<std::string> args;
};

std::optional<Selector> parseSelector(const std::string& s) {
    if (s.size() < 2 || s[0] != '@') return std::nullopt;
    Selector sel;
    const auto open = s.find('(');
    if (open == std::string::npos) {
        sel.kind = s.substr(1);
    } else {
        if (s.back() != ')') throw std::runtime_error("Selector '" + s + "' has no closing parenthesis");
        sel.kind = s.substr(1, open - 1);
        std::stringstream in(s.substr(open + 1, s.size() - open - 2));
        for (std::string part; std::getline(in, part, ',');) sel.args.push_back(trim(part));
    }
    static const std::set<std::string> kinds = {"profiles", "faces", "face", "edges", "selection"};
    if (!kinds.count(sel.kind)) return std::nullopt;  // an ordinary string that starts with @
    return sel;
}

std::optional<kernel::Vec3> axisDir(const std::string& a) {
    if (a.size() != 2 || (a[0] != '+' && a[0] != '-')) return std::nullopt;
    const double s = a[0] == '+' ? 1.0 : -1.0;
    switch (a[1]) {
        case 'x': case 'X': return kernel::Vec3{s, 0, 0};
        case 'y': case 'Y': return kernel::Vec3{0, s, 0};
        case 'z': case 'Z': return kernel::Vec3{0, 0, s};
        default: return std::nullopt;
    }
}
double dot(const kernel::Vec3& a, const kernel::Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

std::vector<const kernel::Body*> requireBodies(const features::ModelState& st, const Selector& sel) {
    if (sel.args.empty() || sel.args[0].empty())
        throw std::runtime_error("@" + sel.kind + " needs a body, e.g. @" + sel.kind + "(f1, +z)");
    auto bodies = bodiesFor(st, sel.args[0]);
    if (bodies.empty()) throw std::runtime_error("@" + sel.kind + ": there is no body '" + sel.args[0] + "' at this point");
    return bodies;
}

// Flat faces facing `dir`, outermost first (largest area first among equals).
std::vector<FaceInfo> facesFacing(const kernel::Body& b, const kernel::Vec3& dir) {
    std::vector<FaceInfo> out;
    for (auto& f : detail::faceInfos(b))
        if (f.normal && dot(*f.normal, dir) > 0.999) out.push_back(std::move(f));
    std::stable_sort(out.begin(), out.end(), [&](const FaceInfo& a, const FaceInfo& c) {
        const double da = dot(a.center, dir), dc = dot(c.center, dir);
        if (std::abs(da - dc) > 1e-6) return da > dc;
        return a.area > c.area;
    });
    return out;
}

std::vector<std::string> selectFaces(const features::ModelState& st, const Selector& sel, bool one) {
    const std::string filter = sel.args.size() > 1 ? sel.args[1] : (one ? "" : "all");
    std::vector<std::string> out;
    for (const kernel::Body* b : requireBodies(st, sel)) {
        if (auto dir = axisDir(filter)) {
            auto faces = facesFacing(*b, *dir);
            if (one) {
                if (!faces.empty()) out.push_back(b->id + "|" + faces.front().name);
                continue;
            }
            for (const auto& f : faces) out.push_back(b->id + "|" + f.name);
            continue;
        }
        if (one) throw std::runtime_error("@face needs a direction: @face(" + sel.args[0] + ", +z)");
        for (const auto& f : detail::faceInfos(*b)) {
            const bool round = f.kind == "cylinder" || f.kind == "cone" || f.kind == "sphere" || f.kind == "torus";
            if (filter == "all" || filter == f.kind || (filter == "round" && round)) out.push_back(b->id + "|" + f.name);
            else if (filter != "plane" && filter != "cylinder" && filter != "cone" && filter != "sphere" &&
                     filter != "torus" && filter != "surface" && filter != "round")
                throw std::runtime_error("@faces: unknown filter '" + filter + "' (all, +x..-z, plane, cylinder, round)");
        }
    }
    if (out.empty()) throw std::runtime_error("No face matches @" + sel.kind + "(" + sel.args[0] + (sel.args.size() > 1 ? ", " + sel.args[1] : "") + ")");
    return out;
}

std::vector<std::string> selectEdges(const features::ModelState& st, const Selector& sel) {
    const std::string filter = sel.args.size() > 1 ? sel.args[1] : "all";
    std::vector<std::string> out;
    for (const kernel::Body* b : requireBodies(st, sel)) {
        const auto edges = detail::edgeInfos(*b);
        if (auto dir = axisDir(filter)) {
            auto faces = facesFacing(*b, *dir);
            if (faces.empty()) continue;
            for (const auto& e : edges)
                if (!e.seam)
                    for (TopExp_Explorer ex(faces.front().shape, TopAbs_EDGE); ex.More(); ex.Next())
                        if (ex.Current().IsSame(e.shape)) {
                            out.push_back(b->id + "|" + e.name);
                            break;
                        }
            continue;
        }
        std::optional<kernel::Vec3> along;
        if (filter == "x") along = kernel::Vec3{1, 0, 0};
        else if (filter == "y") along = kernel::Vec3{0, 1, 0};
        else if (filter == "z") along = kernel::Vec3{0, 0, 1};
        else if (filter != "all" && filter != "line" && filter != "circle")
            throw std::runtime_error("@edges: unknown filter '" + filter + "' (all, x, y, z, line, circle, +x..-z)");
        for (const auto& e : edges) {
            if (e.seam) continue;
            bool take = filter == "all" || filter == e.kind;
            if (along) take = e.direction && std::abs(dot(*e.direction, *along)) > 0.999;
            if (take) out.push_back(b->id + "|" + e.name);
        }
    }
    if (out.empty()) throw std::runtime_error("No edge matches @edges(" + sel.args[0] + (sel.args.size() > 1 ? ", " + sel.args[1] : "") + ")");
    return out;
}

double profileArea(const kernel::Profile& p) {
    GProp_GProps g;
    BRepGProp::SurfaceProperties(p.face, g);
    return g.Mass();
}

std::vector<std::string> selectProfiles(const features::ModelState& st, const Selector& sel) {
    if (sel.args.empty() || sel.args[0].empty()) throw std::runtime_error("@profiles needs a sketch id, e.g. @profiles(f2)");
    const features::SketchObject* s = st.sketch(sel.args[0]);
    if (!s) throw std::runtime_error("@profiles: there is no sketch '" + sel.args[0] + "' at this point");
    const auto& ps = s->shapes.profiles;
    if (ps.empty()) throw std::runtime_error("Sketch " + s->name + " has no closed region");
    const std::string filter = sel.args.size() > 1 ? sel.args[1] : "all";
    std::vector<std::string> out;
    if (filter == "largest" || filter == "smallest") {
        std::size_t best = 0;
        for (std::size_t i = 1; i < ps.size(); ++i) {
            const double a = profileArea(ps[i]), b = profileArea(ps[best]);
            if (filter == "largest" ? a > b : a < b) best = i;
        }
        out.push_back(s->id + "|" + ps[best].key);
        return out;
    }
    for (const auto& p : ps) {
        bool take = filter == "all";
        if (!take) {  // a curve id: the regions it bounds
            std::stringstream in(p.key.substr(0, p.key.find('#')));
            for (std::string id; std::getline(in, id, ',');)
                if (id == filter || id == "edge:" + filter) take = true;
        }
        if (take) out.push_back(s->id + "|" + p.key);
    }
    if (out.empty()) throw std::runtime_error("No region of " + s->name + " is bounded by '" + filter + "'");
    return out;
}

std::vector<std::string> selectSelection(const Selector& sel, const std::vector<std::string>& selection) {
    if (selection.empty()) throw std::runtime_error("Nothing is selected (or @selection is used outside the open window)");
    const std::string what = sel.args.empty() ? "all" : sel.args[0];
    std::vector<std::string> out;
    for (const auto& r : selection) {
        const auto bar = r.find('|');
        std::string kind = "bodies";
        if (bar != std::string::npos) {
            const std::string name = r.substr(bar + 1);
            // Edge names join two face names with '|'; faces have none.
            kind = name.find('|') != std::string::npos ? "edges" : "faces";
            if (name.find(':') == std::string::npos) kind = "profiles";  // sketch curves and regions
        }
        if (what == "all" || what == kind) out.push_back(r);
    }
    if (out.empty()) throw std::runtime_error("The selection has no " + what);
    return out;
}

}  // namespace

bool isSelector(const std::string& s) {
    try {
        return parseSelector(s).has_value();
    } catch (const std::exception&) {
        return true;  // malformed, but meant as one
    }
}

std::vector<std::string> expandSelector(const std::string& s, const features::ModelState& state,
                                        const std::vector<std::string>& selection) {
    auto sel = parseSelector(s);
    if (!sel) return {s};
    if (sel->kind == "profiles") return selectProfiles(state, *sel);
    if (sel->kind == "faces") return selectFaces(state, *sel, false);
    if (sel->kind == "face") return selectFaces(state, *sel, true);
    if (sel->kind == "edges") return selectEdges(state, *sel);
    return selectSelection(*sel, selection);
}

// ----- applyOps -----

namespace {

struct Batch final : OpContext {
    core::Document& doc;
    features::Model& scratch;
    const features::FeatureRegistry& registry;
    const ApplyOptions& options;
    std::set<std::string> hidden;
    bool geometry = false;                       // an op may have changed shapes
    Json notes = Json::array();

    Batch(core::Document& d, features::Model& m, const features::FeatureRegistry& r, const ApplyOptions& o)
        : doc(d), scratch(m), registry(r), options(o), hidden(o.hidden ? *o.hidden : readHidden(d).ids) {}

    // ----- OpContext -----
    core::Document& document() override { return doc; }
    const features::Model& model() override {
        scratch.recompute();
        return scratch;
    }
    void note(const std::string& text) override { notes.push_back(text); }

    static std::vector<std::string> list(const Json& refs) {
        if (refs.is_string()) return {refs.get<std::string>()};
        if (refs.is_array() && !refs.empty() && std::all_of(refs.begin(), refs.end(), [](const Json& r) { return r.is_string(); }))
            return refs.get<std::vector<std::string>>();
        throw std::runtime_error("Expected a reference or a list of references, not " + refs.dump());
    }

    std::vector<std::string> bodies(const Json& refs) override {
        const features::ModelState& st = stateAtMarker();
        std::vector<std::string> out;
        auto add = [&](const std::string& id) {
            if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
        };
        for (const auto& raw : list(refs)) {
            const std::string r = substitute(raw);
            if (r == "all" || r == "*") {
                for (const auto& b : st.bodies) add(b.id);
                continue;
            }
            if (isSelector(r)) {  // the owners of what it gives
                std::size_t taken = 0;
                for (const auto& ref : expandSelector(r, st, options.selection))
                    if (const auto id = ref.substr(0, ref.find('|')); st.find(id)) add(id), ++taken;
                if (!taken) throw std::runtime_error(r + " gives no body. Bodies: " + detail::bodyList(st));
                continue;
            }
            auto found = bodiesFor(st, r);
            const bool byName = !found.empty() && found.front()->name == r && found.front()->id != r;
            if (byName && found.size() > 1)
                throw std::runtime_error("Several bodies are called '" + r + "'; give an id. Bodies: " + detail::bodyList(st));
            if (found.empty()) {  // a bare alias or the name of a feature
                std::string id;
                if (auto it = aliases.find(r); it != aliases.end()) id = it->second;
                for (const auto& f : doc.features())
                    if (id.empty() && f.name == r) id = f.id;
                if (!id.empty()) found = bodiesFor(st, id);
            }
            if (found.empty()) {
                const std::string id = doc.feature(r) ? r : std::string();
                throw std::runtime_error((id.empty() ? "There is no body '" + r + "'"
                                                     : "Feature " + id + " makes no body of its own") +
                                         ". Bodies: " + detail::bodyList(st));
            }
            for (const auto* b : found) add(b->id);
        }
        if (out.empty()) throw std::runtime_error("The design has no bodies yet");
        return out;
    }

    std::vector<std::string> faces(const Json& refs) override {
        const features::ModelState& st = stateAtMarker();
        std::vector<std::string> out;
        auto add = [&](const std::string& ref) {
            if (std::find(out.begin(), out.end(), ref) == out.end()) out.push_back(ref);
        };
        for (const auto& raw : list(refs)) {
            const std::string r = substitute(raw);
            std::vector<std::string> given = isSelector(r) ? expandSelector(r, st, options.selection) : std::vector<std::string>{r};
            for (const auto& ref : given) {
                const auto bar = ref.find('|');
                if (bar == std::string::npos)
                    throw std::runtime_error("'" + ref + "' is not a face: give \"<body>|<face>\" or a selector such as @face(" + ref + ", +z)");
                const auto owners = bodiesFor(st, ref.substr(0, bar));
                if (owners.size() != 1)
                    throw std::runtime_error("There is no body '" + ref.substr(0, bar) + "'. Bodies: " + detail::bodyList(st));
                const std::string face = ref.substr(bar + 1);
                const auto& names = owners.front()->faceNames;
                if (std::find(names.begin(), names.end(), face) == names.end()) {
                    std::string some;
                    for (std::size_t i = 0; i < names.size() && i < 12; ++i) some += (i ? ", " : "") + names[i];
                    if (names.size() > 12) some += ", ...";
                    throw std::runtime_error("Body " + owners.front()->id + " has no face '" + face + "'. Faces: " + some);
                }
                add(owners.front()->id + "|" + face);
            }
        }
        return out;
    }

    // ----- Edits -----
    std::map<std::string, std::string> aliases;  // alias -> feature id
    Json added = Json::object();
    std::vector<std::string> touched;            // feature ids, in order
    std::map<std::string, int> touchedBy;        // feature id -> op index
    std::vector<std::string> labels;

    std::string substitute(const std::string& s) const {
        std::string out;
        std::size_t i = 0;
        while (i < s.size()) {
            const auto open = s.find("${", i);
            if (open == std::string::npos) {
                out += s.substr(i);
                break;
            }
            const auto close = s.find('}', open);
            if (close == std::string::npos) throw std::runtime_error("'${' without '}' in \"" + s + "\"");
            const std::string name = s.substr(open + 2, close - open - 2);
            auto it = aliases.find(name);
            if (it == aliases.end()) throw std::runtime_error("Unknown alias ${" + name + "} (give an add op \"as\": \"" + name + "\" first)");
            out += s.substr(i, open - i) + it->second;
            i = close + 1;
        }
        return out;
    }
    Json substituteAll(const Json& j) const {
        if (j.is_string()) return substitute(j.get<std::string>());
        if (j.is_array()) {
            Json a = Json::array();
            for (const auto& x : j) a.push_back(substituteAll(x));
            return a;
        }
        if (j.is_object()) {
            Json o = Json::object();
            for (auto it = j.begin(); it != j.end(); ++it) o[it.key()] = substituteAll(it.value());
            return o;
        }
        return j;
    }

    // Feature id from an id, an alias ("${a}" or "a") or a feature name.
    std::string feature(const Json& op) const {
        if (!op.contains("feature") || !op["feature"].is_string()) throw std::runtime_error("The op needs \"feature\"");
        const std::string f = substitute(op["feature"].get<std::string>());
        if (doc.feature(f)) return f;
        if (auto it = aliases.find(f); it != aliases.end()) return it->second;
        for (const auto& r : doc.features())
            if (r.name == f) return r.id;
        throw std::runtime_error("There is no feature '" + f + "'");
    }

    const features::CommandDescriptor* descriptor(const std::string& type) const {
        for (const auto& d : builtinDescriptors())
            if (d.featureType == type) return &d;
        if (options.commands)
            for (const auto& d : *options.commands)
                if (d.featureType == type) return &d;
        return nullptr;
    }

    // Selectors in params, resolved on `state`. A list input keeps a list; a
    // single input takes the one reference.
    Json resolveSelectors(const Json& params, const features::ModelState& state, const features::CommandDescriptor* d) const {
        Json out = params;
        for (auto it = out.begin(); it != out.end(); ++it) {
            bool single = false;
            if (d)
                for (const auto& in : d->inputs)
                    if (in.key == it.key())
                        single = !in.multiple && (in.kind == features::InputKind::Face || in.kind == features::InputKind::Edge ||
                                                  in.kind == features::InputKind::Body || in.kind == features::InputKind::Text ||
                                                  in.kind == features::InputKind::Plane);
            Json& v = it.value();
            if (v.is_string() && isSelector(v.get<std::string>())) {
                auto refs = expandSelector(v.get<std::string>(), state, options.selection);
                const bool face = v.get<std::string>().rfind("@face(", 0) == 0;
                if (single) {
                    if (refs.size() != 1)
                        throw std::runtime_error("\"" + it.key() + "\" takes one reference, but " + v.get<std::string>() +
                                                 " gives " + std::to_string(refs.size()));
                    v = refs.front();
                } else if (face && !d) {
                    v = refs.front();
                } else {
                    v = refs;
                }
            } else if (v.is_array()) {
                Json flat = Json::array();
                std::set<std::string> seen;
                bool any = false;
                for (const auto& x : v) {
                    if (x.is_string() && isSelector(x.get<std::string>())) {
                        any = true;
                        for (auto& r : expandSelector(x.get<std::string>(), state, options.selection))
                            if (seen.insert(r).second) flat.push_back(r);
                    } else {
                        if (x.is_string()) seen.insert(x.get<std::string>());
                        flat.push_back(x);
                    }
                }
                if (any) v = flat;
            }
        }
        return out;
    }

    void touch(const std::string& id, int index) {
        if (!touchedBy.count(id)) touched.push_back(id);
        touchedBy[id] = index;
    }

    const features::ModelState& stateAtMarker() {
        scratch.recompute();
        return scratch.current();
    }

    void run(const Json& op, int index) {
        if (!op.is_object() || !op.contains("op")) throw std::runtime_error("Each op is an object with \"op\"");
        if (!op["op"].is_string()) throw std::runtime_error("\"op\" must be text, one of: " + joined(kinds()));
        const std::string kind = op["op"].get<std::string>();
        for (const Extension* e : options.extensions) {
            const auto mine = e->ops();
            if (std::find(mine.begin(), mine.end(), kind) == mine.end()) continue;
            labels.push_back(e->run(kind, op, *this));
            return;
        }
        if (kind == "body") {
            labels.push_back(detail::runBody(op, *this, hidden, options.extensions));
            return;
        }
        if (kind == "visibility") {
            labels.push_back(detail::runVisibility(op, *this, hidden));
            return;
        }
        if (kind == "customize") {
            labels.push_back(detail::runCustomize(op, *this));
            return;
        }
        geometry = true;
        if (kind == "sketch") {
            const std::string id = feature(op);
            labels.push_back(detail::runSketch(op, id, *this));
            touch(id, index);
        } else if (kind == "rename_parameter") {
            labels.push_back(detail::runRenameParameter(op, *this, [this](const std::string& t) { return descriptor(t); }));
        } else if (kind == "add") {
            const std::string type = op.value("type", "");
            if (type.empty()) throw std::runtime_error("\"add\" needs a \"type\"");
            if (!registry.find(type)) throw std::runtime_error("Unknown feature type '" + type + "' (see the types tool)");
            const features::CommandDescriptor* d = descriptor(type);
            Json params = substituteAll(op.value("params", Json::object()));
            if (!params.is_object()) throw std::runtime_error("\"params\" must be an object");
            if (d) {
                for (const auto& in : d->inputs)
                    if (!params.contains(in.key) && !in.optional && !in.defaultValue.is_null()) params[in.key] = in.defaultValue;
                for (auto it = d->fixedParams.begin(); it != d->fixedParams.end(); ++it)
                    if (!params.contains(it.key())) params[it.key()] = it.value();
            }
            params = resolveSelectors(params, stateAtMarker(), d);
            const std::string name = op.value("name", "");
            const std::string id = features::addRegisteredFeature(doc, registry, type, params, name);
            const std::string alias = op.value("as", "");
            if (!alias.empty()) {
                if (aliases.count(alias)) throw std::runtime_error("Alias '" + alias + "' is used twice");
                aliases[alias] = id;
            }
            added[alias.empty() ? "#" + std::to_string(index) : alias] = id;
            touch(id, index);
            labels.push_back("add " + doc.feature(id)->name);
        } else if (kind == "edit") {
            const std::string id = feature(op);
            const core::FeatureRecord* r = doc.feature(id);
            Json delta = substituteAll(op.value("params", Json::object()));
            if (!delta.is_object()) throw std::runtime_error("\"params\" must be an object");
            scratch.recompute();
            const features::ModelState* before = scratch.stateBefore(id);
            if (!before) before = &scratch.current();
            delta = resolveSelectors(delta, *before, descriptor(r->type));
            Json params = r->params;
            for (auto it = delta.begin(); it != delta.end(); ++it) {
                if (it.value().is_null()) params.erase(it.key());
                else params[it.key()] = it.value();
            }
            doc.setFeatureParams(id, params);
            touch(id, index);
            labels.push_back("edit " + r->name);
        } else if (kind == "remove") {
            const std::string id = feature(op);
            labels.push_back("remove " + doc.feature(id)->name);
            doc.removeFeature(id);
            touchedBy.erase(id);
            std::erase(touched, id);
        } else if (kind == "suppress" || kind == "unsuppress") {
            const std::string id = feature(op);
            const bool on = kind == "suppress" ? op.value("value", true) : false;
            doc.setSuppressed(id, on);
            touch(id, index);
            labels.push_back((on ? "suppress " : "unsuppress ") + doc.feature(id)->name);
        } else if (kind == "rename") {
            const std::string id = feature(op);
            const std::string name = op.value("name", "");
            if (name.empty()) throw std::runtime_error("\"rename\" needs a \"name\"");
            doc.renameFeature(id, name);
            labels.push_back("rename " + name);
        } else if (kind == "move") {
            const std::string id = feature(op);
            const int to = op.value("index", -1);
            if (to < 0 || to >= static_cast<int>(doc.features().size())) throw std::runtime_error("\"index\" is out of range");
            doc.moveFeature(id, static_cast<std::size_t>(to));
            touch(id, index);
            labels.push_back("move " + doc.feature(id)->name);
        } else if (kind == "marker") {
            const int to = op.value("index", -1);
            if (to < 0 || to > static_cast<int>(doc.features().size())) throw std::runtime_error("\"index\" is out of range");
            doc.setMarker(static_cast<std::size_t>(to));
            labels.push_back("roll back to " + std::to_string(to));
        } else if (kind == "parameter") {
            core::Parameter p;
            p.name = op.value("name", "");
            const core::Parameter* old = doc.parameters().find(p.name);
            if (old) p = *old;  // what the op leaves out stays
            if (op.contains("expression")) p.expression = op["expression"].is_number() ? op["expression"].dump() : textIn(op, "expression");
            if (op.contains("comment")) p.comment = textIn(op, "comment");
            const std::string k = op.value("kind", "");
            if (k == "angle" || (k.empty() && p.expression.find("deg") != std::string::npos)) p.kind = core::ValueKind::Angle;
            else if (k == "number" || k == "unitless") p.kind = core::ValueKind::Unitless;
            else if (!old || k == "length") p.kind = core::ValueKind::Length;
            if (p.name.empty() || p.expression.empty()) throw std::runtime_error("\"parameter\" needs \"name\" and \"expression\"");
            doc.setParameter(p);
            labels.push_back("set " + p.name);
        } else if (kind == "remove_parameter") {
            const std::string name = op.value("name", "");
            const auto users = doc.parameters().dependents(name);
            if (!users.empty()) throw std::runtime_error("Parameter '" + name + "' is used by " + users.front());
            if (!doc.removeParameter(name)) throw std::runtime_error("There is no parameter '" + name + "'");
            labels.push_back("remove " + name);
        } else {
            throw std::runtime_error("Unknown op '" + kind + "'. Ops: " + joined(kinds()));
        }
    }

    std::vector<std::string> kinds() const {
        std::vector<std::string> out = {"add", "edit", "sketch", "remove", "suppress", "unsuppress", "rename", "move", "marker",
                                        "parameter", "rename_parameter", "remove_parameter", "body", "visibility", "customize"};
        for (const Extension* e : options.extensions)
            for (auto& k : e->ops()) out.push_back(k);
        return out;
    }
};

std::string joinLabel(const std::vector<std::string>& parts) {
    std::string s;
    for (std::size_t i = 0; i < parts.size() && i < 4; ++i) s += (i ? ", " : "") + parts[i];
    if (parts.size() > 4) s += " and " + std::to_string(parts.size() - 4) + " more";
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

Json featureJson(const features::Model& m, const core::FeatureRecord& r) {
    const auto st = m.status(r.id);
    Json j = {{"id", r.id}, {"type", r.type}, {"name", r.name}, {"status", detail::healthName(st.health)}};
    if (!st.message.empty()) j["message"] = st.message;
    return j;
}

}  // namespace

ApplyResult applyOps(const core::Document& base, const features::FeatureRegistry& registry, const Json& input,
                     const ApplyOptions& options) {
    ApplyResult res;
    const Json* opsPtr = &input;
    if (input.is_object()) {
        if (!input.contains("ops")) {
            res.error = "Expected {\"ops\": [...]} or a list of ops";
            return res;
        }
        opsPtr = &input["ops"];
    }
    if (!opsPtr->is_array()) {
        res.error = "\"ops\" must be a list";
        return res;
    }
    const Json& ops = *opsPtr;

    core::Document doc = base;
    features::Model model(doc, registry);
    model.recompute();
    std::set<std::string> errorsBefore;
    for (const auto& r : doc.features())
        if (model.status(r.id).health == features::FeatureHealth::Error) errorsBefore.insert(r.id);

    Batch batch(doc, model, registry, options);
    const std::set<std::string> hiddenBefore = batch.hidden;
    for (std::size_t i = 0; i < ops.size(); ++i) {
        try {
            batch.run(ops[i], static_cast<int>(i));
        } catch (const std::exception& e) {
            res.error = "Op " + std::to_string(i) + ": " + e.what();
            res.failedOp = static_cast<int>(i);
            res.report = {{"done", i}, {"of", ops.size()}};
            return res;
        }
    }
    if (batch.hidden != hiddenBefore) writeHidden(doc, {batch.hidden, readHidden(base).step + 1});
    model.recompute();

    // Features that fail now and did not before: the batch broke them.
    Json failed = Json::array();
    for (const auto& r : doc.features()) {
        const auto st = model.status(r.id);
        if (st.health != features::FeatureHealth::Error || errorsBefore.count(r.id)) continue;
        failed.push_back(featureJson(model, r));
        if (res.error.empty()) {
            res.error = r.name + " (" + r.id + "): " + st.message;
            auto it = batch.touchedBy.find(r.id);
            res.failedOp = it != batch.touchedBy.end() ? it->second : static_cast<int>(ops.size()) - 1;
        }
    }

    Json touched = Json::array();
    for (const auto& id : batch.touched)
        if (const core::FeatureRecord* r = doc.feature(id)) touched.push_back(featureJson(model, *r));
    // Short: what the batch touched, the bodies, and other features that are
    // not fine (the whole timeline is in inspect).
    const Json all = summary(model, options.extensions, batch.hidden);
    Json problems = Json::array();
    for (const auto& f : all["features"])
        if (f["status"] != "ok" && !batch.touchedBy.count(f["id"].get<std::string>())) problems.push_back(f);
    if (batch.geometry) {
        res.report = {{"added", batch.added}, {"touched", touched}, {"bodies", all["bodies"]}};
    } else {  // only properties: sizes did not change
        res.report = {{"bodies", detail::shortBodies(model, options.extensions, batch.hidden)}};
        Json setup = Json::object();
        for (const Extension* e : options.extensions) e->describeDesign(doc, setup);
        if (!setup.empty()) res.report["setup"] = setup;
    }
    if (!batch.notes.empty()) res.report["notes"] = batch.notes;
    if (!problems.empty()) res.report["otherProblems"] = problems;
    if (all.contains("marker")) res.report["marker"] = all["marker"];
    if (!failed.empty()) res.report["failed"] = failed;
    // Profiles of new sketches: what the next extrude needs.
    Json sketches = Json::array();
    for (const auto& id : batch.touched)
        if (const features::SketchObject* s = model.sketch(id)) {
            Json ps = Json::array();
            for (const auto& p : s->shapes.profiles) ps.push_back(s->id + "|" + p.key);
            sketches.push_back({{"id", s->id}, {"profiles", ps}, {"solved", s->solve.converged}});
        }
    if (!sketches.empty()) res.report["sketches"] = sketches;
    res.label = "AI: " + joinLabel(batch.labels);

    if (!failed.empty() && !options.keepErrors) {
        res.ok = false;
        res.report["kept"] = false;
        return res;
    }
    res.ok = true;
    res.error.clear();
    if (!failed.empty()) res.report["warning"] = "Kept although some features fail (keepErrors)";
    res.document = doc;
    return res;
}

}  // namespace modeler::assist
