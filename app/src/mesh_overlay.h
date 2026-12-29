// Display-only triangle meshes in the view: the heat map of a print check,
// the textured preview of faces, and the highlight of an issue's faces.
// SPDX-License-Identifier: MIT
#pragma once

#include <AIS_InteractiveObject.hxx>
#include <Graphic3d_MaterialAspect.hxx>
#include <Quantity_Color.hxx>

#include <QColor>

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace modeler::app {

struct OverlayMesh {
    std::vector<float> positions;        // xyz per vertex
    std::vector<float> normals;          // xyz per vertex (same count as positions)
    std::vector<std::uint8_t> colors;    // rgb per vertex, or empty for one colour
    std::vector<std::uint32_t> indices;  // three per triangle
    std::set<std::uint32_t> plain;       // vertices whose colour is only the usual look, not one the user gave
    std::size_t triangleCount() const { return indices.size() / 3; }
    bool empty() const { return indices.empty(); }
};

class MeshOverlay : public AIS_InteractiveObject {
public:
    // `onTop` pulls the mesh towards the camera, so it wins over the body
    // surface it lies on; `transparency` 0 (opaque) .. 1.
    // `lit` = false shows the colours as they are (heat maps), without shading.
    MeshOverlay(OverlayMesh mesh, const Quantity_Color& color, double transparency, bool onTop, bool lit = true);

    std::size_t triangleCount() const { return mesh_.triangleCount(); }

    // A surface that stands in for part of a body (a textured face) takes the
    // body's render material; nullopt goes back to the overlay's own colour.
    // `tinted` gives the material of parts with a colour of their own (coloured
    // faces); without it they take `material` too. Call Redisplay afterwards.
    using Tinted = std::function<Graphic3d_MaterialAspect(const Quantity_Color&)>;
    void setSurfaceMaterial(const std::optional<Graphic3d_MaterialAspect>& material, Tinted tinted = {}) {
        surface_ = material;
        tinted_ = std::move(tinted);
        SetToUpdate();
    }
    bool hasSurfaceMaterial() const { return surface_.has_value(); }

    bool AcceptDisplayMode(const int mode) const override { return mode == 0 || mode == 1; }  // wire and shaded look alike
    void Compute(const occ::handle<PrsMgr_PresentationManager>& manager, const occ::handle<Prs3d_Presentation>& prs,
                 const int mode) override;
    void ComputeSelection(const occ::handle<SelectMgr_Selection>&, const int) override {}

private:
    OverlayMesh mesh_;
    Quantity_Color color_;
    double transparency_ = 0;
    bool onTop_ = false;
    bool lit_ = true;
    std::optional<Graphic3d_MaterialAspect> surface_;
    Tinted tinted_;
};

// Cool to hot: 0 = teal-blue, 0.5 = yellow, 1 = red. Readable on light and
// dark backgrounds and against the grey bodies.
QColor heatColor(double t);

}  // namespace modeler::app
