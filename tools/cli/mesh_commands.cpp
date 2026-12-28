// niveleer-cli commands of the mesh library:
//   texture-export <document> <out.stl> [--options <json>]
//       Textured, coloured mesh of the visible bodies as one binary STL.
//       Options: nozzle (0.4), keepBedFaceSmooth (true), overhangLimit (45),
//       maxEdge (0.4), boundaryFade (0.8), deflection (0.02),
//       bodies (list of ids, default: all visible), colors (true).
//   mesh-check <document>
//       Checks that every body meshes closed and manifold, with and without
//       its textures. Exit code 2 when one does not.
// SPDX-License-Identifier: MIT
#include "cli_command.h"
#include "modeler/mesh/color.h"
#include "modeler/mesh/features.h"
#include "modeler/mesh/texture.h"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <iostream>

namespace {

using namespace modeler;

struct ExportSettings {
    mesh::TextureOptions texture;
    mesh::MeshOptions meshing;
    std::vector<std::string> bodies;
    bool colors = true;
};

ExportSettings parseOptions(const std::string& text) {
    ExportSettings s;
    const nlohmann::json j = nlohmann::json::parse(text.empty() ? "{}" : text);
    s.texture.nozzle = j.value("nozzle", s.texture.nozzle);
    s.texture.keepBedFaceSmooth = j.value("keepBedFaceSmooth", s.texture.keepBedFaceSmooth);
    s.texture.overhangLimitDeg = j.value("overhangLimit", s.texture.overhangLimitDeg);
    s.texture.maxEdge = j.value("maxEdge", s.texture.maxEdge);
    s.texture.boundaryFade = j.value("boundaryFade", s.texture.boundaryFade);
    s.meshing.linearDeflection = j.value("deflection", s.meshing.linearDeflection);
    s.colors = j.value("colors", true);
    if (j.contains("bodies")) s.bodies = j["bodies"].get<std::vector<std::string>>();
    return s;
}

bool wanted(const kernel::Body& b, const ExportSettings& s) {
    if (s.bodies.empty()) return b.visible;
    for (const auto& id : s.bodies)
        if (id == b.id) return true;
    return false;
}

int runTextureExport(cli::CliContext& ctx) {
    if (ctx.args.size() < 3) {
        std::cerr << "Usage: niveleer-cli texture-export <document> <out.stl> [--options <json>]\n";
        return 1;
    }
    ExportSettings s;
    try {
        s = parseOptions(ctx.options);
    } catch (const std::exception& e) {
        std::cerr << "Bad --options: " << e.what() << "\n";
        return 1;
    }
    const auto& doc = ctx.model.document();
    const nlohmann::json textures = doc.extra(mesh::kTexturesExtra);
    const nlohmann::json colors = doc.extra(mesh::kColorsExtra);
    const bool colored = s.colors && colors.is_object() && !colors.empty();
    mesh::TriMesh all;
    std::vector<mesh::Rgba> triColors;
    std::size_t count = 0;
    for (const auto& b : ctx.model.bodies()) {
        if (!wanted(b, s)) continue;
        try {
            mesh::TextureResult r = mesh::texturedMesh(b, textures, s.texture, s.meshing);
            for (const auto& w : r.warnings) std::cerr << "Warning: " << w << "\n";
            const mesh::MeshCheck c = mesh::checkMesh(r.mesh);
            if (!c.ok()) std::cerr << "Warning: body '" << b.id << "' is not closed after texturing: " << mesh::describe(c) << "\n";
            if (colored) {
                const auto perTri = mesh::coloredMesh(r.mesh, colors).perTriangle();
                triColors.insert(triColors.end(), perTri.begin(), perTri.end());
            }
            all.append(r.mesh);
            ++count;
        } catch (const std::exception& e) {
            std::cerr << "Error: body '" << b.id << "': " << e.what() << "\n";
            return 2;
        }
    }
    if (count == 0) {
        std::cerr << "Error: no bodies to export\n";
        return 2;
    }
    try {
        mesh::writeBinaryStl(all, ctx.args[2], colored ? &triColors : nullptr);
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 3;
    }
    std::printf("Exported %zu bodies, %zu triangles to %s\n", count, all.triangleCount(), ctx.args[2].c_str());
    return 0;
}

int runMeshCheck(cli::CliContext& ctx) {
    const nlohmann::json textures = ctx.model.document().extra(mesh::kTexturesExtra);
    bool allOk = true;
    for (const auto& b : ctx.model.bodies()) {
        try {
            const mesh::MeshCheck plain = mesh::checkMesh(mesh::weldedMesh(b));
            std::printf("%s (%s): %s\n", b.id.c_str(), b.name.c_str(), mesh::describe(plain).c_str());
            allOk = allOk && plain.ok();
            if (!mesh::texturesOfBody(textures, b.id).empty()) {
                mesh::TextureResult r = mesh::texturedMesh(b, textures);
                const mesh::MeshCheck tex = mesh::checkMesh(r.mesh);
                std::printf("  textured (%zu faces): %s\n", r.texturedFaces, mesh::describe(tex).c_str());
                for (const auto& w : r.warnings) std::printf("  warning: %s\n", w.c_str());
                allOk = allOk && tex.ok();
            }
        } catch (const std::exception& e) {
            std::printf("%s (%s): error: %s\n", b.id.c_str(), b.name.c_str(), e.what());
            allOk = false;
        }
    }
    return allOk ? 0 : 2;
}

const cli::FeatureRegistrar meshFeatures{&mesh::registerMeshFeatures};
const cli::DescriptorRegistrar meshDescriptors{&mesh::meshCommands};
const cli::CliRegistrar textureExport{{"texture-export", "texture-export <document> <out.stl> [--options <json>]", &runTextureExport}};
const cli::CliRegistrar meshCheck{{"mesh-check", "mesh-check <document>", &runMeshCheck}};

}  // namespace
