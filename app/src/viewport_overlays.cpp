// Body looks and decorations: colours per body and face, faces drawn by a
// textured preview instead of the B-rep, heat maps; and the face under a
// point of the view for drag and drop.
// SPDX-License-Identifier: MIT
#include "viewport.h"

#include <AIS_ColoredDrawer.hxx>
#include <AIS_ColoredShape.hxx>
#include <Graphic3d_Camera.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Lin.hxx>

#include <QTimer>

#include <cmath>
#include <limits>
#include <sstream>

namespace modeler::app {

namespace {

std::string lookKey(const Viewport::BodyLook& look) {
    std::ostringstream s;
    auto col = [&](const Quantity_Color& c) { s << c.Red() << ',' << c.Green() << ',' << c.Blue() << ';'; };
    if (look.hasColor) col(look.color);
    s << '|';
    for (const auto& [face, c] : look.faceColors) {
        s << face << '=';
        col(c);
    }
    s << '|';
    for (const auto& f : look.hiddenFaces) s << f << ';';
    return s.str();
}

}  // namespace

void Viewport::setBodyLooks(std::map<std::string, BodyLook> looks) {
    looks_ = std::move(looks);
    if (!context_) return;
    applyBodyLooks();
    view_->Invalidate();
    update();
}

void Viewport::setBodyDecorations(const std::string& layer,
                                  std::map<std::string, std::vector<occ::handle<AIS_InteractiveObject>>> objects) {
    if (objects.empty()) decorations_.erase(layer);
    else decorations_[layer] = std::move(objects);
    if (!context_) return;
    applyBodyLooks();
    view_->Invalidate();
    update();
}

std::size_t Viewport::bodyDecorationCount(const std::string& layer) const {
    auto it = decorationsShown_.find(layer);
    return it == decorationsShown_.end() ? 0 : it->second.size();
}

void Viewport::applyBodyLooks() {
    if (!context_) return;
    std::set<std::string> shownIds;
    for (auto& s : shown_) {
        shownIds.insert(s.body.id);
        auto cs = occ::handle<AIS_ColoredShape>::DownCast(s.ais);
        if (cs.IsNull()) continue;
        auto it = looks_.find(s.body.id);
        // The presentation object is part of the key: a new one starts plain.
        std::ostringstream ptr;
        ptr << static_cast<const void*>(cs.get()) << '#';
        const std::string plain = ptr.str();
        const std::string k = it == looks_.end() ? plain : plain + lookKey(it->second);
        auto applied = appliedLooks_.find(s.body.id);
        if (applied != appliedLooks_.end() && applied->second == k) continue;
        // Nothing to undo on a presentation that never got a look.
        const bool fresh = applied == appliedLooks_.end() || applied->second.rfind(plain, 0) != 0 || applied->second == plain;
        if (k == plain && fresh) {
            appliedLooks_[s.body.id] = k;
            continue;
        }
        cs->ClearCustomAspects();
        if (it != looks_.end()) {
            const BodyLook& look = it->second;
            for (TopExp_Explorer ex(s.body.shape, TopAbs_FACE); ex.More(); ex.Next()) {
                const TopoDS_Shape& face = ex.Current();
                const std::string name = kernel::nameOf(s.body, face);
                if (auto fc = look.faceColors.find(name); fc != look.faceColors.end())
                    cs->SetCustomColor(face, fc->second);
                else if (look.hasColor)
                    cs->SetCustomColor(face, look.color);
                if (look.hiddenFaces.count(name)) cs->CustomAspects(face)->SetHidden(true);
            }
        }
        if (context_->IsDisplayed(cs)) context_->Redisplay(cs, false);
        appliedLooks_[s.body.id] = k;
    }
    // Decorations follow their bodies on and off the screen.
    for (auto& [layer, list] : decorationsShown_)
        for (auto& o : list) context_->Remove(o, false);
    decorationsShown_.clear();
    for (auto& [layer, byBody] : decorations_)
        for (auto& [bodyId, list] : byBody) {
            if (!shownIds.count(bodyId)) continue;
            const TopLoc_Location loc(decorationTransform(bodyId));
            for (auto& o : list) {
                if (o.IsNull()) continue;
                context_->SetLocation(o, loc);
                context_->Display(o, 0, -1, false);
                context_->Deactivate(o);
                decorationsShown_[layer].push_back(o);
            }
        }
    if (render_.on) {  // a colour changed or a texture rebuilt while rendering
        applySurfaces();
        render_.frames = 0;
        if (render_.timer && !render_.timer->isActive()) render_.timer->start();
    }
}

gp_Trsf Viewport::decorationTransform(const std::string& bodyId) const {
    gp_Trsf t;
    if (print_.on)
        if (auto it = print_.placement.find(bodyId); it != print_.placement.end()) t = it->second;
    for (const auto& s : shown_)
        if (s.body.id == bodyId) {
            // A drag on the print plate moves the presentation, not the shape.
            if (s.ais->HasTransformation()) t = s.ais->LocalTransformation() * t;
            break;
        }
    return t;
}

void Viewport::placeDecorations(const std::string& bodyId) {
    if (!context_) return;
    const TopLoc_Location loc(decorationTransform(bodyId));
    for (auto& [layer, byBody] : decorations_) {
        auto it = byBody.find(bodyId);
        if (it == byBody.end()) continue;
        for (auto& o : it->second)
            if (!o.IsNull() && context_->IsDisplayed(o)) context_->SetLocation(o, loc);
    }
}

bool Viewport::decorationsPlaced(const std::string& layer) const {
    auto it = decorations_.find(layer);
    if (it == decorations_.end() || !context_) return true;
    for (const auto& [bodyId, list] : it->second) {
        const gp_Trsf want = decorationTransform(bodyId);
        for (const auto& o : list) {
            if (o.IsNull() || !context_->IsDisplayed(o)) continue;
            const gp_Trsf have = o->LocalTransformation();
            for (int r = 1; r <= 3; ++r)
                for (int c = 1; c <= 4; ++c)
                    if (std::abs(have.Value(r, c) - want.Value(r, c)) > 1e-6) return false;
        }
    }
    return true;
}

bool Viewport::faceAt(const QPointF& pos, PickedItem& out) {
    if (!view_) return false;
    const double r = devicePixelRatioF();
    double x, y, z, dx, dy, dz;
    view_->ConvertWithProj(static_cast<int>(pos.x() * r), static_cast<int>(pos.y() * r), x, y, z, dx, dy, dz);
    const gp_Lin ray(gp_Pnt(x, y, z), gp_Dir(dx, dy, dz));
    double best = std::numeric_limits<double>::max();
    bool found = false;
    for (const auto& s : shown_) {
        IntCurvesFace_ShapeIntersector hit;
        hit.Load(s.body.shape, 1e-4);
        hit.Perform(ray, -1e9, 1e9);
        if (!hit.IsDone()) continue;
        for (int i = 1; i <= hit.NbPnt(); ++i) {
            const double w = hit.WParameter(i);
            if (w >= best) continue;
            const TopoDS_Face face = hit.Face(i);
            const std::string name = kernel::nameOf(s.body, face);
            if (name.empty()) continue;
            best = w;
            out = PickedItem{s.body.id, name, face, PickKind::Face};
            found = true;
        }
    }
    return found;
}

void Viewport::centerOn(const gp_Pnt& p, bool animate) {
    if (!view_) initViewer();
    occ::handle<Graphic3d_Camera> target = new Graphic3d_Camera(view_->Camera());
    const gp_Vec shift(target->Center(), p);
    target->SetEyeAndCenter(target->Eye().Translated(shift), p);
    if (animate) {
        animateCameraTo(target);
        return;
    }
    view_->Camera()->Copy(target);
    view_->Invalidate();
    update();
    emit viewChanged();
}

}  // namespace modeler::app
