// SPDX-License-Identifier: MIT
#include "viewport.h"
#include "theme.h"

#include "app_errors.h"

#include <Aspect_DisplayConnection.hxx>
#include <Aspect_Grid.hxx>
#include <Aspect_NeutralWindow.hxx>
#include <Aspect_ScrollDelta.hxx>
#include <AIS_AnimationCamera.hxx>
#include <AIS_ColoredShape.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <Font_FontAspect.hxx>
#include <Graphic3d_TransformPers.hxx>
#include <OpenGl_GraphicDriver.hxx>
#include <Prs3d_Drawer.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Prs3d_ShadingAspect.hxx>
#include <QCoreApplication>
#include <QTimer>
#include <Quantity_Color.hxx>
#include <SelectMgr_EntityOwner.hxx>
#include <SelectMgr_Selection.hxx>
#include <SelectMgr_SensitiveEntity.hxx>
#include <StdSelect_BRepOwner.hxx>
#include <TCollection_ExtendedString.hxx>
#include <Graphic3d_Camera.hxx>
#include <Image_PixMap.hxx>
#include <cstring>
#include <stdexcept>
#include <V3d_AmbientLight.hxx>
#include <V3d_ImageDumpOptions.hxx>
#include <V3d_DirectionalLight.hxx>
#include <V3d_Viewer.hxx>

#include <QMouseEvent>
#include <QKeyEvent>
#include <QWheelEvent>
#include <QNativeGestureEvent>
#include <QPointingDevice>

#include <algorithm>
#include <AIS_ListOfInteractive.hxx>
#include <Bnd_Box.hxx>
#include <cmath>
#include <cmath>
#include <cstdio>

namespace modeler::app {

namespace {

Aspect_VKeyMouse buttonsOf(Qt::MouseButtons b) {
    Aspect_VKeyMouse r = Aspect_VKeyMouse_NONE;
    if (b & Qt::LeftButton) r |= Aspect_VKeyMouse_LeftButton;
    if (b & Qt::MiddleButton) r |= Aspect_VKeyMouse_MiddleButton;
    if (b & Qt::RightButton) r |= Aspect_VKeyMouse_RightButton;
    return r;
}

Aspect_VKeyFlags modifiersOf(Qt::KeyboardModifiers m) {
    Aspect_VKeyFlags r = Aspect_VKeyFlags_NONE;
    if (m & Qt::ShiftModifier) r |= Aspect_VKeyFlags_SHIFT;
    if (m & Qt::ControlModifier) r |= Aspect_VKeyFlags_CTRL;
    if (m & Qt::AltModifier) r |= Aspect_VKeyFlags_ALT;
    return r;
}

// Device pixels: OCCT works in physical pixels, Qt events are logical.
NCollection_Vec2<int> devicePos(const QWidget* w, const QPointF& p) {
    const double r = w->devicePixelRatioF();
    return NCollection_Vec2<int>(static_cast<int>(p.x() * r), static_cast<int>(p.y() * r));
}

Quantity_Color rgb(double r, double g, double b) { return Quantity_Color(r, g, b, Quantity_TOC_sRGB); }

const Quantity_Color kBodyColor = rgb(0.74, 0.78, 0.84);
const Quantity_Color kPreviewColor = rgb(0.25, 0.58, 0.95);
const Quantity_Color kHoverColor = rgb(0.40, 0.75, 1.00);
const Quantity_Color kSelectColor = rgb(0.95, 0.55, 0.10);

// MODELER_TRACE_INPUT=1 prints mouse events and the camera direction after each
// frame to stderr; used to diagnose navigation problems with real input devices.
bool traceInput() {
    static const bool on = qEnvironmentVariableIsSet("MODELER_TRACE_INPUT");
    return on;
}
void trace(const char* what, const QPointF& p, Qt::MouseButtons b) {
    if (traceInput()) std::fprintf(stderr, "%s %.0f,%.0f buttons=%d\n", what, p.x(), p.y(), int(b));
}

// Selection mode of bodies for a filter; -1: bodies are not pickable.
int selectionModeOf(SelectionFilter f) {
    switch (f) {
        case SelectionFilter::Auto:
        case SelectionFilter::Face:
        case SelectionFilter::Reference:
        case SelectionFilter::Plane: return AIS_Shape::SelectionMode(TopAbs_FACE);
        case SelectionFilter::Edge:
        case SelectionFilter::Curve: return AIS_Shape::SelectionMode(TopAbs_EDGE);
        case SelectionFilter::Profile: return AIS_Shape::SelectionMode(TopAbs_FACE);  // flat faces extrude too
        case SelectionFilter::None: return -1;
        case SelectionFilter::Body: break;
    }
    return 0;
}

}  // namespace

Viewport::Viewport(QWidget* parent) : QWidget(parent) {
    // An origin plane shown because it was picked in the browser goes away
    // with its selection.
    connect(this, &Viewport::selectionChanged, this, [this] {
        if (focusedOrigin_.empty() || !context_) return;
        for (const auto& p : selection())
            if (p.bodyId == focusedOrigin_) return;
        focusedOrigin_.clear();
        applySelectionModes();
        view_->Invalidate();
        update();
    });
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_NativeWindow);
    setMouseTracking(true);
    setAcceptDrops(true);  // textures, colours and materials dragged onto the model
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(200, 200);

    // Navigation: middle = pan, right or Shift+middle = orbit, wheel = zoom,
    // left click = select.
    auto& g = ChangeMouseGestureMap();
    g.Clear();
    g.Bind(Aspect_VKeyMouse_MiddleButton, AIS_MouseGesture_Pan);
    g.Bind(unsigned(Aspect_VKeyMouse_MiddleButton) | unsigned(Aspect_VKeyFlags_SHIFT), AIS_MouseGesture_RotateOrbit);
    g.Bind(Aspect_VKeyMouse_RightButton, AIS_MouseGesture_RotateOrbit);
    g.Bind(unsigned(Aspect_VKeyMouse_RightButton) | unsigned(Aspect_VKeyFlags_SHIFT), AIS_MouseGesture_Pan);

    // Click replaces the selection, Ctrl+click toggles an item, Shift+click adds.
    applyClickScheme();
}

Viewport::~Viewport() {
    if (context_) context_->RemoveAll(false);
    if (view_) view_->Remove();
}

void Viewport::initViewer() {
    occ::handle<Aspect_DisplayConnection> display = new Aspect_DisplayConnection();
    occ::handle<OpenGl_GraphicDriver> driver = new OpenGl_GraphicDriver(display, false);
#if defined(__APPLE__)
    // macOS gives a backward-compatible context only as OpenGL 2.1, which has no
    // path tracing (render mode fell back to plain shading, without material
    // colours). The core profile is OpenGL 4.1.
    driver->ChangeOptions().contextCompatible = false;
    driver->ChangeOptions().ffpEnable = false;
#endif
    viewer_ = new V3d_Viewer(driver);
    // Soft ambient light, a key light that follows the camera (faces turned to
    // the viewer are bright) and a fixed light from above to separate sides.
    occ::handle<V3d_AmbientLight> ambient = new V3d_AmbientLight(Quantity_NOC_WHITE);
    ambient->SetIntensity(0.45f);
    occ::handle<V3d_DirectionalLight> key = new V3d_DirectionalLight(gp_Dir(-0.3, -0.4, -1.0), Quantity_NOC_WHITE, true);
    key->SetIntensity(0.75f);
    occ::handle<V3d_DirectionalLight> top = new V3d_DirectionalLight(gp_Dir(0.2, 0.3, -1.0), Quantity_NOC_WHITE, false);
    top->SetIntensity(0.35f);
    viewer_->AddLight(ambient);
    viewer_->AddLight(key);
    viewer_->AddLight(top);
    viewer_->SetLightOn();
    context_ = new AIS_InteractiveContext(viewer_);
    context_->SetDisplayMode(AIS_Shaded, false);
    context_->SetPixelTolerance(4);

    // Hover and selection colours; sub-shape highlights get thick lines so a
    // picked edge is easy to see.
    for (auto [type, color] : {std::pair{Prs3d_TypeOfHighlight_Dynamic, kHoverColor},
                               std::pair{Prs3d_TypeOfHighlight_LocalDynamic, kHoverColor},
                               std::pair{Prs3d_TypeOfHighlight_Selected, kSelectColor},
                               std::pair{Prs3d_TypeOfHighlight_LocalSelected, kSelectColor}}) {
        const occ::handle<Prs3d_Drawer>& d = context_->HighlightStyle(type);
        d->SetColor(color);
        d->SetTransparency(0.0f);
        occ::handle<Prs3d_LineAspect> line = new Prs3d_LineAspect(color, Aspect_TOL_SOLID, 4.0);
        d->SetLineAspect(line);
        d->SetWireAspect(line);
        d->SetFreeBoundaryAspect(line);
        d->SetUnFreeBoundaryAspect(line);
        d->SetFaceBoundaryAspect(line);
    }

    view_ = viewer_->CreateView();
    occ::handle<Aspect_NeutralWindow> wnd = new Aspect_NeutralWindow();
    wnd->SetNativeHandle((Aspect_Drawable)winId());  // WId is an integer or pointer per platform
    const double r = devicePixelRatioF();
    wnd->SetSize(std::max(1, static_cast<int>(width() * r)), std::max(1, static_cast<int>(height() * r)));
    try {
        view_->SetWindow(wnd);
    } catch (const std::exception& e) {
        throw std::runtime_error(
            QCoreApplication::translate("Application", "The 3D view could not start: OpenGL is not available (%1).").arg(QString::fromUtf8(e.what())).toStdString());
    }
    applyBackground();
    view_->SetProj(V3d_XposYnegZpos);
    applyProjection();
    view_->ChangeRenderingParams().IsAntialiasingEnabled = true;
    view_->ChangeRenderingParams().NbMsaaSamples = 4;
    initScenery();
    initNavigator();
    SetLockOrbitZUp(turntable_);
    applyOrbitFeel();
    resizeLater();
}

void Viewport::initScenery() {
    // Ground grid on the XY plane, 10 mm cells. The viewer grid is excluded
    // from "fit all" and from picking.
    viewer_->SetRectangularGridValues(0, 0, 10, 10, 0);
    viewer_->SetRectangularGridGraphicValues(200, 200, 0);
    applyGridColors();
    if (gridVisible_) viewer_->ActivateGrid(Aspect_GT_Rectangular, Aspect_GDM_Lines);

    // Origin axes: X red, Y green, Z blue.
    const double len = 30;
    for (auto [dir, color] : {std::pair{gp_Vec(1, 0, 0), rgb(0.85, 0.20, 0.20)},
                              std::pair{gp_Vec(0, 1, 0), rgb(0.20, 0.65, 0.25)},
                              std::pair{gp_Vec(0, 0, 1), rgb(0.20, 0.40, 0.90)}}) {
        const gp_Pnt origin(0, 0, 0);
        const TopoDS_Shape edge = BRepBuilderAPI_MakeEdge(origin, origin.Translated(dir * len)).Shape();
        occ::handle<AIS_Shape> axis = new AIS_Shape(edge);
        axis->SetColor(color);
        axis->SetWidth(2.5);
        axis->SetInfiniteState(true);  // not part of "fit all"
        context_->Display(axis, AIS_WireFrame, -1, false);  // -1: not selectable
        scenery_.push_back(axis);
    }

    emptyHint_ = new AIS_TextLabel();
    emptyHint_->SetColor(rgb(0.30, 0.36, 0.44));
    emptyHint_->SetHeight(17 * devicePixelRatioF());  // sizes are in device pixels
    emptyHint_->SetFont("Segoe UI");
    emptyHint_->SetHJustification(Graphic3d_HTA_CENTER);
    emptyHint_->SetVJustification(Graphic3d_VTA_CENTER);
    emptyHint_->SetTransformPersistence(
        new Graphic3d_TransformPers(Graphic3d_TMF_2d, Aspect_TOTP_CENTER, NCollection_Vec2<int>(0, 0)));
    emptyHint_->SetZLayer(Graphic3d_ZLayerId_TopOSD);
    emptyHint_->SetInfiniteState(true);
    updateEmptyHint();
}

void Viewport::setEmptyHint(const QString& text) {
    emptyHintText_ = text;
    if (context_) updateEmptyHint();
}

void Viewport::updateEmptyHint() {
    if (emptyHint_.IsNull()) return;
    const bool show = shown_.empty() && preview_.empty() && subObjects_.empty() && !tool_ && !emptyHintText_.isEmpty();
    if (show) {
        emptyHint_->SetText(TCollection_ExtendedString(emptyHintText_.toUtf8().constData(), true));
        if (context_->IsDisplayed(emptyHint_)) context_->Redisplay(emptyHint_, false);
        else context_->Display(emptyHint_, 0, -1, false);
    } else if (context_->IsDisplayed(emptyHint_)) {
        context_->Erase(emptyHint_, false);
    }
}

void Viewport::setGridVisible(bool visible) {
    gridVisible_ = visible;
    applyGrid();
}

void Viewport::setPerspective(bool on) {
    perspective_ = on;
    applyProjection();
}

void Viewport::applyProjection() {
    if (!view_) return;
    const auto type = perspective_ ? Graphic3d_Camera::Projection_Perspective
                                                         : Graphic3d_Camera::Projection_Orthographic;
    const occ::handle<Graphic3d_Camera>& cam = view_->Camera();
    const bool fovChanged = type == Graphic3d_Camera::Projection_Perspective && std::abs(cam->FOVy() - fovDeg_) > 1e-6;
    if (cam->ProjectionType() == type && !fovChanged) return;
    AbortViewAnimation();
    // Keep the size of what is at the centre of the view: a perspective camera
    // turns the scale into a distance from the centre.
    const double scale = cam->Scale();
    cam->SetProjectionType(type);
    if (type == Graphic3d_Camera::Projection_Perspective) cam->SetFOVy(fovDeg_);
    cam->SetScale(scale);
    view_->Invalidate();
    update();
}

void Viewport::setFieldOfView(double degrees) {
    fovDeg_ = std::clamp(degrees, 8.0, 60.0);
    applyProjection();
}

void Viewport::setNavigationFeel(double zoomSpeed, bool invertZoom, bool zoomAtCursor, double orbitSpeed) {
    zoomSpeed_ = std::clamp(zoomSpeed, 0.1, 5.0);
    invertZoom_ = invertZoom;
    orbitSpeed_ = std::clamp(orbitSpeed, 0.1, 5.0);
    SetStickToRayOnZoom(zoomAtCursor);
    applyOrbitFeel();
}

void Viewport::applyOrbitFeel() {
    // Turntable maps the window width to 90 degrees; double it to match the
    // free orbit's feel.
    SetOrbitAcceleration(float((turntable_ ? 2.0 : 1.0) * orbitSpeed_));
}

void Viewport::setSketchLook(bool on) {
    groundSuppressed_ = on;
    applyProjection();
    if (view_) {
        applyBackground();
    }
    applyGrid();
}

void Viewport::applyGrid() {
    if (!viewer_) return;
    const bool visible = gridVisible_ && !groundSuppressed_;
    if (visible) viewer_->ActivateGrid(Aspect_GT_Rectangular, Aspect_GDM_Lines);
    else viewer_->DeactivateGrid();
    for (auto& a : scenery_) {
        if (visible) context_->Display(a, AIS_WireFrame, -1, false);
        else context_->Erase(a, false);
    }
    view_->Invalidate();
    update();
}

void Viewport::paintEvent(QPaintEvent*) {
    if (!view_) initViewer();
    try {
        FlushViewEvents(context_, view_, true);
        renderKick();
        // Zoom or pan changed: listeners (the sketch grid) adapt after this frame.
        const gp_Pnt c = view_->Camera()->Center();
        const double px = view_->Convert(1);
        if (std::abs(px - lastPixel_) > 1e-9 * std::max(1.0, px) || c.Distance(lastCenter_) > px) {
            lastPixel_ = px;
            lastCenter_ = c;
            QMetaObject::invokeMethod(this, &Viewport::viewChanged, Qt::QueuedConnection);
        }
        if (traceInput()) {
            const gp_Dir d = view_->Camera()->Direction();
            std::fprintf(stderr, "frame dir=%.3f,%.3f,%.3f\n", d.X(), d.Y(), d.Z());
        }
    } catch (const Standard_Failure& e) {
        // A degenerate camera (e.g. an invalid depth range after an extreme
        // navigation step) must not take the application down: drop pending
        // input, restore a sane camera and draw again.
        logError(QStringLiteral("Viewport recovered from a rendering error: %1").arg(QString::fromUtf8(e.what())));
        ResetViewInput();
        endTrackpadDrag();
        dropBrokenObjects();
        resetCamera();
        try {
            view_->Redraw();
        } catch (const Standard_Failure&) {
        }
    }
}

// Objects whose extent is not a finite box of a sane size (NaN, infinite, or
// far beyond any print) break the camera's depth range on every frame: they
// leave the view, and the log says which.
void Viewport::dropBrokenObjects() {
    AIS_ListOfInteractive shown;
    context_->DisplayedObjects(shown);
    for (const occ::handle<AIS_InteractiveObject>& obj : shown) {
        Bnd_Box box;
        try {
            obj->BoundingBox(box);
        } catch (const Standard_Failure&) {
            continue;
        }
        if (box.IsVoid() || box.IsOpen()) continue;
        double x0, y0, z0, x1, y1, z1;
        box.Get(x0, y0, z0, x1, y1, z1);
        constexpr double kFar = 1e7;  // mm: ten kilometres
        bool sane = true;
        for (double v : {x0, y0, z0, x1, y1, z1}) sane = sane && std::isfinite(v) && std::abs(v) < kFar;
        if (sane) continue;
        logError(QStringLiteral("Viewport hid an object with a broken extent: %1 (%2 %3 %4 .. %5 %6 %7)")
                     .arg(QString::fromUtf8(obj->DynamicType()->Name()))
                     .arg(x0).arg(y0).arg(z0).arg(x1).arg(y1).arg(z1));
        context_->Erase(obj, false);
    }
}

void Viewport::resetCamera() {
    // Back to the last camera that could be drawn; without one (or if it fails
    // too) a fresh camera: SetProj and FitAll cannot repair NaN coordinates.
    const occ::handle<Graphic3d_Camera>& cam = view_->Camera();
    if (!goodCamera_.IsNull()) {
        cam->Copy(goodCamera_);
        goodCamera_.Nullify();  // used once: if it fails again, start fresh
    } else {
        cam->SetUp(gp_Dir(0, 0, 1));
        cam->SetEyeAndCenter(gp_Pnt(100, -100, 100), gp_Pnt(0, 0, 0));
        cam->SetScale(100.0);
        cam->SetZRange(1.0, 1000.0);
        view_->SetProj(V3d_XposYnegZpos);
        view_->FitAll(0.1, false);
    }
    view_->Invalidate();
}

namespace {
bool finitePoint(const gp_Pnt& p) { return std::isfinite(p.X()) && std::isfinite(p.Y()) && std::isfinite(p.Z()); }
}  // namespace

void Viewport::guardCamera() {
    const occ::handle<Graphic3d_Camera>& cam = view_->Camera();
    // Models are in millimetres: a view from a micrometre to 10 km across is
    // plenty, beyond that OCCT's depth range degenerates and drawing fails.
    constexpr double kMin = 1e-3, kMax = 1e7;
    const double scale = cam->Scale(), dist = cam->Distance();
    const bool ok = finitePoint(cam->Eye()) && finitePoint(cam->Center()) && std::isfinite(scale) &&
                    std::isfinite(dist) && scale >= kMin && scale <= kMax && dist >= kMin && dist <= 1e9 &&
                    cam->Eye().XYZ().Modulus() < 1e9;
    if (ok) {
        if (goodCamera_.IsNull()) goodCamera_ = new Graphic3d_Camera();
        goodCamera_->Copy(cam);
    } else if (!goodCamera_.IsNull()) {
        cam->Copy(goodCamera_);  // undo the step that went too far
        AbortViewAnimation();
    }
}

bool Viewport::pickAt(const NCollection_Vec2<int>& p) {
    try {
        context_->MoveTo(p.x(), p.y(), view_, false);
        return context_->HasDetected();
    } catch (const Standard_Failure& e) {
        logError(QStringLiteral("Viewport picking failed: %1").arg(QString::fromUtf8(e.what())));
        try {
            context_->ClearDetected(false);
        } catch (const Standard_Failure&) {
        }
        resetCamera();
        requestUpdate();
        return false;
    }
}

void Viewport::resizeEvent(QResizeEvent*) {
    if (!view_) return;
    if (auto wnd = occ::handle<Aspect_NeutralWindow>::DownCast(view_->Window())) {
        // A 0x0 window gives a NaN aspect ratio, which poisons the camera.
        const double r = devicePixelRatioF();
        wnd->SetSize(std::max(1, static_cast<int>(width() * r)), std::max(1, static_cast<int>(height() * r)));
    }
    view_->MustBeResized();
    view_->Invalidate();
    update();
    renderKick();
    resizeLater();
}

// On macOS OCCT takes the drawable size from the native view, whose frame Qt
// may set only after the resize event (and after the first paint): the
// picture stayed at the old size, stretched, until the next resize.
void Viewport::resizeLater() {
    QTimer::singleShot(0, this, [this] {
        if (!view_) return;
        view_->MustBeResized();
        view_->Invalidate();
        update();
    });
}

void Viewport::requestUpdate() { update(); }
void Viewport::flushInputNow() {
    try {
        FlushViewEvents(context_, view_, true);
    } catch (const Standard_Failure& e) {
        logError(QStringLiteral("Viewport recovered from a rendering error: %1").arg(QString::fromUtf8(e.what())));
        ResetViewInput();
        resetCamera();
    }
}


void Viewport::handleViewRedraw(const occ::handle<AIS_InteractiveContext>& ctx, const occ::handle<V3d_View>& view) {
    guardCamera();            // input may have taken the camera too far
    updateNavigatorLabels();  // the camera may have moved while handling input
    updateHandleLabels();
    AIS_ViewController::handleViewRedraw(ctx, view);
    if (toAskNextFrame()) requestUpdate();  // continue animations (e.g. smooth zoom)
}

// OCCT processes picking and hover highlighting while handling view events in
// paintEvent, so every mouse event schedules a repaint.
void Viewport::mousePressEvent(QMouseEvent* e) {
    if (!view_) return;
    trace("press", e->position(), e->buttons());
    // Apply the rest of the previous drag first: a new press restarts the
    // orbit/pan state from the current camera, and moves not yet drawn would
    // otherwise be dropped (fast drags lost part of their rotation).
    flushInputNow();
    if (e->button() == Qt::LeftButton && e->buttons() == Qt::LeftButton) {
        // A press on the axis navigator never selects: it aligns or orbits.
        forgetDetection();
        navPressed_ = navigatorBallAt(e->position());
        if (navPressed_ >= 0) {
            navDragging_ = false;
            navPressPos_ = e->position();
            requestUpdate();
            return;
        }
        if (tool_ && tool_->mousePress(e->position(), e->button(), e->modifiers())) {
            requestUpdate();
            return;
        }
        const int h = handleAt(e->position());
        if (h >= 0) {
            // Pulling a drag handle changes a value, it never selects.
            double t = 0.0;
            if (dragParameter(handles_[static_cast<std::size_t>(h)].handle, e->position(), t)) startHandleDrag(h, t);
            requestUpdate();
            return;
        }
        // On a grip (the profile of an extrude, a filleted edge, ...) or on
        // empty space the press waits: moving drags the handle or draws a
        // selection box, releasing in place is an ordinary click.
        if (filter_ != SelectionFilter::None) {
            const int g = gripAt(e->position());
            const auto p = devicePos(this, e->position());
            pickAt(p);
            if (g >= 0 || !context_->HasDetected()) {
                pendingPress_.active = true;
                pendingPress_.grip = g;
                pendingPress_.pos = e->position();
                pendingPress_.mods = e->modifiers();
                pendingPress_.boxing = false;
                pendingPress_.t0 = 0.0;
                if (g >= 0 && !dragParameter(handles_[static_cast<std::size_t>(g)].handle, e->position(), pendingPress_.t0))
                    pendingPress_.grip = -1;
                return;
            }
        }
    }
    if (e->button() == Qt::RightButton) {
        rightPressed_ = true;
        rightDragged_ = false;
        rightPressPos_ = e->position().toPoint();
    }
    UpdateMouseButtons(devicePos(this, e->position()), buttonsOf(e->buttons()), modifiersOf(e->modifiers()), false);
    requestUpdate();
}

void Viewport::mouseReleaseEvent(QMouseEvent* e) {
    if (!view_) return;
    trace("release", e->position(), e->buttons());
    if (handleDrag_.active && e->button() == Qt::LeftButton) {
        handleDrag_.active = false;
        unsetCursor();
        emit handleReleased(QString::fromStdString(handleDrag_.key));
        requestUpdate();
        return;
    }
    if (pendingPress_.active && e->button() == Qt::LeftButton) {
        pendingPress_.active = false;
        if (pendingPress_.boxing) {
            // Box selection: adds to the selection with Ctrl or while a
            // command collects several items.
            NCollection_Sequence<NCollection_Vec2<int>> pts;
            pts.Append(devicePos(this, pendingPress_.pos));
            pts.Append(devicePos(this, e->position()));
            const bool add = additiveClicks_ || (pendingPress_.mods & Qt::ControlModifier);
            SelectInViewer(pts, add ? AIS_SelectionScheme_Add : AIS_SelectionScheme_Replace);
        } else {
            replayClick(pendingPress_.pos, pendingPress_.mods);
        }
        requestUpdate();
        return;
    }
    if (navPressed_ >= 0 && e->button() == Qt::LeftButton) {
        const int ball = navPressed_;
        navPressed_ = -1;
        if (navDragging_) {
            navDragging_ = false;
            UpdateMouseButtons(devicePos(this, e->position()), Aspect_VKeyMouse_NONE, Aspect_VKeyFlags_NONE, false);
        } else {
            alignToNavigatorBall(ball);
        }
        requestUpdate();
        return;
    }
    if (tool_ && e->button() == Qt::LeftButton && tool_->mouseRelease(e->position(), e->button(), e->modifiers())) {
        requestUpdate();
        return;
    }
    UpdateMouseButtons(devicePos(this, e->position()), buttonsOf(e->buttons()), modifiersOf(e->modifiers()), false);
    requestUpdate();
    if (e->button() == Qt::RightButton && rightPressed_) {
        rightPressed_ = false;
        // Only a real click opens the menu: any orbit movement cancels it.
        if (!rightDragged_ && (e->position().toPoint() - rightPressPos_).manhattanLength() < 5) {
            // A click, not an orbit: make sure the item under the cursor is
            // part of the selection the menu acts on.
            forgetDetection();
            if (navigatorBallAt(e->position()) < 0 && context_->HasDetected() &&
                !context_->DetectedOwner()->IsSelected()) {
                context_->SelectDetected(AIS_SelectionScheme_Replace);
                emit selectionChanged();
            }
            emit contextMenuRequested(e->globalPosition().toPoint());
        }
    }
}

void Viewport::mouseMoveEvent(QMouseEvent* e) {
    if (!view_) return;
    trace("move", e->position(), e->buttons());
    if (pendingPress_.active) {
        if ((e->position() - pendingPress_.pos).manhattanLength() < 5) return;
        if (pendingPress_.grip >= 0) {
            pendingPress_.active = false;
            startHandleDrag(pendingPress_.grip, pendingPress_.t0);
        } else {
            pendingPress_.boxing = true;
            UpdateRubberBand(devicePos(this, pendingPress_.pos), devicePos(this, e->position()));
            requestUpdate();
            return;
        }
    }
    if (handleDrag_.active) {
        double t = 0.0;
        if (dragParameter(handleDrag_.h, e->position(), t)) {
            double v = 0.0;
            const bool fine = e->modifiers() & Qt::ControlModifier;
            if (handleDrag_.angular) {
                // Unwrap: follow the cursor around the axis past +-180 degrees.
                double d = t - handleDrag_.prevRaw;
                while (d > 180) d -= 360;
                while (d < -180) d += 360;
                handleDrag_.acc += d;
                handleDrag_.prevRaw = t;
                v = handleDrag_.value0 + handleDrag_.acc;
                v = fine ? std::round(v * 10.0) / 10.0 : std::round(v);
            } else {
                // A drag reaches a few view widths at most: towards the horizon
                // the point on the axis runs off to thousands of metres, and a
                // model that far breaks the camera's depth range.
                const double reach = 3.0 * view_->Convert(std::max(width(), height())) * devicePixelRatioF();
                t = std::clamp(t, handleDrag_.t0 - reach, handleDrag_.t0 + reach);
                // Snap to a step that is a few pixels long at the current zoom;
                // Ctrl drags without snapping.
                v = handleDrag_.value0 + (t - handleDrag_.t0) / handleDrag_.scale;
                if (!fine) {
                    const double pixel = view_->Convert(1) * devicePixelRatioF() / handleDrag_.scale;
                    double step = std::pow(10.0, std::ceil(std::log10(std::max(pixel * 4.0, 1e-6))));
                    if (step / 5.0 >= pixel * 4.0) step /= 5.0;
                    else if (step / 2.0 >= pixel * 4.0) step /= 2.0;
                    v = std::round(v / step) * step;
                } else {
                    v = std::round(v * 100.0) / 100.0;
                }
            }
            v = std::clamp(v, handleDrag_.minValue, handleDrag_.maxValue);
            if (std::abs(v - handleDrag_.last) > 1e-9) {
                handleDrag_.last = v;
                emit handleDragged(QString::fromStdString(handleDrag_.key), v);
            }
        }
        requestUpdate();
        return;
    }
    if (navPressed_ >= 0) {
        // Dragging the navigator orbits the view, like a right-button drag.
        if (!navDragging_ && (e->position() - navPressPos_).manhattanLength() >= 5) {
            navDragging_ = true;
            UpdateMouseButtons(devicePos(this, navPressPos_), Aspect_VKeyMouse_RightButton, Aspect_VKeyFlags_NONE,
                               false);
        }
        if (navDragging_)
            UpdateMousePosition(devicePos(this, e->position()), Aspect_VKeyMouse_RightButton, Aspect_VKeyFlags_NONE,
                                false);
        requestUpdate();
        return;
    }
    if (tool_ && !(e->buttons() & (Qt::RightButton | Qt::MiddleButton)) &&
        tool_->mouseMove(e->position(), e->buttons(), e->modifiers())) {
        requestUpdate();
        return;
    }
    if (rightPressed_ && (e->position().toPoint() - rightPressPos_).manhattanLength() >= 5) rightDragged_ = true;
    UpdateMousePosition(devicePos(this, e->position()), buttonsOf(e->buttons()), modifiersOf(e->modifiers()), false);
    requestUpdate();
}

void Viewport::mouseDoubleClickEvent(QMouseEvent* e) {
    if (tool_ && e->button() == Qt::LeftButton && tool_->mouseDoubleClick(e->position())) {
        requestUpdate();
        return;
    }
    // Auto picking takes a face or an edge; a double-click takes its whole body.
    if (!tool_ && filter_ == SelectionFilter::Auto && e->button() == Qt::LeftButton && context_) {
        flushInputNow();  // the first click's pick is applied lazily: first, so it does not undo this one
        // What is under the cursor, else what the first click of the two picked.
        occ::handle<AIS_InteractiveObject> obj;
        if (context_->HasDetected()) obj = context_->DetectedInteractive();
        else if (context_->InitSelected(), context_->MoreSelected()) obj = context_->SelectedInteractive();
        auto it = std::find_if(shown_.begin(), shown_.end(), [&](const Shown& s) { return s.ais == obj; });
        if (it != shown_.end()) {
            const std::string id = it->body.id;
            setSelectionFilter(SelectionFilter::Body);
            setSelection({PickedItem{id, {}, {}}});
            emit selectionChanged();
            return;
        }
        // A helper (plane, axis, point): open it for editing.
        const auto sel = selection();
        if (sel.size() == 1 && (sel.front().kind == PickKind::Plane || sel.front().kind == PickKind::Axis ||
                                sel.front().kind == PickKind::Point)) {
            emit helperDoubleClicked(QString::fromStdString(sel.front().bodyId));
            return;
        }
    }
    QWidget::mouseDoubleClickEvent(e);
}

void Viewport::keyPressEvent(QKeyEvent* e) {
    if (tool_ && tool_->keyPress(e)) return;
    QWidget::keyPressEvent(e);
}

void Viewport::wheelEvent(QWheelEvent* e) {
    if (!view_) return;
    if (trackpadScroll(e)) return;
    const double wheel = e->angleDelta().y() / 8.0 / 15.0;
    const double delta = (invertZoom_ ? -1.0 : 1.0) * zoomSpeed_ * wheel;  // in wheel "clicks"
    UpdateMouseScroll(Aspect_ScrollDelta(devicePos(this, e->position()), delta));
    requestUpdate();
}

// A Mac trackpad sends two-finger swipes as wheel events with scroll phases
// and pinches as native gestures. Swipes orbit like a right-button drag (Shift
// pans, Cmd zooms) through a virtual cursor; a mouse wheel still zooms.
bool Viewport::trackpadScroll(QWheelEvent* e) {
#if defined(Q_OS_MACOS)
    const bool touchpad = e->phase() != Qt::NoScrollPhase ||
                          (e->pointingDevice() && e->pointingDevice()->type() == QInputDevice::DeviceType::TouchPad);
    if (!touchpad || e->pixelDelta().isNull() && e->phase() != Qt::ScrollEnd) return false;
    e->accept();
    if (e->phase() == Qt::ScrollMomentum) return true;  // no drifting after the fingers lift
    if (e->phase() == Qt::ScrollEnd) {
        endTrackpadDrag();
        return true;
    }
    if (e->buttons() != Qt::NoButton || handleDrag_.active || pendingPress_.active) return true;
    // The direction the fingers moved, whatever the "natural scrolling" setting.
    const QPointF finger = e->inverted() ? QPointF(e->pixelDelta()) : -QPointF(e->pixelDelta());
    if (e->modifiers() & Qt::ControlModifier) {  // Cmd on a Mac
        endTrackpadDrag();
        const double delta = (invertZoom_ ? -1.0 : 1.0) * zoomSpeed_ * finger.y() * 0.5;
        UpdateZoom(Aspect_ScrollDelta(devicePos(this, e->position()), delta));
        requestUpdate();
        return true;
    }
    const Aspect_VKeyFlags flags = (e->modifiers() & Qt::ShiftModifier) ? Aspect_VKeyFlags_SHIFT : Aspect_VKeyFlags_NONE;
    if (trackpad_.active && trackpad_.flags != flags) endTrackpadDrag();  // Shift pressed or released mid-swipe
    if (!trackpad_.active) {
        flushInputNow();
        trackpad_.active = true;
        trackpad_.flags = flags;
        trackpad_.pos = e->position();
        UpdateMouseButtons(devicePos(this, trackpad_.pos), Aspect_VKeyMouse_RightButton, flags, false);
    }
    trackpad_.pos += finger;
    UpdateMousePosition(devicePos(this, trackpad_.pos), Aspect_VKeyMouse_RightButton, flags, false);
    if (!trackpadEnd_) {
        trackpadEnd_ = new QTimer(this);
        trackpadEnd_->setSingleShot(true);
        connect(trackpadEnd_, &QTimer::timeout, this, [this] { endTrackpadDrag(); });
    }
    trackpadEnd_->start(250);  // in case the end of the swipe never arrives
    requestUpdate();
    return true;
#else
    (void)e;
    return false;
#endif
}

void Viewport::endTrackpadDrag() {
    if (trackpadEnd_) trackpadEnd_->stop();
    if (!trackpad_.active) return;
    trackpad_.active = false;
    UpdateMouseButtons(devicePos(this, trackpad_.pos), Aspect_VKeyMouse_NONE, trackpad_.flags, false);
    requestUpdate();
}

bool Viewport::event(QEvent* e) {
    if (e->type() == QEvent::NativeGesture && view_) {
        auto* g = static_cast<QNativeGestureEvent*>(e);
        switch (g->gestureType()) {
        case Qt::ZoomNativeGesture:  // pinch: value() is the change of magnification
            endTrackpadDrag();
            UpdateZoom(Aspect_ScrollDelta(devicePos(this, g->position()), g->value() * 100.0));
            requestUpdate();
            return true;
        case Qt::SmartZoomNativeGesture:  // two-finger double tap
            endTrackpadDrag();
            fitAll();
            return true;
        default:
            break;
        }
    }
    return QWidget::event(e);
}

void Viewport::OnSelectionChanged(const occ::handle<AIS_InteractiveContext>&, const occ::handle<V3d_View>&) {
    emit selectionChanged();
}

// AIS_ViewController skips re-detection while the cursor stays on the same
// pixel, so a click right after the pickable objects or modes changed would
// select a stale owner (e.g. a whole solid after switching to face mode).
void Viewport::forgetDetection() {
    context_->ClearDetected(false);
    ResetPreviousMoveTo();
}

void Viewport::applySelectionMode(const occ::handle<AIS_Shape>& shape) {
    const int mode = selectionModeOf(filter_);
    if (mode < 0) {
        context_->Deactivate(shape);
        return;
    }
    // Exactly one mode active at a time (deactivates the others).
    // Note: an object must be displayed with a selection mode (not -1 followed
    // by Activate), otherwise OCCT 8 never picks it.
    context_->SetSelectionModeActive(shape, mode, true, AIS_SelectionModesConcurrency_Single);
    if (filter_ == SelectionFilter::Reference || filter_ == SelectionFilter::Auto)  // edges as well as faces
        context_->SetSelectionModeActive(shape, AIS_Shape::SelectionMode(TopAbs_EDGE), true,
                                         AIS_SelectionModesConcurrency_Multiple);
}

occ::handle<AIS_Shape> Viewport::makeBodyPresentation(const TopoDS_Shape& shape, bool previewStyle) const {
    occ::handle<AIS_Shape> ais = new AIS_ColoredShape(shape);  // [U3b] face colours (applyBodyLooks)
    ais->SetColor(previewStyle ? kPreviewColor : kBodyColor);
    ais->SetMaterial(Graphic3d_NameOfMaterial_Plastified);
    // Finer tessellation than the OCCT default: curved bodies looked faceted
    // when zoomed in (0.1% of the size and 6 degrees per segment).
    ais->Attributes()->SetDeviationCoefficient(0.0005);
    ais->Attributes()->SetDeviationAngle(6.0 * M_PI / 180.0);
    ais->Attributes()->SetFaceBoundaryDraw(true);
    ais->Attributes()->SetFaceBoundaryAspect(new Prs3d_LineAspect(
        previewStyle ? rgb(0.08, 0.30, 0.60) : Quantity_Color(Quantity_NOC_GRAY25), Aspect_TOL_SOLID, 1.0));
    if (previewStyle) ais->SetTransparency(0.2);
    return ais;
}

void Viewport::setBodies(const std::vector<kernel::Body>& designBodies, const std::set<std::string>& hidden) {
    if (!view_) initViewer();
    const std::vector<kernel::Body> bodies = printPlaced(designBodies);  // the print view moves them onto the beds
    clearPreview();
    forgetDetection();
    // Reuse the presentation of a body whose shape did not change (shown or
    // hidden before): toggling visibility or recomputing other bodies does not
    // tessellate it again.
    std::map<std::string, Shown> old = std::move(erasedBodies_);
    erasedBodies_.clear();
    for (auto& s : shown_) old[s.body.id] = s;
    shown_.clear();
    const auto mode = wireframe_ ? AIS_WireFrame : AIS_Shaded;
    for (const auto& b : bodies) {
        if (b.shape.IsNull()) continue;
        occ::handle<AIS_Shape> ais;
        if (auto it = old.find(b.id); it != old.end() && it->second.body.shape.IsSame(b.shape)) {
            ais = it->second.ais;
            old.erase(it);
        }
        if (hidden.count(b.id)) {
            if (!ais.IsNull()) {
                if (context_->IsDisplayed(ais)) context_->Erase(ais, false);
                erasedBodies_[b.id] = {ais, b};
            }
            continue;
        }
        if (ais.IsNull()) ais = makeBodyPresentation(b.shape, false);
        if (context_->IsDisplayed(ais)) context_->SetDisplayMode(ais, mode, false);
        else context_->Display(ais, mode, 0, false);
        applySelectionMode(ais);
        shown_.push_back({ais, b});
    }
    for (auto& [id, s] : old) context_->Remove(s.ais, false);
    applyBodyLooks();  // [U3b] colours, textured faces, heat map
    applyPrintLook();  // print workspace tints go over the colours
    if (firstFit_ && !shown_.empty()) {
        firstFit_ = false;
        view_->FitAll(0.1, false);
    }
    if (render_.on) {
        applySurfaces();
        updateRenderFloor();
        render_.frames = 0;
        if (render_.timer && !render_.timer->isActive()) render_.timer->start();
    }
    updateEmptyHint();
    view_->Invalidate();
    update();
}

void Viewport::setPreview(const std::vector<kernel::Body>& bodies, const std::set<std::string>& hidden) {
    if (!view_) initViewer();
    clearPreview();
    auto sameShape = [](const TopoDS_Shape& a, const TopoDS_Shape& b) { return !a.IsNull() && a.IsSame(b); };
    // Ghost the displayed bodies that the command changes or consumes.
    for (auto& s : shown_) {
        const bool kept = std::any_of(bodies.begin(), bodies.end(),
                                      [&](const kernel::Body& b) { return sameShape(b.shape, s.body.shape); });
        if (kept) continue;
        context_->SetTransparency(s.ais, 0.82, false);
        ghosted_.push_back(s.ais);
    }
    // Draw what is new.
    for (const auto& b : bodies) {
        if (b.shape.IsNull() || hidden.count(b.id)) continue;
        const bool existing = std::any_of(shown_.begin(), shown_.end(),
                                          [&](const Shown& s) { return sameShape(b.shape, s.body.shape); });
        if (existing) continue;
        occ::handle<AIS_Shape> ais = makeBodyPresentation(b.shape, true);
        context_->Display(ais, wireframe_ ? AIS_WireFrame : AIS_Shaded, -1, false);  // not pickable
        preview_.push_back(ais);
    }
    updateEmptyHint();
    view_->Invalidate();
    update();
}

void Viewport::clearPreview() {
    if (!context_) return;
    for (auto& p : preview_) context_->Remove(p, false);
    for (auto& g : ghosted_) context_->UnsetTransparency(g, false);
    preview_.clear();
    ghosted_.clear();
    updateEmptyHint();
    view_->Invalidate();
    update();
}

void Viewport::setSelectionFilter(SelectionFilter filter) {
    const bool changed = filter != filter_;
    filter_ = filter;
    if (context_) {
        context_->ClearSelected(false);
        context_->SetPixelTolerance(filter == SelectionFilter::Edge ? 7 : filter == SelectionFilter::Auto ? 6 : 4);  // edges are thin targets
        applySelectionModes();
        forgetDetection();
        update();
    }
    if (changed) emit selectionFilterChanged(filter);
    emit selectionChanged();
}

std::vector<PickedItem> Viewport::selection() const {
    std::vector<PickedItem> out;
    if (!context_) return out;
    if (filter_ == SelectionFilter::Profile || filter_ == SelectionFilter::Curve || filter_ == SelectionFilter::Plane ||
        filter_ == SelectionFilter::Reference || filter_ == SelectionFilter::Auto)
        out = subSelection();
    for (context_->InitSelected(); context_->MoreSelected(); context_->NextSelected()) {
        occ::handle<AIS_InteractiveObject> obj = context_->SelectedInteractive();
        auto it = std::find_if(shown_.begin(), shown_.end(), [&](const Shown& s) { return s.ais == obj; });
        if (it == shown_.end()) continue;
        PickedItem p{it->body.id, {}, it->body.shape};
        if (filter_ != SelectionFilter::Body && context_->HasSelectedShape()) {
            p.shape = context_->SelectedShape();
            p.name = kernel::nameOf(it->body, p.shape);
            if (!p.name.empty())
                p.kind = p.shape.ShapeType() == TopAbs_EDGE ? PickKind::Edge
                         : p.shape.ShapeType() == TopAbs_FACE ? PickKind::Face
                                                              : PickKind::Body;
        }
        out.push_back(p);
    }
    return out;
}

void Viewport::setSelection(const std::vector<PickedItem>& items) {
    if (!context_) return;
    context_->ClearSelected(false);
    const int mode = selectionModeOf(filter_);
    for (const auto& item : items) {
        auto it = std::find_if(shown_.begin(), shown_.end(), [&](const Shown& s) { return s.body.id == item.bodyId; });
        if (it == shown_.end()) {
            selectSubItem(item);
            continue;
        }
        if (item.name.empty() || filter_ == SelectionFilter::Body) {
            if (!context_->IsSelected(it->ais)) context_->AddOrRemoveSelected(it->ais, false);
            continue;
        }
        const TopoDS_Shape target = kernel::findByName(it->body, item.name);
        if (target.IsNull()) continue;
        bool done = false;
        for (const auto& sel : it->ais->Selections()) {
            const int wanted = filter_ == SelectionFilter::Reference ? AIS_Shape::SelectionMode(target.ShapeType()) : mode;
            if (sel->Mode() != wanted) continue;
            for (const auto& ent : sel->Entities()) {
                auto owner = occ::handle<StdSelect_BRepOwner>::DownCast(ent->BaseSensitive()->OwnerId());
                if (owner.IsNull() || !owner->Shape().IsSame(target)) continue;
                if (!owner->IsSelected()) context_->AddOrRemoveSelected(owner, false);
                done = true;
                break;
            }
            if (done) break;
        }
    }
    context_->UpdateCurrentViewer();
    update();
    emit selectionChanged();
}

void Viewport::clearSelection() {
    if (!context_) return;
    context_->ClearSelected(false);
    update();
    emit selectionChanged();
}

gp_Dir Viewport::viewDirection() const { return view_ ? view_->Camera()->Direction() : gp_Dir(0, 0, -1); }
gp_Dir Viewport::viewUp() const { return view_ ? view_->Camera()->Up() : gp_Dir(0, 0, 1); }

Viewport::CameraState Viewport::cameraState() const {
    CameraState s;
    s.pixels = size() * devicePixelRatioF();
    if (!view_) return s;
    const occ::handle<Graphic3d_Camera>& c = view_->Camera();
    s.eye = c->Eye();
    s.center = c->Center();
    s.up = c->Up();
    s.fovYDeg = c->FOVy();
    s.orthographic = c->ProjectionType() == Graphic3d_Camera::Projection_Orthographic;
    s.viewHeight = c->ViewDimensions().Y();
    return s;
}

void Viewport::fitAll() {
    if (!view_) return;
    view_->FitAll(0.1, false);
    view_->Invalidate();
    update();
}

void Viewport::setStandardView(V3d_TypeOfOrientation orientation, bool animate) {
    if (!view_) return;
    AbortViewAnimation();
    if (!animate) {
        view_->SetProj(orientation);
        view_->FitAll(0.1, false);
        view_->Invalidate();
        update();
        return;
    }
    occ::handle<Graphic3d_Camera> start = new Graphic3d_Camera(view_->Camera());
    view_->SetProj(orientation);
    view_->FitAll(0.1, false);
    occ::handle<Graphic3d_Camera> target = new Graphic3d_Camera(view_->Camera());
    view_->Camera()->Copy(start);
    animateCameraTo(target);
}

void Viewport::animateCameraTo(const occ::handle<Graphic3d_Camera>& target) {
    const occ::handle<AIS_AnimationCamera>& anim = ViewAnimation();
    if (anim.IsNull()) {
        view_->Camera()->Copy(target);
        view_->Invalidate();
        update();
        return;
    }
    anim->SetView(view_);
    anim->SetCameraStart(new Graphic3d_Camera(view_->Camera()));
    anim->SetCameraEnd(target);
    anim->SetOwnDuration(0.3);
    anim->StartTimer(0.0, 1.0, true, false);
    view_->Invalidate();
    update();  // handleViewRedraw keeps asking for frames until it ends
}

void Viewport::setTurntableOrbit(bool turntable) {
    turntable_ = turntable;
    SetLockOrbitZUp(turntable);
    applyOrbitFeel();
}

// ----- Axis navigator -----

void Viewport::initNavigator() {
    // Overlay layers (navigator, labels) are drawn normally on top of a path
    // traced picture instead of being traced with the model.
    for (const Graphic3d_ZLayerId layer : {Graphic3d_ZLayerId_Top, Graphic3d_ZLayerId_Topmost, Graphic3d_ZLayerId_TopOSD}) {
        Graphic3d_ZLayerSettings s = viewer_->ZLayerSettings(layer);
        s.SetRaytracable(false);
        viewer_->SetZLayerSettings(layer, s);
    }
    const double r = devicePixelRatioF();  // sizes are in device pixels
    const double armLength = 30 * r, ballRadius = 8 * r;
    auto onCorner = [&](const occ::handle<AIS_InteractiveObject>& obj, Graphic3d_ZLayerId layer) {
        obj->SetTransformPersistence(new Graphic3d_TransformPers(
            // Always parallel, so the arms keep their length in a perspective view.
            static_cast<Graphic3d_TransModeFlags>(Graphic3d_TMF_TriedronPers | Graphic3d_TMF_OrthoPers),
            Aspect_TOTP_RIGHT_UPPER,
            NCollection_Vec2<int>(static_cast<int>(58 * r), static_cast<int>(58 * r))));
        obj->SetZLayer(layer);
        // Not infinite: transform-persistent objects are already left out of
        // "fit all", and infinite ones are left out of the depth range (clipped).
    };
    const struct {
        gp_Dir axis;
        Quantity_Color color;
        V3d_TypeOfOrientation orientation;
        const char* label;
    } balls[] = {
        {gp_Dir(1, 0, 0), rgb(0.86, 0.22, 0.22), V3d_Xpos, "X"},
        {gp_Dir(0, 1, 0), rgb(0.22, 0.66, 0.28), V3d_Ypos, "Y"},
        {gp_Dir(0, 0, 1), rgb(0.20, 0.45, 0.92), V3d_Zpos, "Z"},
        {gp_Dir(-1, 0, 0), rgb(0.93, 0.62, 0.62), V3d_Xneg, nullptr},
        {gp_Dir(0, -1, 0), rgb(0.62, 0.84, 0.64), V3d_Yneg, nullptr},
        {gp_Dir(0, 0, -1), rgb(0.62, 0.74, 0.95), V3d_Zneg, nullptr},
    };
    for (const auto& b : balls) {
        const gp_Pnt centre = gp_Pnt(0, 0, 0).Translated(gp_Vec(b.axis) * armLength);
        const TopoDS_Shape sphere = BRepPrimAPI_MakeSphere(centre, b.label ? ballRadius : ballRadius * 0.75).Shape();
        BRepMesh_IncrementalMesh(sphere, ballRadius * 0.02, false, 0.2);
        occ::handle<AIS_Shape> ball = new AIS_Shape(sphere);
        ball->Attributes()->SetFaceBoundaryDraw(false);
        ball->Attributes()->SetAutoTriangulation(false);
        ball->SetColor(b.color);
        // Flat colour: lit spheres this small wash out to the background.
        ball->Attributes()->SetupOwnShadingAspect();
        ball->Attributes()->ShadingAspect()->SetColor(b.color);
        ball->Attributes()->ShadingAspect()->Aspect()->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit);
        onCorner(ball, Graphic3d_ZLayerId_Topmost);
        context_->Display(ball, AIS_Shaded, 0, false);  // pickable
        navBalls_.push_back({ball, b.axis, b.orientation});

        if (!b.label) continue;
        // A thin flat-coloured rod rather than a wide line: an OpenGL core
        // profile (macOS) draws lines one pixel wide only.
        const TopoDS_Shape armShape =
            BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(0, 0, 0), b.axis), 1.5 * r, armLength - ballRadius).Shape();
        BRepMesh_IncrementalMesh(armShape, r * 0.05, false, 0.3);
        occ::handle<AIS_Shape> arm = new AIS_Shape(armShape);
        arm->Attributes()->SetFaceBoundaryDraw(false);
        arm->Attributes()->SetAutoTriangulation(false);
        arm->SetColor(b.color);
        arm->Attributes()->SetupOwnShadingAspect();
        arm->Attributes()->ShadingAspect()->SetColor(b.color);
        arm->Attributes()->ShadingAspect()->Aspect()->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit);
        onCorner(arm, Graphic3d_ZLayerId_Topmost);
        context_->Display(arm, AIS_Shaded, -1, false);
        navDecor_.push_back(arm);

        // Labels are screen-space text: OCCT does not draw text with the
        // corner transform, so updateNavigatorLabels() moves them with the camera.
        occ::handle<AIS_TextLabel> text = new AIS_TextLabel();
        text->SetText(b.label);
        text->SetColor(Quantity_NOC_WHITE);
        text->SetHeight(11 * r);
        text->SetFont("Segoe UI");
        text->SetFontAspect(Font_FA_Bold);
        text->SetHJustification(Graphic3d_HTA_CENTER);
        text->SetVJustification(Graphic3d_VTA_CENTER);
        text->SetZLayer(Graphic3d_ZLayerId_TopOSD);
        text->SetInfiniteState(true);
        navLabels_.push_back({text, b.axis});
    }
    updateNavigatorLabels(true);
    for (auto& l : navLabels_) {
        context_->Display(l.ais, 0, -1, false);
        // Above the balls: in render mode they share the screen overlay layer.
        context_->SetDisplayPriority(l.ais, Graphic3d_DisplayPriority_Topmost);
    }
}

void Viewport::updateNavigatorLabels(bool force) {
    if (navLabels_.empty()) return;
    const gp_Dir dir = view_->Camera()->Direction(), up = view_->Camera()->Up();
    if (!force && dir.IsEqual(navLabelDir_, 1e-9) && up.IsEqual(navLabelUp_, 1e-9)) return;
    navLabelDir_ = dir;
    navLabelUp_ = up;
    const gp_Dir right = dir.Crossed(up);
    const double r = devicePixelRatioF();
    for (auto& l : navLabels_) {
        // Same place as the ball: 58 px from the corner plus the projected arm.
        const int ox = static_cast<int>(std::lround((58.0 - 30.0 * l.axis.Dot(right)) * r));
        const int oy = static_cast<int>(std::lround((58.0 - 30.0 * l.axis.Dot(up)) * r));
        l.ais->SetTransformPersistence(
            new Graphic3d_TransformPers(Graphic3d_TMF_2d, Aspect_TOTP_RIGHT_UPPER, NCollection_Vec2<int>(ox, oy)));
    }
}

int Viewport::navigatorBallAt(const QPointF& pos) {
    const auto p = devicePos(this, pos);
    pickAt(p);
    if (!context_->HasDetected()) return -1;
    const occ::handle<AIS_InteractiveObject> obj = context_->DetectedInteractive();
    for (int i = 0; i < static_cast<int>(navBalls_.size()); ++i)
        if (navBalls_[static_cast<std::size_t>(i)].ais == obj) return i;
    return -1;
}

QPointF Viewport::navigatorBallPos(const gp_Dir& axis) const {
    // The navigator origin sits 58 px from the top-right corner; its arms are
    // 30 px long and drawn with the camera rotation only.
    const gp_Dir dir = viewDirection(), up = viewUp();
    const gp_Dir right = dir.Crossed(up);
    const QPointF origin(width() - 58.0, 58.0);
    return origin + QPointF(axis.Dot(right), -axis.Dot(up)) * 30.0;
}

bool Viewport::isAnimating() {
    return !ViewAnimation().IsNull() && !ViewAnimation()->IsStopped();
}

void Viewport::alignToNavigatorBall(int index) {
    const NavBall& ball = navBalls_[static_cast<std::size_t>(index)];
    // Looking from +X means the camera looks along -X. Clicking the ball of the
    // side already in front turns the model around to show the opposite side.
    V3d_TypeOfOrientation orientation = ball.orientation;
    if (view_->Camera()->Direction().Angle(ball.axis.Reversed()) < 0.02) {
        for (const auto& other : navBalls_)
            if (other.axis.IsOpposite(ball.axis, 1e-6)) orientation = other.orientation;
    }
    AbortViewAnimation();
    occ::handle<Graphic3d_Camera> start = new Graphic3d_Camera(view_->Camera());
    view_->SetProj(orientation);  // keeps the target point and distance
    occ::handle<Graphic3d_Camera> target = new Graphic3d_Camera(view_->Camera());
    view_->Camera()->Copy(start);
    animateCameraTo(target);
}

void Viewport::setWireframe(bool wireframe) {
    wireframe_ = wireframe;
    if (!context_) return;
    for (auto& s : shown_) context_->SetDisplayMode(s.ais, wireframe ? AIS_WireFrame : AIS_Shaded, false);
    for (auto& p : preview_) context_->SetDisplayMode(p, wireframe ? AIS_WireFrame : AIS_Shaded, false);
    update();
}

// ---------------------------------------------------------------------------
// Drag handles

namespace {

// Arrow along `dir` from the origin, in pixels (drawn zoom-persistent).
TopoDS_Shape makeArrowShape(const gp_Dir& dir, double scale) {
    const gp_Pnt o(0, 0, 0);
    const double shaftLength = 34 * scale, coneLength = 18 * scale;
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
            old->arrow.Nullify();
            old->label.Nullify();
        } else {
            hv.arrow = new AIS_Shape(makeArrowShape(h.direction, r));
            hv.arrow->Attributes()->SetFaceBoundaryDraw(false);
            hv.arrow->Attributes()->SetAutoTriangulation(false);
            hv.arrow->Attributes()->SetupOwnShadingAspect();
            hv.arrow->Attributes()->ShadingAspect()->SetColor(handleColor(h.direction));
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
    }
    handles_ = std::move(next);
    for (auto& hv : handles_) {
        placeHandle(hv);
        if (!context_->IsDisplayed(hv.arrow)) context_->Display(hv.arrow, AIS_Shaded, 0, false);  // pickable
        if (!context_->IsDisplayed(hv.label)) context_->Display(hv.label, 0, -1, false);
        else context_->Redisplay(hv.label, false);
    }
    forgetDetection();
    update();
}

void Viewport::clearHandles() {
    if (handles_.empty()) return;
    handleDrag_.active = false;
    for (auto& hv : handles_) {
        context_->Remove(hv.arrow, false);
        context_->Remove(hv.label, false);
    }
    handles_.clear();
    forgetDetection();
    update();
}

void Viewport::placeHandle(HandleView& hv) {
    hv.arrow->SetTransformPersistence(new Graphic3d_TransformPers(Graphic3d_TMF_ZoomPers, hv.handle.origin));
    hv.label->SetText(TCollection_ExtendedString(
        (" " + QString::number(hv.handle.value, 'g', 6) + (hv.handle.angular ? QString::fromUtf8("° ") : QString(" mm "))).toUtf8().constData(), true));
    // The label sits past the arrow tip: 64 px along the arrow at this zoom.
    const double pixel = view_->Convert(1);
    hv.label->SetPosition(hv.handle.origin.Translated(gp_Vec(hv.handle.direction) * (64.0 * devicePixelRatioF() * pixel)));
    handleLabelScale_ = view_->Camera()->Scale();
}

void Viewport::updateHandleLabels(bool force) {
    if (handles_.empty()) return;
    if (!force && std::abs(view_->Camera()->Scale() - handleLabelScale_) <= 1e-9 * handleLabelScale_) return;
    for (auto& hv : handles_) {
        placeHandle(hv);
        context_->Redisplay(hv.label, false);
    }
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

void Viewport::startHandleDrag(int index, double t0) {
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
    handleDrag_.acc = 0.0;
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
    bool any = false;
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

void Viewport::replayClick(const QPointF& pos, Qt::KeyboardModifiers mods) {
    const auto p = devicePos(this, pos);
    UpdateMouseButtons(p, Aspect_VKeyMouse_LeftButton, modifiersOf(mods), false);
    UpdateMouseButtons(p, Aspect_VKeyMouse_NONE, modifiersOf(mods), false);
}

void Viewport::applyClickScheme() {
    auto& s = ChangeMouseSelectionSchemes();
    s.Clear();
    s.Bind(Aspect_VKeyMouse_LeftButton, additiveClicks_ ? AIS_SelectionScheme_XOR : AIS_SelectionScheme_Replace);
    s.Bind(unsigned(Aspect_VKeyMouse_LeftButton) | unsigned(Aspect_VKeyFlags_CTRL), AIS_SelectionScheme_XOR);
    s.Bind(unsigned(Aspect_VKeyMouse_LeftButton) | unsigned(Aspect_VKeyFlags_SHIFT), AIS_SelectionScheme_Add);
}

void Viewport::setAdditiveClicks(bool on) {
    additiveClicks_ = on;
    applyClickScheme();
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
        const QPointF a = project(hv.handle.origin);
        const QPointF b = project(hv.handle.origin.Translated(gp_Vec(hv.handle.direction) * view_->Convert(20)));
        const QPointF d = b - a;
        const double len = std::hypot(d.x(), d.y());
        if (len < 1e-6) return false;
        direction = d / len;
        grab = a + direction * 24.0;  // on the shaft
        return true;
    }
    return false;
}

}  // namespace modeler::app

namespace modeler::app {

void Viewport::setCaption(const QString& text) {
    if (!context_) return;
    if (text.isEmpty()) {
        if (caption_ && context_->IsDisplayed(caption_)) context_->Remove(caption_, false);
        update();
        return;
    }
    if (!caption_) {
        const double r = devicePixelRatioF();
        caption_ = new AIS_TextLabel();
        caption_->SetColor(rgb(1.0, 1.0, 1.0));
        caption_->SetDisplayType(Aspect_TODT_SUBTITLE);
        caption_->SetColorSubTitle(rgb(0.10, 0.33, 0.62));
        caption_->SetHeight(17 * r);
        caption_->SetFont("Segoe UI");
        caption_->SetHJustification(Graphic3d_HTA_LEFT);
        caption_->SetVJustification(Graphic3d_VTA_TOP);
        caption_->SetTransformPersistence(new Graphic3d_TransformPers(
            Graphic3d_TMF_2d, Aspect_TOTP_LEFT_UPPER,
            NCollection_Vec2<int>(static_cast<int>(14 * r), static_cast<int>(14 * r))));
        caption_->SetZLayer(Graphic3d_ZLayerId_TopOSD);
        caption_->SetInfiniteState(true);
    }
    caption_->SetText(TCollection_ExtendedString((" " + text + " ").toUtf8().constData(), true));
    if (context_->IsDisplayed(caption_)) context_->Redisplay(caption_, false);
    else context_->Display(caption_, 0, -1, false);
    update();
}


void Viewport::setGridLegend(const QString& text, double cellPixels) {
    if (!context_) return;
    for (auto& o : gridLegend_)
        if (context_->IsDisplayed(o)) context_->Remove(o, false);
    gridLegend_.clear();
    if (text.isEmpty() || cellPixels <= 0) {
        update();
        return;
    }
    // Bottom left: a bar one grid cell long, with end ticks, and what it measures.
    const double r = devicePixelRatioF();
    const double len = cellPixels * r, tick = 5 * r;
    const int ox = static_cast<int>(16 * r), oy = static_cast<int>(22 * r);
    auto pers = [&](int x) {
        return new Graphic3d_TransformPers(Graphic3d_TMF_2d, Aspect_TOTP_LEFT_LOWER, NCollection_Vec2<int>(x, oy));
    };
    BRep_Builder bb;
    TopoDS_Compound bar;
    bb.MakeCompound(bar);
    bb.Add(bar, BRepBuilderAPI_MakeEdge(gp_Pnt(0, 0, 0), gp_Pnt(len, 0, 0)).Edge());
    bb.Add(bar, BRepBuilderAPI_MakeEdge(gp_Pnt(0, -tick, 0), gp_Pnt(0, tick, 0)).Edge());
    bb.Add(bar, BRepBuilderAPI_MakeEdge(gp_Pnt(len, -tick, 0), gp_Pnt(len, tick, 0)).Edge());
    occ::handle<AIS_Shape> barObj = new AIS_Shape(bar);
    barObj->SetColor(theme::isDark() ? rgb(0.70, 0.75, 0.82) : rgb(0.25, 0.32, 0.42));
    barObj->SetWidth(2.0);
    barObj->SetTransformPersistence(pers(ox));
    barObj->SetZLayer(Graphic3d_ZLayerId_TopOSD);
    barObj->SetInfiniteState(true);
    occ::handle<AIS_TextLabel> label = new AIS_TextLabel();
    label->SetText(TCollection_ExtendedString(text.toUtf8().constData(), true));
    label->SetColor(theme::isDark() ? rgb(0.70, 0.75, 0.82) : rgb(0.25, 0.32, 0.42));
    label->SetHeight(13 * r);
    label->SetFont("Segoe UI");
    label->SetHJustification(Graphic3d_HTA_LEFT);
    label->SetVJustification(Graphic3d_VTA_CENTER);
    label->SetTransformPersistence(pers(ox + static_cast<int>(len + 10 * r)));
    label->SetZLayer(Graphic3d_ZLayerId_TopOSD);
    label->SetInfiniteState(true);
    for (const occ::handle<AIS_InteractiveObject>& o : {occ::handle<AIS_InteractiveObject>(barObj), occ::handle<AIS_InteractiveObject>(label)}) {
        context_->Display(o, 0, -1, false);
        context_->Deactivate(o);  // never picked
        gridLegend_.push_back(o);
    }
    update();
}

}  // namespace modeler::app

namespace modeler::app {

QImage Viewport::snapshot(int width, int height) {
    if (view_.IsNull() || width <= 0 || height <= 0) return {};
    // The model alone, fitted: the ground grid, origin axes and on-screen helpers
    // (navigator, labels: the layers above Default) stay out, the camera is restored.
    occ::handle<Graphic3d_Camera> saved = new Graphic3d_Camera();
    saved->Copy(view_->Camera());
    viewer_->DeactivateGrid();
    for (auto& a : scenery_) context_->Erase(a, false);
    const double aspect = view_->Camera()->Aspect();
    view_->Camera()->SetAspect(double(width) / height);
    view_->FitAll(0.06, false);
    view_->Camera()->SetAspect(aspect);
    Image_PixMap pix;
    V3d_ImageDumpOptions opt;
    opt.Width = width;
    opt.Height = height;
    opt.BufferType = Graphic3d_BT_RGB;
    opt.ToAdjustAspect = true;
    opt.TargetZLayerId = Graphic3d_ZLayerId_Default;
    const bool ok = view_->ToPixMap(pix, opt) && !pix.IsEmpty();
    view_->Camera()->Copy(saved);
    applyGrid();  // puts the grid and the scenery back as they were
    if (!ok) return {};
    QImage img(int(pix.SizeX()), int(pix.SizeY()), QImage::Format_RGB888);
    const std::size_t rowBytes = std::min<std::size_t>(pix.SizeRowBytes(), std::size_t(img.bytesPerLine()));
    for (int y = 0; y < img.height(); ++y) std::memcpy(img.scanLine(y), pix.Row(std::size_t(y)), rowBytes);
    if (pix.Format() == Image_Format_BGR) img = img.rgbSwapped();
    return img;
}

}  // namespace modeler::app

namespace modeler::app {

// The view exactly as the user sees it (camera, grid, selection highlight).
QImage Viewport::viewImage(int width, int height) {
    if (view_.IsNull() || width <= 0 || height <= 0) return {};
    Image_PixMap pix;
    V3d_ImageDumpOptions opt;
    opt.Width = width;
    opt.Height = height;
    opt.BufferType = Graphic3d_BT_RGB;
    opt.ToAdjustAspect = true;
    if (!view_->ToPixMap(pix, opt) || pix.IsEmpty()) return {};
    QImage img(int(pix.SizeX()), int(pix.SizeY()), QImage::Format_RGB888);
    const std::size_t rowBytes = std::min<std::size_t>(pix.SizeRowBytes(), std::size_t(img.bytesPerLine()));
    for (int y = 0; y < img.height(); ++y) std::memcpy(img.scanLine(y), pix.Row(std::size_t(y)), rowBytes);
    if (pix.Format() == Image_Format_BGR) img = img.rgbSwapped();
    return img;
}

}  // namespace modeler::app

namespace modeler::app {

// Model background: a soft vertical gradient; flat while a sketch is edited, so
// every grid cell looks alike. Dark variants for the dark theme.
void Viewport::applyBackground() {
    if (view_.IsNull()) return;
    const bool dark = theme::isDark();
    if (groundSuppressed_) {
        const Quantity_Color flat = dark ? rgb(0.15, 0.16, 0.19) : rgb(0.95, 0.96, 0.98);
        view_->SetBgGradientColors(flat, flat, Aspect_GradientFillMethod_Vertical);
    } else if (dark) {
        view_->SetBgGradientColors(rgb(0.11, 0.12, 0.15), rgb(0.23, 0.25, 0.29), Aspect_GradientFillMethod_Vertical);
    } else {
        view_->SetBgGradientColors(rgb(0.80, 0.85, 0.91), rgb(0.97, 0.98, 0.99), Aspect_GradientFillMethod_Vertical);
    }
}

void Viewport::applyGridColors() {
    if (viewer_.IsNull() || viewer_->Grid().IsNull()) return;
    if (theme::isDark()) viewer_->Grid()->SetColors(rgb(0.27, 0.29, 0.33), rgb(0.38, 0.41, 0.46));
    else viewer_->Grid()->SetColors(rgb(0.78, 0.82, 0.87), rgb(0.62, 0.67, 0.74));
}

void Viewport::applyTheme() {
    if (render_.on) return;  // the render backdrop has its own colours; restored on leaving
    applyBackground();
    applyGridColors();
    if (!view_.IsNull()) view_->Redraw();
    update();
}

}  // namespace modeler::app
