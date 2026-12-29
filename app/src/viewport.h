// 3D viewport: an OpenCascade V3d view rendered into a native Qt widget.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/kernel/kernel.h"

#include <AIS_InteractiveContext.hxx>
#include <AIS_Shape.hxx>
#include <AIS_TextLabel.hxx>
#include <AIS_ViewController.hxx>
#include <Graphic3d_CLight.hxx>
#include <Graphic3d_ClipPlane.hxx>
#include <V3d_View.hxx>

#include <QElapsedTimer>
#include <QImage>
#include <QWidget>

class QTimer;
class IntCurvesFace_ShapeIntersector;
class gp_Lin;

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace modeler::app {

// What a click picks. Profile: closed regions of sketches; Curve: sketch curves
// and body edges; Plane: origin planes, construction planes and flat faces;
// Reference: faces and edges of bodies, sketch curves, construction axes,
// points and planes (axes, "up to" targets, points).
// Auto (the default when no command runs): whatever is under the cursor:
// a face or an edge of a body, a sketch region or curve, a construction
// plane, axis or point. Commands read the kind of each picked item.
// None: nothing (while a sketch is edited).
enum class SelectionFilter { Auto, Body, Face, Edge, Profile, Curve, Plane, Reference, None };

// Takes over left-button input while active (the sketch editor). Each handler
// returns true when it consumed the event; right and middle buttons keep
// navigating the view.
class ViewportTool {
public:
    virtual ~ViewportTool() = default;
    virtual bool mousePress(const QPointF& pos, Qt::MouseButton button, Qt::KeyboardModifiers mods) = 0;
    virtual bool mouseMove(const QPointF& pos, Qt::MouseButtons buttons, Qt::KeyboardModifiers mods) = 0;
    virtual bool mouseRelease(const QPointF& pos, Qt::MouseButton button, Qt::KeyboardModifiers mods) = 0;
    virtual bool mouseDoubleClick(const QPointF& pos) { (void)pos; return false; }
    virtual bool keyPress(QKeyEvent* e) { (void)e; return false; }
};

// A sketch as the viewport shows it.
struct SketchDisplay {
    std::string id;
    kernel::Body profiles;  // id = sketch id, shape = compound of profile faces, faceNames = profile keys
    TopoDS_Shape curves, construction;
    std::map<std::string, TopoDS_Shape> curveEdges;  // curve id -> edge
};

struct PlaneDisplay {
    std::string id;
    kernel::Frame frame;
    double size = 60;  // mm, edge length of the square drawn
};

struct AxisDisplay {
    std::string id;
    gp_Pnt origin;
    gp_Dir direction;
    double length = 100;  // mm, drawn centred on the projection of the model centre
};

struct PointDisplay {
    std::string id;
    gp_Pnt position;
};

enum class PickKind { Body, Face, Edge, Profile, Curve, Plane, Axis, Point };

struct PickedItem {
    std::string bodyId;
    std::string name;    // face/edge stable name; empty when a whole body is picked
    TopoDS_Shape shape;  // the picked face, edge or body shape
    PickKind kind = PickKind::Body;  // what was picked (filled in by Viewport::selection)
};

// How the result of a running command is drawn (Viewport::setPreview).
struct PreviewLook {
    std::string featureId;        // the command's feature: faces named after it are new
    bool parts = false;           // the command divides something: a colour for each part
    bool seeThrough = false;      // the change is inside (a closed hollow)
    bool merges = false;          // bodies that disappear become part of the result
    std::set<std::string> faces;  // "<body>|<face>" the command works on
};

class Viewport : public QWidget, protected AIS_ViewController {
    Q_OBJECT
public:
    explicit Viewport(QWidget* parent = nullptr);
    ~Viewport() override;

    // Replaces displayed geometry. Bodies whose ids are in `hidden` are not shown.
    void setBodies(const std::vector<kernel::Body>& bodies, const std::set<std::string>& hidden);

    // Shows the result of a command before it is applied (viewport_preview.cpp):
    // the bodies as they will be, in their own colours; new faces and new or
    // moved bodies in the accent colour; material that goes away in translucent
    // red. Preview bodies are not pickable: the bodies of the design stay below
    // them, unseen, and can still be selected.
    void setPreview(const std::vector<kernel::Body>& bodies, const std::set<std::string>& hidden, const PreviewLook& look);
    void clearPreview();
    bool handleShown(const std::string& key) const;  // for the self-test
    // While bodies are pulled: shifts the preview, and the sketches that go with
    // it, without making anything anew. `sketches` is where they are in all.
    void movePreview(const gp_Trsf& shift);
    void moveSketches(const std::vector<std::string>& ids, const gp_Trsf& t);
    // For the self-test: result bodies drawn, faces marked as new, red shown.
    std::size_t previewBodies() const { return preview_.size() - (previewGone_ ? 1 : 0); }
    std::size_t previewNewFaces() const { return previewNewFaces_; }
    bool previewShowsRemoved() const { return previewGone_; }
    // One line at the top of the view: what the running command waits for, or
    // why it cannot be done. Empty takes it away.
    void setPrompt(const QString& text, bool isError = false);
    QString prompt() const { return promptText_; }
    bool hasPreview() const { return !preview_.empty() || !ghosted_.empty(); }

    // Drag handles: arrows the user pulls to change a length of the command
    // being edited (e.g. the width of a box). `origin` is where the arrow
    // starts (on the face that moves) and `direction` the way the value grows.
    struct DragHandle {
        std::string key;  // parameter name, reported back by handleDragged
        gp_Pnt origin;
        gp_Dir direction;
        double value = 0.0;  // current value, shown next to the arrow
        double minValue = 0.01;
        double maxValue = 1e9;
        // Millimetres the arrow travels per unit of value (e.g. 0.5 for a
        // diameter measured from the centre).
        double scale = 1.0;
        // Angular handles turn around `axis` through `center`, starting from
        // `zeroDir` (value 0); the value is in degrees and the arrow sits at
        // `radius` from the axis.
        bool angular = false;
        gp_Pnt center;
        gp_Dir axis;
        gp_Dir zeroDir;
        double radius = 10.0;
        bool path = true;  // draw the circle the arrow turns along
        // Moves in the plane of `direction` and `vDirection`, reported by
        // handleMoved: `value` and `vValue` are the coordinates along them.
        bool planar = false;
        gp_Dir vDirection;
        double vValue = 0.0;
        // One of the arrows, squares and arcs around bodies being moved. An arc
        // stands in the direction `zeroDir`, close to the centre.
        bool gizmo = false;
        bool pullsBodies = false;  // planar: the previewed bodies themselves can be pulled
        // Items (owner, sub-shape name as PickedItem gives them) that can be
        // dragged instead of the arrow: the profile of an extrude, the edges
        // of a fillet, ... A click on them without dragging still selects.
        std::vector<std::pair<std::string, std::string>> grips;
    };
    void setHandles(const std::vector<DragHandle>& handles);
    std::size_t handleCount() const { return handles_.size(); }
    // How many objects an overlay group shows (0 when it is not shown).
    std::size_t overlaySize(const std::string& group) const {
        auto it = overlays_.find(group);
        return it == overlays_.end() ? 0 : it->second.size();
    }
    void clearHandles();
    bool isDraggingHandle() const { return handleDrag_.active; }
    // Widget position of a handle's arrow and the screen direction it points
    // to (unit vector); false when there is no such handle.
    bool handleScreenAxis(const std::string& key, QPointF& grab, QPointF& direction) const;

    // Plain clicks add or remove items instead of replacing the selection
    // (while a command collects several items). Ctrl+click always toggles.
    void setAdditiveClicks(bool on);
    // ----- [U1 interface] (public; switch access inside and end with public:) -----
    // Section at a plane (the sketch being edited): the model is cut there and
    // the side the plane's normal points to (towards the camera of a sketch)
    // is taken away, so what lies behind the plane can be seen. Null: off.
    // Independent of the axis section of setSection().
    void setSectionPlane(const kernel::Frame* frame);
    bool sectionPlaneOn() const { return !planeClip_.IsNull(); }

private:
    occ::handle<Graphic3d_ClipPlane> planeClip_;

public:
    // ----- end [U1] -----
    void setSelectionFilter(SelectionFilter filter);
    SelectionFilter selectionFilter() const { return filter_; }
    std::vector<PickedItem> selection() const;
    // Replaces the selection (items whose body or name is not shown are skipped).
    void setSelection(const std::vector<PickedItem>& items);
    // Shows and selects one origin plane ("XY", "XZ", "YZ") by itself; it goes
    // away again once something else is selected.
    void focusOriginPlane(const std::string& id);
    std::size_t originPlaneCount() const { return originPlanes_.size(); }
    void clearSelection();

    // Text shown in the middle of an empty scene.
    void setEmptyHint(const QString& text);
    // Caption in the top-left corner of the view (demos, tutorials); empty hides it.
    void setCaption(const QString& text);
    // Sketch grid scale, bottom left: a bar one cell long (in logical pixels) and its text; empty text hides it.
    void setGridLegend(const QString& text, double cellPixels);

    // Direction the camera looks along, and its up direction (world space).
    gp_Dir viewDirection() const;
    gp_Dir viewUp() const;

    void fitAll();
    // Where the camera is, for drawing the same view elsewhere (rendering).
    struct CameraState {
        gp_Pnt eye, center;
        gp_Dir up;
        double fovYDeg = 30;
        bool orthographic = false;
        double viewHeight = 100;  // mm, orthographic views
        QSize pixels;             // the size of the view on screen
    };
    CameraState cameraState() const;

    // ----- Render mode (viewport_render.cpp) -----
    // A photo-like look in the view itself: path tracing on the graphics card,
    // refined pass by pass while the view stays still; orbiting stays live.
    struct SurfaceLook {
        float color[3] = {0.8f, 0.8f, 0.8f};  // linear RGB
        float metallic = 0, roughness = 0.4f, transmission = 0, clearcoat = 0;
        // Takes the model's colours (setBodyLooks) where the body or a face has
        // one; metals do not. `color` is for bodies without a colour.
        bool tintable = false;
    };
    // Where the model stands in a demo scene (render_scenes.h), or on the
    // studio floor with RenderLook::placed: the side that goes down onto the
    // table (wall scenes: against the wall), a turn about the vertical (wall:
    // about the wall's normal) and a shift over the table or up the wall.
    struct ScenePlacement {
        bool hasSide = false;           // false: chosen from the model (its largest flat side)
        double side[3] = {0, 0, -1};    // outward direction of that side, design coordinates
        double turn = 0;                // degrees
        double shiftX = 0, shiftY = 0;  // mm: across and into the table, or across and up the wall
    };
    struct RenderLook {
        QString environment = QStringLiteral("studio");  // studio, soft, contrast, sunset
        double lightTurn = 0;  // degrees around the vertical
        double exposure = 0;   // stops
        bool floor = true;
        int maxFrames = 1024;
        QString scene;            // empty: the studio; else a scene id (render_scenes.h)
        bool references = true;   // size references in the scene
        bool placed = false;      // studio: the model stands on its placement side too
        bool overhangs = false;   // marks in red what would need support when printed this way up
        bool edges = false;       // render sets: thin dark outlines on the studio views
        double overhangAngle = 45;  // degrees from vertical
        ScenePlacement placement;
    };
    void setRenderMode(bool on);
    // Camera shots for publication pictures; aspect 0 uses the view's.
    // `turn` orbits the shot about the vertical through the model (turntable).
    // Low: just above the floor, so the undersides (overhangs) show.
    enum class RenderShot { Scene, Iso, Front, Top, Back, Low };
    void aimRenderCamera(RenderShot shot, double aspect = 0, double turn = 0);
    // The model's transform from design to view coordinates while rendering
    // (identity in the plain studio) and its bounding box there (x0 y0 z0 x1 y1 z1).
    gp_Trsf renderPlacement() const { return render_.placement; }
    std::array<double, 6> renderModelBox() const { return render_.box; }
    // The next click on a flat face of the model makes it the side that goes
    // down onto the table (or against the wall). Esc or a click elsewhere cancels.
    void startScenePick(bool on = true);
    bool scenePicking() const { return render_.picking; }
    // The flat face under a view position becomes the placement side; false when there is none.
    bool pickSceneSide(const QPointF& pos);
    // The placement changed with the mouse (side picked, dragged, turned); finished on release.
    std::function<void(const ScenePlacement&, bool finished)> scenePlacementEdited;
    std::size_t renderSceneObjects() const { return render_.scene.size(); }
    // A copy of the camera, and putting one back (publication pictures restore the view).
    occ::handle<Graphic3d_Camera> cameraCopy() const { return new Graphic3d_Camera(view_->Camera()); }
    // `aimed` (from aimedCamera()) puts back what counts as the automatic framing,
    // so leaving the render mode afterwards still knows whether the user orbited.
    void restoreCamera(const occ::handle<Graphic3d_Camera>& camera, const occ::handle<Graphic3d_Camera>& aimed = {});
    occ::handle<Graphic3d_Camera> aimedCamera() const { return render_.aimedCamera; }
    // Thin outlines and sharp edges of the placed model as seen by the camera, in
    // pixels of a picture of `size` (studio views with edge lines).
    std::vector<QPolygonF> renderEdgeLines(const QSize& size) const;
    // ----- [U3b analyzer, textures, colours] (public; end with public:) -----
    // How a body looks besides its shape (viewport_overlays.cpp): its colour,
    // colours of single faces, and faces hidden because a decoration draws
    // them instead (the textured preview). Kept across setBodies().
    struct BodyLook {
        bool hasColor = false;
        Quantity_Color color;
        std::map<std::string, Quantity_Color> faceColors;
        std::set<std::string> hiddenFaces;
    };
    void setBodyLooks(std::map<std::string, BodyLook> looks);
    // Display-only objects that belong to bodies (heat map, textured
    // surfaces): shown while their body is shown. Replaces the layer.
    void setBodyDecorations(const std::string& layer,
                            std::map<std::string, std::vector<occ::handle<AIS_InteractiveObject>>> objects);
    std::size_t bodyDecorationCount(const std::string& layer) const;  // objects on screen now
    // True when every shown decoration of `layer` sits where its body is drawn.
    bool decorationsPlaced(const std::string& layer) const;
    // How many shown decorations of `layer` wear their body's render material.
    std::size_t decorationsWithMaterial(const std::string& layer) const;
    // The body face under a point of the view, whatever the selection filter.
    bool faceAt(const QPointF& pos, PickedItem& out);
    // Moves the camera so that `p` is in the middle of the view.
    void centerOn(const gp_Pnt& p, bool animate);

private:
    void applyBodyLooks();
    // Where a body's decorations go: its print placement and drag offset (identity in the design view).
    gp_Trsf decorationTransform(const std::string& bodyId) const;
    void placeDecorations(const std::string& bodyId);
    std::map<std::string, BodyLook> looks_;
    std::map<std::string, std::string> appliedLooks_;  // body id -> what is applied to its presentation
    std::map<std::string, std::map<std::string, std::vector<occ::handle<AIS_InteractiveObject>>>> decorations_;
    std::map<std::string, std::vector<occ::handle<AIS_InteractiveObject>>> decorationsShown_;  // per layer

public:
    // ----- end [U3b] -----
    bool renderMode() const { return render_.on; }
    // Background, grid and overlay colours for the current light or dark theme.
    void applyTheme();
    void setRenderLook(const RenderLook& look);
    const RenderLook& renderLook() const { return render_.look; }
    // Materials by body id; bodies not listed get the default plastic. The
    // colours are the model's.
    void setSurfaceLooks(const std::map<std::string, SurfaceLook>& looks);
    // What a body, or one of its faces, wears in a render: its material in the model's colour.
    SurfaceLook renderSurface(const std::string& bodyId, const std::string& face = {}) const;
    int renderFrames() const { return render_.frames; }
    // The current view rendered off screen; progress(done) may return false to stop early.
    QImage renderImage(int width, int height, int frames, const std::function<bool(int)>& progress = {});
    // The body under a point of the view, empty if none.
    std::string bodyAt(const QPoint& pos);
    // An off-screen picture of the current view (thumbnails); null when the view is not ready.
    QImage snapshot(int width, int height);
    // The view as the user sees it now (camera, grid, highlights); null when not ready.
    QImage viewImage(int width, int height);
    // Looks along a standard direction and fits the model; `animate` turns the
    // camera smoothly instead of jumping.
    void setStandardView(V3d_TypeOfOrientation orientation, bool animate = false);

    // Orbit style: turntable keeps the world Z axis vertical (default); free
    // orbit rotates around the screen axes (trackball).
    void setTurntableOrbit(bool turntable);
    bool turntableOrbit() const { return turntable_; }
    // Perspective (default) or orthographic projection, in sketches too: a
    // plane seen face-on keeps a uniform scale either way, and a turned view
    // keeps its depth.
    void setPerspective(bool on);
    bool perspective() const { return perspective_; }
    // Vertical field of view of the perspective camera, in degrees (8..60).
    // Narrow angles flatten the depth like a long lens; the size of what is at
    // the centre of the view is kept when it changes.
    void setFieldOfView(double degrees);
    double fieldOfView() const { return fovDeg_; }
    // Mouse feel: wheel zoom speed (1 = normal) and direction, zoom towards
    // the cursor or the view centre, orbit speed (1 = normal).
    void setNavigationFeel(double zoomSpeed, bool invertZoom, bool zoomAtCursor, double orbitSpeed);
    // Widget position of the axis navigator ball that looks along `axis`
    // (one of the six world axis directions).
    QPointF navigatorBallPos(const gp_Dir& axis) const;
    // True while a camera animation (standard view, navigator click) runs.
    bool isAnimating();

    // Sketches and construction planes (ids in `hidden` are not shown).
    void setSketches(const std::vector<SketchDisplay>& sketches, const std::set<std::string>& hidden);
    void setPlanes(const std::vector<PlaneDisplay>& planes, const std::set<std::string>& hidden);
    void setConstruction(const std::vector<AxisDisplay>& axes, const std::vector<PointDisplay>& points,
                         const std::set<std::string>& hidden);
    // Section view: cuts the model with a plane perpendicular to axis 0..2 (X, Y, Z)
    // at `offset`; axis -1 turns it off. `flip` keeps the other half.
    void setSection(int axis, double offset, bool flip);
    int sectionAxis() const { return sectionAxis_; }

    // Sketch editing support.
    void setTool(ViewportTool* tool);
    // What is under the widget position (bodies, faces, edges, curves; as the
    // selection filter allows). False over empty space.
    bool itemAt(const QPointF& pos, PickedItem& out);
    // Whether a sketch (its curves or profiles) is displayed.
    bool showsSketch(const std::string& id) const;
    ViewportTool* tool() const { return tool_; }
    // Point under the cursor on a plane, in the plane's coordinates.
    bool screenToPlane(const QPointF& pos, const kernel::Frame& frame, double& x, double& y) const;
    QPointF worldToScreen(const gp_Pnt& p) const;
    double pixelSize() const;  // mm per logical pixel
    // Named groups of display-only objects (not pickable); replacing a group
    // removes its previous objects.
    void setOverlay(const std::string& group, const std::vector<occ::handle<AIS_InteractiveObject>>& objects);
    void clearOverlays();
    // Looks at a plane head-on (from the side its normal points to).
    void lookAlong(const kernel::Frame& frame, bool animate);
    void fitBox(const gp_Pnt& lo, const gp_Pnt& hi);
    // Like fitAll(), but in render mode only the model, not the wide floor and the scene.
    void fitModel();

    void setWireframe(bool wireframe);
    void setGridVisible(bool visible);
    // Sketch mode: hides the ground grid (without changing the user setting)
    // and makes the background flat, so the sketch grid looks even.
    void setSketchLook(bool on);
    // ----- [U2 print workspace] (public; end with public:) -----
    // Print view (viewport_print.cpp): the bodies are shown where they lie on
    // the print beds instead of where they are in the design. `placement`
    // maps body ids to the transform from design to view coordinates; bodies
    // that are not listed are not shown. `tints` colours bodies (their plan
    // colour, or the warning colour). setBodies() keeps applying both, so
    // every caller shows the print placement while the print view is on.
    // Picks keep the bodies' face and edge names.
    void setPrintView(bool on, const std::map<std::string, gp_Trsf>& placement = {},
                      const std::map<std::string, Quantity_Color>& tints = {});
    bool printView() const { return print_.on; }
    // Moves a shown body by `offset` (applied after its placement) without
    // rebuilding it: live feedback while it is dragged, turned or laid down.
    void setPrintOffset(const std::string& bodyId, const gp_Trsf& offset);
    void setPrintTint(const std::string& bodyId, const Quantity_Color& color);
    // Dragging a body over the bed: `canDrag` says whether a body may be
    // dragged (false: the press selects as usual); `dragged` reports the
    // offset on the bed plane (z = 0) while dragging and once more with
    // finished = true on release. A press without moving selects.
    std::function<bool(const std::string& bodyId)> printCanDrag;
    std::function<void(const std::string& bodyId, double dx, double dy, bool finished)> printDragged;
    // Point on the bed plane (z = 0) under a widget position.
    bool bedPoint(const QPointF& pos, double& x, double& y) const;
    // Draws the scene again (after handles or overlays changed without a redraw).
    void redrawPrintView();

private:
    friend class PrintDragTool;
    std::vector<kernel::Body> printPlaced(const std::vector<kernel::Body>& bodies);
    void applyPrintLook();
    struct PrintState {
        bool on = false;
        std::map<std::string, gp_Trsf> placement;
        std::map<std::string, Quantity_Color> tints;
        std::map<std::string, std::pair<gp_Trsf, TopLoc_Location>> locations;  // reused while unchanged
        std::map<const AIS_Shape*, Quantity_Color> savedColors;  // colours before tinting
        ViewportTool* tool = nullptr;  // a QObject child of the viewport
    } print_;

public:
    // ----- end [U2] -----

    QPaintEngine* paintEngine() const override { return nullptr; }

signals:
    void selectionChanged();
    void selectionFilterChanged(modeler::app::SelectionFilter filter);
    // Right click without dragging; the item under the cursor is selected first
    // when the current selection does not include it.
    void contextMenuRequested(const QPoint& globalPos);
    // A double-click on a helper plane, axis or point (its feature id).
    void helperDoubleClicked(const QString& id);
    // A drag handle was pulled to `value` mm (continuously while dragging).
    void handleDragged(const QString& key, double value);
    void handleMoved(const QString& key, double u, double v);  // a planar handle or a body was pulled
    void handleReleased(const QString& key);
    // The camera zoomed or moved (emitted after the frame is drawn).
    void viewChanged();
    // Render mode: passes done so far (restarts when the view or the scene changes).
    void renderProgress(int frames, int maxFrames);
    // Something dragged from the render panel (a material) was dropped on a body.
    void surfaceDropped(const QString& payload, const std::string& bodyId);

protected:
    bool event(QEvent*) override;  // trackpad pinch and smart zoom (native gestures)
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void showEvent(QShowEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dragMoveEvent(QDragMoveEvent*) override;
    void dropEvent(QDropEvent*) override;

    // AIS_ViewController
    void OnSelectionChanged(const occ::handle<AIS_InteractiveContext>& ctx,
                            const occ::handle<V3d_View>& view) override;
    void handleViewRedraw(const occ::handle<AIS_InteractiveContext>& ctx,
                          const occ::handle<V3d_View>& view) override;

private:
    void initViewer();
    void initScenery();
    void applySelectionMode(const occ::handle<AIS_Shape>& shape);
    void applySelectionModes();
    std::vector<PickedItem> subSelection() const;  // picks among sketches and planes
    void selectSubItem(const PickedItem& item);
    void forgetDetection();
    void resetCamera();
    void resizeLater();  // resize the GL drawable again once the native view has its size
    // Picks what is under a device-pixel point; false (nothing detected) when
    // OCCT fails, e.g. on a degenerate camera, instead of throwing.
    bool pickAt(const NCollection_Vec2<int>& p);
    // A camera that cannot be drawn (non-finite or extreme zoom) is replaced
    // by the last good one before a frame is drawn.
    void guardCamera();
    // Two-finger swipe on a trackpad: orbits (Shift pans, Cmd zooms).
    bool trackpadScroll(QWheelEvent* e);
    void endTrackpadDrag();
    // Hides objects whose extent is not a finite box of a sane size (after a failed frame).
    void dropBrokenObjects();
    void updateEmptyHint();
    void requestUpdate();
    occ::handle<AIS_Shape> makeBodyPresentation(const TopoDS_Shape& shape) const;
    void initNavigator();
    int navigatorBallAt(const QPointF& pos);  // index into navBalls_, or -1
    void flushInputNow();  // handle pending view input immediately
    void alignToNavigatorBall(int index);
    void animateCameraTo(const occ::handle<Graphic3d_Camera>& target);

    occ::handle<V3d_Viewer> viewer_;
    occ::handle<V3d_View> view_;
    struct RenderState {
        bool on = false;
        RenderLook look;
        std::map<std::string, SurfaceLook> surfaces;
        occ::handle<AIS_Shape> floor;
        std::vector<occ::handle<Graphic3d_CLight>> savedLights;
        Graphic3d_RenderingParams savedParams;
        QTimer* timer = nullptr;
        int frames = 0;
        QElapsedTimer sinceProgress;    // the panel hears about the passes a few times a second
        std::array<double, 12> cameraKey{};
        bool failed = false;
        // Demo scene (render_scenes.cpp): display-only objects, never picked.
        std::vector<occ::handle<AIS_InteractiveObject>> scene;
        gp_Trsf placement;              // design -> view for the model
        std::array<double, 6> box{};    // the placed model's bounding box
        std::string sceneKey;           // what the scene objects were built for
        bool frame = false;             // aim the camera at the next update
        occ::handle<Graphic3d_Camera> savedCamera;  // the modelling camera, back on leaving
        occ::handle<Graphic3d_Camera> aimedCamera;  // the last automatic framing: an orbit away from it is the user's
        bool picking = false;
        ViewportTool* tool = nullptr;   // drags the model over the table or the wall
    } render_;
    friend class SceneDragTool;
    ViewportTool* makeSceneTool();
    void updateRenderScene();
    float renderPartLuminance() const;  // linear, of the shown bodies' render colours
    void applyScenePlacement();
    void applyRenderLook();
    void applySurfaces();
    void restoreSurfaces();
    // Decorations that stand in for faces (the "texture" layer) take their body's render material.
    void applyDecorationSurfaces();
    void updateRenderFloor();
    void renderTick();
    // Waiting for the monitor on every redraw: on for modelling, off for the passes.
    void setMonitorSync(bool on);
    void finishDrawing();  // returns when the graphics card is done with what was sent to it
    // Restarts the progressive passes when the camera or the view size changed
    // (orbit, zoom, a window restored): every redraw after that would show one pass.
    void renderKick();
    std::array<double, 12> renderCameraKey() const;
    occ::handle<AIS_InteractiveContext> context_;
    struct Shown {
        occ::handle<AIS_Shape> ais;
        kernel::Body body;
    };
    std::vector<Shown> shown_;
    // Hidden bodies keep their presentation (erased, not removed): showing
    // one again does not tessellate it again.
    std::map<std::string, Shown> erasedBodies_;
    std::vector<occ::handle<AIS_Shape>> preview_;
    std::vector<occ::handle<AIS_Shape>> ghosted_;
    bool previewGone_ = false;
    std::size_t previewNewFaces_ = 0;
    occ::handle<AIS_TextLabel> prompt_;
    QString promptText_;
    bool promptError_ = false;
    std::vector<occ::handle<AIS_InteractiveObject>> scenery_;  // origin axes; never pickable
    // Sketch profiles, sketch curves, construction planes and the origin planes
    // (shown while picking a plane).
    struct SubObject {
        enum Kind { Profile, Curves, Construction, Plane, OriginPlane, Axis, Point } kind;
        std::string owner;  // sketch id, plane id or "XY"/"XZ"/"YZ"
        occ::handle<AIS_Shape> ais;
        kernel::Body body;  // profiles: names of the faces
        std::map<std::string, TopoDS_Shape> edges;  // curves: id -> edge
    };
    std::vector<SubObject> subObjects_;
    // The presentations of each sketch, shown or hidden, with the shapes they
    // were made from: kept while those shapes stay the same.
    struct SketchCache {
        TopoDS_Shape curves, construction, profiles;
        std::vector<std::string> profileNames;
        std::vector<SubObject> objects;
    };
    std::map<std::string, SketchCache> sketchCache_;
    std::vector<SubObject> originPlanes_;
    std::map<std::string, std::vector<occ::handle<AIS_InteractiveObject>>> overlays_;
    ViewportTool* tool_ = nullptr;
    occ::handle<Graphic3d_ClipPlane> clip_;
    int sectionAxis_ = -1;
    // The origin planes on screen: all three while planes are being picked,
    // otherwise only the one picked in the browser (focusedOrigin_), if any.
    void showOriginPlanes(bool all);
    std::string focusedOrigin_;
    std::string originShown_;  // which are on screen: "", "*" or a plane id
    occ::handle<AIS_TextLabel> emptyHint_;
    occ::handle<AIS_TextLabel> caption_;
    std::vector<occ::handle<AIS_InteractiveObject>> gridLegend_;
    QString emptyHintText_;
    SelectionFilter filter_ = SelectionFilter::Auto;
    bool wireframe_ = false;
    bool firstFit_ = true;
    bool gridVisible_ = true;
    bool groundSuppressed_ = false;
    bool perspective_ = true;
    void applyProjection();
    double lastPixel_ = 0;
    gp_Pnt lastCenter_;
    void applyGrid();
    void applyBackground();
    void applyGridColors();
    QPoint rightPressPos_;
    bool rightPressed_ = false;
    bool rightDragged_ = false;
    bool turntable_ = true;
    double fovDeg_ = 20.0;
    double zoomSpeed_ = 1.0;
    bool invertZoom_ = false;
    double orbitSpeed_ = 1.0;
    void applyOrbitFeel();

    // Axis navigator in the top-right corner: a ball for each of +-X, +-Y, +-Z.
    // Clicking a ball looks along that axis; dragging the navigator orbits.
    struct NavBall {
        occ::handle<AIS_Shape> ais;
        gp_Dir axis;  // the side of the model the camera moves to
        V3d_TypeOfOrientation orientation;
    };
    std::vector<NavBall> navBalls_;
    std::vector<occ::handle<AIS_InteractiveObject>> navDecor_;  // axis lines
    struct NavLabel {
        occ::handle<AIS_TextLabel> ais;
        gp_Dir axis;
    };
    std::vector<NavLabel> navLabels_;
    gp_Dir navLabelDir_, navLabelUp_;
    void updateNavigatorLabels(bool force = false);
    int navPressed_ = -1;
    occ::handle<Graphic3d_Camera> goodCamera_;  // the last camera that could be drawn
    struct TrackpadDrag {
        bool active = false;
        QPointF pos;  // virtual cursor of the orbit or pan, in widget pixels
        Aspect_VKeyFlags flags = 0;
    } trackpad_;
    QTimer* trackpadEnd_ = nullptr;  // ends the drag when the swipe events stop
    bool navDragging_ = false;
    QPointF navPressPos_;

    struct HandleView {
        DragHandle handle;
        occ::handle<AIS_Shape> arrow;
        occ::handle<AIS_TextLabel> label;
        occ::handle<AIS_Shape> path;  // the circle of a turn
        std::array<double, 7> pathKey{};
    };
    std::vector<HandleView> handles_;
    struct {
        bool active = false;
        std::string key;
        gp_Pnt origin;
        gp_Dir direction;
        double value0 = 0.0, t0 = 0.0, minValue = 0.0, maxValue = 1e9, last = 0.0, scale = 1.0;
        bool angular = false;
        int index = -1;
        double prevRaw = 0.0, acc = 0.0;  // angular: last raw angle, accumulated turn
        DragHandle h;  // the handle as it was when the drag started
        bool byScreen = false;  // see dragsByScreen
        QPointF pressPos, screenDir;
        gp_Pnt hit;  // planar: the grabbed point
        double slope = 0.0, lastV = 0.0;
    } handleDrag_;
    std::array<double, 7> handleCamera_{};  // the camera the handles were placed for
    bool pressedBody_ = false, overMovedBody_ = false;
    gp_Pnt pressHit_;
    // One per preview body, made when the mouse first needs it.
    std::vector<std::pair<TopoDS_Shape, std::shared_ptr<IntCurvesFace_ShapeIntersector>>> previewHits_;
    gp_Trsf previewShift_;  // see movePreview
    gp_Dir sightLine(const gp_Pnt& at) const;
    bool handleUsable(const DragHandle& h) const;
    bool dragsByScreen(const DragHandle& h) const;
    bool mouseRay(const QPointF& pos, gp_Lin& ray) const;
    bool movedBodyAt(const QPointF& pos, gp_Pnt& hit);
    void hoverMovedBody(const QPointF& pos);
    int planeForBodyDrag(const gp_Pnt& hit) const;
    void dragOnPlane(const QPointF& pos, Qt::KeyboardModifiers mods);
    static double dragStep(double pixel);
    int handleAt(const QPointF& pos);  // index into handles_, or -1
    int gripAt(const QPointF& pos);    // handle whose grip is under the cursor, or -1
    bool detectedItem(PickedItem& out) const;  // what the cursor is over (after MoveTo)
    bool dragParameter(const DragHandle& h, const QPointF& pos, double& t) const;
    void startHandleDrag(int index, double t0, const QPointF& press);
    void replayClick(const QPointF& pos, Qt::KeyboardModifiers mods);
    void applyClickScheme();
    // A left press that becomes a grip drag or a selection box once the mouse
    // moves, or a plain click when it is released in place.
    struct {
        bool active = false;
        int grip = -1;  // handle index, or -1 for a selection box
        QPointF pos;
        Qt::KeyboardModifiers mods;
        double t0 = 0.0;
        bool boxing = false;
    } pendingPress_;
    bool additiveClicks_ = false;
    bool rayParameter(const QPointF& pos, const gp_Pnt& origin, const gp_Dir& dir, double& t) const;
    void placeHandle(HandleView& h);
    void updateHandleLabels(bool force = false);
};

}  // namespace modeler::app
