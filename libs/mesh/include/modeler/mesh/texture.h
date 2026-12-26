// Surface textures: knurl, leather, wood grain, honeycomb, Voronoi, fabric,
// stone, hammered metal or an image, pressed into chosen faces of the export
// and preview mesh. The B-rep stays exact; only the mesh is displaced.
//
// Textures are stored in the document extras under "textures":
//   { "<bodyId>|<faceName>": { "pattern": "knurl", "scale": 2, "depth": 0.6,
//                              "rotation": 0, "seed": 1, "invert": false,
//                              "image": { "width": W, "height": H, "data": "<base64 grey bytes>" } } }
// "image" is only used by the "image" pattern; "imageFile" (a path) may be
// given instead, and is read when the texture is applied.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/document.h"
#include "modeler/mesh/heightmap.h"
#include "modeler/mesh/trimesh.h"

#include <nlohmann/json.hpp>

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace modeler::mesh {

// ----- Patterns -----

enum class Pattern { Knurl, Leather, Wood, Honeycomb, Voronoi, Fabric, Stone, Hammered, Image };

const char* toString(Pattern p);
Pattern patternFromString(const std::string& s);  // throws MeshError
const std::vector<Pattern>& allPatterns();

// The pattern at (u, v), in units of the pattern's feature size (one knurl
// diamond, one honeycomb cell, ...). The value is 0..1: 1 is the original
// surface, 0 the deepest point. Every pattern repeats exactly with
// patternPeriod(p) in u and v, so it tiles without seams. `image` is used by
// Pattern::Image only (u to the right, v down; one image width = 1 unit).
double evaluatePattern(Pattern p, double u, double v, std::uint32_t seed, const HeightMap* image = nullptr);
std::array<double, 2> patternPeriod(Pattern p, const HeightMap* image = nullptr);

// ----- Texture of a face -----

struct TextureSpec {
    Pattern pattern = Pattern::Knurl;
    double scale = 2.0;     // mm: size of one feature of the pattern
    double depth = 0.6;     // mm: how deep the pattern goes into the surface
    double rotation = 0.0;  // deg
    std::uint32_t seed = 1;
    bool invert = false;    // swap raised and sunk parts
    std::shared_ptr<const HeightMap> heightMap;  // Pattern::Image
    std::string imageFile;  // Pattern::Image, read when heightMap is empty
};

nlohmann::json toJson(const TextureSpec& spec);
TextureSpec textureFromJson(const nlohmann::json& j);  // throws MeshError

struct TextureOptions {
    double nozzle = 0.4;            // mm: depths below half the nozzle do not print; they are raised to it
    bool keepBedFaceSmooth = true;  // faces lying on the bed (lowest, facing down) stay flat
    double overhangLimitDeg = 45;   // downward faces steeper than this fade the texture out
    double maxEdge = 0.4;           // mm: longest edge in textured faces (also at most scale / 4)
    double boundaryFade = 0.8;      // mm: the texture fades to zero towards the edges of a face
    std::size_t maxTriangles = 3'000'000;  // refinement stops here (with a warning)
};

struct TextureResult {
    TriMesh mesh;
    std::vector<std::string> warnings;
    std::size_t texturedFaces = 0;
};

// Refines the textured faces (only those) and pushes their vertices along
// the smoothed normals. Vertices on the edges of a textured face stay where
// they are, so the mesh stays closed and untextured faces keep exactly their
// triangles. `textures` maps face indices of `mesh` to their texture.
TextureResult applyTextures(const TriMesh& mesh, const std::map<int, TextureSpec>& textures,
                            const TextureOptions& options = {});

// ----- Document storage -----

inline constexpr const char* kTexturesExtra = "textures";

// "<bodyId>|<faceName>" -> spec, from the document extras.
std::map<std::string, TextureSpec> readTextures(const core::Document& doc);
void writeTextures(core::Document& doc, const std::map<std::string, TextureSpec>& textures);
// Sets (or, with nullopt, removes) the texture of one face.
void setFaceTexture(core::Document& doc, const std::string& bodyId, const std::string& faceName,
                    const std::optional<TextureSpec>& spec);
// The entries of one body, by face name, from the "textures" JSON value.
std::map<std::string, TextureSpec> texturesOfBody(const nlohmann::json& textures, const std::string& bodyId);

// The textured export / preview mesh of a body. `textures` is the
// document's "textures" extra (may be null). Faces whose name is not found
// (renamed by an edit) are reported in the warnings.
TextureResult texturedMesh(const kernel::Body& body, const nlohmann::json& textures, const TextureOptions& options = {},
                           const MeshOptions& meshing = {});

}  // namespace modeler::mesh
