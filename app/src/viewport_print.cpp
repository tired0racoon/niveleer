// Print view in the viewport: bodies shown where they lie on the print beds,
// tinted with their print colour, dragged over the bed with the mouse.
// SPDX-License-Identifier: MIT
#include "viewport.h"

#include <QMouseEvent>
#include <QObject>

#include <cmath>

namespace modeler::app {

// Left-button input while the print view is on: a press on a body that may be
// dragged starts a move over the bed once the mouse travels a few pixels; a
// press released in place is an ordinary click (selection).
class PrintDragTool final : public QObject, public ViewportTool {
public:
    explicit PrintDragTool(Viewport* v) : QObject(v), v_(v) {}

    bool mousePress(const QPointF& pos, Qt::MouseButton button, Qt::KeyboardModifiers mods) override {
        if (button != Qt::LeftButton || (mods & (Qt::ControlModifier | Qt::ShiftModifier))) return false;
        PickedItem item;
        if (!v_->itemAt(pos, item) || item.bodyId.empty() || !v_->print_.placement.count(item.bodyId)) return false;
        if (v_->printCanDrag && !v_->printCanDrag(item.bodyId)) return false;
        double x = 0, y = 0;
        if (!v_->bedPoint(pos, x, y)) return false;
        pressed_ = true;
        dragging_ = false;
        body_ = item.bodyId;
        pressPos_ = pos;
        mods_ = mods;
        x0_ = x;
        y0_ = y;
        return true;
    }

    bool mouseMove(const QPointF& pos, Qt::MouseButtons buttons, Qt::KeyboardModifiers) override {
        if (!pressed_) return false;
        if (!(buttons & Qt::LeftButton)) {
            pressed_ = dragging_ = false;
            return false;
        }
        if (!dragging_ && (pos - pressPos_).manhattanLength() < 5) return true;
        double x = 0, y = 0;
        if (!v_->bedPoint(pos, x, y)) return true;
        if (!dragging_) {
            dragging_ = true;
            v_->setCursor(Qt::ClosedHandCursor);
        }
        dx_ = x - x0_;
        dy_ = y - y0_;
        if (v_->printDragged) v_->printDragged(body_, dx_, dy_, false);
        return true;
    }

    bool mouseRelease(const QPointF& pos, Qt::MouseButton button, Qt::KeyboardModifiers) override {
        if (!pressed_ || button != Qt::LeftButton) return false;
        pressed_ = false;
        if (dragging_) {
            dragging_ = false;
            v_->unsetCursor();
            if (v_->printDragged) v_->printDragged(body_, dx_, dy_, true);
        } else {
            v_->replayClick(pressPos_, mods_);
        }
        (void)pos;
        return true;
    }

private:
    Viewport* v_;
    bool pressed_ = false, dragging_ = false;
    std::string body_;
    QPointF pressPos_;
    Qt::KeyboardModifiers mods_;
    double x0_ = 0, y0_ = 0, dx_ = 0, dy_ = 0;
};

void Viewport::setPrintView(bool on, const std::map<std::string, gp_Trsf>& placement,
                            const std::map<std::string, Quantity_Color>& tints) {
    if (!view_) initViewer();
    const bool changed = on != print_.on;
    print_.on = on;
    print_.placement = on ? placement : std::map<std::string, gp_Trsf>{};
    print_.tints = on ? tints : std::map<std::string, Quantity_Color>{};
    if (!on) print_.locations.clear();
    if (!print_.tool) print_.tool = new PrintDragTool(this);
    if (on && !tool_) setTool(print_.tool);
    if (!on && tool_ == print_.tool) setTool(nullptr);
    if (changed) {
        // The ground grid and the origin axes belong to the design; the beds
        // carry their own grid.
        groundSuppressed_ = on;
        applyGrid();
    }
}

std::vector<kernel::Body> Viewport::printPlaced(const std::vector<kernel::Body>& bodies) {
    if (!print_.on) return bodies;
    // Keep a tool installed while the view is on (a sketch session takes it
    // and gives it back as nullptr).
    if (!tool_ && print_.tool) setTool(print_.tool);
    std::vector<kernel::Body> out;
    out.reserve(bodies.size());
    for (const auto& b : bodies) {
        auto it = print_.placement.find(b.id);
        if (it == print_.placement.end() || b.shape.IsNull()) continue;
        // The same location object while the transform stays: the body keeps
        // its presentation (TopoDS_Shape::IsSame compares location objects).
        auto cached = print_.locations.find(b.id);
        bool same = cached != print_.locations.end();
        for (int r = 1; r <= 3 && same; ++r)
            for (int c = 1; c <= 4 && same; ++c)
                same = std::abs(cached->second.first.Value(r, c) - it->second.Value(r, c)) < 1e-9;
        if (!same) cached = print_.locations.insert_or_assign(b.id, std::pair{it->second, TopLoc_Location(it->second)}).first;
        kernel::Body moved = b;
        moved.shape = b.shape.Moved(cached->second.second);
        out.push_back(std::move(moved));
    }
    return out;
}

void Viewport::applyPrintLook() {
    if (!print_.on) return;
    for (auto& s : shown_) {
        auto it = print_.tints.find(s.body.id);
        if (it == print_.tints.end()) continue;
        Quantity_Color current;
        s.ais->Color(current);
        if (!current.IsEqual(it->second)) context_->SetColor(s.ais, it->second, false);
    }
}

void Viewport::setPrintOffset(const std::string& bodyId, const gp_Trsf& offset) {
    if (!context_) return;
    for (auto& s : shown_) {
        if (s.body.id != bodyId) continue;
        context_->SetLocation(s.ais, TopLoc_Location(offset));
        placeDecorations(bodyId);
        break;
    }
    view_->Invalidate();
    update();
}

void Viewport::setPrintTint(const std::string& bodyId, const Quantity_Color& color) {
    if (!context_) return;
    print_.tints[bodyId] = color;
    for (auto& s : shown_) {
        if (s.body.id != bodyId) continue;
        context_->SetColor(s.ais, color, false);
        break;
    }
    view_->Invalidate();
    update();
}

void Viewport::redrawPrintView() {
    if (!view_) return;
    view_->Invalidate();
    update();
}

bool Viewport::bedPoint(const QPointF& pos, double& x, double& y) const {
    return screenToPlane(pos, kernel::Frame{}, x, y);
}

}  // namespace modeler::app
