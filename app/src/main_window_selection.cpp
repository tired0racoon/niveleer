// MainWindow: the selection page of the right-hand panel (shown when no
// command runs) and the commands that apply to the current selection, used by
// that page and by the viewport context menu.
// SPDX-License-Identifier: MIT
#include "main_window.h"
#include "analysis_tools.h"
#include "customize_dialog.h"
#include "panel_kit.h"
#include "print_workspace.h"
#include "selection_panel.h"
#include "viewport.h"

#include "modeler/features/model.h"
#include "modeler/mesh/color.h"

#include <TopExp_Explorer.hxx>

#include <QAction>
#include "dock_layout.h"
#include <QLocale>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStatusBar>

#include <algorithm>
#include <array>

namespace modeler::app {

using core::Json;

QWidget* MainWindow::createSelectionPanel() {
    selectionPage_ = new SelectionPanel(this);
    connect(selectionPage_, &SelectionPanel::renamed, this, [this](const QString& name) {
        const auto ids = selectionContext().bodyIds;
        if (ids.size() != 1) return;
        runCommand(tr("Rename body"), [&] { doc_.setBodyName(ids.front(), name.toStdString()); });
        updateSelectionPanel();
    });
    connect(selectionPage_, &SelectionPanel::colorChosen, this, [this](const QColor& color) {
        analysis_->applyColor({}, selectionContext().bodyIds, color);
        updateSelectionPanel();
    });
    connect(selectionPage_, &SelectionPanel::materialChosen, this, [this](const QString& preset) {
        const auto ids = selectionContext().bodyIds;
        runCommand(tr("Material"), [&] {
            Json render = doc_.extra("render");
            if (!render.is_object()) render = Json::object();
            Json& materials = render["materials"];
            if (!materials.is_object()) materials = Json::object();
            for (const auto& id : ids) {
                if (!materials[id].is_object()) materials[id] = Json::object();
                materials[id]["preset"] = preset.toStdString();
            }
            doc_.setExtra("render", render);
        });
        updateSelectionPanel();
    });
    connect(selectionPage_, &SelectionPanel::hideRequested, this, [this] { actions_["hide-selected"]->trigger(); });
    selectionPanel_ = ui::scrolling(selectionPage_, this);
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
    const SelectionContext c = selectionContext();
    const auto number = [](double v, int decimals) { return QLocale().toString(v, 'f', decimals); };
    const auto precise = [](double v) { return QLocale().toString(v, 'g', 5); };
    SelectionPanel::Info info;
    info.count = static_cast<int>(c.count);
    if (c.count == 0) {
        info.title = tr("Nothing selected");
        info.kind = tr("Pick something in the view, or a command on the toolbar.");
    } else if (c.count == c.bodies.size()) {
        // Bodies: how large and how heavy.
        info.isBody = true;
        info.canRename = c.bodyIds.size() == 1;
        info.title = info.canRename ? objectName(c.bodyIds.front()) : tr("Bodies: %1").arg(c.bodyIds.size());
        gp_XYZ lo(1e300, 1e300, 1e300), hi(-1e300, -1e300, -1e300);
        double volume = 0;
        bool closed = true;
        for (const auto& id : c.bodyIds) {
            const kernel::Body* b = model_.body(id);
            if (!b || b->shape.IsNull()) continue;
            const auto [a, z] = kernel::boundingBox(*b);
            lo = {std::min(lo.X(), a.x), std::min(lo.Y(), a.y), std::min(lo.Z(), a.z)};
            hi = {std::max(hi.X(), z.x), std::max(hi.Y(), z.y), std::max(hi.Z(), z.z)};
            if (kernel::isSurface(*b)) closed = false;
            else volume += kernel::massProperties(*b).volume;
        }
        if (lo.X() <= hi.X()) {
            const gp_XYZ d = hi - lo;
            info.size = std::array<double, 3>{d.X(), d.Y(), d.Z()};
            info.facts << std::pair{tr("Size"), tr("%1 × %2 × %3 mm").arg(precise(d.X()), precise(d.Y()), precise(d.Z()))};
        }
        info.kind = info.canRename ? (closed ? tr("Solid body") : tr("Surface body")) : QString();
        if (closed) {
            info.facts << std::pair{tr("Volume"), tr("%1 cm³").arg(number(volume / 1000, 2))};
            const auto& m = print_->plan().material;
            const double grams = volume / 1000 * m.density;
            info.facts << std::pair{tr("Mass"), tr("%1 g, solid %2").arg(number(grams, grams < 10 ? 2 : 1), QString::fromStdString(m.name))};
        }
        // One colour and material for all, or none shown.
        const Json colors = doc_.extra(mesh::kColorsExtra), render = doc_.extra("render");
        const Json materials = render.is_object() ? render.value("materials", Json::object()) : Json::object();
        bool first = true;
        for (const auto& id : c.bodyIds) {
            const auto rgba = mesh::bodyColor(colors, id);
            const QColor color = rgba ? QColor(rgba->r, rgba->g, rgba->b) : QColor();
            QString material = "plastic";
            if (materials.is_object() && materials.contains(id) && materials[id].is_object())
                material = QString::fromStdString(materials[id].value("preset", std::string("plastic")));
            if (first) info.color = color, info.material = material;
            if (color != info.color) info.color = QColor();
            if (material != info.material) info.material.clear();
            first = false;
        }
    } else {
        info.figure = c.faces.size() == c.count   ? "pick-face"
                      : c.edges.size() == c.count ? "pick-edge"
                      : c.planes.size() == c.count ? "pick-plane"
                      : c.axes.size() == c.count   ? "pick-axis"
                      : c.points.size() == c.count ? "pick-point"
                      : c.profiles.size() + c.curves.size() == c.count ? "pick-sketch"
                                                                       : "pick-many";
        const int n = static_cast<int>(c.count);
        info.title = c.faces.size() == c.count   ? (n == 1 ? tr("Face") : tr("Faces: %1").arg(n))
                     : c.edges.size() == c.count ? (n == 1 ? tr("Edge") : tr("Edges: %1").arg(n))
                     : c.planes.size() == 1 && n == 1 ? objectName(c.planes.front().bodyId)
                     : c.axes.size() == 1 && n == 1   ? objectName(c.axes.front().bodyId)
                     : c.points.size() == 1 && n == 1 ? objectName(c.points.front().bodyId)
                     : c.profiles.size() == c.count   ? (n == 1 ? tr("Sketch region") : tr("Sketch regions: %1").arg(n))
                     : c.curves.size() == c.count     ? (n == 1 ? tr("Sketch curve") : tr("Sketch curves: %1").arg(n))
                                                      : tr("Selected: %1").arg(n);
        info.kind = statusBar()->currentMessage();
        if (c.bodyIds.size() == 1) info.facts << std::pair{tr("Body"), objectName(c.bodyIds.front())};
    }
    selectionPage_->show(info);
    QList<QAction*> actions;
    for (const QString& key : actionsForSelection())
        // Hiding is the eye beside the name.
        if (const auto it = actions_.find(key); it != actions_.end() && !(info.isBody && key == "hide-selected")) actions << it->second;
    selectionPage_->setActions(actions);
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
