// SPDX-License-Identifier: MIT
#include "mesh_overlay.h"

#include <Graphic3d_ArrayOfTriangles.hxx>
#include <Graphic3d_AspectFillArea3d.hxx>
#include <Graphic3d_Group.hxx>
#include <Graphic3d_MaterialAspect.hxx>
#include <Prs3d_Presentation.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <map>
#include <utility>

namespace modeler::app {

MeshOverlay::MeshOverlay(OverlayMesh mesh, const Quantity_Color& color, double transparency, bool onTop, bool lit)
    : mesh_(std::move(mesh)), color_(color), transparency_(transparency), onTop_(onTop), lit_(lit) {
    SetInfiniteState(false);
}

void MeshOverlay::Compute(const occ::handle<PrsMgr_PresentationManager>&, const occ::handle<Prs3d_Presentation>& prs,
                          const int mode) {
    (void)mode;
    if (mesh_.empty()) return;
    const int vertices = static_cast<int>(mesh_.positions.size() / 3);
    // With a body material the vertex colours give way to it.
    const bool colored = !surface_ && mesh_.colors.size() == mesh_.positions.size();
    const bool normals = mesh_.normals.size() == mesh_.positions.size();
    int flags = Graphic3d_ArrayFlags_None;
    if (normals) flags |= Graphic3d_ArrayFlags_VertexNormal;
    if (colored) flags |= Graphic3d_ArrayFlags_VertexColor;
    occ::handle<Graphic3d_ArrayOfTriangles> tris = new Graphic3d_ArrayOfTriangles(
        vertices, static_cast<int>(mesh_.indices.size()), static_cast<Graphic3d_ArrayFlags>(flags));
    for (int i = 0; i < vertices; ++i) {
        const float* p = &mesh_.positions[3 * static_cast<std::size_t>(i)];
        const int v = tris->AddVertex(p[0], p[1], p[2]);
        if (normals) {
            const float* n = &mesh_.normals[3 * static_cast<std::size_t>(i)];
            tris->SetVertexNormal(v, n[0], n[1], n[2]);
        }
        if (colored) {
            const std::uint8_t* c = &mesh_.colors[3 * static_cast<std::size_t>(i)];
            tris->SetVertexColor(v, c[0] / 255.0, c[1] / 255.0, c[2] / 255.0);
        }
    }
    const auto addTriangle = [&](Graphic3d_ArrayOfTriangles& to, std::size_t t) {
        to.AddEdges(static_cast<int>(mesh_.indices[t] + 1), static_cast<int>(mesh_.indices[t + 1] + 1),
                    static_cast<int>(mesh_.indices[t + 2] + 1));
    };

    // Triangles of faces with a colour of their own, by that colour: in a render each needs its own material.
    std::map<std::array<std::uint8_t, 3>, std::vector<std::size_t>> tintedParts;
    const bool split = surface_ && tinted_ && mesh_.colors.size() == mesh_.positions.size();
    bool rest = false;
    for (std::size_t t = 0; t + 2 < mesh_.indices.size(); t += 3) {
        const std::uint32_t v = mesh_.indices[t];
        if (split && !mesh_.plain.count(v)) {
            const std::uint8_t* c = &mesh_.colors[3 * static_cast<std::size_t>(v)];
            tintedParts[{c[0], c[1], c[2]}].push_back(t);
        } else {
            addTriangle(*tris, t);
            rest = true;
        }
    }

    Graphic3d_MaterialAspect material(Graphic3d_NameOfMaterial_Plastified);
    material.SetColor(color_);
    material.SetTransparency(static_cast<float>(transparency_));
    if (surface_) material = *surface_;
    const Quantity_Color interior = surface_ ? material.Color() : color_;
    const bool blend = surface_ ? material.Transparency() > 0 : transparency_ > 0;
    occ::handle<Graphic3d_AspectFillArea3d> aspect = new Graphic3d_AspectFillArea3d();
    aspect->SetInteriorStyle(Aspect_IS_SOLID);
    aspect->SetInteriorColor(interior);
    aspect->SetFrontMaterial(material);
    aspect->SetBackMaterial(material);
    aspect->SetDistinguishOff();
    aspect->SetFaceCulling(Graphic3d_TypeOfBackfacingModel_DoubleSided);
    if (blend) aspect->SetAlphaMode(Graphic3d_AlphaMode_Blend);
    // The bodies use the default offset (factor 1, units 1): a negative one
    // keeps the overlay in front of the surface it was made from.
    if (onTop_) aspect->SetPolygonOffsets(Aspect_POM_Fill, -1.0f, -4.0f);
    if (!normals || (!lit_ && !surface_)) aspect->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit);

    if (rest) {
        occ::handle<Graphic3d_Group> group = prs->NewGroup();
        group->SetGroupPrimitivesAspect(aspect);
        group->AddPrimitiveArray(tris);
    }
    for (const auto& [c, triangles] : tintedParts) {
        // Its own compact copy of the vertices it uses.
        std::map<std::uint32_t, int> index;
        occ::handle<Graphic3d_ArrayOfTriangles> part = new Graphic3d_ArrayOfTriangles(
            static_cast<int>(3 * triangles.size()), static_cast<int>(3 * triangles.size()),
            static_cast<Graphic3d_ArrayFlags>(flags));
        for (const std::size_t t : triangles)
            for (std::size_t k = 0; k < 3; ++k) {
                const std::uint32_t v = mesh_.indices[t + k];
                auto [at, fresh] = index.try_emplace(v, 0);
                if (fresh) {
                    const float* p = &mesh_.positions[3 * static_cast<std::size_t>(v)];
                    at->second = part->AddVertex(p[0], p[1], p[2]);
                    if (normals) {
                        const float* n = &mesh_.normals[3 * static_cast<std::size_t>(v)];
                        part->SetVertexNormal(at->second, n[0], n[1], n[2]);
                    }
                }
                part->AddEdge(at->second);
            }
        const Graphic3d_MaterialAspect own =
            tinted_(Quantity_Color(c[0] / 255.0, c[1] / 255.0, c[2] / 255.0, Quantity_TOC_sRGB));
        occ::handle<Graphic3d_AspectFillArea3d> ownAspect = new Graphic3d_AspectFillArea3d(*aspect);
        ownAspect->SetInteriorColor(own.Color());
        ownAspect->SetFrontMaterial(own);
        ownAspect->SetBackMaterial(own);
        occ::handle<Graphic3d_Group> group = prs->NewGroup();
        group->SetGroupPrimitivesAspect(ownAspect);
        group->AddPrimitiveArray(part);
    }
}

QColor heatColor(double t) {
    t = std::clamp(t, 0.0, 1.0);
    // Stops: teal-blue, green-yellow, orange, red.
    struct Stop {
        double at;
        int r, g, b;
    };
    static const Stop stops[] = {{0.0, 40, 140, 220}, {0.35, 90, 200, 120}, {0.6, 250, 210, 60},
                                 {0.8, 245, 130, 40}, {1.0, 215, 40, 40}};
    for (std::size_t i = 1; i < std::size(stops); ++i) {
        if (t > stops[i].at) continue;
        const Stop& a = stops[i - 1];
        const Stop& b = stops[i];
        const double f = (t - a.at) / (b.at - a.at);
        auto mix = [f](int x, int y) { return static_cast<int>(std::lround(x + (y - x) * f)); };
        return QColor(mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b));
    }
    return QColor(215, 40, 40);
}

}  // namespace modeler::app
