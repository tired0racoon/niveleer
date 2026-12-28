// Colours, render materials and surface textures of bodies and faces.
// SPDX-License-Identifier: MIT
#include "settings.h"

#include "modeler/mesh/color.h"
#include "modeler/mesh/features.h"
#include "modeler/mesh/texture.h"

#include <algorithm>

namespace modeler::assist::settings {

namespace {

std::pair<std::string, std::string> split(const std::string& ref) {
    const auto bar = ref.find('|');
    return {ref.substr(0, bar), bar == std::string::npos ? std::string() : ref.substr(bar + 1)};
}

Json materialsOf(const Json& render) {
    const auto it = render.find("materials");
    return it != render.end() && it->is_object() ? *it : Json::object();
}

// Removes the entries of a body and of its faces.
void eraseBody(core::Document& doc, const char* extra, const std::string& body) {
    Json j = objectExtra(doc, extra);
    for (auto it = j.begin(); it != j.end();)
        it = split(it.key()).first == body ? j.erase(it) : std::next(it);
    storeExtra(doc, extra, j);
}

void setMaterial(core::Document& doc, const std::string& body, const Json& value) {
    Json render = objectExtra(doc, "render");
    Json materials = materialsOf(render);
    if (value.is_null()) materials.erase(body);
    else materials[body] = value;
    render["materials"] = materials;
    if (materials.empty() && render.size() == 1) render = Json::object();
    storeExtra(doc, "render", render);
}

const std::vector<std::string>& patterns() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> out;
        for (auto p : mesh::allPatterns()) out.push_back(mesh::toString(p));
        return out;
    }();
    return names;
}

}  // namespace

std::string bodyLook(const std::string& key, const Json& op, const std::vector<std::string>& bodies, OpContext& ctx) {
    core::Document& doc = ctx.document();
    const Json& v = op.at(key);
    if (key == "look") {
        if (!v.is_null()) throw std::runtime_error("\"look\" takes only null: it clears colours, material and textures");
        for (const auto& b : bodies) {
            eraseBody(doc, mesh::kColorsExtra, b);
            eraseBody(doc, mesh::kTexturesExtra, b);
            setMaterial(doc, b, nullptr);
        }
        return "clear the look of";
    }
    if (key == "color") {
        std::optional<mesh::Rgba> color;
        if (!v.is_null()) color = mesh::parseColor(colorText(v));
        for (const auto& b : bodies) {
            // A render material that took the body's colour follows its new one.
            const Json m = materialsOf(objectExtra(doc, "render")).value(b, Json::object());
            const auto old = mesh::bodyColor(objectExtra(doc, mesh::kColorsExtra), b);
            if (color && old && m.is_object() && m.contains("color") && m["color"] == mesh::formatColor(*old)) {
                Json next = m;
                next["color"] = mesh::formatColor(*color);
                setMaterial(doc, b, next);
            }
            mesh::setBodyColor(doc, b, color);
        }
        return color ? "colour" : "clear the colour of";
    }
    // material: "steel" or {"preset": "steel", "color": "#rrggbb"}
    if (v.is_null()) {
        for (const auto& b : bodies) setMaterial(doc, b, nullptr);
        return "clear the material of";
    }
    const Json given = v.is_string() ? Json{{"preset", v}} : v;
    if (!given.is_object()) throw std::runtime_error("\"material\" is a name or {\"preset\": name, \"color\": \"#rrggbb\"}; names: " + joined(renderMaterials()));
    checkKeys(given, "\"material\"", {"preset", "color"});
    const Json materials = materialsOf(objectExtra(doc, "render"));
    for (const auto& b : bodies) {
        Json m = Json::object();
        const Json old = materials.value(b, Json::object());
        if (given.contains("preset")) m["preset"] = oneOf("material", textIn(given, "preset"), renderMaterials());
        else m["preset"] = old.is_object() && old.contains("preset") ? old["preset"] : Json("plastic");
        if (given.contains("color")) {
            if (!given["color"].is_null()) m["color"] = colorText(given["color"]);
        } else if (op.contains("color") && !op["color"].is_null()) {
            m["color"] = colorText(op["color"]);  // the body's new colour goes for both
        }
        setMaterial(doc, b, m);
    }
    return "set the material of";
}

std::string runFace(const Json& op, OpContext& ctx) {
    checkKeys(op, "\"face\"", {"face", "faces", "color", "texture"});
    const char* key = op.contains("faces") ? "faces" : "face";
    if (!op.contains(key)) throw std::runtime_error("\"face\" needs \"faces\": references or a selector such as \"@face(f1, +z)\"");
    if (!op.contains("color") && !op.contains("texture")) throw std::runtime_error("\"face\" changes nothing: give \"color\" or \"texture\"");
    core::Document& doc = ctx.document();

    // Clearing works for faces an edit has renamed or removed, too.
    const bool clearing = op.value("color", Json()).is_null() && op.value("texture", Json()).is_null();
    std::vector<std::string> faces;
    if (clearing && op[key].is_string() &&
        (objectExtra(doc, mesh::kColorsExtra).contains(op[key].get<std::string>()) ||
         objectExtra(doc, mesh::kTexturesExtra).contains(op[key].get<std::string>())))
        faces = {op[key].get<std::string>()};
    else faces = ctx.faces(op[key]);

    std::string label;
    if (op.contains("color")) {
        std::optional<mesh::Rgba> color;
        if (!op["color"].is_null()) color = mesh::parseColor(colorText(op["color"]));
        for (const auto& f : faces) {
            const auto [b, name] = split(f);
            mesh::setFaceColor(doc, b, name, color);
        }
        label = color ? "colour" : "clear the colour of";
    }
    if (op.contains("texture")) {
        const Json given = op["texture"].is_string() ? Json{{"pattern", op["texture"]}} : op["texture"];
        if (!given.is_null()) {
            if (!given.is_object()) throw std::runtime_error("\"texture\" is a pattern name, an object or null; patterns: " + joined(patterns()));
            checkKeys(given, "\"texture\"", {"pattern", "scale", "depth", "rotation", "seed", "invert", "image"});
        }
        const Json old = objectExtra(doc, mesh::kTexturesExtra);
        std::shared_ptr<const mesh::HeightMap> image;
        if (given.is_object() && given.contains("image"))  // embedded, so the design carries it
            image = std::make_shared<mesh::HeightMap>(mesh::imageFromParams({{"image", textIn(given, "image")}}));
        for (const auto& f : faces) {
            const auto [b, name] = split(f);
            if (given.is_null()) {
                mesh::setFaceTexture(doc, b, name, std::nullopt);
                continue;
            }
            mesh::TextureSpec s = old.contains(f) ? mesh::textureFromJson(old[f]) : mesh::TextureSpec{};
            if (image) s.pattern = mesh::Pattern::Image, s.heightMap = image, s.imageFile.clear();
            if (given.contains("pattern")) s.pattern = mesh::patternFromString(oneOf("texture pattern", textIn(given, "pattern"), patterns()));
            if (given.contains("scale")) s.scale = numberIn(given, "scale", 0.1, 1000);
            if (given.contains("depth")) s.depth = numberIn(given, "depth", 0, 50);
            if (given.contains("rotation")) s.rotation = numberIn(given, "rotation", -360, 360);
            if (given.contains("seed")) s.seed = static_cast<std::uint32_t>(numberIn(given, "seed", 0, 4294967295.0));
            if (given.contains("invert")) s.invert = flagIn(given, "invert");
            if (s.pattern == mesh::Pattern::Image && !s.heightMap && s.imageFile.empty())
                throw std::runtime_error("The \"image\" pattern needs \"image\": the path of a picture");
            mesh::setFaceTexture(doc, b, name, s);
        }
        label += (label.empty() ? "" : " and ") + std::string(given.is_null() ? "remove the texture of" : "texture");
    }
    return label + " " + std::to_string(faces.size()) + (faces.size() == 1 ? " face" : " faces");
}

void describeLook(const core::Document& doc, const std::string& bodyId, Json& out) {
    std::size_t painted = 0;
    const Json colors = objectExtra(doc, mesh::kColorsExtra);
    for (auto it = colors.begin(); it != colors.end(); ++it) {
        const auto [b, face] = split(it.key());
        if (b != bodyId) continue;
        if (face.empty()) out["color"] = it.value();
        else ++painted;
    }
    if (painted) out["colouredFaces"] = painted;
    const Json materials = materialsOf(objectExtra(doc, "render"));
    if (const auto m = materials.find(bodyId); m != materials.end() && m->is_object()) out["material"] = *m;
    Json textures = Json::object();
    const Json all = objectExtra(doc, mesh::kTexturesExtra);
    for (auto it = all.begin(); it != all.end(); ++it)
        if (split(it.key()).first == bodyId && it.value().is_object())
            textures[split(it.key()).second] = it.value().value("pattern", "");
    if (!textures.empty()) out["textures"] = textures;
}

}  // namespace modeler::assist::settings
