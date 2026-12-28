// MainWindow: the selection page of the right-hand panel (shown when no
// command runs) and the commands that apply to the current selection, used by
// that page and by the viewport context menu.
// SPDX-License-Identifier: MIT
#include "main_window.h"
#include "theme.h"

#include "icons.h"
#include "viewport.h"

#include "modeler/features/model.h"

#include <TopExp_Explorer.hxx>

#include <QAction>
#include "dock_layout.h"
#include <QGridLayout>
#include <QLabel>
#include <QStackedWidget>
#include <QStatusBar>
#include <QToolButton>

#include <algorithm>
#include <QVBoxLayout>

namespace modeler::app {

using core::Json;

QWidget* MainWindow::createSelectionPanel() {
    selectionPanel_ = new QWidget(this);
    auto* v = new QVBoxLayout(selectionPanel_);
    v->setContentsMargins(10, 10, 10, 10);
    v->setSpacing(8);
    selectionTitle_ = new QLabel(selectionPanel_);
    QFont f = selectionTitle_->font();
    f.setPointSizeF(f.pointSizeF() * 1.15);
    f.setBold(true);
    selectionTitle_->setFont(f);
    v->addWidget(selectionTitle_);
    selectionInfo_ = new QLabel(selectionPanel_);
    selectionInfo_->setWordWrap(true);
    theme::style(selectionInfo_, "color: {strong};");
    v->addWidget(selectionInfo_);
    selectionActions_ = new QWidget(selectionPanel_);
    new QGridLayout(selectionActions_);
    selectionActions_->layout()->setContentsMargins(0, 0, 0, 0);
    v->addWidget(selectionActions_);
    v->addStretch(1);
    auto* tips = new QLabel(tr("<b>Selecting</b><br>Click: a face, an edge, a sketch region<br>Double-click: the whole body<br>Ctrl+click: add or remove<br>Shift+click: add<br>"
                               "Drag on empty space: select everything in the box<br>Esc: clear the selection"),
                            selectionPanel_);
    tips->setWordWrap(true);
    theme::style(tips, "color: {muted}; background: {panel}; border: 1px solid {border}; border-radius: 4px; padding: 6px;");
    v->addWidget(tips);
    return selectionPanel_;
}

void MainWindow::showIdlePanel() {
    if (!selectionPanel_) return;
    dockStack_->setCurrentWidget(selectionPanel_);
    panelDock_->setWindowTitle(tr("Selection"));
    if (panelDock_->isClosed()) DockLayout::open(panelDock_);
    updateSelectionPanel();
}

std::string MainWindow::SelectionContext::ref(const PickedItem& p) {
    return p.name.empty() ? p.bodyId : p.bodyId + "|" + p.name;
}

MainWindow::SelectionContext MainWindow::selectionContext() const {
    SelectionContext c;
    const auto sel = viewport_->selection();
    c.count = sel.size();
    auto addBody = [&](const std::string& id) {
        if (model_.body(id) && std::find(c.bodyIds.begin(), c.bodyIds.end(), id) == c.bodyIds.end()) c.bodyIds.push_back(id);
    };
    for (const auto& s : sel) {
        switch (s.kind) {
            case PickKind::Body: c.bodies.push_back(s); break;
            case PickKind::Face: c.faces.push_back(s); break;
            case PickKind::Edge: c.edges.push_back(s); break;
            case PickKind::Profile: c.profiles.push_back(s); break;
            case PickKind::Curve: c.curves.push_back(s); break;
            case PickKind::Plane: c.planes.push_back(s); break;
            case PickKind::Axis: c.axes.push_back(s); break;
            case PickKind::Point: c.points.push_back(s); break;
        }
    }
    for (const auto& b : c.bodies) addBody(b.bodyId);
    if (c.bodyIds.empty()) {
        for (const auto& f : c.faces) addBody(f.bodyId);
        for (const auto& e : c.edges) addBody(e.bodyId);
    }
    return c;
}

std::vector<std::string> MainWindow::contextEdges(const SelectionContext& c) const {
    std::vector<std::string> out;
    auto add = [&](const std::string& r) {
        if (std::find(out.begin(), out.end(), r) == out.end()) out.push_back(r);
    };
    for (const auto& e : c.edges) add(SelectionContext::ref(e));
    // A picked face stands for all of its edges (round the whole top, say).
    for (const auto& f : c.faces) {
        const kernel::Body* b = model_.body(f.bodyId);
        if (!b || f.shape.IsNull()) continue;
        for (TopExp_Explorer ex(f.shape, TopAbs_EDGE); ex.More(); ex.Next()) {
            const std::string n = kernel::nameOf(*b, ex.Current());
            if (!n.empty()) add(f.bodyId + "|" + n);
        }
    }
    return out;
}

std::string MainWindow::contextPlane(const SelectionContext& c) const {
    if (!c.planes.empty()) return SelectionContext::ref(c.planes.front());
    for (const auto& f : c.faces)
        if (const kernel::Body* b = model_.body(f.bodyId); b && kernel::planeOfFace(*b, f.name))
            return SelectionContext::ref(f);
    return {};
}

std::string MainWindow::contextAxis(const SelectionContext& c) const {
    if (!c.axes.empty()) return SelectionContext::ref(c.axes.front());
    for (const auto& list : {&c.edges, &c.curves})
        for (const auto& e : *list) {
            try {
                features::resolveAxis(SelectionContext::ref(e), model_.current());
                return SelectionContext::ref(e);
            } catch (const std::exception&) {
                // Not straight or round: not an axis.
            }
        }
    for (const auto& f : c.faces) {  // a round face: its axis
        try {
            features::resolveAxis(SelectionContext::ref(f), model_.current());
            return SelectionContext::ref(f);
        } catch (const std::exception&) {
        }
    }
    return {};
}

std::vector<QString> MainWindow::actionsForSelection() const {
    const SelectionContext c = selectionContext();
    std::vector<QString> keys;
    if (c.count == 0) return keys;
    auto add = [&](std::initializer_list<const char*> list) {
        for (const char* k : list)
            if (std::find(keys.begin(), keys.end(), QString(k)) == keys.end()) keys.push_back(k);
    };
    const bool onlyBodies = c.count == c.bodies.size();
    const bool surfaces = !c.bodyIds.empty() && std::all_of(c.bodyIds.begin(), c.bodyIds.end(), [this](const auto& id) {
        const kernel::Body* b = model_.body(id);
        return b && kernel::isSurface(*b);
    });
    // What the picked items are for, most specific first.
    if (!c.profiles.empty()) {
        add({"extrude", "revolve"});
        if (!c.curves.empty() || !c.edges.empty()) add({"sweep"});
        add({"loft"});
    }
    if (!c.faces.empty()) {
        add({"extrude"});
        if (c.faces.size() == 1 && !contextPlane(c).empty()) add({"sketch", "hole"});
        add({"fillet", "chamfer", "shell", "draft", "split_face"});
        if (c.faces.size() == 1) add({"construction_plane", "construction_axis"});
    }
    if (!c.edges.empty()) {
        add({"fillet", "chamfer", "surface_extrude", "patch"});
        if (c.edges.size() == 1) add({"construction_axis", "construction_point", "construction_plane"});
    }
    if (!c.curves.empty()) add({"surface_extrude", "surface_revolve", "surface_loft", "patch"});
    if (!c.planes.empty() && c.planes.size() == 1) add({"sketch", "construction_plane"});
    if (!c.axes.empty() || !c.points.empty()) add({"construction_plane", "construction_point"});
    // Body commands: for picked bodies, and for the bodies of picked faces or edges.
    if (!c.bodyIds.empty()) {
        if (surfaces) {
            if (c.bodyIds.size() >= 2) add({"stitch"});
            add({"thicken", "offset_surface", "extend_surface", "trim_surface", "mesh_to_brep", "move"});
        } else {
            if (c.bodyIds.size() >= 2) add({"join", "cut", "intersect"});
            add({"move"});
            if (!contextPlane(c).empty() || onlyBodies) add({"mirror"});
            if (!contextAxis(c).empty() || onlyBodies) add({"pattern_circ"});
            if (onlyBodies) add({"pattern_rect", "shell", "split"});
        }
        if (onlyBodies) add({"hide-selected", "remove"});
    }
    if (actions_.count("ai_ask")) add({"ai_ask"});  // the AI console: paste these references, ask
    return keys;
}

void MainWindow::updateSelectionPanel() {
    if (!selectionPanel_ || dockStack_->currentWidget() != selectionPanel_) return;
    const auto sel = viewport_->selection();
    selectionTitle_->setText(sel.empty() ? tr("Nothing selected") : tr("Selected: %n", nullptr, static_cast<int>(sel.size())));
    selectionInfo_->setText(sel.empty() ? tr("Click a body, a face or an edge, or pick a command on the toolbar.")
                                        : statusBar()->currentMessage());
    // Rebuild the command buttons: three per row, the same actions as the menus.
    auto* grid = static_cast<QGridLayout*>(selectionActions_->layout());
    while (QLayoutItem* item = grid->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    int i = 0;
    for (const QString& key : actionsForSelection()) {
        auto it = actions_.find(key);
        if (it == actions_.end()) continue;
        auto* b = new QToolButton(selectionActions_);
        b->setDefaultAction(it->second);
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setIconSize(QSize(26, 26));
        b->setAutoRaise(true);
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        b->setMinimumHeight(54);
        grid->addWidget(b, i / 3, i % 3);
        ++i;
    }
}

void MainWindow::removeSelectedBodies() {
    // Only bodies picked as a whole: a picked face is no reason to remove its body.
    Json ids = Json::array();
    for (const auto& s : selectionContext().bodies)
        if (model_.body(s.bodyId)) ids.push_back(s.bodyId);
    if (ids.empty()) return;
    endCommand();
    runCommand(tr("Remove bodies"), [&] { doc_.addFeature("remove", {{"bodies", ids}}); });
    viewport_->clearSelection();
}

}  // namespace modeler::app
