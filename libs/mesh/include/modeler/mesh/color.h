// Colours per body and per face, carried to the export mesh (3MF, coloured
// STL) and the preview.
//
// Stored in the document extras under "colors":
//   { "<bodyId>": "#rrggbb", "<bodyId>|<faceName>": "#rrggbb" }
// "#rrggbbaa" is accepted too. A face colour wins over its body's colour.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/document.h"
#include "modeler/mesh/trimesh.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace modeler::mesh {

inline constexpr const char* kColorsExtra = "colors";

// "#rgb", "#rrggbb" or "#rrggbbaa"; nullopt for anything else.
std::optional<Rgba> parseColor(const std::string& text);
// "#rrggbb", or "#rrggbbaa" when not opaque.
std::string formatColor(const Rgba& c);

// A mesh with one palette index per triangle: what a 3MF writer needs for
// <basematerials> / <colorgroup> (palette) and per-triangle pid/p1 (indices).
struct ColoredMesh {
    std::vector<float> positions;          // xyz
    std::vector<std::uint32_t> indices;    // 3 per triangle
    std::vector<Rgba> palette;             // distinct colours, palette[0] is the body colour
    std::vector<std::uint32_t> triangleColor;  // palette index per triangle

    std::size_t triangleCount() const { return indices.size() / 3; }
    // One colour per triangle (e.g. for a coloured STL).
    std::vector<Rgba> perTriangle() const;
};

// Colours the triangles of `mesh` (whose bodyId and face names are used to
// look up `colors`, the document's "colors" extra; may be null). Triangles
// without a colour get the body colour, or `fallback`.
ColoredMesh coloredMesh(const TriMesh& mesh, const nlohmann::json& colors, const Rgba& fallback = {});

// Document helpers. An empty colour removes the entry.
void setBodyColor(core::Document& doc, const std::string& bodyId, const std::optional<Rgba>& color);
void setFaceColor(core::Document& doc, const std::string& bodyId, const std::string& faceName,
                  const std::optional<Rgba>& color);
std::optional<Rgba> bodyColor(const nlohmann::json& colors, const std::string& bodyId);
std::optional<Rgba> faceColor(const nlohmann::json& colors, const std::string& bodyId, const std::string& faceName);

}  // namespace modeler::mesh
