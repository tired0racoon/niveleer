// The render settings of a design: scene, light, quality and how the model stands.
// SPDX-License-Identifier: MIT
#include "settings.h"

#include "modeler/print/orientation.h"

namespace modeler::assist {

const std::vector<std::string>& renderMaterials() {
    static const std::vector<std::string> v = {"plastic", "matte", "paint", "ceramic", "rubber", "steel", "aluminium",
                                               "chrome", "brass", "copper", "gold", "glass"};
    return v;
}
const std::vector<std::string>& renderLights() {
    static const std::vector<std::string> v = {"studio", "soft", "contrast", "sunset"};
    return v;
}
const std::vector<SceneName>& renderSceneNames() {
    static const std::vector<SceneName> v = {{"desk", "studio"}, {"workbench", "studio"}, {"kitchen", "soft"},
                                             {"living-wall", "studio"}, {"garage-wall", "studio"}};
    return v;
}

namespace settings {

namespace {

const std::pair<const char*, int> kQualities[] = {{"draft", 128}, {"good", 1024}, {"best", 4096}};

std::vector<std::string> sceneIds() {
    std::vector<std::string> out = {"none"};
    for (const auto& s : renderSceneNames()) out.push_back(s.id);
    return out;
}

}  // namespace

std::string runRender(const Json& op, OpContext& ctx) {
    checkKeys(op, "\"render\"", {"scene", "light", "lightTurn", "brightness", "floor", "references", "edges", "quality", "side", "turn", "shift"});
    if (op.size() < 2) throw std::runtime_error("\"render\" changes nothing: give \"scene\", \"light\", \"brightness\", ... (materials are set with the \"body\" op)");
    Json r = objectExtra(ctx.document(), "render");
    Json place = r.contains("placement") && r["placement"].is_object() ? r["placement"] : Json::object();
    if (op.contains("scene")) {
        const std::string id = op["scene"].is_null() ? "none" : oneOf("scene", textIn(op, "scene"), sceneIds());
        r["scene"] = id == "none" ? "" : id;
        for (const auto& s : renderSceneNames())
            if (s.id == id) r["environment"] = s.light;
        place["shift"] = {0.0, 0.0};  // a new table or wall: back to its middle
    }
    if (op.contains("light")) r["environment"] = oneOf("light", textIn(op, "light"), renderLights());
    if (op.contains("lightTurn")) r["lightTurn"] = std::round(numberIn(op, "lightTurn", -180, 180));
    if (op.contains("brightness")) r["exposure"] = numberIn(op, "brightness", -3, 3);
    for (const char* k : {"floor", "references", "edges"})
        if (op.contains(k)) r[k] = flagIn(op, k);
    if (op.contains("quality")) {
        const std::string q = oneOf("quality", textIn(op, "quality"), {"draft", "good", "best"});
        for (const auto& [name, passes] : kQualities)
            if (q == name) r["quality"] = passes;
    }
    if (op.contains("side")) {
        if (op["side"].is_null()) {
            place.erase("side");
        } else {
            const auto faces = ctx.faces(op["side"]);
            const auto bar = faces.front().find('|');
            const std::string name = faces.front().substr(bar + 1);
            bool flat = false;
            for (const auto& f : print::planarFaces(*ctx.model().body(faces.front().substr(0, bar))))
                if (f.name == name) place["side"] = {f.normal.x, f.normal.y, f.normal.z}, flat = true;
            if (faces.size() != 1 || !flat) throw std::runtime_error("\"side\" is one flat face: the one that goes down onto the table or against the wall");
        }
    }
    if (op.contains("turn")) place["turn"] = numberIn(op, "turn", -360, 360);
    if (op.contains("shift")) {
        const Json& s = op["shift"];
        if (!s.is_array() || s.size() != 2 || !s[0].is_number() || !s[1].is_number())
            throw std::runtime_error("\"shift\" is [across, into the table or up the wall] in mm");
        place["shift"] = s;
    }
    if (!place.empty()) r["placement"] = place;
    storeExtra(ctx.document(), "render", r);
    return "render settings";
}

void describeRender(const core::Document& doc, Json& out) {
    const Json r = objectExtra(doc, "render");
    if (const auto s = r.find("scene"); s != r.end() && s->is_string() && *s != "") out["scene"] = *s;
    if (const auto e = r.find("environment"); e != r.end() && e->is_string() && *e != "studio") out["light"] = *e;
}

Json renderReport(const features::Model& model) {
    const Json r = objectExtra(model.document(), "render");
    auto get = [&](const char* key, Json fallback) {
        const auto it = r.find(key);
        return it == r.end() || it->is_null() ? fallback : *it;
    };
    const Json scene = get("scene", "");
    Json out = {{"scene", scene == "" ? Json("none") : scene}, {"light", get("environment", "studio")}, {"lightTurn", get("lightTurn", 0)},
                {"brightness", get("exposure", 0)}, {"floor", get("floor", true)}, {"references", get("references", true)},
                {"edges", get("edges", false)}, {"quality", get("quality", 1024)}};
    for (const auto& [name, passes] : kQualities)
        if (out["quality"] == passes) out["quality"] = name;
    if (r.contains("placement")) out["placement"] = r["placement"];
    const Json materials = get("materials", Json::object());
    Json bodies = Json::object();
    for (const auto& b : model.bodies())
        bodies[b.id] = materials.is_object() && materials.contains(b.id) ? materials[b.id] : Json{{"preset", "plastic"}};
    out["materials"] = bodies;
    out["choices"] = {{"scene", sceneIds()}, {"light", renderLights()}, {"material", renderMaterials()}, {"quality", {"draft", "good", "best"}}};
    return out;
}

}  // namespace settings

}  // namespace modeler::assist
