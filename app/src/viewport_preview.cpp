// The result of a command before it is applied: the bodies as they will be, in
// their own colours, with the new faces in the accent colour, the material that
// goes away in translucent red, and the parts of a cut in colours of their own.
// Also the line of text at the top of the view that says what to click next.
// SPDX-License-Identifier: MIT
#include "viewport.h"

#include <AIS_ColoredShape.hxx>
#include <AIS_TextLabel.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <Graphic3d_TransformPers.hxx>
#include <NCollection_IndexedMap.hxx>
#include <Prs3d_ShadingAspect.hxx>
#include <TCollection_ExtendedString.hxx>
#include <TopExp.hxx>
#include <TopLoc_Location.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <V3d_View.hxx>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <optional>

namespace modeler::app {

namespace {

Quantity_Color srgb(double r, double g, double b) { return Quantity_Color(r, g, b, Quantity_TOC_sRGB); }

const Quantity_Color kNew = srgb(0.25, 0.58, 0.95);
const Quantity_Color kGone = srgb(0.93, 0.20, 0.18);

// Parts that a cut makes: neighbours differ clearly, in both themes.
Quantity_Color partColor(std::size_t k) {
    static const Quantity_Color colors[] = {srgb(0.25, 0.58, 0.95), srgb(0.98, 0.68, 0.20), srgb(0.36, 0.74, 0.45),
                                            srgb(0.66, 0.48, 0.86), srgb(0.20, 0.72, 0.74)};
    return colors[k % std::size(colors)];
}

// Pieces of a divided face are called "name#1", "name#2".
std::string plainName(const std::string& n) {
    const auto pos = n.rfind('#');
    if (pos == std::string::npos || pos + 1 >= n.size()) return n;
    return std::all_of(n.begin() + static_cast<std::ptrdiff_t>(pos) + 1, n.end(), [](unsigned char c) { return std::isdigit(c); })
               ? n.substr(0, pos)
               : n;
}

// How much there is of a body: its volume, or the area of a sheet.
struct Amount {
    double volume = 0, area = 0;
};
Amount amountOf(const TopoDS_Shape& s) {
    GProp_GProps v, a;
    if (!TopExp_Explorer(s, TopAbs_SOLID).More()) {
        BRepGProp::SurfaceProperties(s, a);
        return {0, a.Mass()};
    }
    BRepGProp::VolumeProperties(s, v);
    return {std::abs(v.Mass()), 0};
}

}  // namespace

void Viewport::setPreview(const std::vector<kernel::Body>& bodies, const std::set<std::string>& hidden,
                          const PreviewLook& look) {
    if (!view_) initViewer();
    clearPreview();
    auto sameShape = [](const TopoDS_Shape& a, const TopoDS_Shape& b) { return !a.IsNull() && a.IsSame(b); };

    std::set<std::string> cut;  // bodies that lose material
    // The bodies as they are now step back: fully where the result takes their
    // place, half where it is somewhere else (a move). They stay pickable.
    for (auto& s : shown_) {
        const bool kept = std::any_of(bodies.begin(), bodies.end(),
                                      [&](const kernel::Body& b) { return sameShape(b.shape, s.body.shape); });
        if (kept) continue;
        const auto now = std::find_if(bodies.begin(), bodies.end(), [&](const kernel::Body& b) { return b.id == s.body.id; });
        bool less = now == bodies.end() && !look.merges, same = false;
        if (now != bodies.end() && now->shape.IsPartner(s.body.shape)) {
            same = true;  // moved or turned: the same geometry elsewhere
        } else if (now != bodies.end() && !look.parts) {
            const Amount before = amountOf(s.body.shape), after = amountOf(now->shape);
            const double b = before.volume > 0 || after.volume > 0 ? before.volume : before.area;
            const double a = before.volume > 0 || after.volume > 0 ? after.volume : after.area;
            const double tol = 1e-6 * std::max(a, b);
            less = a < b - tol;
            same = std::abs(a - b) <= tol;
        }
        if (less && !look.parts && !same) {
            // All of the old body in red, pushed a little behind: the result covers
            // it, and red stays only where material goes away.
            occ::handle<AIS_Shape> gone = makeBodyPresentation(s.body.shape);
            gone->SetColor(kGone);
            gone->SetTransparency(0.68);
            gone->Attributes()->SetFaceBoundaryDraw(false);
            gone->SetPolygonOffsets(Aspect_POM_Fill, 1.0f, 2.0f);
            context_->Display(gone, wireframe_ ? AIS_WireFrame : AIS_Shaded, -1, false);
            preview_.push_back(gone);
            previewGone_ = true;
            cut.insert(s.body.id);
        }
        context_->SetTransparency(s.ais, same ? 0.82 : 1.0, false);
        ghosted_.push_back(s.ais);
    }

    std::size_t part = 0;
    for (const auto& b : bodies) {
        if (b.shape.IsNull() || hidden.count(b.id)) continue;
        const Shown* before = nullptr;
        bool existing = false;
        for (const auto& s : shown_) {
            if (sameShape(b.shape, s.body.shape)) existing = true;
            if (s.body.id == b.id) before = &s;
        }
        if (existing) continue;
        occ::handle<AIS_Shape> ais = makeBodyPresentation(b.shape);
        auto cs = occ::handle<AIS_ColoredShape>::DownCast(ais);
        const auto own = looks_.find(b.id);

        // Which faces the command makes: named after it, or not there before.
        std::set<std::string> oldNames;
        if (before)
            for (const auto& n : before->body.faceNames) oldNames.insert(plainName(n));
        NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> faces;
        TopExp::MapShapes(b.shape, TopAbs_FACE, faces);
        const int count = std::min<int>(faces.Extent(), static_cast<int>(b.faceNames.size()));
        const std::string prefix = look.featureId + ":";
        std::vector<char> made(static_cast<std::size_t>(count), 0);
        bool any = false;
        for (int pass = 0; pass < 2 && !any; ++pass)  // else the faces that were picked (a tilt keeps their names)
            for (int i = 0; i < count; ++i) {
                const std::string& n = b.faceNames[static_cast<std::size_t>(i)];
                const bool hit = pass == 0 ? (!look.featureId.empty() && n.rfind(prefix, 0) == 0) || !oldNames.count(plainName(n))
                                           : look.faces.count(b.id + "|" + n) || look.faces.count(b.id + "|" + plainName(n));
                made[static_cast<std::size_t>(i)] = hit;
                any = any || hit;
            }

        std::optional<Quantity_Color> whole;
        if (look.parts && look.faces.empty()) {
            if (part > 0 || !before) whole = partColor(part > 0 ? part - 1 : 0);
            ++part;
        } else if (!before || !any) {
            whole = kNew;  // a new body, or one that only moved
        }
        std::map<std::string, std::size_t> pieces;  // divided faces: a colour per piece
        for (int i = 0; i < count; ++i) {
            const std::string& n = b.faceNames[static_cast<std::size_t>(i)];
            std::optional<Quantity_Color> c;
            if (whole) c = whole;
            else if (look.parts && !look.faces.empty()) {
                if (made[static_cast<std::size_t>(i)]) c = partColor(pieces[plainName(n)]++);
            } else if (made[static_cast<std::size_t>(i)] && !look.parts && !cut.count(b.id)) {
                c = kNew;  // under the red of a cut, blue would only turn it purple
            }
            if (made[static_cast<std::size_t>(i)] || whole) ++previewNewFaces_;
            if (!c && own != looks_.end()) {
                if (auto fc = own->second.faceColors.find(n); fc != own->second.faceColors.end()) c = fc->second;
                else if (own->second.hasColor) c = own->second.color;
            }
            if (!c) continue;
            if (cs.IsNull()) ais->SetColor(*c);
            else cs->SetCustomColor(faces(i + 1), *c);
        }
        if (look.seeThrough) ais->SetTransparency(0.6);  // a hollow without an opening
        context_->Display(ais, wireframe_ ? AIS_WireFrame : AIS_Shaded, -1, false);  // not pickable
        preview_.push_back(ais);
    }
    updateEmptyHint();
    view_->Invalidate();
    update();
}

void Viewport::movePreview(const gp_Trsf& shift) {
    if (!context_) return;
    previewShift_ = shift;
    for (auto& p : preview_) context_->SetLocation(p, TopLoc_Location(shift));
    view_->Invalidate();
    update();
}

void Viewport::moveSketches(const std::vector<std::string>& ids, const gp_Trsf& t) {
    if (!context_) return;
    for (auto& [id, sketch] : sketchCache_) {
        const bool goes = std::find(ids.begin(), ids.end(), id) != ids.end();
        for (auto& o : sketch.objects) {
            if (goes) context_->SetLocation(o.ais, TopLoc_Location(t));
            else if (context_->HasLocation(o.ais)) context_->ResetLocation(o.ais);
        }
    }
    view_->Invalidate();
    update();
}

void Viewport::clearPreview() {
    if (!context_) return;
    previewHits_.clear();
    previewShift_ = gp_Trsf();
    for (auto& p : preview_) context_->Remove(p, false);
    for (auto& g : ghosted_) context_->UnsetTransparency(g, false);
    preview_.clear();
    ghosted_.clear();
    previewGone_ = false;
    previewNewFaces_ = 0;
    updateEmptyHint();
    view_->Invalidate();
    update();
}

void Viewport::setPrompt(const QString& text, bool isError) {
    if (promptText_ == text && promptError_ == isError) return;
    promptText_ = text;
    promptError_ = isError;
    if (!context_) return;
    if (text.isEmpty()) {
        if (!prompt_.IsNull() && context_->IsDisplayed(prompt_)) context_->Remove(prompt_, false);
        view_->Invalidate();
        update();
        return;
    }
    const double r = devicePixelRatioF();
    if (prompt_.IsNull()) {
        prompt_ = new AIS_TextLabel();
        prompt_->SetColor(srgb(1, 1, 1));
        prompt_->SetDisplayType(Aspect_TODT_SUBTITLE);
        prompt_->SetHeight(16 * r);
        prompt_->SetFont("Segoe UI");
        prompt_->SetHJustification(Graphic3d_HTA_CENTER);
        prompt_->SetVJustification(Graphic3d_VTA_TOP);
        prompt_->SetTransformPersistence(new Graphic3d_TransformPers(Graphic3d_TMF_2d, Aspect_TOTP_TOP,
                                                                     NCollection_Vec2<int>(0, static_cast<int>(16 * r))));
        prompt_->SetZLayer(Graphic3d_ZLayerId_TopOSD);
        prompt_->SetInfiniteState(true);
    }
    prompt_->SetColorSubTitle(isError ? srgb(0.75, 0.16, 0.14) : srgb(0.10, 0.33, 0.62));
    // The first line, as long as the view is wide; the panel has all of it.
    QString line = text.section('\n', 0, 0);
    const auto room = std::max<qsizetype>(24, static_cast<qsizetype>(width() / 9));
    if (line.size() > room) line = line.left(room - 1).trimmed() + QString::fromUtf8("…");
    prompt_->SetText(TCollection_ExtendedString(("  " + line + "  ").toUtf8().constData(), true));
    if (context_->IsDisplayed(prompt_)) context_->Redisplay(prompt_, false);
    else context_->Display(prompt_, 0, -1, false);
    view_->Invalidate();
    update();
}

}  // namespace modeler::app
