// U1 interface polish (stage E): the toolbar tabs with grouped commands and
// menus of related commands, the command search, the Sketch tab, the
// Finish and Cancel buttons of a mode, cursor coordinates while sketching,
// and the browser with its eye toggles and name filter.
// SPDX-License-Identifier: MIT
#include "main_window.h"

#include "command_panel.h"
#include "command_search.h"
#include "dock_layout.h"
#include <DockWidgetTab.h>
#include "timeline_list.h"
#include "icons.h"
#include "render_panel.h"
#include "sketch_editor.h"
#include "sketch_panel.h"
#include "smoke_kit.h"
#include "theme.h"
#include "panel_kit.h"
#include "interface_icons.h"
#include "viewport.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPainter>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QWheelEvent>
#include <QSettings>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace modeler::app {

namespace {

// Item data roles of the browser rows (as in main_window.cpp).
constexpr int kFeatureIdRole = Qt::UserRole + 1;
constexpr int kBodyIdRole = Qt::UserRole + 2;
constexpr int kOriginRole = Qt::UserRole + 3;

// Tabs from left to right; tabs of other names go before View.
// Tabs from left to right; tabs of other names go before View. The Insert
// tab of the generated commands may be named in the language of the interface.
int tabRank(const QString& tab) {
    if (tab == "Model") return 0;
    if (tab == "Insert" || tab == QCoreApplication::translate("modeler::app::MainWindow", "Insert")) return 5;
    if (tab == "Sketch") return 10;
    if (tab == "Print") return 20;
    if (tab == "View") return 40;
    return 30;
}

QString plain(QString s) {
    s.replace("&&", "\x01");
    s.remove('&');
    s.replace("\x01", "&");
    if (s.endsWith("...")) s.chop(3);
    return s;
}

// Coordinates as the user would type them: up to 3 decimals, no trailing zeros.
QString coord(double v) {
    if (std::abs(v) < 5e-4) v = 0;
    QString s = QString::number(v, 'f', 3);
    while (s.endsWith('0')) s.chop(1);
    if (s.endsWith('.')) s.chop(1);
    if (s.startsWith('-')) s.replace(0, 1, QChar(0x2212));  // a real minus sign
    return s;
}

// The mouse wheel over a toolbar tab that is wider than the window scrolls
// it sideways (the tab has no vertical scrolling).
class WheelScrollsSideways : public QObject {
public:
    explicit WheelScrollsSideways(QScrollArea* area) : QObject(area), area_(area) {}
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() != QEvent::Wheel) return QObject::eventFilter(watched, event);
        QScrollBar* bar = area_->horizontalScrollBar();
        if (bar->maximum() <= 0) return false;
        const QPoint d = static_cast<QWheelEvent*>(event)->angleDelta();
        const int delta = std::abs(d.x()) > std::abs(d.y()) ? d.x() : d.y();
        bar->setValue(bar->value() - delta / 2);
        return true;
    }

private:
    QScrollArea* area_;
};

const char* kRibbonSheet =
    "QTabWidget#ribbon::pane { border: none; }"
    "QTabWidget#ribbon::tab-bar { left: 4px; }"
    "QTabWidget#ribbon > QTabBar { background: transparent; }"
    "QTabWidget#ribbon > QTabBar::tab { padding: 5px 16px; margin: 0 2px 0 0; border: none;"
    "  border-bottom: 2px solid transparent; color: {muted}; background: transparent; }"
    "QTabWidget#ribbon > QTabBar::tab:selected { color: {text}; border-bottom: 2px solid {accent}; }"
    "QTabWidget#ribbon > QTabBar::tab:hover:!selected { color: {text}; border-bottom: 2px solid {border}; }"
    "QScrollArea#ribbonScroll, QWidget#ribbonPage { background: transparent; border: none; }"
    "QScrollArea#ribbonScroll QScrollBar:horizontal { height: 6px; background: transparent; }"
    "QScrollArea#ribbonScroll QScrollBar::handle:horizontal { background: {border}; border-radius: 3px; min-width: 30px; }"
    "QScrollArea#ribbonScroll QScrollBar::add-line, QScrollArea#ribbonScroll QScrollBar::sub-line { width: 0px; }"
    "QToolButton[ribbon=\"true\"] { border: 1px solid transparent; border-radius: 4px; padding: 1px 2px; }"
    "QToolButton[ribbon=\"true\"]:hover { background: {accentSoft}; border-color: {hintBorder}; }"
    "QToolButton[ribbon=\"true\"]:checked { background: {accentSoft}; border-color: {accent}; }"
    "QToolButton[ribbon=\"true\"]:pressed { background: {hintBorder}; }"
    "QToolButton[ribbon=\"true\"][popupMode=\"1\"] { padding-right: 13px; }"
    "QToolButton[ribbon=\"true\"]::menu-button { border: none; width: 12px; }"
    "QToolButton[ribbon=\"true\"]::menu-button:hover { background: {hintBorder}; border-radius: 3px; }";

}  // namespace

void setBrowserEye(QTreeWidgetItem* item, bool visible) {
    item->setIcon(1, uiIcon(visible ? "eye" : "eye-off"));
    item->setToolTip(1, visible ? QCoreApplication::translate("modeler::app::MainWindow", "Shown: click to hide")
                                : QCoreApplication::translate("modeler::app::MainWindow", "Hidden: click to show"));
    if (!item->data(0, kBrowserEditingRole).toBool())  // the sketch being edited keeps its accent
        item->setForeground(0, visible ? QBrush() : QBrush(theme::color(theme::Role::Subtle)));
}

// Widgets and state of the interface polish.
struct MainWindow::Interface : QObject {
    using QObject::QObject;
    CommandSearch* search = nullptr;
    QAction* searchAct = nullptr;
    QFrame* modeBar = nullptr;
    QAction* modeBarAction = nullptr;
    QLabel* modeTitle = nullptr;
    QToolButton* modeFinish = nullptr;
    QToolButton* modeCancel = nullptr;
    std::function<void()> onFinish, onCancel;
    bool modeQueued = false;
    QPointer<QWidget> tabBeforeSketch;
    QLineEdit* browserFilter = nullptr;
    QLabel* cursorLabel = nullptr;
};

// ----- Toolbar -----

void MainWindow::createToolbar() {
    if (!ui_) ui_ = new Interface(this);
    // Tabs of captioned groups: big buttons with text for the main commands,
    // small ones for the rest; related commands share a button with a menu.
    // Packages add their own groups through addToolbarGroup(); tabs appear on
    // first use, always in the order Model, Sketch, Print, View.
    QToolBar* tb = addToolBar(tr("Commands"));
    tb->setObjectName("commands");
    tb->setMovable(false);
    tb->setFloatable(false);
    theme::style(tb, "QToolBar#commands { spacing: 0px; padding: 0px 2px 2px 2px; border: none; "
                     "border-bottom: 1px solid {border}; }");
    ribbon_ = new QTabWidget(tb);
    ribbon_->setObjectName("ribbon");
    ribbon_->setDocumentMode(true);
    ribbon_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    theme::style(ribbon_, kRibbonSheet);
    tb->addWidget(ribbon_);

    // The command search, at the right of the tab row.
    ui_->search = new CommandSearch(
        [this] {
            // Where each command lives: its toolbar group, else its menu.
            std::map<QAction*, QString> menuOf;
            std::function<void(QMenu*, const QString&)> scan = [&](QMenu* m, const QString& path) {
                for (QAction* a : m->actions()) {
                    if (a->menu()) scan(a->menu(), path + QString::fromUtf8(" › ") + plain(a->text()));
                    else if (!menuOf.count(a)) menuOf[a] = path;
                }
            };
            for (QAction* top : menuBar()->actions())
                if (top->menu()) scan(top->menu(), plain(top->text()));
            std::vector<CommandSearch::Entry> out;
            for (const auto& [key, a] : actions_) {
                if (!a) continue;
                if (a->objectName().isEmpty()) a->setObjectName(key);
                QString group = a->property("ribbonGroup").toString();
                if (!group.isEmpty()) group = a->property("ribbonTab").toString() + QString::fromUtf8(" › ") + group;
                else if (auto it = menuOf.find(a); it != menuOf.end()) group = it->second;
                out.push_back({a, group});
            }
            return out;
        },
        ribbon_);
    auto* corner = new QWidget(ribbon_);
    auto* cl = new QHBoxLayout(corner);
    cl->setContentsMargins(0, 3, 6, 3);
    cl->addWidget(ui_->search);
    ribbon_->setCornerWidget(corner, Qt::TopRightCorner);
    ui_->searchAct = new QAction(tr("Search Commands"), this);
    ui_->searchAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_K));
    ui_->searchAct->setShortcutContext(Qt::WindowShortcut);
    connect(ui_->searchAct, &QAction::triggered, ui_->search, &CommandSearch::activate);
    addAction(ui_->searchAct);

    // Finish and Cancel of the active mode, at the right end of the toolbar.
    ui_->modeBar = new QFrame(tb);
    ui_->modeBar->setObjectName("modeBar");
    {
        auto* v = new QVBoxLayout(ui_->modeBar);
        v->setContentsMargins(10, 2, 6, 2);
        v->setSpacing(3);
        ui_->modeTitle = new QLabel(ui_->modeBar);
        ui_->modeTitle->setAlignment(Qt::AlignCenter);
        theme::style(ui_->modeTitle, "color: {muted}; font-size: 8pt;");
        v->addWidget(ui_->modeTitle);
        auto* row = new QHBoxLayout();
        row->setSpacing(6);
        ui_->modeFinish = new QToolButton(ui_->modeBar);
        ui_->modeFinish->setObjectName("modeFinish");
        ui_->modeFinish->setIcon(icons::icon("finish-sketch"));
        ui_->modeFinish->setIconSize(QSize(20, 20));
        ui_->modeFinish->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        ui_->modeFinish->setMinimumHeight(36);
        ui_->modeFinish->setCursor(Qt::PointingHandCursor);
        theme::style(ui_->modeFinish,
                     "QToolButton#modeFinish { background: {accent}; color: {base}; font-weight: bold; border: none; "
                     "border-radius: 5px; padding: 4px 14px; } QToolButton#modeFinish:hover { background: {info}; }");
        ui_->modeCancel = new QToolButton(ui_->modeBar);
        ui_->modeCancel->setObjectName("modeCancel");
        ui_->modeCancel->setIcon(uiIcon("cancel"));
        ui_->modeCancel->setIconSize(QSize(16, 16));
        ui_->modeCancel->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        ui_->modeCancel->setMinimumHeight(36);
        ui_->modeCancel->setText(tr("Cancel"));
        ui_->modeCancel->setCursor(Qt::PointingHandCursor);
        theme::style(ui_->modeCancel,
                     "QToolButton#modeCancel { border: 1px solid {border}; border-radius: 5px; padding: 4px 12px; "
                     "color: {text}; } QToolButton#modeCancel:hover { background: {accentSoft}; }");
        row->addWidget(ui_->modeFinish);
        row->addWidget(ui_->modeCancel);
        v->addLayout(row);
        v->addStretch(1);
        theme::style(ui_->modeBar, "QFrame#modeBar { border-left: 1px solid {border}; }");
        connect(ui_->modeFinish, &QToolButton::clicked, this, [this] {
            if (auto f = ui_->onFinish) f();
        });
        connect(ui_->modeCancel, &QToolButton::clicked, this, [this] {
            if (auto f = ui_->onCancel) f();
        });
    }
    ui_->modeBarAction = tb->addWidget(ui_->modeBar);
    ui_->modeBarAction->setVisible(false);

    for (auto& [key, a] : actions_)
        if (a && a->objectName().isEmpty()) a->setObjectName(key);
    using L = QList<QAction*>;
    auto A = [this](const char* key) { return actions_.at(key); };
    addToolbarItems("Model", tr("History"), {L{A("undo")}, L{A("redo")}}, GroupStyle::Icons);
    addToolbarItems("Model", tr("Sketch"), {L{A("sketch")}}, GroupStyle::Big);
    addToolbarItems("Model", tr("Create"),
                    {L{A("extrude")}, L{A("revolve")}, L{A("sweep"), A("loft")},
                     L{A("box"), A("cylinder"), A("sphere"), A("cone"), A("torus")}},
                    GroupStyle::Big);
    addToolbarItems("Model", tr("Modify"),
                    {L{A("fillet"), A("chamfer")}, L{A("shell")}, L{A("hole")}, L{A("draft")}}, GroupStyle::Big);
    addToolbarItems("Model", tr("Combine"), {L{A("join"), A("cut"), A("intersect")}, L{A("split"), A("split_face")}}, GroupStyle::Rows);
    addToolbarItems("Model", tr("Arrange"), {L{A("move")}, L{A("mirror")}, L{A("pattern_rect"), A("pattern_circ")}}, GroupStyle::Rows);
    addToolbarItems("Model", tr("Construct"),
                    {L{A("construction_plane"), A("construction_axis"), A("construction_point")}}, GroupStyle::Big);
    addToolbarItems("Model", tr("Surface"),
                    {L{A("surface_extrude")}, L{A("surface_revolve")}, L{A("surface_loft")}, L{A("patch")}, L{A("stitch")},
                     L{A("thicken")}, L{A("offset_surface")}, L{A("extend_surface")}, L{A("trim_surface")},
                     L{A("mesh_to_brep")}},
                    GroupStyle::Icons);
    addToolbarItems("Model", tr("Design"), {L{A("parameters")}, L{A("export"), A("import")}, L{A("render")}}, GroupStyle::Rows);

    addToolbarItems("View", tr("History"), {L{A("undo")}, L{A("redo")}}, GroupStyle::Icons);
    addToolbarItems("View", tr("Select"), {L{A("select-auto")}, L{A("select-body")}, L{A("select-face")}, L{A("select-edge")}},
                    GroupStyle::Icons);
    addToolbarItems("View", tr("View"), {L{A("fit")}, L{A("home")}, L{A("view-top"), A("view-front"), A("view-right")}}, GroupStyle::Big);
    addToolbarItems("View", tr("Display"), {L{A("wireframe")}, L{A("grid")}, L{A("perspective")}, L{A("free-orbit")}}, GroupStyle::Icons);
    ribbon_->setCurrentIndex(0);
}

QString MainWindow::toolbarTabTitle(const QString& tab) const {
    if (tab == "Model") return tr("Model");
    if (tab == "Sketch") return tr("Sketch");
    if (tab == "Print") return tr("Print");
    if (tab == "Insert") return tr("Insert");
    if (tab == "View") return tr("View");
    return tab;
}

QWidget* MainWindow::addToolbarGroup(const QString& tab, const QString& title, const QList<QAction*>& actions,
                                     bool compact) {
    QList<QList<QAction*>> items;
    for (QAction* a : actions) items << QList<QAction*>{a};
    return addToolbarItems(tab, title, items, compact ? GroupStyle::Icons : GroupStyle::Big);
}

QWidget* MainWindow::addToolbarItems(const QString& tab, const QString& title, const QList<QList<QAction*>>& items,
                                     GroupStyle style) {
    // The tab: a row of groups that scrolls sideways when the window is narrow.
    QWidget* page = nullptr;
    for (int i = 0; i < ribbon_->count(); ++i)
        if (ribbon_->widget(i)->property("tabId").toString() == tab) page = ribbon_->widget(i);
    if (!page) {
        auto* scroll = new QScrollArea;
        scroll->setObjectName("ribbonScroll");
        scroll->setProperty("tabId", tab);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        scroll->viewport()->installEventFilter(new WheelScrollsSideways(scroll));
        auto* inner = new QWidget;
        inner->setObjectName("ribbonPage");
        auto* row = new QHBoxLayout(inner);
        row->setContentsMargins(2, 2, 2, 0);
        row->setSpacing(0);
        row->addStretch(1);
        scroll->setWidget(inner);
        page = scroll;
        int at = ribbon_->count();
        for (int i = 0; i < ribbon_->count(); ++i)
            if (tabRank(ribbon_->widget(i)->property("tabId").toString()) > tabRank(tab)) {
                at = i;
                break;
            }
        const int current = ribbon_->currentIndex();
        QWidget* currentPage = ribbon_->currentWidget();
        ribbon_->insertTab(at, page, toolbarTabTitle(tab));
        // Inserting before the current tab must not switch tabs.
        if (current >= 0 && currentPage) ribbon_->setCurrentWidget(currentPage);
        // The tab row is as high as the tallest group.
        page->setMinimumHeight(94);  // the tallest group, and a thin scroll bar when the window is narrow
    }
    QWidget* inner = static_cast<QScrollArea*>(page)->widget();
    auto* row = static_cast<QHBoxLayout*>(inner->layout());

    auto* box = new QWidget(inner);
    box->setObjectName("toolbarGroup");
    box->setProperty("groupTitle", title);
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(4, 0, 4, 0);
    v->setSpacing(0);
    auto* grid = new QGridLayout();
    grid->setSpacing(1);
    int i = 0;
    const int n = static_cast<int>(items.size());
    const int perRow = style == GroupStyle::Icons ? (n + 1) / 2 : n;  // Rows: filled column by column
    for (const QList<QAction*>& item : items) {
        if (item.isEmpty() || !item.front()) continue;
        for (QAction* a : item) {
            if (a->property("ribbonGroup").toString().isEmpty()) {
                a->setProperty("ribbonGroup", title);
                a->setProperty("ribbonTab", toolbarTabTitle(tab));
            }
        }
        auto* b = new QToolButton(box);
        b->setProperty("ribbon", true);
        b->setAutoRaise(true);
        QAction* first = item.front();
        if (item.size() > 1) {
            // One button for related commands: it runs the last one used, the
            // arrow lists them all. Remembered between sessions.
            const QString key = "ui/toolbar/" + tab + "/" + title + "/" + QString::number(i);
            const QString last = QSettings().value(key).toString();
            for (QAction* a : item)
                if (!last.isEmpty() && a->objectName() == last) first = a;
            auto* menu = new QMenu(b);
            for (QAction* a : item) {
                menu->addAction(a);
                connect(a, &QAction::triggered, b, [b, a, key] {
                    if (b->defaultAction() == a) return;
                    b->setDefaultAction(a);
                    QSettings().setValue(key, a->objectName());
                });
            }
            b->setMenu(menu);
            b->setPopupMode(QToolButton::MenuButtonPopup);
        }
        b->setDefaultAction(first);
        b->setVisible(first->isVisible());
        connect(first, &QAction::changed, b, [b] {
            if (QAction* a = b->defaultAction()) b->setVisible(a->isVisible());
        });
        b->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
        // Wide enough for the longest name of the item: never cut short.
        int textWidth = 0;
        for (QAction* a : item) textWidth = std::max(textWidth, b->fontMetrics().horizontalAdvance(a->iconText()));
        // Room for the arrow of a menu: ours, or one the command brings (a
        // caller may make it a split button later).
        const bool withMenu = item.size() > 1 || std::any_of(item.begin(), item.end(), [](QAction* a) { return a->menu(); });
        const int menuWidth = withMenu ? 16 : 0;
        if (style == GroupStyle::Icons) {
            b->setToolButtonStyle(Qt::ToolButtonIconOnly);
            b->setIconSize(QSize(22, 22));
        } else if (style == GroupStyle::Rows) {
            b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            b->setIconSize(QSize(18, 18));
            b->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
            b->setMinimumWidth(18 + 6 + textWidth + 14 + menuWidth);
        } else {
            b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
            b->setIconSize(QSize(28, 28));
            b->setMinimumWidth(std::max(52, textWidth + 12 + menuWidth));
        }
        if (style == GroupStyle::Rows) grid->addWidget(b, i % 3, i / 3);
        else grid->addWidget(b, i / std::max(1, perRow), i % std::max(1, perRow));
        ++i;
    }
    v->addLayout(grid);
    v->addStretch(1);
    auto* caption = new QLabel(title, box);
    caption->setAlignment(Qt::AlignCenter);
    theme::style(caption, "color: {subtle}; font-size: 8pt; padding-top: 1px;");
    v->addWidget(caption);
    // Before the stretch; a thin separator between groups.
    if (row->count() > 1) {
        auto* sep = new QFrame(inner);
        sep->setFrameShape(QFrame::VLine);
        sep->setFrameShadow(QFrame::Plain);
        sep->setContentsMargins(0, 6, 0, 6);
        theme::style(sep, "color: {border};");
        row->insertWidget(row->count() - 1, sep);
    }
    row->insertWidget(row->count() - 1, box);
    // Tabs and separators follow the groups that come, go or hide. Later,
    // when everything is in place; posted to the window, so nothing runs
    // once it is gone.
    auto later = [this] { QTimer::singleShot(0, this, [this] { refreshRibbonTabs(); }); };
    connect(box, &QObject::destroyed, this, later);
    for (QToolButton* b : box->findChildren<QToolButton*>()) {
        QList<QAction*> acts = b->menu() ? b->menu()->actions() : QList<QAction*>{};
        if (QAction* a = b->defaultAction(); a && !acts.contains(a)) acts << a;
        for (QAction* a : acts) connect(a, &QAction::visibleChanged, this, later);
    }
    later();
    return box;
}

void MainWindow::refreshRibbonTabs() {
    if (!ribbon_) return;
    for (int i = 0; i < ribbon_->count(); ++i) {
        auto* scroll = qobject_cast<QScrollArea*>(ribbon_->widget(i));
        QWidget* inner = scroll ? scroll->widget() : nullptr;
        auto* row = inner ? qobject_cast<QHBoxLayout*>(inner->layout()) : nullptr;
        if (!row) continue;
        // A button shows while one of its commands does; a group while one
        // of its buttons does; a separator only between shown groups.
        int groups = 0;
        QWidget* separator = nullptr;
        for (int k = 0; k < row->count(); ++k) {
            QWidget* w = row->itemAt(k)->widget();
            if (!w) continue;
            if (w->objectName() == "toolbarGroup") {
                bool shown = false;
                for (QToolButton* b : w->findChildren<QToolButton*>()) {
                    QList<QAction*> acts = b->menu() ? b->menu()->actions() : QList<QAction*>{};
                    if (b->defaultAction()) acts << b->defaultAction();
                    const bool on = acts.isEmpty() ||
                                    std::any_of(acts.begin(), acts.end(), [](QAction* a) { return a->isVisible(); });
                    b->setHidden(!on);
                    shown = shown || on;
                }
                w->setHidden(!shown);
                if (shown) {
                    if (separator) separator->setHidden(false);
                    separator = nullptr;
                    ++groups;
                }
            } else if (qobject_cast<QFrame*>(w)) {
                w->setHidden(true);
                if (groups > 0) separator = w;
            }
        }
        // The Sketch tab follows the sketch session; any other shows while
        // it has a group to show.
        if (scroll->property("tabId").toString() != "Sketch") ribbon_->setTabVisible(i, groups > 0);
    }
    // Never stay on a hidden tab.
    if (ribbon_->currentIndex() >= 0 && !ribbon_->isTabVisible(ribbon_->currentIndex()))
        for (int i = 0; i < ribbon_->count(); ++i)
            if (ribbon_->isTabVisible(i)) {
                ribbon_->setCurrentIndex(i);
                break;
            }
}

// ----- Initialisation after the docks -----

void MainWindow::initInterface() {
    if (viewport_->objectName().isEmpty()) viewport_->setObjectName("viewport");

    // The Sketch tab: the tools of the sketch being edited, shown only then.
    for (const auto& [key, a] : sketchPanel_->actions()) actions_["sketch:" + key] = a;
    {
        using L = QList<QAction*>;
        using T = SketchEditor::Tool;
        auto tool = [this](T t) { return sketchPanel_->toolAction(t); };
        auto opt = [this](const char* k) { return sketchPanel_->optionAction(k); };
        addToolbarItems("Sketch", tr("Draw"),
                        {L{tool(T::Select)}, L{tool(T::Line)}, L{tool(T::Rectangle)}, L{tool(T::Circle), tool(T::Arc)},
                         L{tool(T::Spline), tool(T::Point)}, L{tool(T::Dimension)}},
                        GroupStyle::Big);
        addToolbarItems("Sketch", tr("Modify"),
                        {L{tool(T::Trim), tool(T::Extend)}, L{tool(T::Offset)}, L{tool(T::Fillet)}, L{tool(T::Project)},
                         L{opt("construction")}},
                        GroupStyle::Rows);
        QList<QList<QAction*>> cons;
        for (const char* c : {"coincident", "horizontal", "vertical", "parallel", "perpendicular", "tangent", "equal",
                              "concentric", "midpoint", "symmetric", "fix"})
            cons << L{sketchPanel_->constraintAction(c)};
        addToolbarItems("Sketch", tr("Constrain"), cons, GroupStyle::Icons);
        addToolbarItems("Sketch", tr("Show"), {L{opt("constraints")}, L{opt("dimensions")}, L{opt("points")}, L{opt("snap")}},
                        GroupStyle::Icons);
        addToolbarItems("Sketch", tr("View"), {L{opt("look-at")}, L{opt("section")}}, GroupStyle::Rows);
        for (int i = 0; i < ribbon_->count(); ++i)
            if (ribbon_->widget(i)->property("tabId").toString() == "Sketch") ribbon_->setTabVisible(i, false);
    }
    connect(sketchEditor_, &SketchEditor::activeChanged, this, &MainWindow::sketchSessionChanged);

    // Cursor coordinates while sketching, in the status bar.
    ui_->cursorLabel = new QLabel(this);
    ui_->cursorLabel->setObjectName("cursorCoordinates");
    ui_->cursorLabel->setToolTip(tr("Where a click puts a point on the sketch plane (after snapping), in millimetres"));
    ui_->cursorLabel->setMinimumWidth(190);
    theme::style(ui_->cursorLabel, "color: {strong}; padding: 0 10px; border-right: 1px solid {border};");
    ui_->cursorLabel->hide();
    statusBar()->insertPermanentWidget(0, ui_->cursorLabel);
    connect(sketchEditor_, &SketchEditor::cursorMoved, this, [this](double x, double y) {
        ui_->cursorLabel->setText(QString("X %1   Y %2   mm").arg(coord(x), coord(y)));
    });

    // Finish and Cancel follow the panel on the right: a command, a sketch, render mode.
    connect(dockStack_, &QStackedWidget::currentChanged, this, [this] { updateModeBar(); });
    updateModeBar();
}

void MainWindow::sketchSessionChanged(bool active) {
    int index = -1;
    for (int i = 0; i < ribbon_->count(); ++i)
        if (ribbon_->widget(i)->property("tabId").toString() == "Sketch") index = i;
    if (index >= 0) {
        QWidget* sketchPage = ribbon_->widget(index);
        if (active) {
            if (ribbon_->currentWidget() != sketchPage) ui_->tabBeforeSketch = ribbon_->currentWidget();
            ribbon_->setTabVisible(index, true);
            ribbon_->setCurrentIndex(index);
        } else {
            QWidget* back = ui_->tabBeforeSketch ? ui_->tabBeforeSketch.data() : ribbon_->widget(0);
            ribbon_->setTabVisible(index, false);
            if (back) ribbon_->setCurrentWidget(back);
        }
    }
    ui_->cursorLabel->setVisible(active);
    ui_->cursorLabel->setText(active ? tr("Move the mouse over the sketch") : QString());
    updateModeBar();
    // The edited sketch stands out in the browser; the session is complete
    // only after the call that started it. (Ending one rebuilds it anyway.)
    if (active) QTimer::singleShot(0, this, [this] { rebuildBrowser(); });
}

void MainWindow::updateModeBar() {
    // Deferred: a command panel becomes active after its page is shown.
    if (ui_->modeQueued) return;
    ui_->modeQueued = true;
    QTimer::singleShot(0, this, [this] {
        ui_->modeQueued = false;
        QString title, finishText = tr("Finish"), finishTip, cancelTip;
        std::function<void()> finish, cancel;
        if (sketchActive()) {
            title = sketchSession_.label;
            finishText = tr("Finish Sketch");
            finishTip = tr("Store the sketch in the timeline (Enter)");
            cancelTip = tr("Leave the sketch without keeping the changes");
            finish = [this] { finishSketch(); };
            cancel = [this] { cancelSketch(); };
        } else if (commandActive()) {
            title = cmd_.label;
            finishText = tr("OK");
            finishTip = tr("Apply the command (Enter)");
            cancelTip = tr("Close the command without changing the design (Esc)");
            finish = [this] { acceptCommand(); };
            cancel = [this] { endCommand(); };
        } else if (viewport_->renderMode()) {
            title = tr("Render");
            finishText = tr("Done");
            finishTip = tr("Back to modelling (Esc)");
            finish = [this] { leaveRender(); };
        } else if (QWidget* page = dockStack_->currentWidget()) {
            // Panels of packages: a page may name its actions with the dynamic
            // properties "modeFinishAction" and "modeCancelAction" (QAction*)
            // and "modeTitle" (QString).
            auto* f = qobject_cast<QAction*>(page->property("modeFinishAction").value<QObject*>());
            auto* c = qobject_cast<QAction*>(page->property("modeCancelAction").value<QObject*>());
            if (f) {
                title = page->property("modeTitle").toString();
                finishText = plain(f->text());
                finishTip = f->toolTip();
                finish = [f = QPointer<QAction>(f)] {
                    if (f) f->trigger();
                };
            }
            if (c) {
                cancelTip = c->toolTip();
                cancel = [c = QPointer<QAction>(c)] {
                    if (c) c->trigger();
                };
            }
        }
        ui_->onFinish = finish;
        ui_->onCancel = cancel;
        ui_->modeTitle->setText(title);
        ui_->modeFinish->setText(finishText);
        ui_->modeFinish->setToolTip(finishTip);
        ui_->modeCancel->setToolTip(cancelTip);
        ui_->modeCancel->setVisible(bool(cancel));
        ui_->modeBarAction->setVisible(bool(finish));
    });
}

// ----- Browser -----

QWidget* MainWindow::createBrowser() {
    browser_ = new QTreeWidget(this);
    browser_->setObjectName("browserTree");
    browser_->setHeaderHidden(true);
    browser_->setColumnCount(2);
    browser_->header()->setStretchLastSection(false);
    browser_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    browser_->header()->setSectionResizeMode(1, QHeaderView::Fixed);
    browser_->header()->resizeSection(1, 28);
    browser_->setIconSize(QSize(18, 18));
    browser_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(browser_, &QTreeWidget::customContextMenuRequested, this, &MainWindow::showBrowserMenu);
    connect(browser_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int column) {
        const std::string id = item->data(0, kBodyIdRole).toString().toStdString();
        if (column == 1 && !id.empty()) {
            // The eye: show or hide, in any mode.
            const bool hide = !hidden_.count(id);
            if (hide) hidden_.insert(id);
            else hidden_.erase(id);
            if (model_.body(id)) viewport_->setBodies(model_.bodies(), hidden_);
            refreshSceneExtras();
            setBrowserEye(item, !hide);
            updateSelectionPanel();
            return;
        }
        // Clicking an item in the browser selects it in the view: then a
        // command started next works on it (Sketch on a picked plane, ...).
        if (commandActive() || sketchActive()) return;
        const std::string origin = item->data(0, kOriginRole).toString().toStdString();
        if (!origin.empty()) {
            viewport_->focusOriginPlane(origin);  // that plane alone, selected
            return;
        }
        if (id.empty()) return;
        if (model_.body(id)) {
            viewport_->setSelectionFilter(SelectionFilter::Body);
            viewport_->setSelection({PickedItem{id, {}, {}}});
            return;
        }
        PickKind kind = PickKind::Plane;
        if (std::any_of(model_.axes().begin(), model_.axes().end(), [&](const auto& a) { return a.id == id; }))
            kind = PickKind::Axis;
        else if (std::any_of(model_.points().begin(), model_.points().end(), [&](const auto& p) { return p.id == id; }))
            kind = PickKind::Point;
        else if (std::none_of(model_.planes().begin(), model_.planes().end(), [&](const auto& p) { return p.id == id; }))
            return;  // a sketch: double-click edits it
        viewport_->setSelectionFilter(SelectionFilter::Auto);
        viewport_->setSelection({PickedItem{id, {}, {}, kind}});
    });
    connect(browser_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int column) {
        if (column == 1 && !item->data(0, kBodyIdRole).toString().isEmpty()) return;  // a quick second click on the eye
        const std::string fid = item->data(0, kFeatureIdRole).toString().toStdString();
        if (!fid.empty()) editFeature(fid);
        else if (item->data(0, Qt::UserRole).toString() == "parameters") editParameters();
    });

    auto* box = new QWidget(this);
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(4, 4, 4, 0);
    v->setSpacing(4);
    ui_->browserFilter = new QLineEdit(box);
    ui_->browserFilter->setObjectName("browserFilter");
    ui_->browserFilter->setPlaceholderText(tr("Filter by name"));
    ui_->browserFilter->setToolTip(tr("Show only the rows whose name contains this text"));
    ui_->browserFilter->setClearButtonEnabled(true);
    ui_->browserFilter->addAction(uiIcon("search"), QLineEdit::LeadingPosition);
    connect(ui_->browserFilter, &QLineEdit::textChanged, this, [this] { applyBrowserFilter(); });
    v->addWidget(ui_->browserFilter);
    v->addWidget(browser_, 1);

    return box;
}

void MainWindow::applyBrowserFilter() {
    if (!ui_ || !ui_->browserFilter) return;
    const QString f = ui_->browserFilter->text().trimmed();
    for (int i = 0; i < browser_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* top = browser_->topLevelItem(i);
        bool any = false;
        for (int j = 0; j < top->childCount(); ++j) {
            QTreeWidgetItem* c = top->child(j);
            const bool match = f.isEmpty() || c->text(0).contains(f, Qt::CaseInsensitive);
            c->setHidden(!match);
            any = any || match;
        }
        top->setHidden(!(f.isEmpty() || any || top->text(0).contains(f, Qt::CaseInsensitive)));
    }
}

// ----- Self-test -----

void MainWindow::smokeInterface(SmokeKit& kit) {
    QTextStream& out = *kit.out;
    auto tabIds = [this] {
        QStringList ids;
        for (int i = 0; i < ribbon_->count(); ++i) ids << ribbon_->widget(i)->property("tabId").toString();
        return ids;
    };
    auto tabIndex = [this](const QString& id) {
        for (int i = 0; i < ribbon_->count(); ++i)
            if (ribbon_->widget(i)->property("tabId").toString() == id) return i;
        return -1;
    };
    // The same picture in the dark theme, then the theme as it was.
    auto darkShot = [&](const char* name) {
        const theme::Mode before = theme::storedMode();
        theme::setMode(theme::Mode::Dark);
        kit.pump();
        kit.shot(name);
        theme::setMode(before);
        kit.pump();
    };
    auto settle = [&](int ms) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    };
    auto newBox = [&] {
        modified_ = false;
        newDocument();
        runCommand("Box", [&] { doc_.addFeature("box", {{"width", "40"}, {"depth", "30"}, {"height", "20"}}); });
        if (model_.bodies().empty()) throw std::runtime_error("no box");
        return model_.bodies().front().id;
    };
    auto startSketchOnXY = [&] {
        viewport_->focusOriginPlane("XY");
        actions_.at("sketch")->trigger();
        kit.pump();
        if (!sketchActive()) throw std::runtime_error("the sketch did not start");
    };

    kit.step("the building blocks of panels: cards, fields with drawings, states", [&] {
        QWidget w;
        w.resize(360, 420);
        QVBoxLayout* v = ui::column(&w);
        v->addWidget(ui::sectionTitle("Bed", &w));
        auto* cards = new ui::ChoiceCards(&w);
        auto shape = [](bool round) {
            return [round](QPainter& p, const QRectF& r, bool active) {
                p.setPen(active ? ui::draw::accent() : ui::draw::outline());
                p.setBrush(active ? ui::draw::highlight() : ui::draw::body());
                const QRectF b(r.center() - QPointF(20, 20), QSizeF(40, 40));
                if (round) p.drawEllipse(b);
                else p.drawRect(b);
            };
        };
        cards->add("rect", "Rectangle", shape(false));
        cards->add("round", "Round", shape(true));
        v->addWidget(cards);
        QString chosen;
        connect(cards, &ui::ChoiceCards::chosen, &w, [&](const QString& id) { chosen = id; });
        auto* edit = new QLineEdit("220", &w);
        v->addWidget(new ui::FigureField("Width", [](QPainter& p, const QRectF& r, bool active) {
            p.setPen(ui::draw::outline());
            p.setBrush(ui::draw::body());
            p.drawRect(r.adjusted(8, 0, -8, -14));
            ui::draw::arrow(p, {r.left() + 8, r.bottom() - 6}, {r.right() - 8, r.bottom() - 6}, active ? ui::draw::accent() : ui::draw::faint());
        }, edit, &w));
        auto* card = new ui::StatusCard(icons::icon("box"), "Printer", &w);
        card->setState(ui::StatusCard::State::Ready, "Ready");
        card->setButton("Open", true);
        v->addWidget(card);
        v->addWidget(ui::note("A short note that explains the group and wraps in a narrow panel.", &w));
        v->addStretch(1);
        w.show();
        settle(80);
        cards->findChild<ui::ChoiceCard*>("round")->click();
        if (chosen != "round" || cards->current() != "round") throw std::runtime_error("a click on a card chose nothing");
        kit.shotWidget(&w, "ui-kit");
    });

    kit.step("panels dock to any side, float, come back, and the layout is saved and reset", [&] {
        auto* m = docks_->manager();
        ads::CDockWidget* history = m->findDockWidget("timeline");
        ads::CDockWidget* tree = m->findDockWidget("browser");
        if (!history || !tree) throw std::runtime_error("a panel is missing");
        auto side = [&] {
            const QPoint h = history->mapTo(m, history->rect().center()), v = viewport_->mapTo(m, viewport_->rect().center());
            const QRect vr(viewport_->mapTo(m, QPoint()), viewport_->size());
            return h.x() < vr.left() ? 'L' : h.x() > vr.right() ? 'R' : h.y() > v.y() ? 'B' : 'T';
        };
        auto expect = [&](char at, QListView::Flow flow, const char* what) {
            settle(150);
            if (side() != at) throw std::runtime_error(std::string("the history is not at the ") + what);
            if (timeline_->flow() != flow) throw std::runtime_error(std::string("the history runs the wrong way at the ") + what);
        };
        expect('B', QListView::LeftToRight, "bottom");
        const QByteArray before = m->saveState();
        const int viewWidth = viewport_->width();
        for (auto [area, at, flow, what] : {std::tuple{ads::RightDockWidgetArea, 'R', QListView::TopToBottom, "right"},
                                            std::tuple{ads::LeftDockWidgetArea, 'L', QListView::TopToBottom, "left"},
                                            std::tuple{ads::BottomDockWidgetArea, 'B', QListView::LeftToRight, "bottom"}}) {
            history->setFloating();
            settle(80);
            if (!history->isFloating()) throw std::runtime_error("the history does not float");
            m->addDockWidget(area, history);
            expect(at, flow, what);
            if (at == 'L') kit.shot("dock-history-left");
        }
        // A side splits in two: the history under the command panel.
        m->addDockWidget(ads::BottomDockWidgetArea, history, panelDock_->dockAreaWidget());
        settle(150);
        if (side() != 'R' || history->mapTo(m, QPoint()).y() <= panelDock_->mapTo(m, QPoint()).y())
            throw std::runtime_error("the right side did not split");
        kit.shot("dock-right-split");
        const QByteArray split = m->saveState();
        docks_->reset();
        expect('B', QListView::LeftToRight, "bottom after the reset");
        if (std::abs(viewport_->width() - viewWidth) > 40) throw std::runtime_error("the reset changed the width of the view");
        if (!m->restoreState(split) || side() != 'R') throw std::runtime_error("a saved layout does not come back");
        if (!m->restoreState(before)) throw std::runtime_error("the first layout does not come back");
        DockLayout::close(tree);
        settle(80);
        if (DockLayout::isShown(tree)) throw std::runtime_error("the tree did not close");
        DockLayout::open(tree);
        settle(80);
        if (!DockLayout::isShown(tree)) throw std::runtime_error("the tree did not open again");
        expect('B', QListView::LeftToRight, "bottom");
        kit.shot("dock-standard");
        if (auto* x = tree->tabWidget()->findChild<QAbstractButton*>("tabCloseButton")) {
            const QImage img = x->grab().toImage();
            QSet<QRgb> colours;
            for (int i = 0; i < img.width(); ++i)
                for (int j = 0; j < img.height(); ++j) colours << img.pixel(i, j);
            out << "     close button: visible " << x->isVisible() << ", " << x->width() << "x" << x->height() << " at " << x->x()
                << " of " << tree->tabWidget()->width() << ", icon " << x->iconSize().width() << " null " << x->icon().isNull()
                << ", colours " << colours.size() << "\n";
            if (!x->isVisible() || colours.size() < 3) throw std::runtime_error("the close button of a tab does not show");
        }
    });

    kit.step("toolbar tabs are Model, Sketch, Print, View in this order", [&] {
        const QStringList ids = tabIds();
        out << "     tabs: " << ids.join(", ") << "\n";
        int last = -1;
        for (const char* t : {"Model", "Insert", "Sketch", "Print", "View"}) {
            int at = ids.indexOf(t);
            if (QString(t) == "Insert" && at < 0) at = ids.indexOf(tr("Insert"));
            if (at < 0) {
                if (QString(t) != "Print" && QString(t) != "Insert") throw std::runtime_error(std::string("no tab ") + t);
                continue;
            }
            if (at < last) throw std::runtime_error(std::string("tab out of order: ") + t);
            last = at;
        }
        if (ribbon_->isTabVisible(tabIndex("Sketch"))) throw std::runtime_error("the Sketch tab shows without a sketch");
        // A group whose commands are all hidden hides, and so does a tab left
        // without a group; a group that goes away takes its tab with it.
        {
            auto* a1 = new QAction("Smoke one", this);
            auto* a2 = new QAction("Smoke two", this);
            QWidget* g1 = addToolbarItems("SmokeTab", "One", {{a1}}, GroupStyle::Big);
            QWidget* g2 = addToolbarItems("SmokeTab", "Two", {{a2}}, GroupStyle::Big);
            kit.pump();
            const int at = tabIndex("SmokeTab");
            if (at < 0 || !ribbon_->isTabVisible(at)) throw std::runtime_error("a new tab does not show");
            if (at > tabIndex("View")) throw std::runtime_error("View is not the last tab");
            a1->setVisible(false);
            kit.pump();
            if (!g1->isHidden() || g2->isHidden()) throw std::runtime_error("a group of hidden commands still shows");
            a2->setVisible(false);
            kit.pump();
            if (ribbon_->isTabVisible(tabIndex("SmokeTab"))) throw std::runtime_error("a tab without groups still shows");
            a2->setVisible(true);
            kit.pump();
            if (!ribbon_->isTabVisible(tabIndex("SmokeTab")) || g2->isHidden())
                throw std::runtime_error("the tab did not come back with its command");
            delete g2;
            kit.pump();
            if (ribbon_->isTabVisible(tabIndex("SmokeTab"))) throw std::runtime_error("a tab whose groups went still shows");
            QWidget* page = ribbon_->widget(tabIndex("SmokeTab"));
            ribbon_->removeTab(tabIndex("SmokeTab"));
            delete page;
            delete a1;
            delete a2;
            kit.pump();
            out << "     empty groups and tabs hide\n";
        }
        // Groups that do not fit scroll; they never widen the window.
        if (ribbon_->minimumSizeHint().width() > 900)
            throw std::runtime_error("the toolbar wants " + std::to_string(ribbon_->minimumSizeHint().width()) + " px");
        // Related commands share a button with a menu that remembers the last one used.
        QToolButton* prim = nullptr;
        for (QToolButton* b : ribbon_->findChildren<QToolButton*>())
            if (b->menu() && b->menu()->actions().contains(actions_.at("cylinder"))) prim = b;
        if (!prim) throw std::runtime_error("no button with the primitives");
        newBox();
        actions_.at("cylinder")->trigger();
        endCommand();
        if (prim->defaultAction() != actions_.at("cylinder")) throw std::runtime_error("the primitives button did not remember Cylinder");
        actions_.at("box")->trigger();
        endCommand();
        ribbon_->setCurrentIndex(tabIndex("Model"));
        kit.shot("ui-toolbar-model");
        ribbon_->setCurrentIndex(tabIndex("View"));
        kit.shot("ui-toolbar-view");
        for (const QString& t : {QString("Print"), tr("Insert")}) {
            if (tabIndex(t) < 0 || !ribbon_->isTabVisible(tabIndex(t))) continue;
            ribbon_->setCurrentIndex(tabIndex(t));
            kit.pump();
            // Every button is as wide as its name and menu arrow need.
            for (QToolButton* b : ribbon_->currentWidget()->findChildren<QToolButton*>())
                if (b->isVisible() && b->width() < b->minimumWidth())
                    throw std::runtime_error("a button on the " + t.toStdString() + " tab is squeezed");
            kit.shot(t == "Print" ? "ui-toolbar-print" : "ui-toolbar-insert");
        }
        ribbon_->setCurrentIndex(tabIndex("Model"));
        darkShot("ui-toolbar-model-dark");
        ribbon_->setCurrentIndex(tabIndex("Model"));
    });

    kit.step("command search finds Fillet in English and Russian and runs it on the selection", [&] {
        const std::string body = newBox();
        CommandSearch* s = ui_->search;
        auto firstFor = [&](const QString& q) {
            const auto found = s->find(q);
            out << "     \"" << q << "\" -> " << (found.empty() ? QString("nothing") : plain(found.front().action->text()))
                << " (" << found.size() << ")\n";
            return found.empty() ? nullptr : found.front().action;
        };
        for (const QString& q : {QString("Fillet"), QString("fillet"), QString("filet"), QString::fromUtf8("Скругление"),
                                 QString::fromUtf8("скругл")})
            if (firstFor(q) != actions_.at("fillet")) throw std::runtime_error("Fillet not found first for " + q.toStdString());
        if (firstFor("extr") != actions_.at("extrude")) throw std::runtime_error("Extrude not found by \"extr\"");
        if (!s->find("zzqx").empty()) throw std::runtime_error("nonsense matched");
        // Disabled commands are left out.
        actions_.at("redo")->setEnabled(false);
        for (const auto& e : s->find("redo"))
            if (e.action == actions_.at("redo")) throw std::runtime_error("a disabled command was offered");
        updateActions();
        // Ctrl+K, typing, the list, Enter.
        // A face picked: the fillet takes its edges.
        {
            const kernel::Body* b = model_.body(body);
            TopTools_IndexedMapOfShape faces;
            TopExp::MapShapes(b->shape, TopAbs_FACE, faces);
            viewport_->setSelectionFilter(SelectionFilter::Face);
            viewport_->setSelection({PickedItem{body, b->faceNames.front(), faces(1), PickKind::Face}});
            if (viewport_->selection().empty()) throw std::runtime_error("the face was not selected");
        }
        ui_->searchAct->trigger();
        kit.pump();
        if (!s->hasFocus() && QApplication::focusWidget() != s) out << "     (the field did not take the focus: window inactive)\n";
        s->setQuery(QString::fromUtf8("скругл"));
        kit.pump();
        if (!s->popup()->isVisible()) throw std::runtime_error("the list of matches did not show");
        if (s->currentAction() != actions_.at("fillet")) throw std::runtime_error("Fillet is not highlighted");
        kit.shot("ui-command-search");
        kit.shotWidget(s->popup(), "ui-command-search-list");
        if (!s->runCurrent()) throw std::runtime_error("nothing ran");
        kit.pump();
        if (!commandActive() || cmd_.type != "fillet") throw std::runtime_error("Fillet did not start");
        core::Json params;
        QString err;
        panel_->currentParams(params, err);
        const auto edges = params.value("edges", core::Json::array());
        out << "     fillet started with " << edges.size() << " edge(s) of the selected box\n";
        if (edges.empty()) throw std::runtime_error("the fillet did not take the selection");
        if (!s->text().isEmpty() || s->popup()->isVisible()) throw std::runtime_error("the search did not clear");
    });

    kit.step("Finish and Cancel show at the right of the toolbar during a command", [&] {
        if (!commandActive()) actions_.at("fillet")->trigger();
        kit.pump();
        if (!ui_->modeBarAction->isVisible() || !ui_->modeFinish->isVisible())
            throw std::runtime_error("no Finish button during the command");
        out << "     mode: " << ui_->modeTitle->text() << " [" << ui_->modeFinish->text() << "] ["
            << ui_->modeCancel->text() << "]\n";
        kit.shot("ui-mode-command");
        ui_->modeCancel->click();
        kit.pump();
        if (commandActive()) throw std::runtime_error("Cancel did not end the command");
        if (ui_->modeBarAction->isVisible()) throw std::runtime_error("Finish stayed after the command");
        // OK applies.
        const std::size_t before = doc_.features().size();
        {
            const kernel::Body& b = model_.bodies().front();
            TopTools_IndexedMapOfShape faces;
            TopExp::MapShapes(b.shape, TopAbs_FACE, faces);
            viewport_->setSelectionFilter(SelectionFilter::Face);
            viewport_->setSelection({PickedItem{b.id, b.faceNames.front(), faces(1), PickKind::Face}});
        }
        actions_.at("fillet")->trigger();
        kit.pump();
        ui_->modeFinish->click();
        kit.pump();
        if (commandActive() || doc_.features().size() != before + 1) throw std::runtime_error("Finish did not apply the fillet");
        if (model_.status(doc_.features().back().id).health == features::FeatureHealth::Error)
            throw std::runtime_error("the applied fillet failed");
    });

    kit.step("the Sketch tab appears with a sketch and goes with it", [&] {
        newBox();
        ribbon_->setCurrentIndex(tabIndex("View"));
        startSketchOnXY();
        const int si = tabIndex("Sketch");
        if (!ribbon_->isTabVisible(si) || ribbon_->currentIndex() != si) throw std::runtime_error("the Sketch tab is not shown");
        if (!actions_.at("sketch:line")->isEnabled()) throw std::runtime_error("the sketch tools are disabled");
        kit.pump();
        if (!ui_->modeBarAction->isVisible() || ui_->modeFinish->text() != tr("Finish Sketch"))
            throw std::runtime_error("no Finish Sketch at the right of the toolbar");
        kit.shot("ui-sketch-tab");
        ui_->modeCancel->click();
        kit.pump();
        if (sketchActive()) throw std::runtime_error("Cancel did not leave the sketch");
        if (ribbon_->isTabVisible(si)) throw std::runtime_error("the Sketch tab stayed");
        if (ribbon_->currentIndex() != tabIndex("View")) throw std::runtime_error("the previous tab did not come back");
        if (actions_.at("sketch:line")->isEnabled()) throw std::runtime_error("the sketch tools stayed enabled");
        ribbon_->setCurrentIndex(tabIndex("Model"));
    });

    kit.step("sketch options hide and show constraints, points and dimensions; snapping follows", [&] {
        newBox();
        startSketchOnXY();
        sketchEditor_->setTool(SketchEditor::Tool::Rectangle);
        kit.click(sketchEditor_->screenPos(-10, -10), Qt::NoModifier);
        kit.click(sketchEditor_->screenPos(20, 15), Qt::NoModifier);
        sketchEditor_->setTool(SketchEditor::Tool::Select);
        // A dimension on the first line.
        std::string line;
        for (const auto& c : sketchEditor_->sketch().curves)
            if (c.type == sketch::CurveType::Line) {
                line = c.id;
                break;
            }
        if (line.empty()) throw std::runtime_error("no rectangle drawn");
        sketchEditor_->setSelection({line});
        sketchEditor_->dimensionSelection("30 mm");
        sketchEditor_->setSelection({});
        kit.pump();
        const std::size_t labels = viewport_->overlaySize("sk-labels"), points = viewport_->overlaySize("sk-points");
        QCheckBox* cons = sketchPanel_->optionBox("constraints");
        QCheckBox* dims = sketchPanel_->optionBox("dimensions");
        QCheckBox* pts = sketchPanel_->optionBox("points");
        cons->click();
        kit.pump();
        const std::size_t noCons = viewport_->overlaySize("sk-labels");
        dims->click();
        kit.pump();
        const std::size_t noLabels = viewport_->overlaySize("sk-labels");
        pts->click();
        kit.pump();
        const std::size_t noPoints = viewport_->overlaySize("sk-points");
        out << "     labels " << labels << " -> " << noCons << " (no constraints) -> " << noLabels << " (no dimensions); points "
            << points << " -> " << noPoints << "\n";
        if (!(noCons < labels) || noLabels != 0 || !(noPoints < points)) throw std::runtime_error("the options did not change the drawing");
        if (sketchPanel_->optionAction("constraints")->isChecked()) throw std::runtime_error("the action did not follow its box");
        kit.shot("ui-sketch-options-off");
        for (QCheckBox* b : {cons, dims, pts}) b->click();
        kit.pump();
        if (viewport_->overlaySize("sk-labels") != labels || viewport_->overlaySize("sk-points") != points)
            throw std::runtime_error("the drawing did not come back");
        // Construction mode: the X key's action and the box agree.
        sketchPanel_->optionAction("construction")->trigger();
        if (!sketchEditor_->constructionMode() || !sketchPanel_->optionBox("construction")->isChecked())
            throw std::runtime_error("construction mode did not switch on");
        sketchPanel_->optionBox("construction")->click();
        if (sketchEditor_->constructionMode()) throw std::runtime_error("construction mode did not switch off");
        // Snapping: a point a little off the grid lands on it, or stays where it is.
        sketchEditor_->setTool(SketchEditor::Tool::Line);
        const QPointF at = sketchEditor_->screenPos(13.37, 7.21);
        double x = 0, y = 0;
        kit.hover(at);
        sketchEditor_->cursorPosition(x, y);
        const double snappedX = x;
        sketchPanel_->optionBox("snap")->click();
        kit.hover(at + QPointF(1, 0));
        kit.hover(at);
        sketchEditor_->cursorPosition(x, y);
        out << "     x with snapping " << snappedX << ", without " << x << "\n";
        if (std::abs(snappedX - x) < 1e-6) throw std::runtime_error("switching snapping off changed nothing");
        sketchPanel_->optionBox("snap")->click();
        if (!sketchEditor_->snapEnabled()) throw std::runtime_error("snapping did not come back");
        sketchEditor_->setTool(SketchEditor::Tool::Select);
    });

    kit.step("cursor coordinates follow the mouse in the sketch", [&] {
        if (!sketchActive()) startSketchOnXY();
        if (!ui_->cursorLabel->isVisible()) throw std::runtime_error("no coordinates shown while sketching");
        kit.hover(sketchEditor_->screenPos(0, 0));
        const QString a = ui_->cursorLabel->text();
        kit.hover(sketchEditor_->screenPos(20, 10));
        const QString b = ui_->cursorLabel->text();
        out << "     " << a << "  |  " << b << "\n";
        if (a == b || !b.contains("mm") || !b.contains("20")) throw std::runtime_error("the coordinates did not follow the cursor");
    });

    kit.step("Look At turns the camera to the sketch plane; Section cuts there until the sketch ends", [&] {
        if (!sketchActive()) startSketchOnXY();
        viewport_->setStandardView(V3d_XposYnegZpos, false);
        settle(50);
        const gp_Dir n(0, 0, 1);
        out << "     before: view . normal = " << viewport_->viewDirection().Dot(n) << "\n";
        sketchPanel_->optionAction("look-at")->trigger();
        for (int i = 0; i < 300 && viewport_->isAnimating(); ++i) settle(10);
        settle(30);
        const double d = viewport_->viewDirection().Dot(n);
        out << "     after: view . normal = " << d << "\n";
        if (std::abs(std::abs(d) - 1) > 1e-3) throw std::runtime_error("the camera does not look at the plane");
        sketchPanel_->optionBox("section")->click();
        if (!viewport_->sectionPlaneOn()) throw std::runtime_error("no section at the sketch plane");
        kit.shot("ui-sketch-section");
        darkShot("ui-sketch-section-dark");
        // The big Finish of the panel stores the sketch and ends the cut.
        sketchPanel_->finishButton()->click();
        kit.pump();
        if (sketchActive()) throw std::runtime_error("Finish did not end the sketch");
        if (viewport_->sectionPlaneOn() || sketchPanel_->optionAction("section")->isChecked())
            throw std::runtime_error("the section stayed after the sketch");
        if (ui_->cursorLabel->isVisible()) throw std::runtime_error("the coordinates stayed after the sketch");
        // Later steps expect the usual view.
        viewport_->setStandardView(V3d_XposYnegZpos, false);
        viewport_->fitAll();
    });

    kit.step("browser: the eye hides and shows a body; the sketch being edited stands out", [&] {
        const std::string body = newBox();
        QTreeWidgetItem* row = nullptr;
        for (QTreeWidgetItemIterator it(browser_); *it; ++it)
            if ((*it)->data(0, kBodyIdRole).toString().toStdString() == body) row = *it;
        if (!row) throw std::runtime_error("no row for the box");
        if (row->icon(1).isNull()) throw std::runtime_error("no eye on the row");
        if (row->data(0, Qt::CheckStateRole).isValid()) throw std::runtime_error("the row still has a check box");
        emit browser_->itemClicked(row, 1);
        kit.pump();
        if (!hidden_.count(body)) throw std::runtime_error("the eye did not hide the body");
        kit.shot("ui-browser-hidden");
        emit browser_->itemClicked(row, 1);
        kit.pump();
        if (hidden_.count(body)) throw std::runtime_error("the eye did not show the body again");
        // A sketch, then edited: its row is bold in the accent colour.
        startSketchOnXY();
        sketchEditor_->setTool(SketchEditor::Tool::Circle);
        kit.click(sketchEditor_->screenPos(0, 0), Qt::NoModifier);
        kit.click(sketchEditor_->screenPos(8, 0), Qt::NoModifier);
        finishSketch();
        kit.pump();
        const std::string sketchId = model_.sketches().empty() ? std::string() : model_.sketches().back().id;
        if (sketchId.empty()) throw std::runtime_error("no sketch stored");
        editFeature(sketchId);
        settle(30);
        QTreeWidgetItem* srow = nullptr;
        for (QTreeWidgetItemIterator it(browser_); *it; ++it)
            if ((*it)->data(0, kBodyIdRole).toString().toStdString() == sketchId) srow = *it;
        if (!srow || !srow->font(0).bold() || srow->foreground(0).color() != theme::color(theme::Role::Accent))
            throw std::runtime_error("the sketch being edited is not highlighted");
        cancelSketch();
        kit.pump();
    });

    kit.step("browser filter keeps only the rows with the name", [&] {
        newBox();
        runCommand("Box", [&] { doc_.addFeature("box", {{"width", "10"}, {"depth", "10"}, {"height", "10"}}); });
        const QString name = QString::fromStdString(model_.bodies().back().name);
        ui_->browserFilter->setText(name);
        kit.pump();
        int shown = 0, hiddenRows = 0;
        for (QTreeWidgetItemIterator it(browser_); *it; ++it) {
            if ((*it)->childCount()) continue;
            if ((*it)->isHidden() || ((*it)->parent() && (*it)->parent()->isHidden())) ++hiddenRows;
            else {
                ++shown;
                if (!(*it)->text(0).contains(name, Qt::CaseInsensitive)) throw std::runtime_error("a row without the name stayed");
            }
        }
        out << "     filter \"" << name << "\": " << shown << " shown, " << hiddenRows << " hidden\n";
        if (shown < 1 || hiddenRows < 1) throw std::runtime_error("the filter did not hide other rows");
        kit.shot("ui-browser-filter");
        // A rebuild keeps the filter.
        refresh();
        for (QTreeWidgetItemIterator it(browser_); *it; ++it)
            if (!(*it)->childCount() && !(*it)->isHidden() && !(*it)->text(0).contains(name, Qt::CaseInsensitive))
                throw std::runtime_error("the filter was lost on a rebuild");
        ui_->browserFilter->clear();
        kit.pump();
        for (QTreeWidgetItemIterator it(browser_); *it; ++it)
            if ((*it)->isHidden()) throw std::runtime_error("clearing the filter did not show every row");
        modified_ = false;
        newDocument();
        // The steps after these expect the usual view (a sketch turns the
        // camera to its plane).
        viewport_->setStandardView(V3d_XposYnegZpos, false);
        kit.pump();
    });
}

}  // namespace modeler::app
