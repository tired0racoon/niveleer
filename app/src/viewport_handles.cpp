// Drag handles: arrows for lengths, arcs for turns, squares for moves in a plane,
// and pulling a body by itself. How a handle looks, where it stands, and what a
// mouse position means for its value.
// SPDX-License-Identifier: MIT
#include "viewport.h"

#include <AIS_Shape.hxx>
#include <AIS_TextLabel.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepPrimAPI_MakeTorus.hxx>
#include <BRep_Builder.hxx>
#include <Graphic3d_Camera.hxx>
#include <Graphic3d_TransformPers.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <Prs3d_Drawer.hxx>
#include <Prs3d_ShadingAspect.hxx>
#include <TCollection_ExtendedString.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Ax3.hxx>
#include <gp_Circ.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>

namespace modeler::app {

namespace {

Quantity_Color rgb(double r, double g, double b) { return Quantity_Color(r, g, b, Quantity_TOC_sRGB); }

NCollection_Vec2<int> devicePos(const QWidget* w, const QPointF& p) {
    const double r = w->devicePixelRatioF();
    return NCollection_Vec2<int>(static_cast<int>(p.x() * r), static_cast<int>(p.y() * r));
}

}  // namespace

namespace {

// Arrow along `dir` from the origin, in pixels (drawn zoom-persistent).
TopoDS_Shape makeArrowShape(const gp_Dir& dir, double scale, double shaft) {
    const gp_Pnt o(0, 0, 0);
    const double shaftLength = shaft * scale, coneLength = 18 * scale;
    TopoDS_Compound c;
    BRep_Builder b;
    b.MakeCompound(c);
    b.Add(c, BRepPrimAPI_MakeSphere(o, 5.0 * scale).Shape());
    b.Add(c, BRepPrimAPI_MakeCylinder(gp_Ax2(o, dir), 2.4 * scale, shaftLength).Shape());
    b.Add(c, BRepPrimAPI_MakeCone(gp_Ax2(o.Translated(gp_Vec(dir) * shaftLength), dir), 8.0 * scale, 0.0, coneLength)
                 .Shape());
    BRepMesh_IncrementalMesh(c, 0.3 * scale, false, 0.3);
    return c;
}

// A turn: an arc with a head at both ends, in pixels. `middle` points from the
// centre of the arc to its middle; `offset` puts the centre.
TopoDS_Shape makeTurnShape(const gp_Dir& axis, const gp_Dir& middle, const gp_Vec& offset, double radius, double half, double scale) {
    const gp_Pnt centre = gp_Pnt(0, 0, 0).Translated(offset);
    const gp_Vec m(middle), w = gp_Vec(axis).Crossed(m);
    auto at = [&](double a) { return m * std::cos(a) + w * std::sin(a); };
    TopoDS_Compound c;
    BRep_Builder b;
    b.MakeCompound(c);
    b.Add(c, BRepPrimAPI_MakeTorus(gp_Ax2(centre, axis, gp_Dir(at(-half))), radius, 2.4 * scale, 2 * half).Shape());
    for (int side : {-1, 1}) {
        const gp_Vec r = at(side * half);
        const gp_Dir along(gp_Vec(axis).Crossed(r) * side);
        b.Add(c, BRepPrimAPI_MakeCone(gp_Ax2(centre.Translated(r * radius), along), 6.5 * scale, 0.0, 14 * scale).Shape());
    }
    BRepMesh_IncrementalMesh(c, 0.3 * scale, false, 0.2);
    return c;
}

constexpr double kTileNear = 26, kTileFar = 46;           // between two arrows

// A square between two arrows: moves in their plane. In pixels.
TopoDS_Shape makeTileShape(const gp_Dir& u, const gp_Dir& v, double scale) {
    const gp_Ax3 ax(gp_Pnt(0, 0, 0), u.Crossed(v), u);
    const TopoDS_Shape s = BRepBuilderAPI_MakeFace(gp_Pln(ax), kTileNear * scale, kTileFar * scale, kTileNear * scale, kTileFar * scale).Shape();
    BRepMesh_IncrementalMesh(s, 1.0);
    return s;
}

constexpr double kTurnRadius = 84, kTurnHalf = 0.34;     // around the middle of the bodies
constexpr double kPathRadius = 40, kPathHalf = 0.62;     // on the circle a value turns along

Quantity_Color handleColor(const gp_Dir& d) {
    if (std::abs(d.X()) > 0.99) return rgb(0.83, 0.18, 0.18);
    if (std::abs(d.Y()) > 0.99) return rgb(0.18, 0.55, 0.24);
    if (std::abs(d.Z()) > 0.99) return rgb(0.12, 0.44, 0.85);
    return rgb(0.12, 0.53, 0.90);
}

}  // namespace

void Viewport::setHandles(const std::vector<DragHandle>& handles) {
    if (!context_) return;
    const double r = devicePixelRatioF();
    std::vector<HandleView> next;
    for (DragHandle h : handles) {
        if (h.angular) {
            // The arrow sits on the circle at the current angle, along it.
            const gp_Vec z(h.zeroDir), w = gp_Vec(h.axis).Crossed(z);
            const double a = h.value * M_PI / 180.0;
            const gp_Vec radial = z * std::cos(a) + w * std::sin(a);
            h.origin = h.center.Translated(radial * h.radius);
            h.direction = gp_Dir(gp_Vec(h.axis).Crossed(radial));
            if (h.gizmo) {  // stays in its place around the centre, whatever the angle
                h.origin = h.center;
                h.direction = gp_Dir(gp_Vec(h.axis).Crossed(z));
            }
        }
        HandleView hv;
        hv.handle = h;
        // Reuse the presentation when the arrow keeps its direction: only the
        // anchor moves, which is cheap enough to do on every drag step.
        auto old = std::find_if(handles_.begin(), handles_.end(), [&](const HandleView& o) {
            return o.handle.key == h.key && o.arrow && o.handle.direction.IsEqual(h.direction, 1e-9);
        });
        if (old != handles_.end()) {
            hv.arrow = old->arrow;
            hv.label = old->label;
            hv.path = old->path;
            old->path.Nullify();
            old->arrow.Nullify();
            old->label.Nullify();
        } else {
            hv.arrow = new AIS_Shape(
                h.planar    ? makeTileShape(h.direction, h.vDirection, r)
                : !h.angular ? makeArrowShape(h.direction, r, h.gizmo ? 66 : 34)
                : h.gizmo    ? makeTurnShape(h.axis, h.zeroDir, gp_Vec(), kTurnRadius * r, kTurnHalf, r)
                             : makeTurnShape(h.axis, h.direction.Crossed(h.axis), gp_Vec(h.direction.Crossed(h.axis)) * (-kPathRadius * r),
                                             kPathRadius * r, kPathHalf, r));
            hv.arrow->Attributes()->SetFaceBoundaryDraw(false);
            hv.arrow->Attributes()->SetAutoTriangulation(false);
            hv.arrow->Attributes()->SetupOwnShadingAspect();
            hv.arrow->Attributes()->ShadingAspect()->SetColor(handleColor(h.angular ? h.axis : h.planar ? h.direction.Crossed(h.vDirection) : h.direction));
            if (h.planar) hv.arrow->SetTransparency(0.35);
            hv.arrow->Attributes()->ShadingAspect()->Aspect()->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit);
            hv.arrow->SetZLayer(Graphic3d_ZLayerId_Topmost);  // visible through the body
            hv.label = new AIS_TextLabel();
            hv.label->SetColor(rgb(0.13, 0.17, 0.22));
            hv.label->SetDisplayType(Aspect_TODT_SUBTITLE);
            hv.label->SetColorSubTitle(rgb(1.0, 1.0, 1.0));
            hv.label->SetHeight(12 * r);
            hv.label->SetFont("Segoe UI");
            hv.label->SetHJustification(Graphic3d_HTA_LEFT);
            hv.label->SetVJustification(Graphic3d_VTA_CENTER);
            hv.label->SetZLayer(Graphic3d_ZLayerId_Topmost);
        }
        next.push_back(hv);
    }
    for (auto& o : handles_) {
        if (o.arrow) context_->Remove(o.arrow, false);
        if (o.label) context_->Remove(o.label, false);
        if (o.path) context_->Remove(o.path, false);
    }
    handles_ = std::move(next);
    for (auto& hv : handles_) {
        const DragHandle& h = hv.handle;
        if (h.angular && !h.gizmo && h.path) {
            // The circle it turns along, drawn thin.
            const gp_Circ circle(gp_Ax2(h.center, h.axis, h.zeroDir), h.radius);
            const std::array<double, 7> key{circle.Location().X(), circle.Location().Y(), circle.Location().Z(),
                                            h.axis.X(), h.axis.Y(), h.axis.Z(), h.radius};
            if (hv.path.IsNull() || key != hv.pathKey) {
                if (!hv.path.IsNull()) context_->Remove(hv.path, false);
                hv.path = new AIS_Shape(TopoDS_Shape(BRepBuilderAPI_MakeEdge(circle).Edge()));
                hv.path->SetColor(handleColor(h.axis));
                hv.path->SetWidth(1.2);
                hv.path->SetZLayer(Graphic3d_ZLayerId_Topmost);
                hv.path->SetInfiniteState(true);  // not part of "fit all"
                context_->Display(hv.path, AIS_WireFrame, -1, false);
                hv.pathKey = key;
            }
        }
        placeHandle(hv);
    }
    forgetDetection();
    update();
}

void Viewport::clearHandles() {
    if (handles_.empty()) return;
    if (overMovedBody_) unsetCursor();
    overMovedBody_ = false;
    handleDrag_.active = false;
    for (auto& hv : handles_) {
        context_->Remove(hv.arrow, false);
        context_->Remove(hv.label, false);
        if (hv.path) context_->Remove(hv.path, false);
    }
    handles_.clear();
    forgetDetection();
    update();
}

// From the eye through a point of the scene.
gp_Dir Viewport::sightLine(const gp_Pnt& at) const {
    const occ::handle<Graphic3d_Camera>& cam = view_->Camera();
    if (cam->IsOrthographic() || cam->Eye().Distance(at) < 1e-9) return cam->Direction();
    return gp_Dir(gp_Vec(cam->Eye(), at));
}

// An arrow that points at the viewer, or a tile or turn seen from its edge,
// cannot be pulled in any sensible way: with others around it, it goes away.
bool Viewport::handleUsable(const DragHandle& h) const {
    if (!h.gizmo) return true;
    const double along = std::abs(sightLine(h.origin).Dot(h.angular ? h.axis : h.planar ? h.direction.Crossed(h.vDirection) : h.direction));
    return h.angular || h.planar ? along > 0.17 : along < 0.985;  // about 10 degrees
}

bool Viewport::handleShown(const std::string& key) const {
    return std::any_of(handles_.begin(), handles_.end(), [&](const HandleView& h) { return h.handle.key == key && context_->IsDisplayed(h.arrow); });
}

void Viewport::placeHandle(HandleView& hv) {
    hv.arrow->SetTransformPersistence(new Graphic3d_TransformPers(Graphic3d_TMF_ZoomPers, hv.handle.origin));
    hv.label->SetText(TCollection_ExtendedString(
        (" " + QString::number(std::abs(hv.handle.value) < 1e-9 ? 0.0 : hv.handle.value, 'g', 6) + (hv.handle.angular ? QString::fromUtf8("° ") : QString(" mm "))).toUtf8().constData(), true));
    // The label sits past the arrow tip: 64 px along the arrow at this zoom.
    const double pixel = view_->Convert(1);
    const double px = devicePixelRatioF() * pixel;
    const DragHandle& h = hv.handle;
    if (h.angular && h.gizmo) hv.label->SetPosition(h.center.Translated(gp_Vec(h.zeroDir) * ((kTurnRadius + 14.0) * px)));
    else if (h.angular) hv.label->SetPosition(h.origin.Translated(gp_Vec(h.direction.Crossed(h.axis)) * (16.0 * px)));
    else hv.label->SetPosition(h.origin.Translated(gp_Vec(h.direction) * ((h.gizmo ? 96.0 : 64.0) * px)));
    const bool dragged = handleDrag_.active && handleDrag_.key == h.key;
    const bool show = dragged || handleUsable(h);
    if (show != bool(context_->IsDisplayed(hv.arrow))) {
        if (show) context_->Display(hv.arrow, AIS_Shaded, 0, false);  // pickable
        else context_->Erase(hv.arrow, false);
    }
    // Around bodies being moved only the values that say something.
    const bool labelled = show && !h.planar && (!h.gizmo || dragged || std::abs(h.value) > 1e-9);
    if (!labelled) {
        if (context_->IsDisplayed(hv.label)) context_->Erase(hv.label, false);
    } else if (context_->IsDisplayed(hv.label)) context_->Redisplay(hv.label, false);
    else context_->Display(hv.label, 0, -1, false);
}

void Viewport::updateHandleLabels(bool force) {
    if (handles_.empty()) return;
    const occ::handle<Graphic3d_Camera>& cam = view_->Camera();
    const std::array<double, 7> key{cam->Scale(), cam->Eye().X(), cam->Eye().Y(), cam->Eye().Z(),
                                    cam->Direction().X(), cam->Direction().Y(), cam->Direction().Z()};
    if (!force && key == handleCamera_) return;
    handleCamera_ = key;
    for (auto& hv : handles_) placeHandle(hv);
}

int Viewport::handleAt(const QPointF& pos) {
    if (handles_.empty()) return -1;
    const auto p = devicePos(this, pos);
    pickAt(p);
    if (!context_->HasDetected()) return -1;
    const occ::handle<AIS_InteractiveObject> obj = context_->DetectedInteractive();
    for (int i = 0; i < static_cast<int>(handles_.size()); ++i)
        if (handles_[static_cast<std::size_t>(i)].arrow == obj) return i;
    return -1;
}

bool Viewport::dragParameter(const DragHandle& h, const QPointF& pos, double& t) const {
    if (h.planar) return true;  // see dragOnPlane
    if (handleDrag_.active ? handleDrag_.byScreen : dragsByScreen(h)) {
        // The value goes with the mouse along the arrow as it shows on the
        // screen; for one that points at the viewer, up is more.
        QPointF grab, along;
        const QPointF from = handleDrag_.active ? handleDrag_.pressPos : pos;
        if (handleDrag_.active) along = handleDrag_.screenDir;
        else if (!handleScreenAxis(h.key, grab, along) || !h.angular) along = QPointF(0, -1);
        const QPointF d = pos - from;
        t = (d.x() * along.x() + d.y() * along.y()) * pixelSize();
        if (h.angular) t *= 180.0 / M_PI / std::max(h.radius, 1e-6);
        return true;
    }
    if (!h.angular) return rayParameter(pos, h.origin, h.direction, t);
    // Angle (degrees) of the point where the mouse ray meets the plane of the turn.
    const auto p = devicePos(this, pos);
    double x, y, z, vx, vy, vz;
    view_->ConvertWithProj(p.x(), p.y(), x, y, z, vx, vy, vz);
    const gp_Vec ray(vx, vy, vz), n(h.axis);
    const double denom = ray.Dot(n);
    if (std::abs(denom) < 1e-3 * ray.Magnitude()) return false;  // the plane is seen edge-on
    const gp_Pnt eye(x, y, z);
    const double s = gp_Vec(eye, h.center).Dot(n) / denom;
    const gp_Vec v(h.center, eye.Translated(ray * s));
    const gp_Vec zero(h.zeroDir), w = n.Crossed(zero);
    if (v.Magnitude() < 1e-9) return false;
    t = std::atan2(v.Dot(w), v.Dot(zero)) * 180.0 / M_PI;
    return true;
}

// Too steep to follow the ray under the mouse: a pixel would be worth many
// millimetres (an arrow within 15 degrees of the line of sight), or a turn is
// seen from its edge.
bool Viewport::dragsByScreen(const DragHandle& h) const {
    const double along = std::abs(sightLine(h.origin).Dot(h.angular ? h.axis : h.direction));
    return h.angular ? along < 0.2 : along > 0.966;
}

bool Viewport::mouseRay(const QPointF& pos, gp_Lin& ray) const {
    const auto p = devicePos(this, pos);
    double x, y, z, vx, vy, vz;
    view_->ConvertWithProj(p.x(), p.y(), x, y, z, vx, vy, vz);
    if (gp_Vec(vx, vy, vz).Magnitude() < 1e-12) return false;
    ray = gp_Lin(gp_Pnt(x, y, z), gp_Dir(vx, vy, vz));
    return true;
}

// The point of the moved bodies under the mouse.
bool Viewport::movedBodyAt(const QPointF& pos, gp_Pnt& hit) {
    gp_Lin ray;
    if (!mouseRay(pos, ray)) return false;
    // From far in front: a parallel view starts its rays near the target.
    const occ::handle<Graphic3d_Camera>& cam = view_->Camera();
    if (cam->IsOrthographic()) ray.SetLocation(ray.Location().Translated(gp_Vec(ray.Direction()) * -1e5));
    double best = 1e300;
    // Before the first move there is no preview yet: the bodies themselves.
    std::vector<TopoDS_Shape> shapes;
    for (const auto& p : preview_) shapes.push_back(p->Shape());
    if (shapes.empty())
        for (const auto& hv : handles_)
            if (hv.handle.pullsBodies) {
                for (const auto& s : shown_)
                    for (const auto& g : hv.handle.grips)
                        if (g.first == s.body.id) shapes.push_back(s.body.shape);
                break;
            }
    previewHits_.resize(shapes.size());
    for (std::size_t i = 0; i < shapes.size(); ++i) {
        auto& [shape, inter] = previewHits_[i];
        if (!inter || !shape.IsEqual(shapes[i])) {
            shape = shapes[i];
            inter = std::make_shared<IntCurvesFace_ShapeIntersector>();
            inter->Load(shape, 1e-4);
        }
        // The body may be shifted since the preview was made (movePreview).
        const gp_Trsf back = previewShift_.Inverted();
        inter->PerformNearest(ray.Transformed(back), 0, 1e7);
        if (inter->NbPnt() < 1) continue;
        const gp_Pnt p = inter->Pnt(1).Transformed(previewShift_);
        const double d = gp_Vec(ray.Location(), p).Dot(ray.Direction());
        if (d < best) best = d, hit = p;
    }
    return best < 1e299;
}

// A hand over a body that can be pulled.
void Viewport::hoverMovedBody(const QPointF& pos) {
    const bool pulls = std::any_of(handles_.begin(), handles_.end(), [](const HandleView& h) { return h.handle.pullsBodies; });
    gp_Pnt hit;
    const bool over = pulls && movedBodyAt(pos, hit);
    if (over == overMovedBody_) return;
    overMovedBody_ = over;
    if (over) setCursor(Qt::OpenHandCursor);
    else unsetCursor();
}

// The plane a body pulled by itself moves in: over the table; seen from the
// side (less than 20 degrees above it), the upright plane that faces the viewer.
int Viewport::planeForBodyDrag(const gp_Pnt& hit) const {
    const gp_Dir d = sightLine(hit);
    const gp_Dir n = std::abs(d.Z()) >= 0.342 ? gp_Dir(0, 0, 1) : std::abs(d.X()) > std::abs(d.Y()) ? gp_Dir(1, 0, 0) : gp_Dir(0, 1, 0);
    for (int i = 0; i < static_cast<int>(handles_.size()); ++i) {
        const DragHandle& h = handles_[static_cast<std::size_t>(i)].handle;
        if (h.planar && h.pullsBodies && std::abs(h.direction.Crossed(h.vDirection).Dot(n)) > 0.99) return i;
    }
    return -1;
}

// The plane through the grabbed point, so that point stays under the mouse.
void Viewport::dragOnPlane(const QPointF& pos, Qt::KeyboardModifiers mods) {
    const DragHandle& h = handleDrag_.h;
    const gp_Vec n(h.direction.Crossed(h.vDirection));
    gp_Lin ray;
    if (!mouseRay(pos, ray)) return;
    const double slope = gp_Vec(ray.Direction()).Dot(n);
    if (std::abs(slope) < 0.05 || slope * handleDrag_.slope < 0) return;  // at the horizon, or past it
    const gp_Pnt p = ray.Location().Translated(gp_Vec(ray.Direction()) * (gp_Vec(ray.Location(), handleDrag_.hit).Dot(n) / slope));
    double du = gp_Vec(handleDrag_.hit, p).Dot(gp_Vec(h.direction)), dv = gp_Vec(handleDrag_.hit, p).Dot(gp_Vec(h.vDirection));
    const double reach = 3.0 * view_->Convert(std::max(width(), height())) * devicePixelRatioF();
    du = std::clamp(du, -reach, reach), dv = std::clamp(dv, -reach, reach);
    if (mods & Qt::ShiftModifier) (std::abs(du) >= std::abs(dv) ? dv : du) = 0.0;  // along one axis only
    auto snap = [&](double from, double delta) {
        if (delta == 0.0) return from;
        const double step = mods & Qt::ControlModifier ? 0.01 : dragStep(pixelSize());
        return std::round((from + delta) / step) * step;
    };
    const double u = snap(h.value, du), v = snap(h.vValue, dv);
    if (std::abs(u - handleDrag_.last) < 1e-9 && std::abs(v - handleDrag_.lastV) < 1e-9) return;
    handleDrag_.last = u, handleDrag_.lastV = v;
    emit handleMoved(QString::fromStdString(h.key), u, v);
}

// A round step a few pixels long at the current zoom.
double Viewport::dragStep(double pixel) {
    double step = std::pow(10.0, std::ceil(std::log10(std::max(pixel * 4.0, 1e-6))));
    if (step / 5.0 >= pixel * 4.0) step /= 5.0;
    else if (step / 2.0 >= pixel * 4.0) step /= 2.0;
    return step;
}

void Viewport::startHandleDrag(int index, double t0, const QPointF& press) {
    const HandleView& hv = handles_[static_cast<std::size_t>(index)];
    handleDrag_.active = true;
    handleDrag_.index = index;
    handleDrag_.h = hv.handle;
    handleDrag_.key = hv.handle.key;
    handleDrag_.origin = hv.handle.origin;
    handleDrag_.direction = hv.handle.direction;
    handleDrag_.value0 = handleDrag_.last = hv.handle.value;
    handleDrag_.minValue = hv.handle.minValue;
    handleDrag_.maxValue = hv.handle.maxValue;
    handleDrag_.scale = std::abs(hv.handle.scale) > 1e-9 ? hv.handle.scale : 1.0;
    handleDrag_.angular = hv.handle.angular;
    handleDrag_.t0 = handleDrag_.prevRaw = t0;
    handleDrag_.pressPos = press;
    handleDrag_.byScreen = !hv.handle.planar && dragsByScreen(hv.handle);
    if (handleDrag_.byScreen) {
        QPointF grab;
        if (!handleScreenAxis(hv.handle.key, grab, handleDrag_.screenDir) || !hv.handle.angular) handleDrag_.screenDir = QPointF(0, -1);
        handleDrag_.t0 = handleDrag_.prevRaw = 0.0;
    }
    handleDrag_.acc = 0.0;
    handleDrag_.lastV = hv.handle.vValue;
    if (hv.handle.planar) {
        const gp_Vec n(hv.handle.direction.Crossed(hv.handle.vDirection));
        gp_Lin ray;
        if (!mouseRay(press, ray)) return handleDrag_.active = false, void();
        handleDrag_.slope = gp_Vec(ray.Direction()).Dot(n);
        if (std::abs(handleDrag_.slope) < 0.05) return handleDrag_.active = false, void();
        if (!pressedBody_)  // on the tile: the point of its plane under the mouse
            pressHit_ = ray.Location().Translated(gp_Vec(ray.Direction()) *
                                                  (gp_Vec(ray.Location(), hv.handle.origin).Dot(n) / handleDrag_.slope));
        handleDrag_.hit = pressHit_;
    }
    setCursor(Qt::SizeAllCursor);
}

bool Viewport::detectedItem(PickedItem& out) const {
    if (!context_->HasDetected()) return false;
    const occ::handle<AIS_InteractiveObject> obj = context_->DetectedInteractive();
    const TopoDS_Shape sh = context_->HasDetectedShape() ? context_->DetectedShape() : TopoDS_Shape();
    const bool sub = !sh.IsNull() && (sh.ShapeType() == TopAbs_FACE || sh.ShapeType() == TopAbs_EDGE);
    for (const auto& s : shown_) {
        if (s.ais != obj) continue;
        out = {s.body.id, sub ? kernel::nameOf(s.body, sh) : std::string(), sh};
        return true;
    }
    for (const auto* list : {&subObjects_, &originPlanes_})
        for (const auto& o : *list) {
            if (o.ais != obj) continue;
            out = {o.owner, {}, sh};
            if (o.kind == SubObject::Profile && sub) out.name = kernel::nameOf(o.body, sh);
            if (o.kind == SubObject::Curves || o.kind == SubObject::Construction)
                for (const auto& [id, e] : o.edges)
                    if (e.IsSame(sh)) out.name = id;
            return true;
        }
    return false;
}

bool Viewport::itemAt(const QPointF& pos, PickedItem& out) {
    const auto p = devicePos(this, pos);
    pickAt(p);
    return detectedItem(out);
}

int Viewport::gripAt(const QPointF& pos) {
    bool any = false, bodies = false;
    for (const auto& hv : handles_) bodies = bodies || hv.handle.pullsBodies;
    pressedBody_ = bodies && movedBodyAt(pos, pressHit_);
    if (pressedBody_) return planeForBodyDrag(pressHit_);
    for (const auto& hv : handles_) any = any || !hv.handle.grips.empty();
    if (!any) return -1;
    const auto p = devicePos(this, pos);
    pickAt(p);
    PickedItem item;
    if (!detectedItem(item)) return -1;
    for (int i = 0; i < static_cast<int>(handles_.size()); ++i)
        for (const auto& [owner, name] : handles_[static_cast<std::size_t>(i)].handle.grips)
            if (owner == item.bodyId && (name.empty() || name == item.name)) return i;
    return -1;
}

// Parameter along the handle axis of the point closest to the mouse ray.
bool Viewport::rayParameter(const QPointF& pos, const gp_Pnt& origin, const gp_Dir& dir, double& t) const {
    const auto p = devicePos(this, pos);
    double x, y, z, vx, vy, vz;
    view_->ConvertWithProj(p.x(), p.y(), x, y, z, vx, vy, vz);
    const gp_Vec v(vx, vy, vz);
    if (v.Magnitude() < 1e-12) return false;
    const gp_Vec d(dir), rayDir = v.Normalized();
    const gp_Vec w0(gp_Pnt(x, y, z), origin);
    const double b = d.Dot(rayDir), dd = d.Dot(w0), e = rayDir.Dot(w0);
    const double denom = 1.0 - b * b;
    // The ray runs almost along the axis (the axis points at the viewer, or the
    // cursor is near the horizon of a perspective view): the nearest point on
    // the axis is far away and jumps with every pixel, so it means nothing.
    if (denom < 1e-3) return false;
    t = (b * e - dd) / denom;
    return std::isfinite(t);
}

bool Viewport::handleScreenAxis(const std::string& key, QPointF& grab, QPointF& direction) const {
    for (const auto& hv : handles_) {
        if (hv.handle.key != key) continue;
        const double r = devicePixelRatioF();
        auto project = [&](const gp_Pnt& p) {
            int xp = 0, yp = 0;
            view_->Convert(p.X(), p.Y(), p.Z(), xp, yp);
            return QPointF(xp / r, yp / r);
        };
        const DragHandle& h = hv.handle;
        const double px = view_->Convert(1) * r;
        gp_Pnt from = h.origin;
        if (h.gizmo && h.angular) from = h.center.Translated(gp_Vec(h.zeroDir) * (kTurnRadius * px));
        if (h.planar) from = h.origin.Translated((gp_Vec(h.direction) + gp_Vec(h.vDirection)) * ((kTileNear + kTileFar) / 2 * px));
        const QPointF a = project(from);
        const QPointF b = project(from.Translated(gp_Vec(h.direction) * view_->Convert(20)));
        const QPointF d = b - a;
        const double len = std::hypot(d.x(), d.y());
        if (len < 1e-6) return false;
        direction = d / len;
        grab = h.angular || h.planar ? a : a + direction * 24.0;  // on the shaft
        return true;
    }
    return false;
}

}  // namespace modeler::app
