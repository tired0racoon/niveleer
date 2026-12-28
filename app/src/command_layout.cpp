// The table of the commands (command_layout.h), and the toolbar tabs and menus
// built from it.
// SPDX-License-Identifier: MIT
#include "command_layout.h"

#include "descriptor_ui.h"
#include "icons.h"
#include "main_window.h"
#include "ribbon.h"

#include <QAction>
#include <QActionGroup>
#include <QCoreApplication>
#include <QHash>
#include <QMenu>
#include <QMenuBar>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSettings>
#include <QTabWidget>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <functional>

namespace modeler::app {

namespace {

// "*extrude *sweep,loft move": buttons apart by spaces, the commands of one
// button joined by commas, * for a large one.
QList<CommandButton> buttons(const char* text) {
    QList<CommandButton> out;
    for (QString item : QString::fromLatin1(text).split(' ', Qt::SkipEmptyParts)) {
        CommandButton b;
        if (item.startsWith('*')) b.large = true, item.remove(0, 1);
        b.keys = item.split(',');
        out << b;
    }
    return out;
}

QString plain(QString s) {
    s.remove('&');
    if (s.endsWith("...")) s.chop(3);
    return s;
}

// The mouse wheel scrolls a page that is wider than the window even with
// every group folded (a very narrow window).
class WheelScrollsSideways : public QObject {
public:
    explicit WheelScrollsSideways(QScrollArea* area) : QObject(area), area_(area) {}
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() != QEvent::Wheel) return QObject::eventFilter(watched, event);
        QScrollBar* bar = area_->horizontalScrollBar();
        if (bar->maximum() <= 0) return false;
        const QPoint d = static_cast<QWheelEvent*>(event)->angleDelta();
        bar->setValue(bar->value() - (std::abs(d.x()) > std::abs(d.y()) ? d.x() : d.y()) / 2);
        return true;
    }

private:
    QScrollArea* area_;
};

}  // namespace

// ----- The table -----

QList<CommandTab> MainWindow::commandLayout() const {
    QList<CommandTab> tabs{
        {"Model", tr("Model"), tr("&Model"),
         {
             {"Sketch", tr("Sketch"), "sketch", buttons("*sketch")},
             {"Create", tr("Create"), "extrude", buttons("*extrude *revolve *sweep,loft *box,cylinder,sphere,cone,torus")},
             {"Modify", tr("Modify"), "fillet", buttons("*fillet,chamfer *shell *hole *draft")},
             {"Combine", tr("Combine"), "join", buttons("join cut intersect split split_face")},
             {"Arrange", tr("Arrange"), "move", buttons("move mirror pattern_rect,pattern_circ")},
             {"Construct", tr("Construct"), "construction_plane", buttons("construction_plane construction_axis construction_point")},
             {"Surface", tr("Surface"), "surface_loft",
              buttons("surface_extrude,surface_revolve,surface_loft patch stitch thicken offset_surface extend_surface,trim_surface")},
             {"Values", tr("Values"), "parameters", buttons("*parameters")},
         }},
        {"Parts", tr("Parts"), tr("P&arts"),
         {
             {"Fasteners", tr("Fasteners"), "cmd:fasteners.bolt_hole",
              buttons("*cmd:fasteners.bolt_hole *cmd:fasteners.thread *cmd:fasteners.insert_hole *cmd:fasteners.nut_trap")},
             {"Joints", tr("Joints"), "cmd:joints.snap_fit",
              buttons("*cmd:joints.snap_fit cmd:joints.dovetail cmd:joints.press_pin cmd:joints.living_hinge,cmd:joints.print_in_place_hinge")},
             {"Parts", tr("Purchased"), "cmd:parts.screw",
              buttons("*cmd:parts.screw,cmd:parts.nut,cmd:parts.washer,cmd:parts.insert "
                      "cmd:parts.bearing,cmd:parts.linear_bearing cmd:parts.profile,cmd:parts.corner_bracket "
                      "cmd:parts.stepper,cmd:parts.pulley,cmd:parts.rail")},
             {"Shapes", tr("Shapes"), "cmd:shapes.gear",
              buttons("*cmd:shapes.text *cmd:shapes.box_with_lid,cmd:shapes.gridfinity_bin,cmd:shapes.gridfinity_baseplate "
                      "cmd:shapes.gear cmd:shapes.knurl cmd:shapes.vent_grille cmd:shapes.magnet_pocket,cmd:shapes.bearing_pocket")},
             {"Mesh", tr("Mesh"), "cmd:mesh.boolean",
              buttons("cmd:mesh.boolean cmd:mesh.split_connectors mesh_to_brep cmd:mesh.lithophane,cmd:mesh.relief")},
             {"File", tr("From a File"), "import", buttons("*import")},
         }},
        {"Sketch", tr("Sketch"), {},
         {
             {"Draw", tr("Draw"), "line",
              buttons("*sketch:select-tool *sketch:line *sketch:rectangle *sketch:circle,sketch:arc *sketch:spline,sketch:point "
                      "*sketch:dimension")},
             {"SketchModify", tr("Modify"), "trim",
              buttons("sketch:trim sketch:extend sketch:offset sketch:sketch-fillet sketch:project sketch:construction")},
             {"Constrain", tr("Constrain"), "c-perpendicular",
              buttons("sketch:c-coincident sketch:c-horizontal sketch:c-vertical sketch:c-parallel sketch:c-perpendicular "
                      "sketch:c-tangent sketch:c-equal sketch:c-concentric sketch:c-midpoint sketch:c-symmetric sketch:c-fix"),
              true},
             {"SketchView", tr("On the Sketch"), "show-dimensions",
              buttons("sketch:show-constraints sketch:show-dimensions sketch:show-points sketch:snap sketch:look-at sketch:section"),
              true},
         }},
        {"Print", tr("Print"), tr("&Print"),
         {
             {"Printer", tr("Printer"), "print:printer", buttons("*print:printer *print:material *print:process print:profiles")},
             {"Plates", tr("Plates"), "print:view", buttons("*print:view *print:arrange *print:plates")},
             {"Position", tr("Position"), "print:lay-flat",
              buttons("*print:lay-flat *print:auto-orient print:rotate-left print:rotate-right print:exclude print:pin"), true},
             {"Check", tr("Check"), "analysis:check",
              buttons("*analysis:check *analysis:heatmap cmd:analysis.teardrop_hole cmd:analysis.thicken_faces "
                      "cmd:analysis.bed_chamfer")},
             {"Fit", tr("Fit Test"), "print:calibrate", buttons("*print:calibrate *cmd:print.tolerance_test")},
             {"Export", tr("Export"), "print:export-3mf", buttons("*print:open-slicer print:export-3mf print:export-zip export")},
         }},
        {"Show", tr("Show"), tr("Sho&w"),
         {
             {"Appearance", tr("Appearance"), "texture:color", buttons("*texture:color *texture:panel")},
             {"Pictures", tr("Pictures"), "render", buttons("*render")},
             {"Share", tr("Share"), "publish", buttons("*analysis:customize *publish")},
         }},
        {"View", tr("View"), tr("&View"),
         {
             {"Camera", tr("Camera"), "fit", buttons("*fit *home view-top view-front view-right perspective free-orbit")},
             {"Display", tr("Display"), "grid", buttons("*wireframe *grid")},
             {"Section", tr("Section"), "section", buttons("*section-1 section0 section1 section2 section-flip")},
             {"Select", tr("Select"), "select-auto", buttons("*select-auto select-body select-face select-edge")},
             {"Panels", tr("Panels"), "panels", buttons("*panels")},
         }},
    };

    // Commands of plugins that the table does not know.
    QSet<QString> known;
    for (const CommandTab& t : tabs)
        for (const CommandGroup& g : t.groups)
            for (const QString& k : g.keys()) known << k;
    for (const auto& d : commands_.all()) {
        const QString key = "cmd:" + QString::fromStdString(d.id);
        if (known.contains(key) || !actions_.count(key)) continue;
        const QString tabId = d.tab == "Print" || d.tab == "Show" || d.tab == "View" ? QString::fromStdString(d.tab) : "Parts";
        auto tab = std::find_if(tabs.begin(), tabs.end(), [&](const CommandTab& t) { return t.id == tabId; });
        const QString id = d.group.empty() ? QString("Commands") : QString::fromStdString(d.group);
        auto group = std::find_if(tab->groups.begin(), tab->groups.end(), [&](const CommandGroup& g) { return g.id == id; });
        if (group == tab->groups.end()) {
            tab->groups << CommandGroup{id, d.group.empty() ? tr("Commands") : descriptors::text(d.group), key, {}};
            group = tab->groups.end() - 1;
        }
        group->buttons << CommandButton{{key}, false};
    }
    return tabs;
}

// Names short enough for a button; the menus and tips keep the full ones.
QString MainWindow::commandCaption(const QString& key) const {
    static const QHash<QString, const char*> names = {
        {"box", QT_TR_NOOP("Box")},
        {"move", QT_TR_NOOP("Move")},
        {"split", QT_TR_NOOP("Split")},
        {"split_face", QT_TR_NOOP("Split Face")},
        {"thicken", QT_TR_NOOP("Thicken")},
        {"pattern_rect", QT_TR_NOOP("Grid Pattern")},
        {"pattern_circ", QT_TR_NOOP("Round Pattern")},
        {"surface_extrude", QT_TR_NOOP("Extrude Sheet")},
        {"surface_revolve", QT_TR_NOOP("Revolve Sheet")},
        {"surface_loft", QT_TR_NOOP("Loft Sheet")},
        {"offset_surface", QT_TR_NOOP("Offset")},
        {"extend_surface", QT_TR_NOOP("Extend")},
        {"trim_surface", QT_TR_NOOP("Trim")},
        {"mesh_to_brep", QT_TR_NOOP("Mesh to Solid")},
        {"cmd:fasteners.insert_hole", QT_TR_NOOP("Insert Hole")},
        {"cmd:joints.press_pin", QT_TR_NOOP("Press Pin")},
        {"cmd:joints.print_in_place_hinge", QT_TR_NOOP("Printed Hinge")},
        {"cmd:parts.insert", QT_TR_NOOP("Insert")},
        {"cmd:parts.bearing", QT_TR_NOOP("Bearing")},
        {"cmd:parts.linear_bearing", QT_TR_NOOP("Linear Bearing")},
        {"cmd:parts.profile", QT_TR_NOOP("Profile")},
        {"cmd:parts.corner_bracket", QT_TR_NOOP("Bracket")},
        {"cmd:parts.stepper", QT_TR_NOOP("Motor")},
        {"cmd:parts.pulley", QT_TR_NOOP("Pulley")},
        {"cmd:parts.rail", QT_TR_NOOP("Rail")},
        {"cmd:shapes.gridfinity_bin", QT_TR_NOOP("Grid Bin")},
        {"cmd:shapes.gridfinity_baseplate", QT_TR_NOOP("Grid Plate")},
        {"cmd:mesh.boolean", QT_TR_NOOP("Combine Meshes")},
        {"cmd:mesh.split_connectors", QT_TR_NOOP("Cut with Pins")},
        {"cmd:print.tolerance_test", QT_TR_NOOP("Test Piece")},
        {"cmd:analysis.teardrop_hole", QT_TR_NOOP("Teardrop Hole")},
        {"cmd:analysis.thicken_faces", QT_TR_NOOP("Thicken Wall")},
        {"cmd:analysis.bed_chamfer", QT_TR_NOOP("Bed Chamfer")},
        {"print:open-slicer", QT_TR_NOOP("To Slicer")},
        {"print:export-zip", QT_TR_NOOP("STL in ZIP")},
        {"print:calibrate", QT_TR_NOOP("Calibration")},
        {"export", QT_TR_NOOP("STEP and Others")},
        {"import", QT_TR_NOOP("Import")},
        {"section-1", QT_TR_NOOP("Whole")},
        {"section-flip", QT_TR_NOOP("Other Half")},
    };
    const char* name = names.value(key, nullptr);
    return name ? tr(name) : QString();
}

// ----- Toolbar tabs and menus -----

QList<QAction*> MainWindow::layoutActions(const QStringList& keys) const {
    QList<QAction*> out;
    for (const QString& k : keys)
        if (auto it = actions_.find(k); it != actions_.end() && it->second) out << it->second;
    return out;
}

int MainWindow::ribbonIndex(const QString& tab) const {
    for (int i = 0; i < ribbon_->count(); ++i)
        if (ribbon_->widget(i)->property("tabId").toString() == tab) return i;
    return -1;
}

void MainWindow::showRibbonTab(const QString& tab) {
    if (const int i = ribbonIndex(tab); i >= 0 && ribbon_->isTabVisible(i)) ribbon_->setCurrentIndex(i);
}

QString MainWindow::toolbarTabTitle(const QString& tab) const {
    for (const CommandTab& t : commandLayout())
        if (t.id == tab) return t.title;
    return tab;
}

void MainWindow::rebuildCommandBars() {
    for (const auto& [key, a] : actions_) {
        if (!a) continue;
        if (a->objectName().isEmpty()) a->setObjectName(key);
        if (icons::has(key)) a->setIcon(icons::icon(key));
        if (const QString c = commandCaption(key); !c.isEmpty()) a->setIconText(c);
        a->setProperty("ribbonTab", QVariant());
        a->setProperty("ribbonGroup", QVariant());
    }
    const QList<CommandTab> tabs = commandLayout();
    auto iconOf = [this](const QString& name) {
        const auto it = actions_.find(name);
        return icons::has(name) || it == actions_.end() ? icons::icon(name) : it->second->icon();
    };
    for (const CommandTab& t : tabs) {
        auto* page = new RibbonPage(t.id);
        for (const CommandGroup& g : t.groups) {
            QList<RibbonGroup::Item> items;
            for (const CommandButton& b : g.buttons) {
                const QList<QAction*> acts = layoutActions(b.keys);
                if (acts.isEmpty()) continue;
                items << RibbonGroup::Item{acts, b.large ? RibbonButton::Look::Large : RibbonButton::Look::Row};
                for (QAction* a : acts) {
                    a->setProperty("ribbonTab", t.title);
                    a->setProperty("ribbonGroup", g.title);
                    connect(a, &QAction::visibleChanged, this, &MainWindow::queueRibbonRefresh, Qt::UniqueConnection);
                }
            }
            if (!items.isEmpty()) page->add(new RibbonGroup(g.id, g.title, iconOf(g.icon), items, g.glyphs, page));
        }
        QScrollArea* scroll = nullptr;
        if (const int i = ribbonIndex(t.id); i >= 0) {
            scroll = static_cast<QScrollArea*>(ribbon_->widget(i));
            // Later: a button of the old page may be what started this.
            if (QWidget* old = scroll->takeWidget()) old->hide(), old->deleteLater();
        } else {
            scroll = new QScrollArea;
            scroll->setObjectName("ribbonScroll");
            scroll->setProperty("tabId", t.id);
            scroll->setFrameShape(QFrame::NoFrame);
            scroll->setWidgetResizable(true);
            scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            scroll->viewport()->installEventFilter(new WheelScrollsSideways(scroll));
            scroll->setFixedHeight(RibbonGroup::kHeight);
            ribbon_->addTab(scroll, t.title);
            if (t.id == "Sketch") ribbon_->setTabVisible(ribbon_->count() - 1, false);
        }
        scroll->setWidget(page);
    }
    buildMenus(tabs);
    updateAiButton();
    refreshRibbonTabs();
}

void MainWindow::queueRibbonRefresh() {
    if (ribbonQueued_) return;
    ribbonQueued_ = true;
    QTimer::singleShot(0, this, [this] {
        ribbonQueued_ = false;
        refreshRibbonTabs();
    });
}

void MainWindow::refreshRibbonTabs() {
    if (!ribbon_) return;
    for (int i = 0; i < ribbon_->count(); ++i) {
        auto* scroll = qobject_cast<QScrollArea*>(ribbon_->widget(i));
        auto* page = scroll ? qobject_cast<RibbonPage*>(scroll->widget()) : nullptr;
        if (!page) continue;
        page->setMinimumWidth(page->narrowest());
        const bool any = page->refresh();
        // The Sketch tab follows the sketch session; any other shows while it
        // has a group to show.
        if (page->property("tabId").toString() != "Sketch") ribbon_->setTabVisible(i, any);
    }
    // Never stay on a hidden tab.
    if (ribbon_->currentIndex() >= 0 && !ribbon_->isTabVisible(ribbon_->currentIndex()))
        for (int i = 0; i < ribbon_->count(); ++i)
            if (ribbon_->isTabVisible(i)) {
                ribbon_->setCurrentIndex(i);
                break;
            }
    // Submenus without a command that is there (a plugin switched off).
    for (QMenu* m : menuBar()->findChildren<QMenu*>()) {
        if (!m->property("commandGroup").isValid()) continue;
        bool any = false;
        for (QAction* a : m->actions()) any = any || (a->isVisible() && !a->isSeparator());
        m->menuAction()->setVisible(any);
    }
}

void MainWindow::fillTabMenu(QMenu* menu, const CommandTab& tab) {
    // A group of three or more commands is a submenu, a smaller one stands in
    // the menu itself.
    bool separate = false;
    for (const CommandGroup& g : tab.groups) {
        const QList<QAction*> acts = layoutActions(g.keys());
        if (acts.isEmpty()) continue;
        if (acts.size() >= 3) {
            if (separate) menu->addSeparator();
            separate = false;
            auto* sub = new QMenu(g.title, menu);
            sub->setProperty("commandGroup", g.id);
            sub->setIcon(icons::has(g.icon) || !actions_.count(g.icon) ? icons::icon(g.icon) : actions_.at(g.icon)->icon());
            for (QAction* a : acts) sub->addAction(a);
            menu->addMenu(sub);
        } else {
            if (!menu->isEmpty()) menu->addSeparator();
            for (QAction* a : acts) menu->addAction(a);
            separate = true;
        }
    }
}

void MainWindow::buildMenus(const QList<CommandTab>& tabs) {
    // The menus stay, what is in them is made anew.
    auto menuFor = [this](const QString& id, const QString& title) {
        for (QMenu* m : menuBar()->findChildren<QMenu*>(QString(), Qt::FindDirectChildrenOnly))
            if (m->property("menuId").toString() == id) {
                m->clear();
                for (QMenu* sub : m->findChildren<QMenu*>(QString(), Qt::FindDirectChildrenOnly)) sub->deleteLater();
                return m;
            }
        QMenu* m = menuBar()->addMenu(title);
        m->setProperty("menuId", id);
        return m;
    };
    auto addAll = [this](QMenu* m, const char* keys) {
        for (const QString& k : QString::fromLatin1(keys).split(' ', Qt::SkipEmptyParts)) {
            if (k == "|") m->addSeparator();
            else for (QAction* a : layoutActions({k})) m->addAction(a);
        }
    };
    addAll(menuFor("File", tr("&File")), "new open save saveas | new_project open_project | import export | quit");
    addAll(menuFor("Edit", tr("&Edit")), "undo redo | remove hide-selected | ai_ask search");
    for (const CommandTab& t : tabs) {
        if (t.menu.isEmpty()) continue;
        QMenu* menu = menuFor(t.id, t.menu);
        fillTabMenu(menu, t);
        if (t.id != "Model") continue;
        // The tools of the sketch, while one is edited (like their tab).
        for (const CommandTab& s : tabs)
            if (s.id == "Sketch") {
                sketchMenu_ = new QMenu(tr("Sketch Tools"), menu);
                sketchMenu_->setIcon(icons::icon("line"));
                fillTabMenu(sketchMenu_, s);
                const QList<QAction*> entries = menu->actions();
                menu->insertMenu(entries.size() > 1 ? entries[1] : nullptr, sketchMenu_);
                sketchMenu_->menuAction()->setVisible(sketchActive());
            }
    }

    QMenu* settings = menuFor("Settings", tr("&Settings"));
    addAll(settings, "preferences | plugins ai_settings |");
    QMenu* lang = settings->addMenu(tr("&Language"));
    auto* langGroup = new QActionGroup(lang);
    const QString current = QSettings().value("language", "auto").toString();
    for (auto [code, name] : {std::pair{"auto", tr("System default")}, std::pair{"en", QString("English")},
                              std::pair{"ru", QString::fromUtf8("Русский")}}) {
        QAction* a = lang->addAction(name);
        a->setCheckable(true);
        a->setChecked(current == code);
        langGroup->addAction(a);
        connect(a, &QAction::triggered, this, [this, c = QString(code)] { setLanguage(c); });
    }
    menuFor("Help", tr("&Help"))->addAction(tr("&About Niveleer"), this, &MainWindow::about);
}

// Where a command is found, for the search: its tab and group, else its menu.
QString MainWindow::commandPlace(QAction* action) const {
    const QString sep = QString::fromUtf8(" › ");
    if (const QString group = action->property("ribbonGroup").toString(); !group.isEmpty())
        return action->property("ribbonTab").toString() + sep + group;
    std::function<QString(QMenu*, const QString&)> scan = [&](QMenu* m, const QString& path) -> QString {
        for (QAction* a : m->actions()) {
            if (a == action) return path;
            if (a->menu())
                if (const QString p = scan(a->menu(), path + sep + plain(a->text())); !p.isEmpty()) return p;
        }
        return {};
    };
    for (QAction* top : menuBar()->actions())
        if (top->menu())
            if (const QString p = scan(top->menu(), plain(top->text())); !p.isEmpty()) return p;
    return {};
}

}  // namespace modeler::app
