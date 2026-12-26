// SPDX-License-Identifier: MIT
#include "sketch_editor.h"
#include "theme.h"

#include <AIS_Shape.hxx>
#include <AIS_TextLabel.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRep_Builder.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Prs3d_Drawer.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Prs3d_PointAspect.hxx>
#include <Prs3d_ShadingAspect.hxx>
#include <TCollection_ExtendedString.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>

#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QCursor>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>

#include <algorithm>
#include <limits>
#include <map>
#include <cmath>
#include <numbers>

namespace modeler::app {

namespace {

constexpr double pi = std::numbers::pi;

Quantity_Color rgb(double r, double g, double b) { return Quantity_Color(r, g, b, Quantity_TOC_sRGB); }
const Quantity_Color kFree = rgb(0.12, 0.47, 0.90);       // under-constrained
// Fully constrained: near-black, or near-white on the dark theme.
Quantity_Color fixedColor() { return theme::isDark() ? rgb(0.90, 0.92, 0.95) : rgb(0.10, 0.12, 0.16); }
const Quantity_Color kConstr = rgb(0.92, 0.55, 0.12);     // construction
const Quantity_Color kSelected = rgb(0.95, 0.40, 0.10);
const Quantity_Color kHover = rgb(0.35, 0.80, 1.00);
const Quantity_Color kRubber = rgb(0.20, 0.60, 0.95);
const Quantity_Color kError = rgb(0.85, 0.10, 0.10);

double dist(double ax, double ay, double bx, double by) { return std::hypot(ax - bx, ay - by); }

double segDist(double px, double py, double ax, double ay, double bx, double by) {
    const double dx = bx - ax, dy = by - ay;
    const double l2 = dx * dx + dy * dy;
    double t = l2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / l2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    return dist(px, py, ax + t * dx, ay + t * dy);
}

double niceStep(double v) {
    const double p = std::pow(10.0, std::floor(std::log10(std::max(v, 1e-9))));
    for (double m : {1.0, 2.0, 5.0, 10.0})
        if (m * p >= v) return m * p;
    return 10 * p;
}

// Spacing of the sketch grid lines for a pixel size (mm per pixel).
double gridStep(double px) { return niceStep(px * 20); }

// Grid snapping lands exactly on the crossings of the drawn lines (finer
// steps come with zooming in; Ctrl places freely).
double snapStep(double px) { return gridStep(px); }

QString fmt(double v) {
    QString s = QString::number(v, 'f', 3);
    while (s.endsWith('0')) s.chop(1);
    if (s.endsWith('.')) s.chop(1);
    return s;
}

occ::handle<AIS_TextLabel> makeLabel(const QString& text, const gp_Pnt& at, const Quantity_Color& color, double dpr,
                                     bool boxed) {
    occ::handle<AIS_TextLabel> l = new AIS_TextLabel();
    l->SetText(TCollection_ExtendedString(text.toUtf8().constData(), true));
    l->SetPosition(at);
    l->SetColor(color);
    l->SetHeight(12 * dpr);
    l->SetFont("Segoe UI");
    l->SetHJustification(Graphic3d_HTA_CENTER);
    l->SetVJustification(Graphic3d_VTA_CENTER);
    if (boxed) {
        l->SetDisplayType(Aspect_TODT_SUBTITLE);
        l->SetColorSubTitle(rgb(1, 1, 1));
    }
    l->SetZLayer(Graphic3d_ZLayerId_Topmost);
    return l;
}

occ::handle<AIS_Shape> lineObject(const TopoDS_Shape& s, const Quantity_Color& c, double width, Aspect_TypeOfLine type) {
    occ::handle<AIS_Shape> a = new AIS_Shape(s);
    a->SetColor(c);
    a->SetWidth(width);
    a->Attributes()->SetWireAspect(new Prs3d_LineAspect(c, type, width));
    a->SetZLayer(Graphic3d_ZLayerId_Topmost);
    a->SetDisplayMode(AIS_WireFrame);
    return a;
}

}  // namespace

SketchEditor::SketchEditor(Viewport* viewport, QObject* parent) : QObject(parent), viewport_(viewport) {
    connect(viewport_, &Viewport::viewChanged, this, [this] { updateGrid(false); });
}

SketchEditor::~SketchEditor() {
    filletCorner_.clear();  // the viewport may be gone: leave its cursor alone
    closePopup();
}

void SketchEditor::begin(const kernel::Frame& frame, const sketch::Sketch& s) {
    frame_ = frame;
    sketch_ = s;
    history_.clear();
    future_.clear();
    selection_.clear();
    hover_.clear();
    error_.clear();
    resetDrawing();
    tool_ = Tool::Line;
    construction_ = false;
    active_ = true;
    if (sketch_.points.empty()) {
        // The origin: a fixed point to start from and to snap to.
        auto o = sketch_.addPoint(0, 0);
        sketch::Constraint fix;
        fix.type = "fix";
        fix.refs = {o};
        sketch_.addConstraint(fix);
    }
    gridN_ = 0;  // the grid is built by rebuild()
    viewport_->setSketchLook(true);
    viewport_->setTool(this);
    resolve();
    rebuild();
    emit activeChanged(true);
    emit toolChanged();
    emit changed();
}

void SketchEditor::end() {
    closePopup();
    filletCorner_.clear();
    filletBatch_.clear();
    filletFirstLine_.clear();
    filletPendingUndo_ = filletDragging_ = filletMoved_ = false;
    active_ = false;
    viewport_->setTool(nullptr);
    viewport_->clearOverlays();
    viewport_->setSketchLook(false);
    viewport_->setGridLegend({}, 0);
    legendText_.clear();
    legendCell_ = 0;
    gridN_ = 0;
    rulerKey_.clear();
    mouseValid_ = false;
    emit activeChanged(false);
}

void SketchEditor::resetDrawing() {
    placed_.clear();
    placedPos_.clear();
    placedSnap_.clear();
    chainStart_.clear();
    offsetIds_.clear();
    offsetRef_.clear();
    offsetDist_ = 0;
}

void SketchEditor::setTool(Tool tool) {
    finishCurrent();
    if (!filletCorner_.empty() || filletPendingUndo_) cancelFillet();
    filletFirstLine_.clear();
    filletBatch_.clear();
    // What is selected when a tool is chosen is what the tool works on.
    const std::vector<std::string> picked = selection_;
    tool_ = tool;
    resetDrawing();
    rebuildRubber();
    emit toolChanged();
    if (picked.empty()) return;
    switch (tool) {
        case Tool::Fillet: {
            // Corners: picked corner points, and the points where two picked
            // lines meet (a whole rectangle picked: all four corners).
            std::vector<std::string> lines, corners;
            for (const auto& id : picked)
                if (const auto* c = sketch_.curve(id); c && c->type == sketch::CurveType::Line) lines.push_back(id);
            auto isCorner = [&](const std::string& p) { return sketch::filletGeometry(sketch_, p, 1e-6).has_value(); };
            auto addCorner = [&](const std::string& p) {
                if (std::find(corners.begin(), corners.end(), p) == corners.end() && isCorner(p)) corners.push_back(p);
            };
            for (const auto& id : picked)
                if (sketch_.point(id)) addCorner(id);
            for (std::size_t i = 0; i < lines.size(); ++i)
                for (std::size_t j = i + 1; j < lines.size(); ++j) {
                    const auto *a = sketch_.curve(lines[i]), *b = sketch_.curve(lines[j]);
                    for (const auto& p : {a->a, a->b})
                        if (p == b->a || p == b->b) addCorner(p);
                }
            if (!corners.empty()) {
                selection_.clear();
                filletPressPos_ = {};
                filletBatch_.assign(corners.begin() + 1, corners.end());
                beginFillet(corners.front(), false);
                filletFollow_ = false;  // the cursor is over the panel: drag the arrow or type
                if (!filletBatch_.empty())
                    emit message(tr("%n corners are rounded together: drag the arrow or type the radius", nullptr,
                                    static_cast<int>(corners.size())));
                return;
            }
            // Two lines that do not share an end: rounded where they meet.
            if (lines.size() == 2) {
                auto mid = [&](const std::string& id) {
                    const auto* c = sketch_.curve(id);
                    const auto *a = sketch_.point(c->a), *b = sketch_.point(c->b);
                    return std::pair{(a->x + b->x) / 2, (a->y + b->y) / 2};
                };
                const auto [x1, y1] = mid(lines[0]);
                const auto [x2, y2] = mid(lines[1]);
                filletPressPos_ = {};
                filletFromLines(lines[0], x1, y1, lines[1], x2, y2);
                filletFollow_ = false;
            }
            return;
        }
        case Tool::Offset: {
            // The picked curves are offset at once: move the mouse for the distance.
            for (const auto& id : picked)
                if (sketch_.curve(id)) {
                    startOffset(id);
                    break;
                }
            return;
        }
        case Tool::Dimension: {
            // A picked item (or two) gets its dimension at once.
            const QString err = dimensionSelection();
            if (!err.isEmpty()) {
                selection_.clear();
                rebuild();
            }
            return;
        }
        default: return;
    }
}

void SketchEditor::setConstructionMode(bool on) {
    // Picked curves switch between real and construction geometry; with
    // nothing picked the switch is for what is drawn next.
    std::vector<sketch::Curve*> curves;
    for (const auto& id : selection_)
        if (auto* c = sketch_.curve(id)) curves.push_back(c);
    if (!curves.empty()) {
        const bool to = std::any_of(curves.begin(), curves.end(), [](const sketch::Curve* c) { return !c->construction; });
        pushUndo();
        for (auto* c : curves) c->construction = to;
        commit();
        emit message(to ? tr("Made construction geometry: %n curve(s)", nullptr, static_cast<int>(curves.size()))
                        : tr("Made real geometry: %n curve(s)", nullptr, static_cast<int>(curves.size())));
        emit toolChanged();  // the button shows the mode for new curves again
        return;
    }
    construction_ = on;
    emit toolChanged();
}

void SketchEditor::setShowConstraints(bool on) {
    if (showConstraints_ == on) return;
    showConstraints_ = on;
    rebuild();
}

void SketchEditor::setShowDimensions(bool on) {
    if (showDimensions_ == on) return;
    showDimensions_ = on;
    rebuild();
}

void SketchEditor::setShowPoints(bool on) {
    if (showPoints_ == on) return;
    showPoints_ = on;
    rebuild();
}

void SketchEditor::setSelection(const std::vector<std::string>& ids) {
    selection_ = ids;
    rebuild();
    emit changed();
}

double SketchEditor::tolerance(double pixels) const { return pixels * viewport_->pixelSize(); }

bool SketchEditor::toSketch(const QPointF& pos, double& x, double& y) const {
    return viewport_->screenToPlane(pos, frame_, x, y);
}

QPointF SketchEditor::screenPos(double x, double y) const {
    const kernel::Vec3 w = sketch::toWorld(frame_, x, y);
    return viewport_->worldToScreen(gp_Pnt(w.x, w.y, w.z));
}

SketchEditor::Snap SketchEditor::snap(const QPointF& pos, Qt::KeyboardModifiers mods, const std::string& exclude) const {
    // Gentle snapping, strongest first: existing points (ends, centres) within
    // 9 px, the middle of a line within 7 px, a line, circle or arc itself
    // within 5 px, then the sketch axes and the grid. Ctrl places freely
    // (existing points still attract, so shapes stay connected).
    Snap s;
    if (!toSketch(pos, s.x, s.y)) return s;
    const double tol = tolerance(9);
    double best = tol;
    for (const auto& p : sketch_.points) {
        if (p.id == exclude) continue;
        const double d = dist(s.x, s.y, p.x, p.y);
        if (d < best) {
            best = d;
            s.point = p.id;
        }
    }
    if (!s.point.empty()) {
        const auto* p = sketch_.point(s.point);
        s.x = p->x, s.y = p->y;
        s.kind = 'p';
        return s;
    }
    const bool free = (mods & Qt::ControlModifier) || !snap_;
    if (!free) {
        // Curves moving with the dragged point do not attract it.
        auto uses = [&](const sketch::Curve& c) {
            return !exclude.empty() && (c.a == exclude || c.b == exclude || c.c == exclude ||
                                        std::find(c.pts.begin(), c.pts.end(), exclude) != c.pts.end());
        };
        double bestMid = tolerance(7);
        for (const auto& c : sketch_.curves) {
            if (c.type != sketch::CurveType::Line || uses(c)) continue;
            const auto *a = sketch_.point(c.a), *b = sketch_.point(c.b);
            if (!a || !b) continue;
            const double mx = (a->x + b->x) / 2, my = (a->y + b->y) / 2;
            const double d = dist(s.x, s.y, mx, my);
            if (d < bestMid) {
                bestMid = d;
                s.kind = 'm';
                s.curve = c.id;
                s.snapX = mx, s.snapY = my;
            }
        }
        if (s.kind == 'm') {
            s.x = s.snapX, s.y = s.snapY;
            return s;
        }
        double bestOn = tolerance(5);
        for (const auto& c : sketch_.curves) {
            if (uses(c)) continue;
            double qx = 0, qy = 0;
            if (c.type == sketch::CurveType::Line) {
                const auto *a = sketch_.point(c.a), *b = sketch_.point(c.b);
                if (!a || !b) continue;
                const double dx = b->x - a->x, dy = b->y - a->y, l2 = dx * dx + dy * dy;
                if (l2 < 1e-18) continue;
                const double t = std::clamp(((s.x - a->x) * dx + (s.y - a->y) * dy) / l2, 0.0, 1.0);
                qx = a->x + t * dx, qy = a->y + t * dy;
            } else if (c.type == sketch::CurveType::Circle || c.type == sketch::CurveType::Arc) {
                const auto* o = sketch_.point(c.c);
                if (!o) continue;
                const double r = sketch_.radiusOf(c), l = dist(s.x, s.y, o->x, o->y);
                if (l < 1e-12) continue;
                qx = o->x + (s.x - o->x) / l * r, qy = o->y + (s.y - o->y) / l * r;
                if (c.type == sketch::CurveType::Arc) {
                    // Counter-clockwise from a to b.
                    const auto *a = sketch_.point(c.a), *b = sketch_.point(c.b);
                    if (!a || !b) continue;
                    auto ang = [&](double x, double y) { return std::atan2(y - o->y, x - o->x); };
                    auto wrap = [](double v) { return v < 0 ? v + 2 * M_PI : v; };
                    const double ta = ang(a->x, a->y);
                    if (wrap(ang(qx, qy) - ta) > wrap(ang(b->x, b->y) - ta)) continue;
                }
            } else {
                continue;  // splines: no on-curve constraint
            }
            const double d = dist(s.x, s.y, qx, qy);
            if (d < bestOn) {
                bestOn = d;
                s.kind = 'o';
                s.curve = c.id;
                s.snapX = qx, s.snapY = qy;
            }
        }
        if (s.kind == 'o') {
            s.x = s.snapX, s.y = s.snapY;
            return s;
        }
    }
    // The sketch axes attract points too: a profile meant to touch the axis of
    // a revolve must not cross it by a hair.
    const bool onYAxis = snap_ && std::abs(s.x) < tol, onXAxis = snap_ && std::abs(s.y) < tol;
    if (onYAxis) s.x = 0;
    if (onXAxis) s.y = 0;
    if (!free) {
        // Line up with existing points: within 6 px of a point's x or y, the
        // cursor takes that coordinate and a guide line shows it. Both can
        // hold at once (the corner of an imagined rectangle).
        const double atol = tolerance(6);
        double bx = atol, by = atol, bxOther = 0, byOther = 0;
        for (const auto& p : sketch_.points) {
            if (p.id == exclude) continue;
            const double dx = std::abs(s.x - p.x), dy = std::abs(s.y - p.y);
            // Several points on one line: the guide starts at the nearest.
            if (!onYAxis && (dx < bx - 1e-9 || (dx < bx + 1e-9 && !s.alignX.empty() && dy < bxOther))) {
                bx = dx, bxOther = dy;
                s.alignX = p.id;
            }
            if (!onXAxis && (dy < by - 1e-9 || (dy < by + 1e-9 && !s.alignY.empty() && dx < byOther))) {
                by = dy, byOther = dx;
                s.alignY = p.id;
            }
        }
        if (!s.alignX.empty()) s.x = sketch_.point(s.alignX)->x;
        if (!s.alignY.empty()) s.y = sketch_.point(s.alignY)->y;
    }
    if (!free) {
        // Grid snapping keeps typed-in looking values; Ctrl places freely.
        const double step = snapStep(viewport_->pixelSize());
        if (!onYAxis && s.alignX.empty()) s.x = std::round(s.x / step) * step;
        if (!onXAxis && s.alignY.empty()) s.y = std::round(s.y / step) * step;
    }
    return s;
}

std::string SketchEditor::pick(const QPointF& pos) const {
    double x, y;
    if (!toSketch(pos, x, y)) return {};
    const double tol = tolerance(8);
    std::string best;
    double bestD = tol;
    for (const auto& p : sketch_.points) {
        const double d = dist(x, y, p.x, p.y);
        if (d < bestD) bestD = d, best = p.id;
    }
    if (!best.empty()) return best;
    bestD = tolerance(6);
    for (const auto& [id, pts] : samples_) {
        for (std::size_t i = 1; i < pts.size(); ++i) {
            const double d = segDist(x, y, pts[i - 1].first, pts[i - 1].second, pts[i].first, pts[i].second);
            if (d < bestD) bestD = d, best = id;
        }
    }
    return best;
}

std::string SketchEditor::pickCurve(const QPointF& pos) const {
    double x, y;
    if (!toSketch(pos, x, y)) return {};
    std::string best;
    double bestD = tolerance(7);
    for (const auto& [id, pts] : samples_) {
        for (std::size_t i = 1; i < pts.size(); ++i) {
            const double d = segDist(x, y, pts[i - 1].first, pts[i - 1].second, pts[i].first, pts[i].second);
            if (d < bestD) bestD = d, best = id;
        }
    }
    return best;
}

std::string SketchEditor::pointFor(const Snap& s) {
    if (!s.point.empty()) return s.point;
    const std::string p = sketch_.addPoint(s.x, s.y);
    // Snapped to the middle of a line or onto a curve: the point stays there.
    if (s.kind == 'm') addConstraint("midpoint", {p, s.curve});
    else if (s.kind == 'o') addConstraint("pointOnCurve", {p, s.curve});
    return p;
}

void SketchEditor::pushUndo() {
    history_.push_back(sketch_.toJson());
    future_.clear();  // a new change: what was undone cannot come back
    if (history_.size() > 200) history_.erase(history_.begin());
}

void SketchEditor::undo() {
    if (history_.empty()) return;
    closePopup();
    filletCorner_.clear();
    filletBatch_.clear();
    filletPendingUndo_ = false;
    future_.push_back(sketch_.toJson());
    sketch_ = sketch::Sketch::fromJson(history_.back());
    history_.pop_back();
    selection_.clear();
    resetDrawing();
    resolve();
    rebuild();
    rebuildRubber();
    emit changed();
}

void SketchEditor::redo() {
    if (future_.empty()) return;
    closePopup();
    filletCorner_.clear();
    filletBatch_.clear();
    history_.push_back(sketch_.toJson());
    sketch_ = sketch::Sketch::fromJson(future_.back());
    future_.pop_back();
    selection_.clear();
    resetDrawing();
    resolve();
    rebuild();
    rebuildRubber();
    emit changed();
}

void SketchEditor::resolve(std::optional<std::string> dragPoint, double dx, double dy) {
    error_.clear();
    try {
        sketch::evaluateDimensions(sketch_, [&](const sketch::Constraint& k, std::string& err) -> std::optional<double> {
            if (!evaluate_) {
                err = "no evaluator";
                return std::nullopt;
            }
            auto v = evaluate_(QString::fromStdString(k.value), k.type == "angle");
            if (!v) err = "cannot evaluate";
            return v;
        });
        sketch::SolveOptions opt;
        if (dragPoint) {
            opt.dragPoint = dragPoint;
            opt.dragX = dx;
            opt.dragY = dy;
        }
        solve_ = sketch::solve(sketch_, opt);
        if (!solve_.converged) error_ = tr("Some constraints cannot be satisfied together");
    } catch (const std::exception& e) {
        error_ = QString::fromUtf8(e.what());
        solve_ = {};
    }
}

bool SketchEditor::commit(const QString& failMessage) {
    resolve();
    if (!solve_.converged && !failMessage.isEmpty() && !history_.empty()) {
        const QString err = error_;
        sketch_ = sketch::Sketch::fromJson(history_.back());
        history_.pop_back();
        resolve();
        rebuild();
        emit message(failMessage);
        emit changed();
        return false;
    }
    rebuild();
    emit changed();
    return true;
}

double SketchEditor::gridSpacing() const { return gridStep(viewport_->pixelSize()); }

std::string SketchEditor::setDimension(const std::string& type, const std::vector<std::string>& refs,
                                       const std::string& value) {
    for (auto& k : sketch_.constraints)
        if (k.type == type && k.refs == refs) {
            k.value = value;
            return k.id;
        }
    sketch::Constraint k;
    k.type = type;
    k.refs = refs;
    k.value = value;
    return sketch_.addConstraint(k);
}

void SketchEditor::addConstraint(const std::string& type, std::vector<std::string> refs, const std::string& value) {
    sketch::Constraint k;
    k.type = type;
    k.refs = std::move(refs);
    k.value = value;
    if (type == "fix") {
        if (const auto* p = sketch_.point(k.refs.front())) k.x = p->x, k.y = p->y;
    }
    sketch_.addConstraint(k);
}

void SketchEditor::addHV(const std::string& lineId) {
    const auto* c = sketch_.curve(lineId);
    if (!c) return;
    const auto* a = sketch_.point(c->a);
    const auto* b = sketch_.point(c->b);
    const double dx = b->x - a->x, dy = b->y - a->y;
    const double len = std::hypot(dx, dy);
    if (len < 1e-9) return;
    // Within about 3 degrees of horizontal or vertical: make it exact.
    if (std::abs(dy) / len < 0.05) addConstraint("horizontal", {lineId});
    else if (std::abs(dx) / len < 0.05) addConstraint("vertical", {lineId});
}

// ----- Mouse -----

// Places the next point of the drawing tool at a snapped position (a click,
// or a size typed in). Returns true when the input was used.
bool SketchEditor::place(const Snap& s) {
    switch (tool_) {
        case Tool::Point: {
            if (!s.point.empty()) return true;
            pushUndo();
            pointFor(s);
            commit();
            return true;
        }
        case Tool::Line: {
            if (placed_.empty()) {
                pushUndo();
                const std::string p = pointFor(s);
                placed_ = {p};
                chainStart_ = p;
                rebuildRubber();
                return true;
            }
            const std::string last = placed_.back();
            const auto* lp = sketch_.point(last);
            if (s.point == last || (lp && dist(lp->x, lp->y, s.x, s.y) < tolerance(2))) return true;  // same spot
            pushUndo();
            const std::string p = pointFor(s);
            const std::string line = sketch_.addLine(last, p);
            sketch_.curve(line)->construction = construction_;
            addHV(line);
            commit();
            if (p == chainStart_) {
                resetDrawing();  // closed the loop
                emit message(tr("Closed shape: a profile appears inside it"));
            } else {
                placed_ = {p};
            }
            rebuildRubber();
            return true;
        }
        case Tool::Rectangle: {
            if (placed_.empty()) {
                placed_ = {s.point};
                placedPos_ = {{s.x, s.y}};
                placedSnap_ = {s};
                rebuildRubber();
                return true;
            }
            const auto [x0, y0] = placedPos_.front();
            if (std::abs(s.x - x0) < tolerance(2) || std::abs(s.y - y0) < tolerance(2)) return true;
            pushUndo();
            const std::string p1 = placed_.front().empty() ? pointFor(placedSnap_.front()) : placed_.front();
            const std::string p2 = sketch_.addPoint(s.x, y0);
            const std::string p3 = pointFor(s);
            const std::string p4 = sketch_.addPoint(x0, s.y);
            const std::string l1 = sketch_.addLine(p1, p2), l2 = sketch_.addLine(p2, p3), l3 = sketch_.addLine(p3, p4),
                              l4 = sketch_.addLine(p4, p1);
            for (const auto& l : {l1, l2, l3, l4}) sketch_.curve(l)->construction = construction_;
            addConstraint("horizontal", {l1});
            addConstraint("vertical", {l2});
            addConstraint("horizontal", {l3});
            addConstraint("vertical", {l4});
            // Width and height as dimensions: the sizes show and a double-click
            // changes them. Left out if they clash with what the corners snapped to.
            {
                auto len = [&](const std::string& a, const std::string& b) {
                    const auto *pa = sketch_.point(a), *pb = sketch_.point(b);
                    return fmt(std::round(dist(pa->x, pa->y, pb->x, pb->y) * 1000) / 1000) + " mm";
                };
                const std::string w = setDimension("length", {l1}, len(p1, p2).toStdString());
                const std::string h = setDimension("length", {l2}, len(p2, p3).toStdString());
                resolve();
                if (!solve_.converged) {
                    sketch_.removeConstraint(w);
                    sketch_.removeConstraint(h);
                }
            }
            resetDrawing();
            commit();
            rebuildRubber();
            return true;
        }
        case Tool::Circle: {
            if (placed_.empty()) {
                placed_ = {s.point};
                placedPos_ = {{s.x, s.y}};
                placedSnap_ = {s};
                rebuildRubber();
                return true;
            }
            const auto [cx, cy] = placedPos_.front();
            const double r = dist(cx, cy, s.x, s.y);
            if (r < tolerance(2)) return true;
            pushUndo();
            const std::string c = placed_.front().empty() ? pointFor(placedSnap_.front()) : placed_.front();
            const std::string circle = sketch_.addCircle(c, r);
            sketch_.curve(circle)->construction = construction_;
            resetDrawing();
            commit();
            rebuildRubber();
            return true;
        }
        case Tool::Arc: {
            // Start, end, then a point the arc passes through.
            if (placed_.size() < 2) {
                if (placed_.size() == 1) {
                    const auto [x0, y0] = placedPos_.front();
                    if (dist(x0, y0, s.x, s.y) < tolerance(2)) return true;
                }
                placed_.push_back(s.point);
                placedPos_.push_back({s.x, s.y});
                placedSnap_.push_back(s);
                rebuildRubber();
                return true;
            }
            const auto [ax, ay] = placedPos_[0];
            const auto [bx, by] = placedPos_[1];
            const double mx = s.x, my = s.y;
            const double d = 2 * (ax * (by - my) + bx * (my - ay) + mx * (ay - by));
            if (std::abs(d) < 1e-9) return true;  // on a straight line
            const double ux = ((ax * ax + ay * ay) * (by - my) + (bx * bx + by * by) * (my - ay) + (mx * mx + my * my) * (ay - by)) / d;
            const double uy = ((ax * ax + ay * ay) * (mx - bx) + (bx * bx + by * by) * (ax - mx) + (mx * mx + my * my) * (bx - ax)) / d;
            pushUndo();
            std::string pa = placed_[0].empty() ? pointFor(placedSnap_[0]) : placed_[0];
            std::string pb = placed_[1].empty() ? pointFor(placedSnap_[1]) : placed_[1];
            // Arcs run counter-clockwise from start to end. If start, through point,
            // end turn clockwise, the arc must run from the end to the start instead.
            const double orient = (mx - ax) * (by - ay) - (my - ay) * (bx - ax);
            if (orient < 0) std::swap(pa, pb);
            const std::string c = sketch_.addPoint(ux, uy);
            const std::string arc = sketch_.addArc(c, pa, pb);
            sketch_.curve(arc)->construction = construction_;
            resetDrawing();
            commit();
            rebuildRubber();
            return true;
        }
        case Tool::Spline: {
            if (!placed_.empty() && s.point == placed_.front() && placed_.size() >= 3) {
                // Clicking the first point closes the spline.
                pushUndo();
                const std::string sp = sketch_.addSpline(placed_, true);
                sketch_.curve(sp)->construction = construction_;
                resetDrawing();
                commit();
                rebuildRubber();
                return true;
            }
            if (placed_.empty()) pushUndo();
            placed_.push_back(pointFor(s));
            rebuild();
            return true;
        }
        default: return false;
    }
}

bool SketchEditor::mousePress(const QPointF& pos, Qt::MouseButton button, Qt::KeyboardModifiers mods) {
    if (!active_ || button != Qt::LeftButton) return false;
    // A click closes an open value field, except the fillet radius: clicking
    // the next corner rounds the current one with it.
    if (!(tool_ == Tool::Fillet && !filletCorner_.empty())) closePopup();
    pressPos_ = pos;
    const Snap s = snap(pos, mods);
    if (tool_ == Tool::Point || tool_ == Tool::Line || tool_ == Tool::Rectangle || tool_ == Tool::Circle ||
        tool_ == Tool::Arc || tool_ == Tool::Spline)
        return place(s);

    switch (tool_) {
        case Tool::Select: {
            const std::string id = pick(pos);
            if (mods & Qt::ControlModifier) {
                if (!id.empty()) {
                    auto it = std::find(selection_.begin(), selection_.end(), id);
                    if (it == selection_.end()) selection_.push_back(id);
                    else selection_.erase(it);
                }
            } else if (id.empty()) {
                selection_.clear();
            } else if (std::find(selection_.begin(), selection_.end(), id) == selection_.end()) {
                selection_ = {id};
            }
            dragItem_ = id;
            dragging_ = false;
            dragUndoPushed_ = false;
            rebuild();
            emit changed();
            return true;
        }
        case Tool::Trim:
        case Tool::Extend: {
            const std::string id = pickCurve(pos);
            double x, y;
            if (id.empty() || !toSketch(pos, x, y)) return true;
            pushUndo();
            const bool done = tool_ == Tool::Trim ? sketch::trimCurve(sketch_, id, x, y)
                                                  : sketch::extendCurve(sketch_, id, x, y);
            if (!done) {
                history_.pop_back();
                emit message(tool_ == Tool::Trim ? tr("This curve cannot be trimmed here")
                                                 : tr("Nothing to extend to in that direction"));
                return true;
            }
            selection_.clear();
            hover_.clear();
            commit(tr("The change conflicts with the constraints, so it was undone"));
            return true;
        }
        case Tool::Offset: {
            if (!offsetIds_.empty()) {
                // Second click: place the copy at the distance shown.
                applyOffset(offsetDist_);
                return true;
            }
            const std::string id = pickCurve(pos);
            if (!id.empty()) startOffset(id);
            return true;
        }
        case Tool::Fillet: {
            filletPressPos_ = pos;
            if (popup_ && !filletCorner_.empty()) {
                // Pressing the arrow (or the corner again) drags the radius.
                if (filletHandleAt(pos) || filletCornerAt(pos) == filletCorner_) {
                    viewport_->setCursor(Qt::ClosedHandCursor);
                    filletDragging_ = true;
                    filletMoved_ = false;
                    filletFollow_ = true;
                    filletBaseR_ = filletRadius().value_or(0);
                    filletBaseD_ = filletAlong(pos);
                    return true;
                }
                const bool onCorner = !filletCornerAt(pos).empty();
                applyFillet();  // round the corner being edited, then go on
                if (popup_ || !onCorner) return true;  // refused (field stays), or a click elsewhere
            }
            if (const std::string corner = filletCornerAt(pos); !corner.empty()) {
                filletFirstLine_.clear();
                beginFillet(corner, true);
                return true;
            }
            // Or two lines, one after the other: rounded where they meet.
            const std::string line = pickCurve(pos);
            const auto* lc = line.empty() ? nullptr : sketch_.curve(line);
            double x, y;
            if (!lc || lc->type != sketch::CurveType::Line || !toSketch(pos, x, y)) {
                emit message(tr("Click a corner where two lines meet, or two lines"));
                return true;
            }
            if (filletFirstLine_.empty() || filletFirstLine_ == line || !sketch_.curve(filletFirstLine_)) {
                filletFirstLine_ = line;
                filletKeepX_ = x, filletKeepY_ = y;
                selection_ = {line};
                rebuild();
                emit changed();
                emit message(tr("Now click the second line"));
                return true;
            }
            const std::string first = filletFirstLine_;
            filletFirstLine_.clear();
            filletFromLines(first, filletKeepX_, filletKeepY_, line, x, y);
            return true;
        }
        case Tool::Project: {
            PickedItem item;
            if (!viewport_->itemAt(pos, item) || item.shape.IsNull()) {
                emit message(tr("Click an edge or a face of a body to project it"));
                return true;
            }
            pushUndo();
            const auto ids = sketch::projectShape(sketch_, frame_, item.shape, construction_);
            if (ids.empty()) {
                history_.pop_back();
                emit message(tr("Nothing to project: the edge is perpendicular to the sketch"));
                return true;
            }
            commit();
            emit message(tr("Projected %n curve(s)", nullptr, static_cast<int>(ids.size())));
            return true;
        }
        case Tool::Dimension: {
            const std::string id = pick(pos);
            if (id.empty()) {
                selection_.clear();
                rebuild();
                emit changed();
                return true;
            }
            selection_.push_back(id);
            // A single curve gets its dimension at once; points wait for a second item.
            const auto* c = sketch_.curve(id);
            if (selection_.size() == 1 && c) {
                const QString err = dimensionSelection();
                if (!err.isEmpty()) emit message(err);
            } else if (selection_.size() >= 2) {
                const QString err = dimensionSelection();
                if (!err.isEmpty()) {
                    emit message(err);
                    selection_.clear();
                }
            }
            rebuild();
            emit changed();
            return true;
        }
    }
    return false;
}

bool SketchEditor::mouseMove(const QPointF& pos, Qt::MouseButtons buttons, Qt::KeyboardModifiers mods) {
    if (!active_) return false;
    if (popup_ && !sizeInputs().empty()) return false;  // the typed sizes drive the preview
    if (tool_ == Tool::Fillet && !filletCorner_.empty()) {
        if (filletDragging_) {
            // The radius follows the mouse only while the arrow (or corner) is held.
            if (!filletMoved_ && (pos - filletPressPos_).manhattanLength() < 4) return true;
            filletMoved_ = true;
            filletRadiusFromMouse(pos, mods);
        } else {
            // Released: the arrow waits to be grabbed again.
            viewport_->setCursor(filletHandleAt(pos) ? Qt::OpenHandCursor : Qt::ArrowCursor);
        }
        return true;
    }
    const Snap s = snap(pos, mods, dragging_ ? dragItem_ : std::string());
    lastSnap_ = s;
    mouseX_ = s.x;
    mouseY_ = s.y;
    mouseValid_ = true;
    emit cursorMoved(s.x, s.y);

    if (tool_ == Tool::Select && (buttons & Qt::LeftButton) && !dragItem_.empty()) {
        if (!dragging_ && (pos - pressPos_).manhattanLength() < 4) return true;
        dragging_ = true;
        if (!dragUndoPushed_) {
            pushUndo();
            dragUndoPushed_ = true;
        }
        double x, y;
        if (!toSketch(pos, x, y)) return true;
        if (sketch_.point(dragItem_)) {
            resolve(dragItem_, x, y);
        } else if (auto* c = sketch_.curve(dragItem_)) {
            if (c->type == sketch::CurveType::Circle) {
                const auto* o = sketch_.point(c->c);
                c->r = std::max(dist(o->x, o->y, x, y), 1e-3);
                resolve();
            } else if (c->type == sketch::CurveType::Line) {
                // Move the line: drag its start point by the mouse movement.
                double x0, y0;
                if (toSketch(pressPos_, x0, y0)) {
                    // Move both ends by the mouse movement, then let the solver settle.
                    const double ddx = x - x0, ddy = y - y0;
                    for (const auto* id : {&c->a, &c->b}) {
                        auto* p = sketch_.point(*id);
                        p->x += ddx;
                        p->y += ddy;
                    }
                    resolve();
                    pressPos_ = pos;
                }
            }
        }
        rebuild();
        emit changed();
        return true;
    }

    if (tool_ == Tool::Project) return false;  // the viewport highlights body edges and faces
    if (tool_ == Tool::Offset && !offsetIds_.empty()) {
        double x, y;
        if (toSketch(pos, x, y)) {
            double d = offsetDistanceAt(x, y);
            if (!(mods & Qt::ControlModifier)) {
                const double step = snapStep(viewport_->pixelSize());
                d = std::round(d / step) * step;
            }
            offsetDist_ = d;
            if (auto* in = popup_ ? popup_->findChild<QLineEdit*>("sketchOffsetInput") : nullptr; in && !in->isModified())
                in->setText(fmt(d) + " mm");
        }
        rebuildRubber();
        return true;
    }
    const bool curvesOnly = tool_ == Tool::Trim || tool_ == Tool::Extend || tool_ == Tool::Offset;
    std::string h = tool_ == Tool::Fillet ? filletCornerAt(pos)
                    : curvesOnly         ? pickCurve(pos)
                    : (tool_ == Tool::Select || tool_ == Tool::Dimension) ? pick(pos)
                                                                          : s.point;
    if (h != hover_) {
        hover_ = h;
        rebuild();
    } else {
        rebuildRubber();
    }
    return false;
}

bool SketchEditor::mouseRelease(const QPointF& pos, Qt::MouseButton button, Qt::KeyboardModifiers) {
    if (!active_ || button != Qt::LeftButton) return false;
    if (tool_ == Tool::Fillet && filletDragging_) {
        // Letting go keeps the rounding open: grab the arrow again to adjust,
        // type a value (it is selected), Enter or a click elsewhere to finish.
        filletDragging_ = false;
        viewport_->setCursor(filletHandleAt(pos) ? Qt::OpenHandCursor : Qt::ArrowCursor);
        if (popup_) {
            popup_->activateWindow();
            if (auto* in = popup_->findChild<QLineEdit*>("sketchFilletInput")) {
                in->setFocus();
                in->selectAll();
            }
        }
        return true;
    }
    if (tool_ == Tool::Select) {
        const bool wasDragging = dragging_;
        dragItem_.clear();
        dragging_ = false;
        if (wasDragging) commit();
        return true;
    }
    return tool_ != Tool::Select;
}

bool SketchEditor::mouseDoubleClick(const QPointF& pos) {
    if (!active_) return false;
    if (placed_.empty())
        for (const auto& d : dimLabels_) {
            const QPointF at = screenPos(d.x, d.y);
            if (std::abs(at.x() - pos.x()) < 40 && std::abs(at.y() - pos.y()) < 12) {
                askEditDimension(d.id);
                return true;
            }
        }
    if (tool_ == Tool::Line || tool_ == Tool::Spline) {
        finishCurrent();
        return true;
    }
    return tool_ != Tool::Select;
}

void SketchEditor::finishCurrent() {
    if (tool_ == Tool::Spline && placed_.size() >= 2) {
        const std::string sp = sketch_.addSpline(placed_, false);
        sketch_.curve(sp)->construction = construction_;
        resetDrawing();
        commit();
    } else if (tool_ == Tool::Spline && !placed_.empty()) {
        resetDrawing();
        sketch_.removeOrphanPoints();
        commit();
    }
    if (tool_ == Tool::Line && !placed_.empty()) {
        resetDrawing();
        sketch_.removeOrphanPoints();
        commit();
    }
    resetDrawing();
    rebuildRubber();
}

// ----- Editing commands -----

QString SketchEditor::applyConstraint(const std::string& type) {
    std::vector<std::string> pts, lines, rounds;
    for (const auto& id : selection_) {
        if (sketch_.point(id)) pts.push_back(id);
        else if (const auto* c = sketch_.curve(id)) {
            if (c->type == sketch::CurveType::Line) lines.push_back(id);
            else if (c->type == sketch::CurveType::Circle || c->type == sketch::CurveType::Arc) rounds.push_back(id);
        }
    }
    const std::size_t n = selection_.size();
    pushUndo();
    bool ok = true;
    if (type == "coincident") {
        if (pts.size() == 2 && n == 2) addConstraint("coincident", pts);
        else if (pts.size() == 1 && n == 2 && (lines.size() == 1 || rounds.size() == 1))
            addConstraint("pointOnCurve", {pts[0], lines.empty() ? rounds[0] : lines[0]});
        else ok = false;
    } else if (type == "horizontal" || type == "vertical") {
        if (!lines.empty() && lines.size() == n) {
            for (const auto& l : lines) addConstraint(type, {l});
        } else if (pts.size() == 2 && n == 2) {
            addConstraint(type, pts);
        } else {
            ok = false;
        }
    } else if (type == "parallel" || type == "perpendicular") {
        if (lines.size() == 2 && n == 2) addConstraint(type, lines);
        else ok = false;
    } else if (type == "tangent") {
        if (n == 2 && rounds.size() >= 1 && lines.size() + rounds.size() == 2) addConstraint(type, selection_);
        else ok = false;
    } else if (type == "equal") {
        if (n == 2 && (lines.size() == 2 || rounds.size() == 2)) addConstraint(type, selection_);
        else ok = false;
    } else if (type == "concentric") {
        if (rounds.size() == 2 && n == 2) addConstraint(type, rounds);
        else ok = false;
    } else if (type == "fix") {
        if (pts.empty() && n > 0) {
            for (const auto& id : selection_)
                if (const auto* c = sketch_.curve(id))
                    for (const auto* p : {&c->a, &c->b, &c->c})
                        if (!p->empty()) pts.push_back(*p);
        }
        if (pts.empty()) ok = false;
        for (const auto& p : pts) addConstraint("fix", {p});
    } else if (type == "midpoint") {
        if (pts.size() == 1 && lines.size() == 1 && n == 2) addConstraint(type, {pts[0], lines[0]});
        else ok = false;
    } else if (type == "symmetric") {
        if (pts.size() == 2 && lines.size() == 1 && n == 3) addConstraint(type, {pts[0], pts[1], lines[0]});
        else ok = false;
    } else {
        ok = false;
    }
    if (!ok) {
        history_.pop_back();
        static const std::map<std::string, const char*> need = {
            {"coincident", QT_TR_NOOP("Select two points, or a point and a curve")},
            {"horizontal", QT_TR_NOOP("Select lines, or two points")},
            {"vertical", QT_TR_NOOP("Select lines, or two points")},
            {"parallel", QT_TR_NOOP("Select two lines")},
            {"perpendicular", QT_TR_NOOP("Select two lines")},
            {"tangent", QT_TR_NOOP("Select a line and an arc or circle, or two arcs/circles")},
            {"equal", QT_TR_NOOP("Select two lines, or two arcs/circles")},
            {"concentric", QT_TR_NOOP("Select two arcs or circles")},
            {"fix", QT_TR_NOOP("Select points or curves to fix")},
            {"midpoint", QT_TR_NOOP("Select a point and a line")},
            {"symmetric", QT_TR_NOOP("Select two points and the line of symmetry")},
        };
        auto it = need.find(type);
        return it == need.end() ? tr("Unknown constraint") : tr(it->second);
    }
    if (!commit(tr("This constraint conflicts with the others, so it was not added"))) return tr("Conflicting constraint");
    return {};
}

QString SketchEditor::dimensionSelection(const QString& valueText) {
    std::vector<std::string> pts, lines, rounds;
    for (const auto& id : selection_) {
        if (sketch_.point(id)) pts.push_back(id);
        else if (const auto* c = sketch_.curve(id)) {
            if (c->type == sketch::CurveType::Line) lines.push_back(id);
            else if (c->type == sketch::CurveType::Circle || c->type == sketch::CurveType::Arc) rounds.push_back(id);
        }
    }
    const std::size_t n = selection_.size();
    std::string type;
    std::vector<std::string> refs;
    double current = 0;
    bool angle = false;
    auto P = [&](const std::string& id) { return sketch_.point(id); };
    if (n == 1 && lines.size() == 1) {
        const auto* c = sketch_.curve(lines[0]);
        type = "length";
        refs = lines;
        current = dist(P(c->a)->x, P(c->a)->y, P(c->b)->x, P(c->b)->y);
    } else if (n == 1 && rounds.size() == 1) {
        const auto* c = sketch_.curve(rounds[0]);
        type = c->type == sketch::CurveType::Circle ? "diameter" : "radius";
        refs = rounds;
        current = sketch_.radiusOf(*c) * (type == "diameter" ? 2 : 1);
    } else if (n == 2 && pts.size() == 2) {
        const auto *a = P(pts[0]), *b = P(pts[1]);
        const double dx = std::abs(b->x - a->x), dy = std::abs(b->y - a->y);
        refs = pts;
        if (dy < 1e-6 * std::max(1.0, dx)) type = "hdistance", current = dx;
        else if (dx < 1e-6 * std::max(1.0, dy)) type = "vdistance", current = dy;
        else type = "distance", current = std::hypot(dx, dy);
    } else if (n == 2 && pts.size() == 1 && lines.size() == 1) {
        const auto* c = sketch_.curve(lines[0]);
        const auto *p = P(pts[0]), *a = P(c->a), *b = P(c->b);
        const double lx = b->x - a->x, ly = b->y - a->y;
        current = std::abs(lx * (p->y - a->y) - ly * (p->x - a->x)) / std::max(std::hypot(lx, ly), 1e-9);
        type = "distance";
        refs = {pts[0], lines[0]};
    } else if (n == 2 && lines.size() == 2) {
        const auto *c1 = sketch_.curve(lines[0]), *c2 = sketch_.curve(lines[1]);
        const double ax = P(c1->b)->x - P(c1->a)->x, ay = P(c1->b)->y - P(c1->a)->y;
        const double bx = P(c2->b)->x - P(c2->a)->x, by = P(c2->b)->y - P(c2->a)->y;
        current = std::abs(std::atan2(ax * by - ay * bx, ax * bx + ay * by)) * 180 / pi;
        type = "angle";
        angle = true;
        refs = lines;
    } else {
        return tr("For a dimension select a line, an arc or circle, two points, a point and a line, or two lines");
    }
    if (current <= 1e-9 && !angle) return tr("The items are at the same place");
    if (valueText.isEmpty()) {
        askValue(type, refs, current, angle);
        return {};
    }
    pushUndo();
    setDimension(type, refs, valueText.toStdString());  // replaces a dimension already there
    selection_.clear();
    if (!commit(tr("This dimension conflicts with the other constraints, so it was not added")))
        return tr("Conflicting dimension");
    return {};
}

void SketchEditor::askValue(const std::string& type, const std::vector<std::string>& refs, double current, bool angle) {
    closePopup();
    auto* frame = new QFrame(viewport_->window(), Qt::Tool | Qt::FramelessWindowHint);
    frame->setFrameShape(QFrame::Box);
    theme::style(frame, "QFrame { background: {base}; border: 2px solid {accent}; border-radius: 4px; }");
    auto* row = new QHBoxLayout(frame);
    row->setContentsMargins(6, 4, 6, 4);
    static const std::map<std::string, const char*> names = {
        {"length", QT_TR_NOOP("Length")},         {"diameter", QT_TR_NOOP("Diameter")},
        {"radius", QT_TR_NOOP("Radius")},         {"distance", QT_TR_NOOP("Distance")},
        {"hdistance", QT_TR_NOOP("Horizontal")}, {"vdistance", QT_TR_NOOP("Vertical")},
        {"angle", QT_TR_NOOP("Angle")},
    };
    row->addWidget(new QLabel(tr(names.at(type)), frame));
    auto* edit = new QLineEdit(fmt(current) + (angle ? " deg" : " mm"), frame);
    edit->setObjectName("sketchDimensionInput");
    edit->setMinimumWidth(110);
    edit->selectAll();
    row->addWidget(edit);
    connect(edit, &QLineEdit::returnPressed, this, [this, edit, type, refs] {
        const QString text = edit->text().trimmed();
        closePopup();
        if (text.isEmpty()) return;
        pushUndo();
        setDimension(type, refs, text.toStdString());
        selection_.clear();
        if (!evaluate_ || !evaluate_(text, type == "angle")) {
            sketch_ = sketch::Sketch::fromJson(history_.back());
            history_.pop_back();
            emit message(tr("\"%1\" is not a valid value").arg(text));
            rebuild();
            emit changed();
            return;
        }
        commit(tr("This dimension conflicts with the other constraints, so it was not added"));
    });
    frame->adjustSize();
    QPoint at = QCursor::pos() + QPoint(16, 12);
    if (!viewport_->rect().contains(viewport_->mapFromGlobal(QCursor::pos())))
        at = viewport_->mapToGlobal(viewport_->rect().center());
    movePopupInside(frame, at);
    frame->show();
    frame->raise();
    frame->activateWindow();
    edit->setFocus();
    popup_ = frame;
    guardPopupKeys(frame);
    // Escape cancels.
    auto* esc = new QAction(frame);
    esc->setShortcut(Qt::Key_Escape);
    esc->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(esc, &QAction::triggered, this, [this] {
        closePopup();
        selection_.clear();
        rebuild();
        emit changed();
    });
    frame->addAction(esc);
}

// ----- Sizes typed while drawing -----

bool SketchEditor::keyPress(QKeyEvent* e) {
    if (!active_ || popup_) return false;
    const bool sizing = (tool_ == Tool::Line || tool_ == Tool::Rectangle || tool_ == Tool::Circle) && !placed_.empty();
    if (!sizing) return false;
    const QString t = e->text();
    if (t.size() == 1 && (t[0].isDigit() || t == "." || t == ",")) {
        askSize(t == "," ? QString(".") : t);
        return true;
    }
    if (e->key() == Qt::Key_Space) {  // the fields with the current sizes
        askSize({});
        return true;
    }
    return false;
}

std::vector<QLineEdit*> SketchEditor::sizeInputs() const {
    std::vector<QLineEdit*> out;
    if (!popup_) return out;
    for (const auto& e : sizeEdits_)
        if (e) out.push_back(e);
    return out;
}

bool SketchEditor::sizeTarget(double& x, double& y) const {
    const auto edits = sizeInputs();
    if (edits.empty() || placedPos_.empty() || !evaluate_) return false;
    auto value = [&](std::size_t i, bool angle) -> std::optional<double> {
        if (i >= edits.size()) return std::nullopt;
        return evaluate_(edits[i]->text().trimmed(), angle);
    };
    double x0 = placedPos_.front().first, y0 = placedPos_.front().second;
    if (tool_ == Tool::Line && !placed_.empty())
        if (const auto* p = sketch_.point(placed_.back())) x0 = p->x, y0 = p->y;
    if (tool_ == Tool::Line) {
        const auto l = value(0, false), a = value(1, true);
        if (!l || !a || *l <= 0) return false;
        x = x0 + *l * std::cos(*a), y = y0 + *l * std::sin(*a);
        return true;
    }
    if (tool_ == Tool::Rectangle) {
        const auto w = value(0, false), h = value(1, false);
        if (!w || !h || *w <= 0 || *h <= 0) return false;
        // Towards the cursor's side of the first corner.
        x = x0 + (sizeSignX_ < 0 ? -*w : *w), y = y0 + (sizeSignY_ < 0 ? -*h : *h);
        return true;
    }
    if (tool_ == Tool::Circle) {
        const auto d = value(0, false);
        if (!d || *d <= 0) return false;
        x = x0 + *d / 2, y = y0;
        return true;
    }
    return false;
}

void SketchEditor::askSize(const QString& firstText) {
    closePopup();
    sizeEdits_.clear();
    double x0 = placedPos_.empty() ? 0 : placedPos_.front().first, y0 = placedPos_.empty() ? 0 : placedPos_.front().second;
    if (tool_ == Tool::Line && !placed_.empty())
        if (const auto* p = sketch_.point(placed_.back())) x0 = p->x, y0 = p->y;
    const double mx = mouseX_, my = mouseY_;
    sizeSignX_ = mx < x0 ? -1 : 1;
    sizeSignY_ = my < y0 ? -1 : 1;
    auto num = [](double v) { return fmt(std::round(v * 100) / 100); };
    struct Field {
        QString label, value, unit;
    };
    std::vector<Field> fields;
    if (tool_ == Tool::Line) {
        double deg = std::atan2(my - y0, mx - x0) * 180 / M_PI;
        if (deg < 0) deg += 360;
        fields = {{tr("Length"), num(dist(x0, y0, mx, my)), tr("mm")}, {tr("Angle"), num(deg), QString::fromUtf8("°")}};
    } else if (tool_ == Tool::Rectangle) {
        fields = {{tr("Width"), num(std::abs(mx - x0)), tr("mm")}, {tr("Height"), num(std::abs(my - y0)), tr("mm")}};
    } else {
        fields = {{tr("Diameter"), num(2 * dist(x0, y0, mx, my)), tr("mm")}};
    }
    if (!firstText.isNull()) fields.front().value = firstText;

    auto* frame = new QFrame(viewport_->window(), Qt::Tool | Qt::FramelessWindowHint);
    frame->setFrameShape(QFrame::Box);
    theme::style(frame, "QFrame { background: {base}; border: 2px solid {accent}; border-radius: 4px; }"
                         "QLabel { border: none; }");
    auto* grid = new QGridLayout(frame);
    grid->setContentsMargins(6, 4, 6, 4);
    grid->setHorizontalSpacing(4);
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const int r = static_cast<int>(i);
        grid->addWidget(new QLabel(fields[i].label, frame), r, 0);
        auto* edit = new QLineEdit(fields[i].value, frame);
        edit->setObjectName(QString("sketchSizeInput%1").arg(r));
        edit->setMinimumWidth(80);
        grid->addWidget(edit, r, 1);
        grid->addWidget(new QLabel(fields[i].unit, frame), r, 2);
        sizeEdits_.push_back(edit);
        connect(edit, &QLineEdit::textChanged, this, [this] {
            double x, y;
            if (sizeTarget(x, y)) {
                mouseX_ = x, mouseY_ = y, mouseValid_ = true;
                lastSnap_ = {};
                rebuildRubber();
            }
        });
        connect(edit, &QLineEdit::returnPressed, this, [this] { applySize(); });
    }
    // How to use the fields goes to the status bar, so the popup stays small.
    emit message(tr("Tab: next field, Enter: apply, Esc: cancel"));
    for (auto& e : sizeEdits_) e->setToolTip(tr("Tab: next field, Enter: apply, Esc: cancel"));
    frame->adjustSize();
    QPoint at = QCursor::pos() + QPoint(16, 12);
    if (!viewport_->rect().contains(viewport_->mapFromGlobal(QCursor::pos())))
        at = viewport_->mapToGlobal(viewport_->rect().center());
    movePopupInside(frame, at);
    frame->show();
    frame->raise();
    frame->activateWindow();
    QLineEdit* first = sizeEdits_.front();
    first->setFocus();
    if (firstText.isNull()) first->selectAll();
    else first->end(false);
    popup_ = frame;
    guardPopupKeys(frame);
    auto* esc = new QAction(frame);
    esc->setShortcut(Qt::Key_Escape);
    esc->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(esc, &QAction::triggered, this, [this] {
        closePopup();
        rebuildRubber();
    });
    frame->addAction(esc);
    emit first->textChanged(first->text());  // preview the typed size right away
}

void SketchEditor::applySize() {
    double x, y;
    if (!sizeTarget(x, y)) {
        emit message(tr("Type a positive size, for example 25 or 1 in or width/2"));
        return;
    }
    std::vector<QString> texts;
    for (QLineEdit* e : sizeInputs()) texts.push_back(e->text().trimmed());
    closePopup();
    Snap s;
    s.x = x, s.y = y;
    const std::size_t before = sketch_.curves.size();
    const Tool tool = tool_;
    place(s);
    if (sketch_.curves.size() <= before) return;
    // The typed sizes stay as dimensions, so the shape keeps them.
    if (tool == Tool::Line) {
        setDimension("length", {sketch_.curves.back().id}, texts[0].toStdString());
    } else if (tool == Tool::Rectangle && sketch_.curves.size() >= before + 4) {
        setDimension("length", {sketch_.curves[before].id}, texts[0].toStdString());
        setDimension("length", {sketch_.curves[before + 1].id}, texts[1].toStdString());
    } else if (tool == Tool::Circle) {
        setDimension("diameter", {sketch_.curves.back().id}, texts[0].toStdString());
    }
    commit(tr("The typed size conflicts with the other constraints, so the shape was not added"));
}

void SketchEditor::askEditDimension(const std::string& constraintId) {
    const sketch::Constraint* k = nullptr;
    for (const auto& c : sketch_.constraints)
        if (c.id == constraintId) k = &c;
    if (!k) return;
    closePopup();
    auto* frame = new QFrame(viewport_->window(), Qt::Tool | Qt::FramelessWindowHint);
    frame->setFrameShape(QFrame::Box);
    theme::style(frame, "QFrame { background: {base}; border: 2px solid {accent}; border-radius: 4px; }");
    auto* row = new QHBoxLayout(frame);
    row->setContentsMargins(6, 4, 6, 4);
    static const std::map<std::string, const char*> names = {
        {"length", QT_TR_NOOP("Length")},         {"diameter", QT_TR_NOOP("Diameter")},
        {"radius", QT_TR_NOOP("Radius")},         {"distance", QT_TR_NOOP("Distance")},
        {"hdistance", QT_TR_NOOP("Horizontal")}, {"vdistance", QT_TR_NOOP("Vertical")},
        {"angle", QT_TR_NOOP("Angle")},
    };
    auto n = names.find(k->type);
    row->addWidget(new QLabel(n != names.end() ? tr(n->second) : QString::fromStdString(k->type), frame));
    auto* edit = new QLineEdit(QString::fromStdString(k->value), frame);
    edit->setObjectName("sketchDimensionInput");
    edit->setMinimumWidth(110);
    edit->selectAll();
    row->addWidget(edit);
    const std::string id = constraintId;
    connect(edit, &QLineEdit::returnPressed, this, [this, edit, id] {
        const QString text = edit->text().trimmed();
        closePopup();
        if (!text.isEmpty()) setDimensionValue(id, text);
        rebuild();
    });
    frame->adjustSize();
    QPoint at = QCursor::pos() + QPoint(16, 12);
    if (!viewport_->rect().contains(viewport_->mapFromGlobal(QCursor::pos())))
        at = viewport_->mapToGlobal(viewport_->rect().center());
    movePopupInside(frame, at);
    frame->show();
    frame->raise();
    frame->activateWindow();
    edit->setFocus();
    popup_ = frame;
    guardPopupKeys(frame);
    auto* esc = new QAction(frame);
    esc->setShortcut(Qt::Key_Escape);
    esc->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(esc, &QAction::triggered, this, [this] { closePopup(); });
    frame->addAction(esc);
}

// ----- Offset -----

void SketchEditor::startOffset(const std::string& curveId) {
    // The selected curves when the click is on one of them, otherwise the
    // chain of curves joined end to end with the clicked one.
    std::vector<std::string> ids;
    if (std::find(selection_.begin(), selection_.end(), curveId) != selection_.end()) {
        for (const auto& id : selection_)
            if (sketch_.curve(id)) ids.push_back(id);
    } else {
        std::set<std::string> in{curveId}, ends;
        auto addEnds = [&](const sketch::Curve& c) {
            if (c.type == sketch::CurveType::Line || c.type == sketch::CurveType::Arc) ends.insert({c.a, c.b});
        };
        addEnds(*sketch_.curve(curveId));
        for (bool grew = true; grew;) {
            grew = false;
            for (const auto& c : sketch_.curves) {
                if (in.count(c.id) || c.construction != sketch_.curve(curveId)->construction) continue;
                if (c.type != sketch::CurveType::Line && c.type != sketch::CurveType::Arc) continue;
                if (ends.count(c.a) || ends.count(c.b)) {
                    in.insert(c.id);
                    addEnds(c);
                    grew = true;
                }
            }
        }
        ids.push_back(curveId);
        for (const auto& c : sketch_.curves)
            if (in.count(c.id) && c.id != curveId) ids.push_back(c.id);
    }
    offsetIds_ = ids;
    offsetRef_ = curveId;
    offsetDist_ = 0;
    selection_ = ids;
    rebuild();
    emit changed();
    emit message(tr("Move the mouse to set the distance and click, or type it and press Enter"));
    askOffset();
}

double SketchEditor::offsetDistanceAt(double x, double y) const {
    const auto* ref = sketch_.curve(offsetRef_);
    auto it = samples_.find(offsetRef_);
    if (!ref || it == samples_.end()) return 0;
    auto pointOf = [&](const std::string& id) {
        const auto* p = sketch_.point(id);
        return p ? std::pair{p->x, p->y} : std::pair{0.0, 0.0};
    };
    if (ref->type == sketch::CurveType::Circle || ref->type == sketch::CurveType::Arc) {
        const auto [ox, oy] = pointOf(ref->c);
        return dist(x, y, ox, oy) - sketch_.radiusOf(*ref);
    }
    // Nearest point on the clicked curve.
    const auto& pts = it->second;
    double best = 1e300, qx = x, qy = y;
    for (std::size_t i = 1; i < pts.size(); ++i) {
        const double ax = pts[i - 1].first, ay = pts[i - 1].second, bx = pts[i].first, by = pts[i].second;
        const double dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
        const double t = l2 > 0 ? std::clamp(((x - ax) * dx + (y - ay) * dy) / l2, 0.0, 1.0) : 0;
        const double px = ax + t * dx, py = ay + t * dy;
        if (const double d = dist(x, y, px, py); d < best) best = d, qx = px, qy = py;
    }
    if (offsetIds_.size() == 1 && ref->type == sketch::CurveType::Line) {
        // A lone line: positive to its left (as offsetCurves does).
        const auto [ax, ay] = pointOf(ref->a);
        const auto [bx, by] = pointOf(ref->b);
        return ((bx - ax) * (y - ay) - (by - ay) * (x - ax)) >= 0 ? best : -best;
    }
    // Positive away from the middle of the curves, as offsetCurves measures.
    double mx = 0, my = 0;
    int n = 0;
    for (const auto& id : offsetIds_)
        if (const auto* c = sketch_.curve(id))
            for (const auto* pid : {&c->a, &c->b, &c->c})
                if (!pid->empty()) {
                    const auto [px, py] = pointOf(*pid);
                    mx += px, my += py, ++n;
                }
    if (n) mx /= n, my /= n;
    return ((x - qx) * (qx - mx) + (y - qy) * (qy - my)) >= 0 ? best : -best;
}

void SketchEditor::applyOffset(double distance) {
    closePopup();
    if (offsetIds_.empty() || std::abs(distance) < 1e-9) {
        resetDrawing();
        rebuildRubber();
        return;
    }
    pushUndo();
    const auto ids = sketch::offsetCurves(sketch_, offsetIds_, distance);
    resetDrawing();
    selection_ = ids;
    if (ids.empty()) {
        history_.pop_back();
        emit message(tr("Cannot offset by that distance"));
    }
    commit();
    rebuildRubber();
}

void SketchEditor::askOffset() {
    closePopup();
    auto* frame = new QFrame(viewport_->window(), Qt::Tool | Qt::FramelessWindowHint);
    frame->setFrameShape(QFrame::Box);
    theme::style(frame, "QFrame { background: {base}; border: 2px solid {accent}; border-radius: 4px; }");
    auto* row = new QHBoxLayout(frame);
    row->setContentsMargins(6, 4, 6, 4);
    row->addWidget(new QLabel(tr("Offset"), frame));
    auto* edit = new QLineEdit("0 mm", frame);
    edit->setObjectName("sketchOffsetInput");
    edit->setMinimumWidth(110);
    edit->selectAll();
    row->addWidget(edit);
    connect(edit, &QLineEdit::returnPressed, this, [this, edit] {
        const QString text = edit->text().trimmed();
        const auto v = evaluate_ ? evaluate_(text, false) : std::nullopt;
        if (!v) {
            emit message(tr("\"%1\" is not a valid value").arg(text));
            return;
        }
        applyOffset(*v);
    });
    frame->adjustSize();
    QPoint at = QCursor::pos() + QPoint(16, 12);
    if (!viewport_->rect().contains(viewport_->mapFromGlobal(QCursor::pos())))
        at = viewport_->mapToGlobal(viewport_->rect().center());
    movePopupInside(frame, at);
    frame->show();
    frame->raise();
    popup_ = frame;
    guardPopupKeys(frame);
    auto* esc = new QAction(frame);
    esc->setShortcut(Qt::Key_Escape);
    esc->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(esc, &QAction::triggered, this, [this] {
        closePopup();
        resetDrawing();
        rebuildRubber();
    });
    frame->addAction(esc);
}

// ----- Fillet -----

namespace {
// A rounding that looks reasonable on a corner nobody has rounded before:
// about a fifth of the shorter side, on a round number.
QString defaultFilletText(const sketch::Sketch& s, const std::string& corner) {
    double shortest = 1e18;
    for (const auto& c : s.curves) {
        if (c.type != sketch::CurveType::Line || (c.a != corner && c.b != corner)) continue;
        const auto *a = s.point(c.a), *b = s.point(c.b);
        if (a && b) shortest = std::min(shortest, std::hypot(b->x - a->x, b->y - a->y));
    }
    if (shortest > 1e17) return "1 mm";
    double r = niceStep(shortest * 0.2);
    if (r >= shortest * 0.45) r /= 2;
    return fmt(r) + " mm";
}

// Messages of sketch::filletGeometry, for translation.
[[maybe_unused]] const char* const kFilletErrors[] = {
    QT_TRANSLATE_NOOP("modeler::app::SketchEditor", "Only a corner between two lines can be rounded"),
    QT_TRANSLATE_NOOP("modeler::app::SketchEditor", "Only a corner where exactly two lines meet can be rounded"),
    QT_TRANSLATE_NOOP("modeler::app::SketchEditor", "The radius must be positive"),
    QT_TRANSLATE_NOOP("modeler::app::SketchEditor", "The lines at the corner are in line, so there is no corner to round"),
    QT_TRANSLATE_NOOP("modeler::app::SketchEditor", "The radius is too large for these lines"),
    QT_TRANSLATE_NOOP("modeler::app::SketchEditor", "A line at the corner has no length"),
    QT_TRANSLATE_NOOP("modeler::app::SketchEditor", "Select two lines"),
    QT_TRANSLATE_NOOP("modeler::app::SketchEditor", "The lines are parallel, so they have no corner"),
    QT_TRANSLATE_NOOP("modeler::app::SketchEditor",
                      "The lines meet at the end that would be kept, so there is no corner to round"),
};
}  // namespace

std::string SketchEditor::filletCornerAt(const QPointF& pos) const {
    double x, y;
    if (!toSketch(pos, x, y)) return {};
    std::string best;
    double bestD = tolerance(12);
    for (const auto& p : sketch_.points) {
        const double d = dist(x, y, p.x, p.y);
        if (d >= bestD) continue;
        // Only corners where exactly two lines meet (any radius small enough).
        if (!sketch::filletGeometry(sketch_, p.id, 1e-6)) continue;
        bestD = d;
        best = p.id;
    }
    return best;
}

std::optional<double> SketchEditor::filletRadius() const {
    QString text = filletText_;
    if (auto* in = popup_ ? popup_->findChild<QLineEdit*>("sketchFilletInput") : nullptr) text = in->text().trimmed();
    if (text.isEmpty() || !evaluate_) return std::nullopt;
    const auto v = evaluate_(text, false);
    if (!v || *v <= 0) return std::nullopt;
    return v;
}

void SketchEditor::askFillet(const std::string& corner, bool focus) {
    closePopup();
    filletCorner_ = corner;
    auto* frame = new QFrame(viewport_->window(), Qt::Tool | Qt::FramelessWindowHint);
    frame->setFrameShape(QFrame::Box);
    theme::style(frame, "QFrame { background: {base}; border: 2px solid {accent}; border-radius: 4px; }"
                         "QLabel { border: none; }");
    auto* grid = new QGridLayout(frame);
    grid->setContentsMargins(6, 4, 6, 4);
    grid->setHorizontalSpacing(4);
    grid->addWidget(new QLabel(tr("Radius"), frame), 0, 0);
    auto* edit = new QLineEdit(filletText_.isEmpty() ? defaultFilletText(sketch_, corner) : filletText_, frame);
    edit->setObjectName("sketchFilletInput");
    edit->setMinimumWidth(90);
    edit->selectAll();
    grid->addWidget(edit, 0, 1);
    emit message(tr("Drag the arrow (again and again) or type the radius. Enter or a click elsewhere: round, Esc: cancel"));
    edit->setToolTip(tr("Drag the arrow (again and again) or type the radius. Enter or a click elsewhere: round, Esc: cancel"));
    connect(edit, &QLineEdit::textChanged, this, [this] { rebuildRubber(); });
    connect(edit, &QLineEdit::textEdited, this, [this] { filletFollow_ = false; });  // typing wins over the mouse
    connect(edit, &QLineEdit::returnPressed, this, [this] { applyFillet(); });
    frame->adjustSize();
    // Outside the corner, so the field does not cover the way the arrow is dragged.
    QPoint at = viewport_->mapToGlobal(viewport_->rect().center());
    const auto g = sketch::filletGeometry(sketch_, corner, 1e-6);
    if (const auto* p = sketch_.point(corner); g && p) {
        const QPointF a = screenPos(p->x, p->y), inward = screenPos(p->x + g->bx, p->y + g->by) - a;
        const QPoint c = viewport_->mapToGlobal(a.toPoint());
        const int left = c.x() - frame->width() - 16, right = c.x() + 16;
        const int above = c.y() - frame->height() - 12, below = c.y() + 12;
        const int ox = inward.x() > 0 ? left : right, ix = inward.x() > 0 ? right : left;
        const int oy = inward.y() > 0 ? above : below, iy = inward.y() > 0 ? below : above;
        // Outside the corner if it fits in the view, else across one side of it.
        const QRect area(viewport_->mapToGlobal(QPoint(0, 0)), viewport_->size());
        at = QPoint(ox, oy);
        for (const QPoint& p : {QPoint(ox, oy), QPoint(ox, iy), QPoint(ix, oy), QPoint(ix, iy)})
            if (area.contains(QRect(p, frame->size()))) {
                at = p;
                break;
            }
    }
    movePopupInside(frame, at);
    frame->show();
    frame->raise();
    if (focus) {
        frame->activateWindow();
        edit->setFocus();
    }
    popup_ = frame;
    guardPopupKeys(frame);
    auto* esc = new QAction(frame);
    esc->setShortcut(Qt::Key_Escape);
    esc->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(esc, &QAction::triggered, this, [this] { cancelFillet(); });
    frame->addAction(esc);
    rebuildRubber();
}

void SketchEditor::applyFillet() {
    auto* in = popup_ ? popup_->findChild<QLineEdit*>("sketchFilletInput") : nullptr;
    if (!in || filletCorner_.empty()) return;
    const QString text = in->text().trimmed();
    const auto r = filletRadius();
    if (!r) {
        emit message(tr("\"%1\" is not a valid value").arg(text));
        return;
    }
    // A corner made from two lines already has its undo step.
    if (!filletPendingUndo_) pushUndo();
    const sketch::Json before = history_.back();
    std::string err;
    const std::string arc = sketch::filletCorner(sketch_, filletCorner_, *r, text.toStdString(), &err);
    // Corners picked together get the same radius, in one undo step.
    std::vector<std::string> arcs{arc};
    for (const auto& corner : filletBatch_) {
        if (arc.empty()) break;
        const std::string more = sketch::filletCorner(sketch_, corner, *r, text.toStdString(), &err);
        if (more.empty()) {
            arcs.clear();
            break;
        }
        arcs.push_back(more);
    }
    if (arc.empty() || arcs.empty()) {
        sketch_ = sketch::Sketch::fromJson(before);
        if (!filletPendingUndo_) history_.pop_back();
        emit message(tr(err.c_str()));
        rebuild();
        return;  // the field stays open to try another radius
    }
    for (const auto& a : arcs) sketch_.curve(a)->construction = sketch_.curve(a)->construction || construction_;
    filletBatch_.clear();
    filletPendingUndo_ = false;
    filletFollow_ = false;
    filletDragging_ = false;
    filletText_ = text;
    closePopup();
    filletCorner_.clear();
    hover_.clear();
    commit(tr("The rounding conflicts with the other constraints, so it was undone"));
    rebuildRubber();
}

double SketchEditor::filletAlong(const QPointF& pos) const {
    const auto g = sketch::filletGeometry(sketch_, filletCorner_, 1e-6);
    const auto* p = sketch_.point(filletCorner_);
    double x, y;
    if (!g || !p || !toSketch(pos, x, y)) return 0;
    return (x - p->x) * g->bx + (y - p->y) * g->by;
}

bool SketchEditor::filletHandleAt(const QPointF& pos) const {
    if (filletCorner_.empty()) return false;
    const auto r = filletRadius();
    const auto g = r ? sketch::filletGeometry(sketch_, filletCorner_, *r) : std::nullopt;
    const auto* p = sketch_.point(filletCorner_);
    if (!g || !p) return false;
    // The middle of the arc, where the arrow starts, and the arrow's tip.
    const double h = *r / g->sinHalf - *r, len = viewport_->pixelSize() * 28;
    const QPointF a = screenPos(p->x + g->bx * h, p->y + g->by * h);
    const QPointF b = screenPos(p->x + g->bx * (h + len), p->y + g->by * (h + len));
    return std::hypot(pos.x() - a.x(), pos.y() - a.y()) < 12 || std::hypot(pos.x() - b.x(), pos.y() - b.y()) < 12 ||
           segDist(pos.x(), pos.y(), a.x(), a.y(), b.x(), b.y()) < 6;
}

double SketchEditor::filletLimit() const {
    // The largest radius every corner being rounded allows. Corners rounded
    // together share lines: on each line the two roundings take
    // r / tan(half angle) each, and they must fit in its length.
    std::vector<std::string> corners{filletCorner_};
    corners.insert(corners.end(), filletBatch_.begin(), filletBatch_.end());
    std::map<std::string, double> use;  // line -> sum of 1 / tan(half angle)
    double limit = std::numeric_limits<double>::max();
    for (const auto& c : corners) {
        const auto g = sketch::filletGeometry(sketch_, c, 1e-6);
        if (!g) continue;
        limit = std::min(limit, g->maxRadius);
        const double s = std::clamp(g->sinHalf, 1e-9, 1.0), t = s / std::sqrt(std::max(1e-18, 1 - s * s));
        use[g->line1] += 1 / t;
        use[g->line2] += 1 / t;
    }
    if (corners.size() > 1)
        for (const auto& [line, k] : use) {
            const auto* l = sketch_.curve(line);
            const auto *a = l ? sketch_.point(l->a) : nullptr, *b = l ? sketch_.point(l->b) : nullptr;
            if (a && b && k > 0) limit = std::min(limit, dist(a->x, a->y, b->x, b->y) / k);
        }
    return limit;
}

void SketchEditor::filletRadiusFromMouse(const QPointF& pos, Qt::KeyboardModifiers mods) {
    const auto g = sketch::filletGeometry(sketch_, filletCorner_, 1e-6);
    auto* in = popup_ ? popup_->findChild<QLineEdit*>("sketchFilletInput") : nullptr;
    if (!g || !in) return;
    const double maxRadius = filletLimit();
    // The middle of the arc moves with the cursor along the bisector: it lies
    // r * (1 / sin(half angle) - 1) from the corner.
    const double k = 1 / g->sinHalf - 1;
    double r = filletBaseR_ + (filletAlong(pos) - filletBaseD_) / std::max(k, 1e-9);
    if (!(mods & Qt::ControlModifier)) {
        const double step = niceStep(viewport_->pixelSize() * 8 / std::max(k, 0.2));
        r = std::round(r / step) * step;
        while (r >= maxRadius && r > step) r -= step;  // a round value the lines allow
        if (r <= 0) r = step;
    }
    // Shown with 3 decimals: stay below the largest radius after rounding too.
    const double top = std::floor(maxRadius * 1000 - 1) / 1000;
    r = std::clamp(r, 1e-3, std::max(1e-3, top));
    in->setText(fmt(r) + " mm");  // textEdited is not emitted, so the mouse keeps control
}

void SketchEditor::beginFillet(const std::string& corner, bool dragging) {
    askFillet(corner, !dragging);  // while dragging the field must not take the mouse
    if (dragging) viewport_->setCursor(Qt::ClosedHandCursor);
    filletDragging_ = dragging;
    filletMoved_ = false;
    filletFollow_ = true;
    filletBaseR_ = filletRadius().value_or(0);
    filletBaseD_ = filletAlong(filletPressPos_);
}

void SketchEditor::cancelFillet() {
    closePopup();
    filletCorner_.clear();
    filletBatch_.clear();
    filletFirstLine_.clear();
    filletFollow_ = filletDragging_ = filletMoved_ = false;
    if (filletPendingUndo_) {
        filletPendingUndo_ = false;
        undo();  // the two lines go back to how they were
        if (!future_.empty()) future_.pop_back();  // and cancelling is not something to redo
    }
    rebuild();
    rebuildRubber();
}

bool SketchEditor::filletFromLines(const std::string& l1, double k1x, double k1y, const std::string& l2, double k2x,
                                   double k2y) {
    const std::size_t points = sketch_.points.size();
    pushUndo();
    std::string err;
    const std::string corner = sketch::cornerOfLines(sketch_, l1, l2, k1x, k1y, k2x, k2y, &err);
    if (corner.empty()) {
        history_.pop_back();
        emit message(tr(err.c_str()));
        return false;
    }
    if (sketch_.points.size() == points) {
        history_.pop_back();  // they already met at a shared end
    } else {
        filletPendingUndo_ = true;
        resolve();
    }
    selection_.clear();
    rebuild();
    emit changed();
    beginFillet(corner, false);
    return true;
}

QLineEdit* SketchEditor::dimensionInput() const {
    return popup_ ? popup_->findChild<QLineEdit*>("sketchDimensionInput") : nullptr;
}

void SketchEditor::movePopupInside(QWidget* popup, QPoint at) const {
    const QRect area(viewport_->mapToGlobal(QPoint(0, 0)), viewport_->size());
    const QSize s = popup->sizeHint().expandedTo(popup->size());
    at.setX(std::clamp(at.x(), area.left() + 4, std::max(area.left() + 4, area.right() - s.width() - 4)));
    at.setY(std::clamp(at.y(), area.top() + 4, std::max(area.top() + 4, area.bottom() - s.height() - 4)));
    popup->move(at);
}

void SketchEditor::guardPopupKeys(QWidget* popup) {
    for (QLineEdit* e : popup->findChildren<QLineEdit*>()) e->installEventFilter(this);
}

bool SketchEditor::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress) return QObject::eventFilter(watched, event);
    const int key = static_cast<QKeyEvent*>(event)->key();
    const bool enter = key == Qt::Key_Return || key == Qt::Key_Enter;
    if (!enter && key != Qt::Key_Escape) return QObject::eventFilter(watched, event);
    if (event->type() == QEvent::ShortcutOverride) {
        event->accept();  // deliver the key to the field instead of a shortcut
        return true;
    }
    if (key == Qt::Key_Escape && popup_) {
        for (QAction* a : popup_->actions())
            if (a->shortcut() == QKeySequence(Qt::Key_Escape)) {
                a->trigger();
                return true;
            }
        closePopup();
        rebuildRubber();
        return true;
    }
    return QObject::eventFilter(watched, event);  // Enter: the field emits returnPressed
}

void SketchEditor::closePopup() {
    sizeEdits_.clear();
    if (!filletCorner_.empty()) viewport_->unsetCursor();  // the fillet arrow's hand
    if (popup_) {
        popup_->hide();
        popup_->deleteLater();
    }
    popup_ = nullptr;
}

bool SketchEditor::setDimensionValue(const std::string& constraintId, const QString& text) {
    for (auto& k : sketch_.constraints) {
        if (k.id != constraintId) continue;
        if (!evaluate_ || !evaluate_(text, k.type == "angle")) {
            emit message(tr("\"%1\" is not a valid value").arg(text));
            return false;
        }
        pushUndo();
        k.value = text.toStdString();
        return commit(tr("This value conflicts with the other constraints"));
    }
    return false;
}

void SketchEditor::removeConstraint(const std::string& id) {
    pushUndo();
    sketch_.removeConstraint(id);
    commit();
}

void SketchEditor::toggleConstruction() {
    bool any = false;
    for (const auto& id : selection_)
        if (sketch_.curve(id)) any = true;
    if (!any) {
        setConstructionMode(!construction_);
        return;
    }
    pushUndo();
    for (const auto& id : selection_)
        if (auto* c = sketch_.curve(id)) c->construction = !c->construction;
    commit();
}

void SketchEditor::deleteSelection() {
    if (selection_.empty()) return;
    pushUndo();
    for (const auto& id : selection_) sketch_.remove(id);
    selection_.clear();
    commit();
}

// ----- Display -----

void SketchEditor::sampleCurves() {
    samples_.clear();
    for (const auto& [id, edge] : shapes_.edges) {
        BRepAdaptor_Curve c(TopoDS::Edge(edge));
        std::vector<std::pair<double, double>> pts;
        const int n = c.GetType() == GeomAbs_Line ? 1 : 72;
        for (int i = 0; i <= n; ++i) {
            const gp_Pnt p = c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * i / n);
            pts.push_back(sketch::toSketch(frame_, {p.X(), p.Y(), p.Z()}));
        }
        samples_[id] = std::move(pts);
    }
}

void SketchEditor::rebuild() {
    if (!active_) return;
    try {
        shapes_ = sketch::buildShapes(sketch_, frame_);
    } catch (const std::exception&) {
        shapes_ = {};
    }
    sampleCurves();
    const double dpr = viewport_->devicePixelRatioF();
    auto isSel = [&](const std::string& id) { return std::find(selection_.begin(), selection_.end(), id) != selection_.end(); };
    const bool failing = !solve_.converged;
    auto colorOf = [&](const std::string& id, bool construction) {
        if (isSel(id)) return kSelected;
        if (id == hover_) return kHover;
        if (failing && std::find(solve_.failing.begin(), solve_.failing.end(), id) != solve_.failing.end()) return kError;
        if (construction) return kConstr;
        return solve_.freeItems.count(id) ? kFree : fixedColor();
    };
    auto world = [&](double x, double y) {
        const kernel::Vec3 w = sketch::toWorld(frame_, x, y);
        return gp_Pnt(w.x, w.y, w.z);
    };

    updateGrid(false);

    // Profiles: light fill shows which regions are closed.
    {
        std::vector<occ::handle<AIS_InteractiveObject>> fills;
        if (!shapes_.profiles.empty()) {
            BRep_Builder bb;
            TopoDS_Compound c;
            bb.MakeCompound(c);
            for (const auto& p : shapes_.profiles) bb.Add(c, p.face);
            occ::handle<AIS_Shape> a = new AIS_Shape(c);
            a->SetColor(rgb(0.60, 0.80, 1.0));
            a->SetTransparency(0.65);
            a->Attributes()->SetFaceBoundaryDraw(false);
            a->Attributes()->SetupOwnShadingAspect();
            a->Attributes()->ShadingAspect()->Aspect()->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit);
            a->Attributes()->ShadingAspect()->SetColor(rgb(0.60, 0.80, 1.0));
            a->Attributes()->ShadingAspect()->SetTransparency(0.65);
            // Drawn on a face of a body: pulled towards the eye so the fill does
            // not flicker through the face.
            a->Attributes()->ShadingAspect()->Aspect()->SetPolygonOffsets(Aspect_POM_Fill, -1.0f, -4.0f);
            a->SetDisplayMode(AIS_Shaded);
            fills.push_back(a);
        }
        viewport_->setOverlay("sk-profiles", fills);
    }

    // Curves.
    {
        std::vector<occ::handle<AIS_InteractiveObject>> objs;
        for (const auto& c : sketch_.curves) {
            auto it = shapes_.edges.find(c.id);
            if (it == shapes_.edges.end()) continue;
            const Quantity_Color col = colorOf(c.id, c.construction);
            const double w = isSel(c.id) || c.id == hover_ ? 3.5 : 2.2;
            objs.push_back(lineObject(it->second, col, w, c.construction ? Aspect_TOL_DASH : Aspect_TOL_SOLID));
        }
        viewport_->setOverlay("sk-curves", objs);
    }

    // Points.
    {
        std::vector<occ::handle<AIS_InteractiveObject>> objs;
        for (const auto& p : sketch_.points) {
            if (!showPoints_ && !isSel(p.id) && p.id != hover_) continue;
            occ::handle<AIS_Shape> a = new AIS_Shape(BRepBuilderAPI_MakeVertex(world(p.x, p.y)).Vertex());
            const Quantity_Color col = colorOf(p.id, false);
            a->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_BALL, col, isSel(p.id) || p.id == hover_ ? 2.2 : 1.4));
            a->SetColor(col);
            a->SetZLayer(Graphic3d_ZLayerId_Topmost);
            objs.push_back(a);
        }
        viewport_->setOverlay("sk-points", objs);
    }

    // Dimensions and constraint glyphs.
    {
        std::vector<occ::handle<AIS_InteractiveObject>> objs;
        const double px = viewport_->pixelSize();
        auto mid = [&](const sketch::Curve& c) -> std::pair<double, double> {
            auto it = samples_.find(c.id);
            if (it == samples_.end() || it->second.empty()) return {0, 0};
            const auto& s = it->second;
            if (s.size() == 2) return {(s[0].first + s[1].first) / 2, (s[0].second + s[1].second) / 2};
            return s[s.size() / 2];
        };
        dimLabels_.clear();
        std::map<std::string, int> glyphCount;
        for (const auto& k : sketch_.constraints) {
            const bool bad = std::find(solve_.failing.begin(), solve_.failing.end(), k.id) != solve_.failing.end();
            // Hidden kinds are left out, unless they are what makes the sketch fail.
            if (!bad && (k.isDimension() ? !showDimensions_ : !showConstraints_)) continue;
            if (k.isDimension()) {
                double x = 0, y = 0;
                const sketch::Curve* c = sketch_.curve(k.refs.front());
                if (k.refs.size() == 1 && c) {
                    if (c->type == sketch::CurveType::Line) {
                        const auto *a = sketch_.point(c->a), *b = sketch_.point(c->b);
                        double nx = -(b->y - a->y), ny = b->x - a->x;
                        const double l = std::max(std::hypot(nx, ny), 1e-9);
                        x = (a->x + b->x) / 2 + nx / l * 16 * px;
                        y = (a->y + b->y) / 2 + ny / l * 16 * px;
                    } else {
                        const auto* o = sketch_.point(c->c);
                        const double r = sketch_.radiusOf(*c);
                        x = o->x + r * 0.7071;
                        y = o->y + r * 0.7071;
                    }
                } else {
                    // Between the items.
                    double sx = 0, sy = 0;
                    int n = 0;
                    for (const auto& r : k.refs) {
                        if (const auto* p = sketch_.point(r)) sx += p->x, sy += p->y, ++n;
                        else if (const auto* cc = sketch_.curve(r)) {
                            auto m = mid(*cc);
                            sx += m.first, sy += m.second, ++n;
                        }
                    }
                    if (n) x = sx / n, y = sy / n + 12 * px;
                    if (k.refs.size() == 2 && sketch_.point(k.refs[0]) && sketch_.point(k.refs[1])) {
                        const auto *a = sketch_.point(k.refs[0]), *b = sketch_.point(k.refs[1]);
                        objs.push_back(lineObject(BRepBuilderAPI_MakeEdge(world(a->x, a->y), world(b->x, b->y)).Edge(),
                                                  rgb(0.45, 0.50, 0.58), 1.0, Aspect_TOL_DOT));
                    }
                }
                dimLabels_.push_back({k.id, x, y});
                QString text = QString::fromStdString(k.value);
                const QString prefix = k.type == "diameter" ? QString(QChar(0x00D8)) : k.type == "radius" ? "R" : "";
                objs.push_back(makeLabel(" " + prefix + text + " ", world(x, y), bad ? kError : rgb(0.12, 0.16, 0.22), dpr, true));
            } else {
                static const std::map<std::string, const char*> glyph = {
                    {"horizontal", "H"}, {"vertical", "V"},  {"parallel", "//"},  {"perpendicular", "L"},
                    {"tangent", "T"},    {"equal", "="},     {"concentric", "O"}, {"fix", "F"},
                    {"midpoint", "M"},   {"symmetric", "S"}, {"pointOnCurve", "*"},
                };
                auto g = glyph.find(k.type);
                if (g == glyph.end()) continue;  // coincident: points share a place
                for (const auto& r : k.refs) {
                    double x, y;
                    if (const auto* c = sketch_.curve(r)) {
                        auto m = mid(*c);
                        x = m.first, y = m.second;
                    } else if (const auto* p = sketch_.point(r)) {
                        x = p->x, y = p->y;
                    } else {
                        continue;
                    }
                    // Side by side when an item has several glyphs.
                    const int i = glyphCount[r]++;
                    if (k.type == "fix" && sketch_.point(r) && r == sketch_.points.front().id) continue;  // origin
                    objs.push_back(makeLabel(QString::fromLatin1(g->second), world(x + (10 + 14 * i) * px, y - 10 * px),
                                             bad ? kError : rgb(0.30, 0.38, 0.50), dpr * 0.85, false));
                    if (k.type == "symmetric" || k.type == "midpoint" || k.type == "pointOnCurve") break;
                }
            }
        }
        viewport_->setOverlay("sk-labels", objs);
    }
    rebuildRubber();
}

// Grid and axes of the sketch plane: around the visible area, with a step
// that follows the zoom (about 20 px per cell, 1-2-5 steps, every fifth line
// darker). Rebuilt only when the step changes or the view leaves the grid.
void SketchEditor::updateGrid(bool force) {
    if (!active_) return;
    const double px = viewport_->pixelSize();
    const double step = gridStep(px);
    double cx = 0, cy = 0;
    if (!toSketch(QPointF(viewport_->width() / 2.0, viewport_->height() / 2.0), cx, cy)) cx = cy = 0;
    const double major = step * 5;
    cx = std::round(cx / major) * major;
    cy = std::round(cy / major) * major;
    // The scale in the corner: what one cell and one bold line step measure.
    {
        const QString text = tr("1 cell = %1 mm · bold lines every %2 mm").arg(fmt(step), fmt(step * 5));
        const double cell = step / px;
        if (text != legendText_ || std::abs(cell - legendCell_) > 0.5) {
            legendText_ = text;
            legendCell_ = cell;
            viewport_->setGridLegend(text, cell);
        }
    }
    updateRulers(major);
    const double half = px * std::hypot(viewport_->width(), viewport_->height()) / 2;
    int n = std::clamp(static_cast<int>(std::ceil(half / step)) + 10, 20, 200);
    n = (n + 4) / 5 * 5;
    if (!force && gridN_ > 0 && std::abs(step - gridStep_) < 1e-12 &&
        std::max(std::abs(cx - gridCx_), std::abs(cy - gridCy_)) + half <= (gridN_ - 2) * gridStep_)
        return;
    gridStep_ = step;
    gridCx_ = cx;
    gridCy_ = cy;
    gridN_ = n;

    auto world = [&](double x, double y) {
        const kernel::Vec3 w = sketch::toWorld(frame_, x, y);
        return gp_Pnt(w.x, w.y, w.z);
    };
    std::vector<occ::handle<AIS_InteractiveObject>> grid;
    BRep_Builder bb;
    TopoDS_Compound minor, major5;
    bb.MakeCompound(minor);
    bb.MakeCompound(major5);
    const double s = step;
    const double x0 = cx - n * s, x1 = cx + n * s, y0 = cy - n * s, y1 = cy + n * s;
    const long long kx = std::llround(cx / s), ky = std::llround(cy / s);
    for (int i = -n; i <= n; ++i) {
        // Lines through 0 are the axes, drawn below.
        if (kx + i != 0) bb.Add(i % 5 == 0 ? major5 : minor, BRepBuilderAPI_MakeEdge(world(cx + i * s, y0), world(cx + i * s, y1)).Edge());
        if (ky + i != 0) bb.Add(i % 5 == 0 ? major5 : minor, BRepBuilderAPI_MakeEdge(world(x0, cy + i * s), world(x1, cy + i * s)).Edge());
    }
    // Solid colours on the flat sketch background (see Viewport::setSketchLook):
    // every cell looks alike from top to bottom.
    const bool dark = theme::isDark();
    auto g1 = lineObject(minor, dark ? rgb(0.23, 0.25, 0.29) : rgb(0.87, 0.90, 0.93), 1.0, Aspect_TOL_SOLID);
    auto g2 = lineObject(major5, dark ? rgb(0.32, 0.35, 0.40) : rgb(0.76, 0.81, 0.87), 1.0, Aspect_TOL_SOLID);
    g1->SetZLayer(Graphic3d_ZLayerId_Default);
    g2->SetZLayer(Graphic3d_ZLayerId_Default);
    grid.push_back(g1);
    grid.push_back(g2);
    if (y0 < 0 && y1 > 0)
        grid.push_back(lineObject(BRepBuilderAPI_MakeEdge(world(x0, 0), world(x1, 0)).Edge(), rgb(0.85, 0.3, 0.3), 1.2,
                                  Aspect_TOL_DASH));
    if (x0 < 0 && x1 > 0)
        grid.push_back(lineObject(BRepBuilderAPI_MakeEdge(world(0, y0), world(0, y1)).Edge(), rgb(0.3, 0.65, 0.35), 1.2,
                                  Aspect_TOL_DASH));
    viewport_->setOverlay("sk-grid", grid);
}

// Rulers: where each bold grid line meets the top edge of the view (X values)
// or the left edge (Y values), its distance from the sketch origin. A screen
// edge is a straight line on the sketch plane too (also in perspective), so
// the crossing is found in sketch coordinates and lands exactly on the line.
void SketchEditor::updateRulers(double major) {
    const double w = viewport_->width(), h = viewport_->height();
    const double dpr = viewport_->devicePixelRatioF();
    struct Mark {
        double x, y;
        QString text;
    };
    std::vector<Mark> marks;
    // Along a screen segment a→b: the crossings with x = k·major (coord 0) or
    // y = k·major (coord 1), skipping those closer than `keepOut` px to the ends.
    auto along = [&](QPointF a, QPointF b, int coord, double keepA, double keepB) {
        double ax, ay, bx, by;
        if (!toSketch(a, ax, ay) || !toSketch(b, bx, by)) return;
        const double ua = coord == 0 ? ax : ay, ub = coord == 0 ? bx : by;
        if (std::abs(ub - ua) < 1e-12) return;
        const double lo = std::min(ua, ub), hi = std::max(ua, ub);
        const long long k0 = static_cast<long long>(std::ceil(lo / major)), k1 = static_cast<long long>(std::floor(hi / major));
        if (k1 - k0 > 200) return;
        for (long long k = k0; k <= k1; ++k) {
            const double v = k * major;
            const double t = (v - ua) / (ub - ua);
            const double x = ax + t * (bx - ax), y = ay + t * (by - ay);
            const QPointF s = screenPos(x, y);
            const double along = coord == 0 ? s.x() - std::min(a.x(), b.x()) : s.y() - std::min(a.y(), b.y());
            const double len = coord == 0 ? std::abs(b.x() - a.x()) : std::abs(b.y() - a.y());
            if (along < keepA || along > len - keepB) continue;
            marks.push_back({x, y, fmt(std::abs(v) < 1e-9 ? 0.0 : v)});
        }
    };
    along(QPointF(0, 12), QPointF(w, 12), 0, 40, 130);  // top: X values (the axis gizmo is top right)
    along(QPointF(18, 0), QPointF(18, h), 1, 30, 40);    // left: Y values (the scale is bottom left)
    QString key;
    for (const Mark& m : marks) {
        const QPointF s = screenPos(m.x, m.y);
        key += QStringLiteral("%1@%2,%3;").arg(m.text).arg(qRound(s.x())).arg(qRound(s.y()));
    }
    if (key == rulerKey_) return;
    rulerKey_ = key;
    std::vector<occ::handle<AIS_InteractiveObject>> objs;
    for (const Mark& m : marks) {
        const kernel::Vec3 p = sketch::toWorld(frame_, m.x, m.y);
        objs.push_back(makeLabel(" " + m.text + " ", gp_Pnt(p.x, p.y, p.z), rgb(0.35, 0.43, 0.55), dpr * 0.9, true));
    }
    viewport_->setOverlay("sk-rulers", objs);
}

void SketchEditor::rebuildRubber() {
    if (!active_) return;
    std::vector<occ::handle<AIS_InteractiveObject>> objs;
    auto world = [&](double x, double y) {
        const kernel::Vec3 w = sketch::toWorld(frame_, x, y);
        return gp_Pnt(w.x, w.y, w.z);
    };
    const gp_Dir n(frame_.normal.x, frame_.normal.y, frame_.normal.z);
    const gp_Dir xd(frame_.xDir.x, frame_.xDir.y, frame_.xDir.z);
    auto edge = [&](double ax, double ay, double bx, double by) {
        if (dist(ax, ay, bx, by) < 1e-9) return;
        objs.push_back(lineObject(BRepBuilderAPI_MakeEdge(world(ax, ay), world(bx, by)).Edge(), kRubber, 2.0, Aspect_TOL_DASH));
    };
    const double mx = mouseX_, my = mouseY_;
    if (mouseValid_) {
        auto posOf = [&](std::size_t i) -> std::pair<double, double> {
            if (i < placed_.size() && !placed_[i].empty())
                if (const auto* p = sketch_.point(placed_[i])) return {p->x, p->y};
            return i < placedPos_.size() ? placedPos_[i] : std::pair{0.0, 0.0};
        };
        switch (tool_) {
            case Tool::Line:
                if (!placed_.empty()) {
                    auto [x, y] = posOf(0);
                    edge(x, y, mx, my);
                }
                break;
            case Tool::Rectangle:
                if (!placed_.empty()) {
                    auto [x, y] = posOf(0);
                    edge(x, y, mx, y), edge(mx, y, mx, my), edge(mx, my, x, my), edge(x, my, x, y);
                }
                break;
            case Tool::Circle:
                if (!placed_.empty()) {
                    auto [x, y] = posOf(0);
                    const double r = dist(x, y, mx, my);
                    if (r > 1e-9)
                        objs.push_back(lineObject(BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(world(x, y), n, xd), r)).Edge(), kRubber,
                                                  2.0, Aspect_TOL_DASH));
                    edge(x, y, mx, my);
                }
                break;
            case Tool::Arc:
                if (placed_.size() == 1) {
                    auto [x, y] = posOf(0);
                    edge(x, y, mx, my);
                } else if (placed_.size() == 2) {
                    auto [ax, ay] = posOf(0);
                    auto [bx, by] = posOf(1);
                    try {
                        GC_MakeArcOfCircle mk(world(ax, ay), world(mx, my), world(bx, by));
                        if (mk.IsDone())
                            objs.push_back(lineObject(BRepBuilderAPI_MakeEdge(mk.Value()).Edge(), kRubber, 2.0, Aspect_TOL_DASH));
                    } catch (...) {
                    }
                }
                break;
            case Tool::Spline:
                if (!placed_.empty()) {
                    for (std::size_t i = 1; i < placed_.size(); ++i) {
                        auto [ax, ay] = posOf(i - 1);
                        auto [bx, by] = posOf(i);
                        edge(ax, ay, bx, by);
                    }
                    auto [x, y] = posOf(placed_.size() - 1);
                    edge(x, y, mx, my);
                }
                break;
            case Tool::Fillet: {
                // The arc the corner would get: the one being edited, else
                // the one under the cursor with the last radius used.
                const std::string corner = !filletCorner_.empty() ? filletCorner_ : hover_;
                if (corner.empty()) break;
                std::optional<double> r = filletRadius();
                if (!r && evaluate_) r = evaluate_(defaultFilletText(sketch_, corner), false);
                const auto g = r ? sketch::filletGeometry(sketch_, corner, *r) : std::nullopt;
                if (!g) break;
                sketch::Sketch only;
                auto addArcOf = [&](const sketch::FilletGeometry& fg) {
                    const std::string t1 = only.addPoint(fg.t1x, fg.t1y), t2 = only.addPoint(fg.t2x, fg.t2y),
                                      c = only.addPoint(fg.cx, fg.cy);
                    const double cross = (fg.t1x - fg.cx) * (fg.t2y - fg.cy) - (fg.t1y - fg.cy) * (fg.t2x - fg.cx);
                    if (cross > 0) only.addArc(c, t1, t2);
                    else only.addArc(c, t2, t1);
                };
                addArcOf(*g);
                if (!filletCorner_.empty())  // the corners picked together follow the same radius
                    for (const auto& more : filletBatch_)
                        if (const auto mg = sketch::filletGeometry(sketch_, more, *r)) addArcOf(*mg);
                try {
                    const auto sh = sketch::buildShapes(only, frame_);
                    for (const auto& [id, e] : sh.edges) objs.push_back(lineObject(e, kRubber, 2.0, Aspect_TOL_DASH));
                } catch (...) {
                }
                if (const auto* p = sketch_.point(corner); p && !filletCorner_.empty()) {
                    // The arrow to drag, from the middle of the arc into the
                    // corner's inside, and the radius beside its tip.
                    const double px = viewport_->pixelSize(), h = *r / g->sinHalf - *r, len = px * 28;
                    const double ax = p->x + g->bx * h, ay = p->y + g->by * h;
                    const double tx = ax + g->bx * len, ty = ay + g->by * len;
                    const Quantity_Color orange = rgb(0.95, 0.55, 0.10);
                    auto seg = [&](double x0, double y0, double x1, double y1) {
                        occ::handle<AIS_Shape> l =
                            lineObject(BRepBuilderAPI_MakeEdge(world(x0, y0), world(x1, y1)).Edge(), orange, 3.0, Aspect_TOL_SOLID);
                        l->SetZLayer(Graphic3d_ZLayerId_Topmost);
                        objs.push_back(l);
                    };
                    seg(ax, ay, tx, ty);
                    const double hl = px * 9, ca = std::cos(0.45), sa = std::sin(0.45);
                    for (double sgn : {1.0, -1.0})
                        seg(tx, ty, tx + hl * (-g->bx * ca + sgn * g->by * sa), ty + hl * (-sgn * g->bx * sa - g->by * ca));
                    occ::handle<AIS_Shape> grip = new AIS_Shape(BRepBuilderAPI_MakeVertex(world(ax, ay)).Vertex());
                    grip->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_BALL, orange, 2.5));
                    grip->SetZLayer(Graphic3d_ZLayerId_Topmost);
                    objs.push_back(grip);
                    objs.push_back(makeLabel(" R " + tr("%1 mm").arg(fmt(std::round(*r * 100) / 100)) + " ",
                                             world(tx + g->bx * px * 18, ty + g->by * px * 18), rgb(0.08, 0.32, 0.66),
                                             viewport_->devicePixelRatioF(), true));
                }
                break;
            }
            case Tool::Offset:
                if (!offsetIds_.empty() && std::abs(offsetDist_) > 1e-9) {
                    sketch::Sketch copy = sketch_;
                    const auto ids = sketch::offsetCurves(copy, offsetIds_, offsetDist_);
                    sketch::Sketch only;
                    only.points = copy.points;
                    for (const auto& id : ids)
                        if (const auto* c = copy.curve(id)) only.curves.push_back(*c);
                    try {
                        const auto sh = sketch::buildShapes(only, frame_);
                        for (const auto& [id, e] : sh.edges) objs.push_back(lineObject(e, kRubber, 2.0, Aspect_TOL_DASH));
                    } catch (...) {
                    }
                }
                break;
            default: break;
        }
        // Live sizes of what is being drawn (and of the curve under the
        // cursor), next to the shape, so the sizes are known before clicking.
        {
            const double px = viewport_->pixelSize();
            const double dpr = viewport_->devicePixelRatioF();
            auto num = [](double v) { return fmt(std::round(v * 100) / 100); };
            auto mm = [&](double v) { return tr("%1 mm").arg(num(v)); };
            // A boxed label at (x, y) moved by `off` pixels along (nx, ny).
            auto tag = [&](const QString& text, double x, double y, double nx = 0, double ny = 0, double off = 16) {
                objs.push_back(makeLabel(" " + text + " ", world(x + nx * off * px, y + ny * off * px), rgb(0.08, 0.32, 0.66),
                                         dpr, true));
            };
            // Beside a segment, on the side away from the cursor's turn.
            auto alongSegment = [&](const QString& text, double ax, double ay, double bx, double by) {
                const double l = dist(ax, ay, bx, by);
                if (l < 1e-9) return;
                tag(text, (ax + bx) / 2, (ay + by) / 2, -(by - ay) / l, (bx - ax) / l);
            };
            switch (tool_) {
                case Tool::Line:
                    if (!placed_.empty()) {
                        auto [x, y] = posOf(0);
                        const double deg = std::atan2(my - y, mx - x) * 180 / M_PI;
                        alongSegment(mm(dist(x, y, mx, my)) + QString::fromUtf8("  ∠ ") + num(deg < 0 ? deg + 360 : deg) +
                                         QString::fromUtf8("°"),
                                     x, y, mx, my);
                    }
                    break;
                case Tool::Rectangle:
                    if (!placed_.empty()) {
                        auto [x, y] = posOf(0);
                        if (std::abs(mx - x) > 1e-9) tag(mm(std::abs(mx - x)), (x + mx) / 2, std::min(y, my), 0, -1);
                        if (std::abs(my - y) > 1e-9) tag(mm(std::abs(my - y)), std::max(x, mx), (y + my) / 2, 1, 0, 30);
                    }
                    break;
                case Tool::Circle:
                    if (!placed_.empty()) {
                        auto [x, y] = posOf(0);
                        const double r = dist(x, y, mx, my);
                        alongSegment("R " + mm(r) + QString("  ") + QChar(0x00D8) + " " + num(2 * r), x, y, mx, my);
                    }
                    break;
                case Tool::Arc:
                    if (placed_.size() == 1) {
                        auto [x, y] = posOf(0);
                        alongSegment(mm(dist(x, y, mx, my)), x, y, mx, my);
                    } else if (placed_.size() == 2) {
                        auto [ax, ay] = posOf(0);
                        auto [bx, by] = posOf(1);
                        const double area2 = std::abs((bx - ax) * (my - ay) - (by - ay) * (mx - ax));
                        if (area2 > 1e-9) {
                            const double r = dist(ax, ay, bx, by) * dist(bx, by, mx, my) * dist(mx, my, ax, ay) / (2 * area2);
                            tag("R " + mm(r), mx, my, 1, 1, 22);
                        }
                    }
                    break;
                case Tool::Spline:
                    if (!placed_.empty()) {
                        auto [x, y] = posOf(placed_.size() - 1);
                        alongSegment(mm(dist(x, y, mx, my)), x, y, mx, my);
                    }
                    break;
                case Tool::Select:
                    if (!hover_.empty())
                        if (const auto* c = sketch_.curve(hover_)) {
                            const auto* a = sketch_.point(c->a);
                            const auto* b = sketch_.point(c->b);
                            const auto* o = sketch_.point(c->c);
                            QString text;
                            if (c->type == sketch::CurveType::Line && a && b) text = mm(dist(a->x, a->y, b->x, b->y));
                            else if (c->type == sketch::CurveType::Circle) text = "R " + mm(c->r);
                            else if (c->type == sketch::CurveType::Arc && a && o) text = "R " + mm(dist(o->x, o->y, a->x, a->y));
                            if (!text.isEmpty()) tag(text, mx, my, 1, 1, 22);
                        }
                    break;
                default: break;
            }
        }
        // Cursor marker while drawing.
        const bool drawing = tool_ != Tool::Select && tool_ != Tool::Dimension && tool_ != Tool::Trim &&
                             tool_ != Tool::Extend && tool_ != Tool::Project && tool_ != Tool::Offset &&
                             tool_ != Tool::Fillet;
        if (drawing) {
            occ::handle<AIS_Shape> a = new AIS_Shape(BRepBuilderAPI_MakeVertex(world(mx, my)).Vertex());
            a->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_PLUS, kRubber, 2.0));
            a->SetZLayer(Graphic3d_ZLayerId_Topmost);
            objs.push_back(a);
            // What the point snaps to: a ring on a point, a star in the middle
            // of a line, a cross on a curve.
            if (lastSnap_.kind) {
                const Aspect_TypeOfMarker m = lastSnap_.kind == 'p' ? Aspect_TOM_RING1
                                              : lastSnap_.kind == 'm' ? Aspect_TOM_O_STAR
                                                                         : Aspect_TOM_O_X;
                occ::handle<AIS_Shape> sm = new AIS_Shape(BRepBuilderAPI_MakeVertex(world(mx, my)).Vertex());
                sm->Attributes()->SetPointAspect(new Prs3d_PointAspect(m, rgb(0.95, 0.55, 0.10), 3.0));
                sm->SetZLayer(Graphic3d_ZLayerId_Topmost);
                objs.push_back(sm);
            }
        }
        // Guides to the points the cursor lines up with.
        if (drawing || dragging_) {
            for (const std::string* id : {&lastSnap_.alignX, &lastSnap_.alignY}) {
                const auto* p = id->empty() ? nullptr : sketch_.point(*id);
                if (!p || dist(p->x, p->y, mx, my) < 1e-9) continue;
                objs.push_back(lineObject(BRepBuilderAPI_MakeEdge(world(p->x, p->y), world(mx, my)).Edge(),
                                          rgb(0.95, 0.55, 0.10), 1.5, Aspect_TOL_DOT));
            }
        }
    }
    viewport_->setOverlay("sk-rubber", objs);
}

}  // namespace modeler::app
