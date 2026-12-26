// Interactive sketch editing in the viewport: drawing tools with snapping,
// selection and dragging (the solver keeps constraints while points move),
// constraints and dimensions. The editor works on a copy of the sketch; the
// main window stores it in the sketch feature when the user finishes.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/sketch/sketch.h"
#include "viewport.h"

#include <QObject>
#include <QPointer>

#include <functional>
#include <optional>
#include <string>
#include <vector>

class QKeyEvent;
class QLineEdit;
class QWidget;

namespace modeler::app {

class SketchEditor : public QObject, public ViewportTool {
    Q_OBJECT
public:
    enum class Tool { Select, Line, Rectangle, Circle, Arc, Spline, Point, Dimension, Trim, Extend, Offset, Project, Fillet };

    explicit SketchEditor(Viewport* viewport, QObject* parent = nullptr);
    ~SketchEditor() override;

    void begin(const kernel::Frame& frame, const sketch::Sketch& sketch);
    void end();
    bool isActive() const { return active_; }
    // Redraws the grid and the sketch in the colours of the current theme.
    void applyTheme() {
        if (!active_) return;
        updateGrid(true);
        rebuild();
    }

    const sketch::Sketch& sketch() const { return sketch_; }
    const kernel::Frame& frame() const { return frame_; }
    const sketch::SolveResult& solveResult() const { return solve_; }
    QString lastError() const { return error_; }

    // Expressions of dimensions (document parameters allowed).
    void setEvaluator(std::function<std::optional<double>(const QString& text, bool angle)> eval) {
        evaluate_ = std::move(eval);
    }

    void setTool(Tool tool);
    Tool tool() const { return tool_; }
    void setConstructionMode(bool on);
    bool constructionMode() const { return construction_; }

    // What the sketch shows and how points snap (the sketch options). Hidden
    // dimensions cannot be clicked; with snapping off points land where the
    // cursor is (as with Ctrl held), existing points still attract.
    void setShowConstraints(bool on);
    void setShowDimensions(bool on);
    void setShowPoints(bool on);  // off: only picked and hovered points are drawn
    void setSnap(bool on) { snap_ = on; }
    bool showConstraints() const { return showConstraints_; }
    bool showDimensions() const { return showDimensions_; }
    bool showPoints() const { return showPoints_; }
    bool snapEnabled() const { return snap_; }
    Viewport* viewport() const { return viewport_; }
    // The last cursor position on the sketch plane after snapping (sketch mm).
    bool cursorPosition(double& x, double& y) const {
        x = mouseX_, y = mouseY_;
        return mouseValid_;
    }

    // Selected point and curve ids.
    const std::vector<std::string>& selection() const { return selection_; }
    void setSelection(const std::vector<std::string>& ids);

    // Applies a constraint to the selection; returns an error text or empty.
    QString applyConstraint(const std::string& type);
    // Dimension for the selection (or empty string -> error text). `valueText`
    // empty asks the user in a popup next to the cursor.
    QString dimensionSelection(const QString& valueText = {});
    bool setDimensionValue(const std::string& constraintId, const QString& text);
    void removeConstraint(const std::string& id);
    void toggleConstruction();
    void deleteSelection();
    void finishCurrent();  // ends a line chain or spline being drawn

    bool canUndo() const { return !history_.empty(); }
    bool canRedo() const { return !future_.empty(); }
    void undo();
    void redo();

    // Widget position of a sketch point (x, y), for scripted input.
    QPointF screenPos(double x, double y) const;
    // The dimension popup, if open (scripted input types into it).
    QLineEdit* dimensionInput() const;

    // ViewportTool
    bool mousePress(const QPointF& pos, Qt::MouseButton button, Qt::KeyboardModifiers mods) override;
    bool mouseMove(const QPointF& pos, Qt::MouseButtons buttons, Qt::KeyboardModifiers mods) override;
    bool mouseRelease(const QPointF& pos, Qt::MouseButton button, Qt::KeyboardModifiers mods) override;
    bool mouseDoubleClick(const QPointF& pos) override;
    bool keyPress(QKeyEvent* e) override;
    // Size fields of the typed-size popup, if open (scripted input).
    std::vector<QLineEdit*> sizeInputs() const;
    QWidget* popupWidget() const { return popup_; }  // the open value field, if any
    double gridSpacing() const;  // spacing of the drawn sketch grid lines, mm (points snap to their crossings)

signals:
    void changed();      // geometry, constraints or selection
    void toolChanged();
    void message(const QString& text);  // feedback for the status line
    void activeChanged(bool active);    // a sketch session began or ended
    // The cursor moved over the sketch plane: where a click would place a
    // point (after snapping), in sketch coordinates (mm).
    void cursorMoved(double x, double y);

private:
    struct Snap {
        double x = 0, y = 0;
        std::string point;  // existing point snapped to
        std::string curve;  // line whose middle, or curve onto which, it snapped
        char kind = 0;      // 'p' point, 'm' middle of a line, 'o' on a curve, 0 none
        double snapX = 0, snapY = 0;
        // Existing points whose x (vertical guide) or y (horizontal guide)
        // the cursor lines up with.
        std::string alignX, alignY;
    };
    bool toSketch(const QPointF& pos, double& x, double& y) const;
    Snap snap(const QPointF& pos, Qt::KeyboardModifiers mods, const std::string& exclude = {}) const;
    std::string pick(const QPointF& pos) const;  // point or curve id under the cursor
    std::string pickCurve(const QPointF& pos) const;  // curve id under the cursor
    void startOffset(const std::string& curveId);
    double offsetDistanceAt(double x, double y) const;
    void applyOffset(double distance);
    void askOffset();
    // Fillet tool: the corner (point where two lines meet) under the cursor,
    // the radius popup and applying it.
    std::string filletCornerAt(const QPointF& pos) const;
    std::optional<double> filletRadius() const;  // popup value, else the last one used
    void askFillet(const std::string& corner, bool focus = true);
    void applyFillet();
    void beginFillet(const std::string& corner, bool dragging);
    void cancelFillet();  // closes the radius field; undoes a corner made from two lines
    bool filletFromLines(const std::string& l1, double k1x, double k1y, const std::string& l2, double k2x, double k2y);
    double filletLimit() const;  // largest radius all corners being rounded allow
    void filletRadiusFromMouse(const QPointF& pos, Qt::KeyboardModifiers mods);
    bool filletHandleAt(const QPointF& pos) const;  // on the arrow that drags the radius
    double filletAlong(const QPointF& pos) const;     // cursor distance from the corner along its bisector
    std::string pointFor(const Snap& s);         // existing or new point
    bool place(const Snap& s);                   // next point of the drawing tool
    // Sizes typed while drawing: a popup with the fields of the tool (line:
    // length and angle; rectangle: width and height; circle: diameter).
    void askSize(const QString& firstText);
    bool sizeTarget(double& x, double& y) const;  // the point the typed sizes give
    void applySize();
    void askEditDimension(const std::string& constraintId);
    void pushUndo();
    // Solves; on failure of a change, undoes it and reports `failMessage`.
    bool commit(const QString& failMessage = {});
    void resolve(std::optional<std::string> dragPoint = {}, double dx = 0, double dy = 0);
    void rebuild();          // all overlays
    void rebuildRubber();    // the shape being drawn
    void updateGrid(bool force);  // the sketch grid around the visible area
    void updateRulers(double major);  // distances of the bold grid lines at the view edges
    void addHV(const std::string& line);
    void addConstraint(const std::string& type, std::vector<std::string> refs, const std::string& value = {});
    // A dimension of this type on these items: changes the value of the one
    // already there, or adds it. Returns its id.
    std::string setDimension(const std::string& type, const std::vector<std::string>& refs, const std::string& value);
    void askValue(const std::string& type, const std::vector<std::string>& refs, double current, bool angle);
    void closePopup();
    // Enter and Esc in a popup field belong to the field, not to the main
    // window shortcuts (Enter there finishes the whole sketch).
    void guardPopupKeys(QWidget* popup);
    // Moves a popup to `at` (global), kept inside the viewport.
    void movePopupInside(QWidget* popup, QPoint at) const;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void resetDrawing();
    double tolerance(double pixels) const;
    void sampleCurves();

    Viewport* viewport_;
    bool active_ = false;
    kernel::Frame frame_;
    sketch::Sketch sketch_;
    sketch::SolveResult solve_;
    sketch::SketchShapes shapes_;
    std::map<std::string, std::vector<std::pair<double, double>>> samples_;  // curve polylines (sketch coords)
    QString error_;
    std::function<std::optional<double>(const QString&, bool)> evaluate_;
    std::vector<sketch::Json> history_;
    std::vector<sketch::Json> future_;  // undone states, for redo

    Tool tool_ = Tool::Select;
    bool construction_ = false;
    bool showConstraints_ = true, showDimensions_ = true, showPoints_ = true, snap_ = true;
    std::vector<std::string> selection_;
    std::string hover_;

    // Drawing state
    std::vector<std::string> placed_;  // points placed by the current tool
    std::vector<std::pair<double, double>> placedPos_;
    double mouseX_ = 0, mouseY_ = 0;
    bool mouseValid_ = false;
    std::string chainStart_;

    // Dragging
    std::string dragItem_;
    bool dragging_ = false;
    bool dragUndoPushed_ = false;
    QPointF pressPos_;
    std::vector<Snap> placedSnap_;  // how the placed points snapped (parallel to placedPos_)
    Snap lastSnap_;                  // under the cursor, for the snap marker
    struct DimLabel {
        std::string id;
        double x = 0, y = 0;
    };
    std::vector<DimLabel> dimLabels_;  // where dimension values are drawn
    std::vector<QPointer<QLineEdit>> sizeEdits_;
    int sizeSignX_ = 1, sizeSignY_ = 1;  // rectangle: side of the first corner the cursor was on
    double gridStep_ = 10;
    double gridCx_ = 0, gridCy_ = 0;
    int gridN_ = 0;  // half the number of cells; 0: not built
    QString legendText_;      // the grid scale shown in the corner
    double legendCell_ = 0;   // one cell, in pixels, as shown
    QString rulerKey_;        // the ruler labels as shown (text and pixel positions)

    // Offset: curves being offset, the clicked one, and the live distance.
    std::vector<std::string> offsetIds_;
    std::string offsetRef_;
    double offsetDist_ = 0;
    std::string filletCorner_;  // corner whose radius the popup edits
    std::vector<std::string> filletBatch_;  // more corners rounded with the same radius (picked together)
    QString filletText_;        // last radius typed (reused for the next corner)
    bool filletFollow_ = false;      // the radius follows the mouse
    bool filletDragging_ = false;    // button held since pressing the corner or the arrow
    bool filletMoved_ = false;       // the mouse moved during that press
    QPointF filletPressPos_;
    bool filletPendingUndo_ = false; // the corner was made from two lines (undone on cancel)
    std::string filletFirstLine_;    // first of two lines clicked, and where
    double filletKeepX_ = 0, filletKeepY_ = 0;
    double filletBaseR_ = 0, filletBaseD_ = 0;  // radius and cursor position when the drag began

    QPointer<QWidget> popup_;
};

}  // namespace modeler::app
