// Viewport: sketches, construction planes, section view and the support the
// sketch editor needs (tool input, plane picking, overlays, head-on views).
// SPDX-License-Identifier: MIT
#include "viewport.h"
#include "theme.h"

#include <AIS_AnimationCamera.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <Prs3d_PointAspect.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <Graphic3d_ClipPlane.hxx>
#include <Prs3d_Drawer.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Prs3d_ShadingAspect.hxx>
#include <SelectMgr_EntityOwner.hxx>
#include <SelectMgr_Selection.hxx>
#include <SelectMgr_SensitiveEntity.hxx>
#include <StdSelect_BRepOwner.hxx>
#include <StdSelect_BRepSelectionTool.hxx>
#include <StdPrs_ToolTriangulatedShape.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>

namespace modeler::app {

namespace {

Quantity_Color rgb(double r, double g, double b) { return Quantity_Color(r, g, b, Quantity_TOC_sRGB); }

Quantity_Color sketchCurveColor() { return theme::isDark() ? rgb(0.45, 0.68, 0.98) : rgb(0.10, 0.32, 0.62); }
const Quantity_Color kConstruction = rgb(0.90, 0.55, 0.10);
const Quantity_Color kProfileFill = rgb(0.55, 0.75, 0.98);
const Quantity_Color kPlaneFill = rgb(0.98, 0.78, 0.35);

gp_Pnt pnt(const kernel::Vec3& v) { return {v.x, v.y, v.z}; }
gp_Dir dir(const kernel::Vec3& v) { return {v.x, v.y, v.z}; }

TopoDS_Shape planeSquare(const kernel::Frame& f, double size) {
    gp_Ax3 ax(pnt(f.origin), dir(f.normal), dir(f.xDir));
    return BRepBuilderAPI_MakeFace(gp_Pln(ax), -size / 2, size / 2, -size / 2, size / 2).Face();
}

occ::handle<AIS_Shape> planePresentation(const TopoDS_Shape& face, const Quantity_Color& color, double transparency) {
    occ::handle<AIS_Shape> ais = new AIS_Shape(face);
    ais->SetColor(color);
    ais->SetTransparency(transparency);
    ais->Attributes()->SetFaceBoundaryDraw(true);
    ais->Attributes()->SetFaceBoundaryAspect(new Prs3d_LineAspect(color, Aspect_TOL_SOLID, 1.5));
    ais->Attributes()->SetupOwnShadingAspect();
    ais->Attributes()->ShadingAspect()->Aspect()->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit);
    ais->Attributes()->ShadingAspect()->SetColor(color);
    ais->Attributes()->ShadingAspect()->SetTransparency(transparency);
    ais->Attributes()->ShadingAspect()->Aspect()->SetPolygonOffsets(Aspect_POM_Fill, -1.0f, -4.0f);
    return ais;
}

// Sketch profiles lie on body faces when the sketch is on a face: at the same
// depth the profile wins the pick (a higher selection priority).
class ProfileShape final : public AIS_Shape {
public:
    using AIS_Shape::AIS_Shape;
    void ComputeSelection(const occ::handle<SelectMgr_Selection>& sel, const int mode) override {
        if (myshape.IsNull()) return;
        StdSelect_BRepSelectionTool::Load(sel, this, myshape, AIS_Shape::SelectionType(mode),
                                          StdPrs_ToolTriangulatedShape::GetDeflection(myshape, myDrawer),
                                          myDrawer->DeviationAngle(), myDrawer->IsAutoTriangulation(), 10);
    }
};

}  // namespace

// ----- Sketches and planes -----

void Viewport::setSketches(const std::vector<SketchDisplay>& sketches, const std::set<std::string>& hidden) {
    if (!view_) initViewer();
    // Planes, axes and points stay; each sketch reuses its presentations while
    // its shapes are the same (showing or hiding one redraws nothing else).
    std::vector<SubObject> keep;
    for (auto& s : subObjects_)
        if (s.kind == SubObject::Plane || s.kind == SubObject::Axis || s.kind == SubObject::Point) keep.push_back(s);
    subObjects_ = std::move(keep);
    auto sameChildren = [](const TopoDS_Shape& a, const TopoDS_Shape& b) {
        if (a.IsNull() || b.IsNull()) return a.IsNull() == b.IsNull();
        if (a.IsSame(b)) return true;
        TopoDS_Iterator i(a), j(b);
        for (; i.More() && j.More(); i.Next(), j.Next())
            if (!i.Value().IsSame(j.Value())) return false;
        return !i.More() && !j.More();
    };
    auto sameShape = [](const TopoDS_Shape& a, const TopoDS_Shape& b) {
        return a.IsNull() ? b.IsNull() : a.IsSame(b);
    };
    std::map<std::string, SketchCache> old = std::move(sketchCache_);
    sketchCache_.clear();
    for (const auto& sk : sketches) {
        SketchCache entry;
        if (auto it = old.find(sk.id); it != old.end() && sameShape(it->second.curves, sk.curves) &&
                                       sameShape(it->second.construction, sk.construction) &&
                                       sameChildren(it->second.profiles, sk.profiles.shape) &&
                                       it->second.profileNames == sk.profiles.faceNames) {
            entry = std::move(it->second);
            old.erase(it);
            for (auto& o : entry.objects)
                if (o.kind != SubObject::Profile) o.edges = sk.curveEdges;
        } else {
            entry.curves = sk.curves;
            entry.construction = sk.construction;
            entry.profiles = sk.profiles.shape;
            entry.profileNames = sk.profiles.faceNames;
            if (!sk.profiles.shape.IsNull()) {
                SubObject o{SubObject::Profile, sk.id, new ProfileShape(sk.profiles.shape), sk.profiles, {}};
                o.ais->SetColor(kProfileFill);
                o.ais->SetTransparency(0.7);
                o.ais->Attributes()->SetFaceBoundaryDraw(false);
                o.ais->Attributes()->SetupOwnShadingAspect();
                o.ais->Attributes()->ShadingAspect()->Aspect()->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit);
                o.ais->Attributes()->ShadingAspect()->SetColor(kProfileFill);
                o.ais->Attributes()->ShadingAspect()->SetTransparency(0.7);
                // On a face of a body: pulled towards the eye, no flicker.
                o.ais->Attributes()->ShadingAspect()->Aspect()->SetPolygonOffsets(Aspect_POM_Fill, -1.0f, -4.0f);
                entry.objects.push_back(o);
            }
            for (auto [kind, shape, color] : {std::tuple{SubObject::Curves, sk.curves, sketchCurveColor()},
                                              std::tuple{SubObject::Construction, sk.construction, kConstruction}}) {
                if (shape.IsNull()) continue;
                bool empty = true;
                for (TopExp_Explorer ex(shape, TopAbs_EDGE); ex.More(); ex.Next()) empty = false;
                if (empty) continue;
                SubObject o{kind, sk.id, new AIS_Shape(shape), {}, sk.curveEdges};
                o.ais->SetColor(color);
                o.ais->SetWidth(kind == SubObject::Curves ? 2.0 : 1.5);
                if (kind == SubObject::Construction)
                    o.ais->Attributes()->SetWireAspect(new Prs3d_LineAspect(color, Aspect_TOL_DASH, 1.5));
                o.ais->SetZLayer(Graphic3d_ZLayerId_Topmost);
                entry.objects.push_back(o);
            }
        }
        const bool show = !hidden.count(sk.id);
        for (auto& o : entry.objects) {
            if (!show) {
                if (context_->IsDisplayed(o.ais)) context_->Erase(o.ais, false);
                continue;
            }
            if (!context_->IsDisplayed(o.ais))
                context_->Display(o.ais, o.kind == SubObject::Profile ? AIS_Shaded : AIS_WireFrame, 0, false);
            subObjects_.push_back(o);
        }
        sketchCache_[sk.id] = std::move(entry);
    }
    for (auto& [id, entry] : old)
        for (auto& o : entry.objects) context_->Remove(o.ais, false);
    forgetDetection();
    updateEmptyHint();
    view_->Invalidate();
    update();
}

void Viewport::setPlanes(const std::vector<PlaneDisplay>& planes, const std::set<std::string>& hidden) {
    if (!view_) initViewer();
    std::vector<SubObject> keep;
    for (auto& s : subObjects_) {
        if (s.kind != SubObject::Plane) keep.push_back(s);
        else context_->Remove(s.ais, false);
    }
    subObjects_ = std::move(keep);
    for (const auto& p : planes) {
        if (hidden.count(p.id)) continue;
        SubObject o{SubObject::Plane, p.id, planePresentation(planeSquare(p.frame, p.size), kPlaneFill, 0.75), {}, {}};
        context_->Display(o.ais, AIS_Shaded, 0, false);
        subObjects_.push_back(o);
    }
    applySelectionModes();
    forgetDetection();
    view_->Invalidate();
    update();
}

void Viewport::setConstruction(const std::vector<AxisDisplay>& axes, const std::vector<PointDisplay>& points,
                               const std::set<std::string>& hidden) {
    if (!view_) initViewer();
    std::vector<SubObject> keep;
    for (auto& s : subObjects_) {
        if (s.kind != SubObject::Axis && s.kind != SubObject::Point) keep.push_back(s);
        else context_->Remove(s.ais, false);
    }
    subObjects_ = std::move(keep);
    const Quantity_Color color = rgb(0.85, 0.45, 0.10);
    for (const auto& a : axes) {
        if (hidden.count(a.id)) continue;
        const gp_Vec d(a.direction);
        const TopoDS_Shape e = BRepBuilderAPI_MakeEdge(a.origin.Translated(d * (-a.length / 2)),
                                                       a.origin.Translated(d * (a.length / 2))).Shape();
        SubObject o{SubObject::Axis, a.id, new AIS_Shape(e), {}, {}};
        o.ais->SetColor(color);
        o.ais->Attributes()->SetWireAspect(new Prs3d_LineAspect(color, Aspect_TOL_DOTDASH, 2.0));
        o.ais->SetZLayer(Graphic3d_ZLayerId_Topmost);
        context_->Display(o.ais, AIS_WireFrame, 0, false);
        subObjects_.push_back(o);
    }
    for (const auto& p : points) {
        if (hidden.count(p.id)) continue;
        SubObject o{SubObject::Point, p.id, new AIS_Shape(BRepBuilderAPI_MakeVertex(p.position).Vertex()), {}, {}};
        o.ais->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_BALL, color, 2.5));
        o.ais->SetZLayer(Graphic3d_ZLayerId_Topmost);
        context_->Display(o.ais, AIS_WireFrame, 0, false);
        subObjects_.push_back(o);
    }
    applySelectionModes();
    forgetDetection();
    view_->Invalidate();
    update();
}

void Viewport::showOriginPlanes(bool all) {
    const std::string wanted = all ? "*" : focusedOrigin_;
    if (wanted == originShown_ && (!wanted.empty() == !originPlanes_.empty())) return;
    for (auto& o : originPlanes_) context_->Remove(o.ais, false);
    originPlanes_.clear();
    originShown_ = wanted;
    if (wanted.empty()) return;
    // Sized to the model, at least 60 mm.
    double size = 60;
    Bnd_Box box;
    for (const auto& s : shown_) {
        auto [lo, hi] = kernel::boundingBox(s.body);
        box.Update(lo.x, lo.y, lo.z, hi.x, hi.y, hi.z);
    }
    if (!box.IsVoid()) size = std::max(size, 1.2 * box.CornerMin().Distance(box.CornerMax()));
    const struct {
        const char* id;
        kernel::Frame f;
        Quantity_Color color;
    } planes[] = {
        {"XY", {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, rgb(0.30, 0.50, 0.95)},
        {"XZ", {{0, 0, 0}, {1, 0, 0}, {0, 0, 1}, {0, -1, 0}}, rgb(0.30, 0.70, 0.35)},
        {"YZ", {{0, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 0}}, rgb(0.90, 0.35, 0.30)},
    };
    for (const auto& p : planes) {
        if (wanted != "*" && wanted != p.id) continue;
        kernel::Frame f = p.f;
        // Offset so the square sits in the positive quadrant, like a corner.
        f.origin = {(f.xDir.x + f.yDir.x) * size / 2, (f.xDir.y + f.yDir.y) * size / 2, (f.xDir.z + f.yDir.z) * size / 2};
        SubObject o{SubObject::OriginPlane, p.id, planePresentation(planeSquare(f, size), p.color, 0.8), {}, {}};
        context_->Display(o.ais, AIS_Shaded, 0, false);
        originPlanes_.push_back(o);
    }
}

void Viewport::applySelectionModes() {
    if (!context_) return;
    for (auto& s : shown_) applySelectionMode(s.ais);
    showOriginPlanes(filter_ == SelectionFilter::Plane);  // not for Reference: they would cover the model
    auto activate = [&](const occ::handle<AIS_Shape>& ais, int mode) {
        if (mode < 0) context_->Deactivate(ais);
        else context_->SetSelectionModeActive(ais, mode, true, AIS_SelectionModesConcurrency_Single);
    };
    for (auto& o : subObjects_) {
        int mode = -1;
        switch (o.kind) {
            case SubObject::Profile:
                if (filter_ == SelectionFilter::Profile || filter_ == SelectionFilter::Auto)
                    mode = AIS_Shape::SelectionMode(TopAbs_FACE);
                break;
            case SubObject::Curves:
            case SubObject::Construction:
                if (filter_ == SelectionFilter::Curve || filter_ == SelectionFilter::Reference ||
                    filter_ == SelectionFilter::Auto)
                    mode = AIS_Shape::SelectionMode(TopAbs_EDGE);
                break;
            case SubObject::Plane:
            case SubObject::OriginPlane:
                if (filter_ == SelectionFilter::Plane || filter_ == SelectionFilter::Reference ||
                    filter_ == SelectionFilter::Auto)
                    mode = 0;
                break;
            case SubObject::Axis:
            case SubObject::Point:
                if (filter_ == SelectionFilter::Curve || filter_ == SelectionFilter::Reference ||
                    filter_ == SelectionFilter::Auto)
                    mode = 0;
                break;
        }
        activate(o.ais, mode);
    }
    // A plane picked in the browser stays pickable in the ordinary filters too.
    for (auto& o : originPlanes_)
        activate(o.ais, filter_ == SelectionFilter::Plane || filter_ == SelectionFilter::Auto ||
                                filter_ == SelectionFilter::Reference
                            ? 0
                            : -1);
}

void Viewport::focusOriginPlane(const std::string& id) {
    if (!view_) initViewer();
    if (filter_ != SelectionFilter::Plane && filter_ != SelectionFilter::Auto) setSelectionFilter(SelectionFilter::Auto);
    focusedOrigin_ = id;
    applySelectionModes();
    setSelection({PickedItem{id, {}, {}, PickKind::Plane}});
}

std::vector<PickedItem> Viewport::subSelection() const {
    std::vector<PickedItem> out;
    for (context_->InitSelected(); context_->MoreSelected(); context_->NextSelected()) {
        occ::handle<AIS_InteractiveObject> obj = context_->SelectedInteractive();
        const SubObject* found = nullptr;
        for (const auto* list : {&subObjects_, &originPlanes_})
            for (const auto& o : *list)
                if (o.ais == obj) found = &o;
        if (!found) continue;
        const TopoDS_Shape shape = context_->HasSelectedShape() ? context_->SelectedShape() : found->ais->Shape();
        switch (found->kind) {
            case SubObject::Profile:
                out.push_back({found->owner, kernel::nameOf(found->body, shape), shape, PickKind::Profile});
                break;
            case SubObject::Curves:
            case SubObject::Construction:
                for (const auto& [id, e] : found->edges)
                    if (e.IsSame(shape)) out.push_back({found->owner, id, shape, PickKind::Curve});
                break;
            case SubObject::Plane:
            case SubObject::OriginPlane:
                out.push_back({found->owner, {}, shape, PickKind::Plane});
                break;
            case SubObject::Axis:
            case SubObject::Point:
                out.push_back({found->owner, {}, shape, found->kind == SubObject::Axis ? PickKind::Axis : PickKind::Point});
                break;
        }
    }
    return out;
}

void Viewport::selectSubItem(const PickedItem& item) {
    auto selectOwner = [&](const occ::handle<AIS_Shape>& ais, const TopoDS_Shape& target, int mode) {
        for (const auto& sel : ais->Selections()) {
            if (sel->Mode() != mode) continue;
            for (const auto& ent : sel->Entities()) {
                auto owner = occ::handle<SelectMgr_EntityOwner>::DownCast(ent->BaseSensitive()->OwnerId());
                if (owner.IsNull()) continue;
                auto brep = occ::handle<StdSelect_BRepOwner>::DownCast(owner);
                if (!target.IsNull() && (brep.IsNull() || !brep->Shape().IsSame(target))) continue;
                if (!owner->IsSelected()) context_->AddOrRemoveSelected(owner, false);
                return true;
            }
        }
        return false;
    };
    for (const auto* list : {&subObjects_, &originPlanes_}) {
        for (const auto& o : *list) {
            if (o.owner != item.bodyId) continue;
            switch (o.kind) {
                case SubObject::Profile:
                    if ((filter_ == SelectionFilter::Profile || filter_ == SelectionFilter::Auto) && !item.name.empty())
                        selectOwner(o.ais, kernel::findByName(o.body, item.name), AIS_Shape::SelectionMode(TopAbs_FACE));
                    break;
                case SubObject::Curves:
                case SubObject::Construction:
                    if (filter_ == SelectionFilter::Curve || filter_ == SelectionFilter::Reference || filter_ == SelectionFilter::Auto)
                        if (auto it = o.edges.find(item.name); it != o.edges.end())
                            selectOwner(o.ais, it->second, AIS_Shape::SelectionMode(TopAbs_EDGE));
                    break;
                case SubObject::Plane:
                case SubObject::OriginPlane:
                    if ((filter_ == SelectionFilter::Plane || filter_ == SelectionFilter::Reference || filter_ == SelectionFilter::Auto) &&
                        !context_->IsSelected(o.ais))
                        context_->AddOrRemoveSelected(o.ais, false);
                    break;
                case SubObject::Axis:
                case SubObject::Point:
                    if ((filter_ == SelectionFilter::Curve || filter_ == SelectionFilter::Reference || filter_ == SelectionFilter::Auto) &&
                        !context_->IsSelected(o.ais))
                        context_->AddOrRemoveSelected(o.ais, false);
                    break;
            }
        }
    }
}

// ----- Section view -----

void Viewport::setSection(int axis, double offset, bool flip) {
    if (!view_) initViewer();
    if (!clip_.IsNull()) {
        view_->RemoveClipPlane(clip_);
        clip_.Nullify();
    }
    sectionAxis_ = axis;
    if (axis >= 0 && axis <= 2) {
        gp_Dir n(axis == 0 ? 1 : 0, axis == 1 ? 1 : 0, axis == 2 ? 1 : 0);
        if (!flip) n.Reverse();  // keep the negative half by default: the cut faces the default camera
        gp_Pnt o(axis == 0 ? offset : 0, axis == 1 ? offset : 0, axis == 2 ? offset : 0);
        clip_ = new Graphic3d_ClipPlane(gp_Pln(o, n));
        clip_->SetCapping(true);
        clip_->SetUseObjectMaterial(false);
        clip_->SetCappingColor(rgb(0.95, 0.45, 0.35));
        clip_->SetCappingHatchOn();
        clip_->SetCappingHatch(Aspect_HS_DIAGONAL_45);
        view_->AddClipPlane(clip_);
    }
    view_->Invalidate();
    update();
}

void Viewport::setSectionPlane(const kernel::Frame* frame) {
    if (!view_) initViewer();
    if (!planeClip_.IsNull()) {
        view_->RemoveClipPlane(planeClip_);
        planeClip_.Nullify();
    }
    if (frame) {
        // Keeps the half behind the plane. The plane sits a hair in front of
        // the sketch so that curves drawn on it are not cut away themselves.
        const gp_Dir n = dir(frame->normal);
        const gp_Pnt o = pnt(frame->origin).Translated(gp_Vec(n) * 0.02);
        planeClip_ = new Graphic3d_ClipPlane(gp_Pln(o, n.Reversed()));
        planeClip_->SetCapping(true);
        planeClip_->SetUseObjectMaterial(false);
        planeClip_->SetCappingColor(rgb(0.95, 0.45, 0.35));
        planeClip_->SetCappingHatchOn();
        planeClip_->SetCappingHatch(Aspect_HS_DIAGONAL_45);
        view_->AddClipPlane(planeClip_);
    }
    view_->Invalidate();
    update();
}

// ----- Sketch editing support -----

void Viewport::setTool(ViewportTool* tool) {
    tool_ = tool;
    if (context_) forgetDetection();
}

bool Viewport::screenToPlane(const QPointF& pos, const kernel::Frame& frame, double& x, double& y) const {
    if (!view_) return false;
    const double r = devicePixelRatioF();
    double px, py, pz, vx, vy, vz;
    view_->ConvertWithProj(static_cast<int>(pos.x() * r), static_cast<int>(pos.y() * r), px, py, pz, vx, vy, vz);
    const gp_Vec v(vx, vy, vz);
    const gp_Vec n(frame.normal.x, frame.normal.y, frame.normal.z);
    const double denom = v.Dot(n);
    if (std::abs(denom) < 1e-9) return false;
    const gp_Vec w(gp_Pnt(px, py, pz), pnt(frame.origin));
    const double t = w.Dot(n) / denom;
    const gp_Pnt hit = gp_Pnt(px, py, pz).Translated(v * t);
    const gp_Vec d(pnt(frame.origin), hit);
    x = d.Dot(gp_Vec(frame.xDir.x, frame.xDir.y, frame.xDir.z));
    y = d.Dot(gp_Vec(frame.yDir.x, frame.yDir.y, frame.yDir.z));
    return true;
}

QPointF Viewport::worldToScreen(const gp_Pnt& p) const {
    if (!view_) return {};
    int xp = 0, yp = 0;
    view_->Convert(p.X(), p.Y(), p.Z(), xp, yp);
    const double r = devicePixelRatioF();
    return {xp / r, yp / r};
}

double Viewport::pixelSize() const {
    if (!view_) return 1.0;
    return view_->Convert(1) * devicePixelRatioF();
}

void Viewport::setOverlay(const std::string& group, const std::vector<occ::handle<AIS_InteractiveObject>>& objects) {
    if (!view_) initViewer();
    auto& list = overlays_[group];
    for (auto& o : list) context_->Remove(o, false);
    list = objects;
    for (auto& o : list) context_->Display(o, false), context_->Deactivate(o);
    view_->Invalidate();
    update();
}

void Viewport::clearOverlays() {
    if (!context_) return;
    for (auto& [name, list] : overlays_)
        for (auto& o : list) context_->Remove(o, false);
    overlays_.clear();
    view_->Invalidate();
    update();
}

void Viewport::lookAlong(const kernel::Frame& frame, bool animate) {
    if (!view_) initViewer();
    AbortViewAnimation();
    occ::handle<Graphic3d_Camera> start = new Graphic3d_Camera(view_->Camera());
    occ::handle<Graphic3d_Camera> target = new Graphic3d_Camera(view_->Camera());
    const gp_Pnt c = pnt(frame.origin);
    const double dist = std::max(target->Distance(), 100.0);
    target->SetCenter(c);
    target->SetEye(c.Translated(gp_Vec(dir(frame.normal)) * dist));
    target->SetUp(dir(frame.yDir));
    if (!animate) {
        view_->Camera()->Copy(target);
        view_->Invalidate();
        update();
        return;
    }
    view_->Camera()->Copy(start);
    animateCameraTo(target);
}

// Frames a box (world mm) in the current view direction.
void Viewport::fitBox(const gp_Pnt& lo, const gp_Pnt& hi) {
    if (!view_) initViewer();
    AbortViewAnimation();
    Bnd_Box box;
    box.Update(lo.X(), lo.Y(), lo.Z(), hi.X(), hi.Y(), hi.Z());
    view_->FitAll(box, 0.05, false);
    view_->Invalidate();
    update();
}

bool Viewport::showsSketch(const std::string& id) const {
    for (const auto& o : subObjects_)
        if (o.owner == id && (o.kind == SubObject::Curves || o.kind == SubObject::Profile)) return true;
    return false;
}

}  // namespace modeler::app
