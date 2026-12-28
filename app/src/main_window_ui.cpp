// The frame of the toolbar: the row of tabs with undo and redo before it, the
// Finish and Cancel buttons of a mode, the assistant and the command search
// after it (the tabs themselves: command_layout.cpp); cursor coordinates while
// sketching; the browser with its eye toggles and name filter.
// SPDX-License-Identifier: MIT
#include "main_window.h"

#include "command_layout.h"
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
#include "ribbon.h"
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
    "QToolButton#ribbonCorner { border: 1px solid transparent; border-radius: 4px; padding: 2px; }"
    "QToolButton#ribbonCorner:hover { background: {accentSoft}; border-color: {hintBorder}; }"
    "QToolButton#aiButton { border: 1px solid {border}; border-radius: 11px; padding: 2px 10px 2px 6px; color: {text};"
    "  background: {base}; }"
    "QToolButton#aiButton:hover { background: {accentSoft}; border-color: {hintBorder}; }"
    "QToolButton#aiButton:checked { background: {accentSoft}; border-color: {accent}; }";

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
    QWidget* corner = nullptr;   // right of the tabs: mode bar, assistant, search
    QToolButton* ai = nullptr;
    QFrame* modeBar = nullptr;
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
    QToolBar* tb = addToolBar(tr("Commands"));
    tb->setObjectName("commands");
    tb->setMovable(false);
    tb->setFloatable(false);
    theme::style(tb, "QToolBar#commands { spacing: 0px; padding: 0px 2px 2px 2px; border: none; "
                     "border-bottom: 1px solid {border}; }");
    ribbon_ = new QTabWidget(tb);
    ribbon_->setObjectName("ribbon");
    ribbon_->setDocumentMode(true);
    ribbon_->tabBar()->setDrawBase(false);
    ribbon_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    theme::style(ribbon_, kRibbonSheet);
    tb->addWidget(ribbon_);

    // The command search, at the right of the tab row.
    ui_->search = new CommandSearch(
        [this] {
            std::vector<CommandSearch::Entry> out;
            for (const auto& [key, a] : actions_)
                if (a) out.push_back({a, commandPlace(a)});
            return out;
        },
        ribbon_);
    // Undo and redo, before the tabs: within reach on every one of them.
    auto* before = new QWidget(ribbon_);
    auto* bl = new QHBoxLayout(before);
    bl->setContentsMargins(4, 2, 4, 2);
    bl->setSpacing(1);
    for (QAction* a : {undoAct_, redoAct_}) {
        auto* b = new QToolButton(before);
        b->setObjectName("ribbonCorner");
        b->setAutoRaise(true);
        b->setDefaultAction(a);
        b->setToolButtonStyle(Qt::ToolButtonIconOnly);
        b->setIconSize(QSize(18, 18));
        bl->addWidget(b);
    }
    ribbon_->setCornerWidget(before, Qt::TopLeftCorner);

    ui_->searchAct = new QAction(tr("Search Commands"), this);
    ui_->searchAct->setIcon(uiIcon("search"));
    ui_->searchAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_K));
    ui_->searchAct->setShortcutContext(Qt::WindowShortcut);
    connect(ui_->searchAct, &QAction::triggered, ui_->search, &CommandSearch::activate);
    addAction(ui_->searchAct);
    actions_["search"] = ui_->searchAct;

    // Finish and Cancel of the active mode, in the tab row: the groups below
    // keep their places when a command starts.
    ui_->corner = new QWidget(ribbon_);
    ui_->modeBar = new QFrame(ui_->corner);
    ui_->modeBar->setObjectName("modeBar");
    {
        auto* row = new QHBoxLayout(ui_->modeBar);
        row->setContentsMargins(0, 0, 10, 0);
        row->setSpacing(6);
        ui_->modeTitle = new QLabel(ui_->modeBar);
        theme::style(ui_->modeTitle, "color: {muted}; padding-right: 4px;");
        row->addWidget(ui_->modeTitle);
        ui_->modeFinish = new QToolButton(ui_->modeBar);
        ui_->modeFinish->setObjectName("modeFinish");
        ui_->modeFinish->setIcon(uiIcon("finish-bright"));
        ui_->modeFinish->setIconSize(QSize(16, 16));
        ui_->modeFinish->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        ui_->modeFinish->setCursor(Qt::PointingHandCursor);
        theme::style(ui_->modeFinish,
                     "QToolButton#modeFinish { background: {accent}; color: {base}; font-weight: bold; border: none; "
                     "border-radius: 4px; padding: 3px 12px; } QToolButton#modeFinish:hover { background: {info}; }");
        ui_->modeCancel = new QToolButton(ui_->modeBar);
        ui_->modeCancel->setObjectName("modeCancel");
        ui_->modeCancel->setIcon(uiIcon("cancel"));
        ui_->modeCancel->setIconSize(QSize(14, 14));
        ui_->modeCancel->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        ui_->modeCancel->setText(tr("Cancel"));
        ui_->modeCancel->setCursor(Qt::PointingHandCursor);
        theme::style(ui_->modeCancel,
                     "QToolButton#modeCancel { border: 1px solid {border}; border-radius: 4px; padding: 2px 10px; "
                     "color: {text}; } QToolButton#modeCancel:hover { background: {accentSoft}; }");
        row->addWidget(ui_->modeFinish);
        row->addWidget(ui_->modeCancel);
        connect(ui_->modeFinish, &QToolButton::clicked, this, [this] {
            if (auto f = ui_->onFinish) f();
        });
        connect(ui_->modeCancel, &QToolButton::clicked, this, [this] {
            if (auto f = ui_->onCancel) f();
        });
    }
    ui_->modeBar->hide();

    // The assistant: one button, on every tab. It follows the action of its
    // panel, which comes later (updateAiButton).
    ui_->ai = new QToolButton(ui_->corner);
    ui_->ai->setObjectName("aiButton");
    ui_->ai->setCheckable(true);
    ui_->ai->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    ui_->ai->setIcon(icons::icon("ai"));
    ui_->ai->setIconSize(QSize(18, 18));
    ui_->ai->setText(tr("AI"));
    ui_->ai->hide();

    auto* cl = new QHBoxLayout(ui_->corner);
    cl->setContentsMargins(0, 3, 6, 3);
    cl->setSpacing(6);
    cl->addWidget(ui_->modeBar);
    cl->addWidget(ui_->ai);
    cl->addWidget(ui_->search);
    ribbon_->setCornerWidget(ui_->corner, Qt::TopRightCorner);
}

void MainWindow::updateAiButton() {
    const auto it = actions_.find("ai_console");
    QAction* a = it == actions_.end() ? nullptr : it->second;
    ui_->ai->setVisible(a != nullptr);
    if (!a || ui_->ai->property("bound").toBool()) return;
    ui_->ai->setProperty("bound", true);
    auto sync = [this, a] {
        ui_->ai->setChecked(a->isChecked());
        ui_->ai->setEnabled(a->isEnabled());
        ui_->ai->setToolTip(a->toolTip());
    };
    connect(a, &QAction::changed, ui_->ai, sync);
    connect(ui_->ai, &QToolButton::clicked, a, [a, sync] {
        a->trigger();
        sync();
    });
    sync();
}

// ----- Initialisation after the docks -----

void MainWindow::initInterface() {
    if (viewport_->objectName().isEmpty()) viewport_->setObjectName("viewport");

    // The tools of the sketch being edited (the Sketch tab).
    for (const auto& [key, a] : sketchPanel_->actions()) actions_["sketch:" + key] = a;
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
    const int index = ribbonIndex("Sketch");
    if (sketchMenu_) sketchMenu_->menuAction()->setVisible(active);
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
        // The corner takes the room it needs from the tab row; the title of
        // the mode gives way in a narrow window.
        ui_->modeBar->setVisible(bool(finish));
        layoutCorner();
    });
}

void MainWindow::layoutCorner() {
    if (!ui_ || !ui_->corner) return;
    const bool mode = !ui_->modeBar->isHidden();
    ui_->modeTitle->setVisible(!mode || width() >= 1300);
    ui_->search->setFixedWidth(width() >= 1300 ? 240 : mode ? 130 : 180);
    ui_->corner->adjustSize();
    ribbon_->setCornerWidget(ui_->corner, Qt::TopRightCorner);  // lays the tab row out again
    ui_->corner->show();
}

void MainWindow::resizeEvent(QResizeEvent* e) {
    QMainWindow::resizeEvent(e);
    layoutCorner();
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
    auto tabIndex = [this](const QString& id) { return ribbonIndex(id); };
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
        // The very first picture of the window has our style, not the docking library's.
        kit.shot("dock-first");
        if (auto* x = tree->tabWidget()->findChild<QAbstractButton*>("tabCloseButton"); !x || x->iconSize().width() != 12)
            throw std::runtime_error("the panels start in the style of the docking library");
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

    smokeCommandBars(kit);

    kit.step("related commands share a button that remembers the last one", [&] {
        RibbonButton* prim = nullptr;
        for (RibbonButton* b : ribbon_->findChildren<RibbonButton*>())
            if (b->commands().contains(actions_.at("cylinder"))) prim = b;
        if (!prim) throw std::runtime_error("no button with the primitives");
        newBox();
        actions_.at("cylinder")->trigger();
        endCommand();
        if (prim->defaultAction() != actions_.at("cylinder")) throw std::runtime_error("the primitives button did not remember Cylinder");
        actions_.at("box")->trigger();
        endCommand();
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
        if (!ui_->modeBar->isVisible() || !ui_->modeFinish->isVisible())
            throw std::runtime_error("no Finish button during the command");
        out << "     mode: " << ui_->modeTitle->text() << " [" << ui_->modeFinish->text() << "] ["
            << ui_->modeCancel->text() << "]\n";
        kit.shot("ui-mode-command");
        // In a narrow window too, without pushing tabs off the row.
        const QSize usual = size();
        resize(1100, usual.height());
        kit.pump();
        QTabBar* row = ribbon_->tabBar();
        const bool room = row->tabRect(row->count() - 1).right() <= row->width() && ui_->modeFinish->isVisible();
        kit.shot("ui-mode-command-1100");
        resize(usual);
        kit.pump();
        if (!room) throw std::runtime_error("the tabs and the Finish button do not fit 1100 px");
        ui_->modeCancel->click();
        kit.pump();
        if (commandActive()) throw std::runtime_error("Cancel did not end the command");
        if (ui_->modeBar->isVisible()) throw std::runtime_error("Finish stayed after the command");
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
        if (!ui_->modeBar->isVisible() || ui_->modeFinish->text() != tr("Finish Sketch"))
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
