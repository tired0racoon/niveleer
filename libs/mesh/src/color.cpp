// Colours per body and face.
// SPDX-License-Identifier: MIT
#include "modeler/mesh/color.h"

#include <cstdio>

namespace modeler::mesh {

std::optional<Rgba> parseColor(const std::string& text) {
    if (text.empty() || text[0] != '#') return std::nullopt;
    auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    std::vector<int> d;
    for (std::size_t i = 1; i < text.size(); ++i) {
        const int v = hex(text[i]);
        if (v < 0) return std::nullopt;
        d.push_back(v);
    }
    Rgba c;
    if (d.size() == 3) {
        c.r = static_cast<std::uint8_t>(d[0] * 17);
        c.g = static_cast<std::uint8_t>(d[1] * 17);
        c.b = static_cast<std::uint8_t>(d[2] * 17);
        c.a = 255;
        return c;
    }
    if (d.size() != 6 && d.size() != 8) return std::nullopt;
    c.r = static_cast<std::uint8_t>(d[0] * 16 + d[1]);
    c.g = static_cast<std::uint8_t>(d[2] * 16 + d[3]);
    c.b = static_cast<std::uint8_t>(d[4] * 16 + d[5]);
    c.a = d.size() == 8 ? static_cast<std::uint8_t>(d[6] * 16 + d[7]) : 255;
    return c;
}

std::string formatColor(const Rgba& c) {
    char buf[16];
    if (c.a == 255) std::snprintf(buf, sizeof buf, "#%02x%02x%02x", c.r, c.g, c.b);
    else std::snprintf(buf, sizeof buf, "#%02x%02x%02x%02x", c.r, c.g, c.b, c.a);
    return buf;
}

std::vector<Rgba> ColoredMesh::perTriangle() const {
    std::vector<Rgba> out;
    out.reserve(triangleColor.size());
    for (auto i : triangleColor) out.push_back(i < palette.size() ? palette[i] : Rgba{});
    return out;
}

std::optional<Rgba> bodyColor(const nlohmann::json& colors, const std::string& bodyId) {
    if (!colors.is_object()) return std::nullopt;
    auto it = colors.find(bodyId);
    if (it == colors.end() || !it->is_string()) return std::nullopt;
    return parseColor(it->get<std::string>());
}

std::optional<Rgba> faceColor(const nlohmann::json& colors, const std::string& bodyId, const std::string& faceName) {
    return bodyColor(colors, bodyId + "|" + faceName);
}

ColoredMesh coloredMesh(const TriMesh& mesh, const nlohmann::json& colors, const Rgba& fallback) {
    ColoredMesh out;
    out.positions.reserve(mesh.positions.size() * 3);
    for (const auto& p : mesh.positions)
        out.positions.insert(out.positions.end(), {static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
    const Rgba base = bodyColor(colors, mesh.bodyId).value_or(fallback);
    out.palette.push_back(base);
    auto paletteIndex = [&](const Rgba& c) {
        for (std::size_t i = 0; i < out.palette.size(); ++i)
            if (out.palette[i] == c) return static_cast<std::uint32_t>(i);
        out.palette.push_back(c);
        return static_cast<std::uint32_t>(out.palette.size() - 1);
    };
    std::vector<std::uint32_t> faceSlot(mesh.faces.size(), 0);
    for (std::size_t f = 0; f < mesh.faces.size(); ++f)
        if (auto c = faceColor(colors, mesh.bodyId, mesh.faces[f].name)) faceSlot[f] = paletteIndex(*c);
    out.indices.reserve(mesh.triangles.size() * 3);
    out.triangleColor.reserve(mesh.triangles.size());
    for (std::size_t t = 0; t < mesh.triangles.size(); ++t) {
        out.indices.insert(out.indices.end(), {mesh.triangles[t][0], mesh.triangles[t][1], mesh.triangles[t][2]});
        const std::int32_t f = t < mesh.triangleFace.size() ? mesh.triangleFace[t] : -1;
        out.triangleColor.push_back(f >= 0 && static_cast<std::size_t>(f) < faceSlot.size() ? faceSlot[static_cast<std::size_t>(f)] : 0);
    }
    return out;
}

namespace {

void setEntry(core::Document& doc, const std::string& key, const std::optional<Rgba>& color) {
    nlohmann::json j = doc.extra(kColorsExtra);
    if (!j.is_object()) j = nlohmann::json::object();
    if (color) j[key] = formatColor(*color);
    else j.erase(key);
    doc.setExtra(kColorsExtra, j.empty() ? nlohmann::json() : j);
}

}  // namespace

void setBodyColor(core::Document& doc, const std::string& bodyId, const std::optional<Rgba>& color) {
    setEntry(doc, bodyId, color);
}

void setFaceColor(core::Document& doc, const std::string& bodyId, const std::string& faceName,
                  const std::optional<Rgba>& color) {
    setEntry(doc, bodyId + "|" + faceName, color);
}

}  // namespace modeler::mesh
