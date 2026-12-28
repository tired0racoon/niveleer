// Reports for an assistant: compact JSON with short numbers.
// SPDX-License-Identifier: MIT
#include "detail.h"

#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>

#include <stdexcept>

namespace modeler::assist {

namespace {

using detail::round3;
using detail::vec;

Json bodyJson(const kernel::Body& b) {
    Json j = {{"id", b.id}, {"name", b.name}};
    try {
        const auto mp = kernel::massProperties(b);
        const auto [lo, hi] = kernel::boundingBox(b);
        const auto t = kernel::topology(b);
        const bool sheet = kernel::isSurface(b);
        j["kind"] = sheet ? "surface" : "solid";
        if (!sheet) j["volume"] = round3(mp.volume);
        j["area"] = round3(mp.area);
        j["size"] = vec({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z});
        j["min"] = vec(lo);
        j["max"] = vec(hi);
        j["faces"] = t.faces;
        j["edges"] = t.edges;
        if (!kernel::isValid(b)) j["valid"] = false;
    } catch (const std::exception& e) {
        j["error"] = e.what();
    }
    if (!b.visible) j["hidden"] = true;
    return j;
}

void describe(const core::Document& doc, const kernel::Body& b, const std::vector<const Extension*>& extensions,
              const std::set<std::string>& hidden, Json& j) {
    if (hidden.count(b.id)) j["hidden"] = true;
    for (const Extension* e : extensions) e->describeBody(doc, b.id, j);
}

}  // namespace

Json detail::shortBodies(const features::Model& model, const std::vector<const Extension*>& extensions,
                         const std::set<std::string>& hidden) {
    Json out = Json::array();
    for (const auto& b : model.bodies()) {
        Json j = {{"id", b.id}, {"name", b.name}};
        describe(model.document(), b, extensions, hidden, j);
        out.push_back(std::move(j));
    }
    return out;
}

Json summary(const features::Model& model, const std::vector<const Extension*>& extensions, const std::set<std::string>& hidden) {
    const auto& doc = model.document();
    Json features = Json::array();
    for (const auto& r : doc.features()) {
        const auto st = model.status(r.id);
        Json j = {{"id", r.id}, {"type", r.type}, {"name", r.name}, {"status", detail::healthName(st.health)}};
        if (!st.message.empty()) j["message"] = st.message;
        if (!st.missingPlugin.empty()) j["missingPlugin"] = st.missingPlugin;
        features.push_back(std::move(j));
    }
    Json bodies = Json::array();
    for (const auto& b : model.bodies()) {
        Json j = bodyJson(b);
        describe(doc, b, extensions, hidden, j);
        bodies.push_back(std::move(j));
    }
    Json out = {{"features", features}, {"bodies", bodies}};
    if (doc.marker() < doc.features().size()) out["marker"] = doc.marker();
    return out;
}

Json inspect(const features::Model& model, const InspectOptions& options) {
    const auto& doc = model.document();
    Json out = summary(model, options.extensions, options.hidden);
    if (!options.feature.empty()) {
        bool found = false;
        for (std::size_t i = 0; i < doc.features().size(); ++i) {
            const auto& r = doc.features()[i];
            if (options.feature != "all" && options.feature != r.id && options.feature != r.name) continue;
            out["features"][i]["params"] = r.params;
            found = true;
        }
        if (!found && options.feature != "all") throw std::runtime_error("There is no feature '" + options.feature + "'");
    }
    Json setup = Json::object();
    for (const Extension* e : options.extensions) e->describeDesign(doc, setup);
    if (!setup.empty()) out["setup"] = setup;
    Json hiddenOthers = Json::array();  // sketches and construction
    for (const auto& id : options.hidden)
        if (!model.body(id) && (model.sketch(id) || doc.feature(id))) hiddenOthers.push_back(id);
    if (!hiddenOthers.empty()) out["hidden"] = hiddenOthers;
    const Json marks = doc.extra("customize");

    Json params = Json::array();
    const auto values = doc.parameters().evaluate();
    for (const auto& p : doc.parameters().all()) {
        Json j = {{"name", p.name}, {"expression", p.expression}};
        auto it = values.find(p.name);
        if (it != values.end() && it->second.value) {
            const double v = it->second.value->value;
            j["value"] = round3(p.kind == core::ValueKind::Angle ? v * 180.0 / 3.14159265358979323846 : v);
        } else if (it != values.end()) {
            j["error"] = it->second.error;
        }
        if (!p.comment.empty()) j["comment"] = p.comment;
        if (marks.is_object() && marks.contains(p.name)) j["customize"] = marks[p.name];
        params.push_back(std::move(j));
    }
    out["parameters"] = params;

    Json sketches = Json::array();
    for (const auto& s : model.sketches()) {
        Json ps = Json::array();
        for (const auto& p : s.shapes.profiles) {
            GProp_GProps g;
            BRepGProp::SurfaceProperties(p.face, g);
            const gp_Pnt c = g.CentreOfMass();
            ps.push_back({{"ref", s.id + "|" + p.key}, {"area", round3(g.Mass())}, {"center", vec({c.X(), c.Y(), c.Z()})}});
        }
        Json curves = Json::array();
        for (const auto& c : s.sketch.curves) curves.push_back(c.id);
        Json j = {{"id", s.id}, {"name", s.name}, {"origin", vec(s.frame.origin)}, {"normal", vec(s.frame.normal)},
                  {"curves", curves}, {"profiles", ps}};
        if (!s.solve.converged) j["solved"] = false;
        sketches.push_back(std::move(j));
    }
    if (!sketches.empty()) out["sketches"] = sketches;

    Json construction = Json::array();
    for (const auto& p : model.planes())
        construction.push_back({{"id", p.id}, {"kind", "plane"}, {"origin", vec(p.frame.origin)}, {"normal", vec(p.frame.normal)}});
    for (const auto& a : model.axes())
        construction.push_back({{"id", a.id}, {"kind", "axis"}, {"origin", vec(a.origin)}, {"direction", vec(a.direction)}});
    for (const auto& p : model.points()) construction.push_back({{"id", p.id}, {"kind", "point"}, {"position", vec(p.position)}});
    if (!construction.empty()) out["construction"] = construction;

    if (!options.body.empty()) {
        const auto bodies = detail::bodiesFor(model.current(), options.body);
        if (bodies.size() != 1)
            throw std::runtime_error((bodies.empty() ? "There is no body '" : "Several bodies match '") + options.body +
                                     "'. Bodies: " + detail::bodyList(model.current()));
        const kernel::Body* b = bodies.front();
        Json detailJson = {{"id", b->id}};
        if (options.faces) {
            Json faces = Json::array();
            const auto infos = detail::faceInfos(*b);
            for (std::size_t i = 0; i < infos.size() && i < options.limit; ++i) {
                const auto& f = infos[i];
                Json j = {{"ref", b->id + "|" + f.name}, {"kind", f.kind}, {"area", round3(f.area)}, {"center", vec(f.center)}};
                if (f.normal) j["normal"] = vec(*f.normal);
                if (f.radius > 0) j["radius"] = round3(f.radius);
                faces.push_back(std::move(j));
            }
            if (infos.size() > options.limit) detailJson["facesOmitted"] = infos.size() - options.limit;
            detailJson["faces"] = faces;
        }
        if (options.edges) {
            Json edges = Json::array();
            std::size_t n = 0, total = 0;
            for (const auto& e : detail::edgeInfos(*b)) {
                if (e.seam) continue;
                ++total;
                if (n >= options.limit) continue;
                ++n;
                Json j = {{"ref", b->id + "|" + e.name}, {"kind", e.kind}, {"length", round3(e.length)}, {"mid", vec(e.mid)}};
                if (e.direction) j["direction"] = vec(*e.direction);
                if (e.kind == "circle") {
                    j["center"] = vec(e.center);
                    j["radius"] = round3(e.radius);
                }
                edges.push_back(std::move(j));
            }
            if (total > n) detailJson["edgesOmitted"] = total - n;
            detailJson["edges"] = edges;
        }
        out["detail"] = detailJson;
    }
    if (!options.selection.empty()) out["selection"] = options.selection;
    return out;
}

}  // namespace modeler::assist
