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

}  // namespace

Json summary(const features::Model& model) {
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
    for (const auto& b : model.bodies()) bodies.push_back(bodyJson(b));
    Json out = {{"features", features}, {"bodies", bodies}};
    if (doc.marker() < doc.features().size()) out["marker"] = doc.marker();
    return out;
}

Json inspect(const features::Model& model, const InspectOptions& options) {
    const auto& doc = model.document();
    Json out = summary(model);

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
        const kernel::Body* b = model.body(options.body);
        if (!b) throw std::runtime_error("There is no body '" + options.body + "'");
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
