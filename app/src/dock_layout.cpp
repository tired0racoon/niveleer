// SPDX-License-Identifier: MIT
#include "dock_layout.h"

#include "interface_icons.h"
#include "theme.h"

#include <DockAreaWidget.h>
#include <DockSplitter.h>
#include <FloatingDockContainer.h>

#include <QAbstractButton>
#include <QMainWindow>
#include <QMenu>
#include <QSettings>
#include <QTimer>

namespace modeler::app {
namespace {

// Raise when a panel is added, removed or renamed: older saved layouts are
// then dropped in favour of the standard one.
constexpr int kLayoutVersion = 1;
constexpr const char* kStateKey = "window/docks";
constexpr const char* kGeometryKey = "window/geometry";

const char* kSheet =
    "ads--CDockContainerWidget { background: {border}; }"
    "ads--CDockContainerWidget > QSplitter { padding: 0; }"
    "ads--CDockSplitter::handle { background: {border}; }"
    "ads--CDockAreaWidget { background: {panel}; border: none; }"
    "ads--CDockAreaTitleBar { background: {panel}; border-bottom: 1px solid {border}; padding: 0; min-height: 26px; }"
    "ads--CDockWidget { background: {panel}; border: none; }"
    "ads--CDockWidgetTab { background: transparent; border: none; border-bottom: 2px solid transparent; "
    "padding: 3px 4px 1px 8px; }"
    "ads--CDockWidgetTab[activeTab=\"true\"] { border-bottom: 2px solid {accent}; }"
    "ads--CDockWidgetTab QLabel { color: {muted}; }"
    "ads--CDockWidgetTab[activeTab=\"true\"] QLabel { color: {text}; }"
    "ads--CTitleBarButton, #tabCloseButton { background: transparent; border: none; border-radius: 3px; padding: 2px; "
    "qproperty-iconSize: 12px; }"
    "#tabCloseButton { min-width: 14px; min-height: 14px; margin: 0 2px; }"
    "ads--CTitleBarButton:hover, #tabCloseButton:hover { background: {accentSoft}; }"
    "#tabsMenuButton::menu-indicator { image: none; }";

}  // namespace

DockLayout::DockLayout(QMainWindow* window, QWidget* centralView) : QObject(window), window_(window) {
    using M = ads::CDockManager;
    M::setConfigFlags(M::DefaultNonOpaqueConfig);
    M::setConfigFlag(M::OpaqueSplitterResize);
    M::setConfigFlag(M::DockAreaDynamicTabsMenuButtonVisibility);
    M::setConfigFlag(M::TabCloseButtonIsToolButton);
    M::setConfigFlag(M::DockAreaHasCloseButton, false);  // each tab has its own
    // Panels never pin to the edge: a panel sliding over the 3D view would be
    // drawn under its native window.
    M::setAutoHideConfigFlags({});

    manager_ = new M(window);  // becomes the window's central widget
    // Qt drops the cached rules of the library's sheet only for a polished widget.
    manager_->ensurePolished();
    theme::style(manager_, kSheet);
    view_ = new Panel(manager_, QStringLiteral("View"));
    view_->setObjectName("view");
    view_->setWidget(centralView, Panel::ForceNoScrollArea);
    view_->setMinimumSizeHintMode(Panel::MinimumSizeHintFromContentMinimumSize);
    view_->setFeatures(Panel::NoTab);
    // The view needs no title bar of its own.
    const auto later = [this] { QTimer::singleShot(0, this, &DockLayout::setIcons); };
    connect(manager_, &M::dockAreaCreated, this, later);
    connect(manager_, &M::stateRestored, this, later);
    connect(manager_, &M::floatingWidgetCreated, this, later);
    manager_->setCentralWidget(view_)->setDockAreaFlag(ads::CDockAreaWidget::HideSingleWidgetTitleBar, true);
}

// The library's own style sheet replaces button icons with SVG files, which
// need a Qt module Niveleer does not ship; ours go back in their place.
void DockLayout::setIcons() {
    for (ads::CDockContainerWidget* c : manager_->dockContainers())
        for (QAbstractButton* b : c->findChildren<QAbstractButton*>()) {
            const QString n = b->objectName();
            if (n == "tabCloseButton") b->setIcon(uiIcon("dock-close"));
            else if (n == "detachGroupButton") b->setIcon(uiIcon("dock-float"));
            else if (n == "tabsMenuButton") b->setIcon(uiIcon("dock-menu"));
        }
}

DockLayout::Panel* DockLayout::add(QWidget* content, const QString& id, const QString& title, Place place, Panel* relative,
                                   int size) {
    auto* p = new Panel(manager_, title);
    p->setObjectName(id);
    p->setWidget(content, Panel::ForceNoScrollArea);
    p->setMinimumSizeHintMode(Panel::MinimumSizeHintFromContentMinimumSize);
    p->setFeatures(Panel::DockWidgetClosable | Panel::DockWidgetMovable | Panel::DockWidgetFloatable);
    ads::CDockAreaWidget* area = relative ? relative->dockAreaWidget() : nullptr;
    switch (place) {
        case Place::Left: manager_->addDockWidget(ads::LeftDockWidgetArea, p); break;
        case Place::Right: manager_->addDockWidget(ads::RightDockWidgetArea, p); break;
        case Place::Bottom: manager_->addDockWidget(ads::BottomDockWidgetArea, p); break;
        case Place::Below: manager_->addDockWidget(ads::BottomDockWidgetArea, p, area); break;
        case Place::Tab: manager_->addDockWidget(ads::CenterDockWidgetArea, p, area); break;
    }
    panels_ << p;
    if (size > 0) sizes_[p] = size;
    return p;
}

void DockLayout::setPermanent(Panel* panel) { panel->setFeature(Panel::DockWidgetClosable, false); }

void DockLayout::open(Panel* panel) {
    if (!panel) return;
    panel->toggleView(true);
    panel->setAsCurrentTab();
    if (panel->isInFloatingContainer()) panel->floatingDockContainer()->raise();
}

void DockLayout::close(Panel* panel) {
    if (panel && !panel->isClosed()) panel->toggleView(false);
}

bool DockLayout::isShown(const Panel* panel) { return panel && !panel->isClosed() && panel->isVisible(); }

void DockLayout::applySizes() {
    // Every panel that starts a column or a row gets its size; the view
    // takes the rest.
    for (auto it = sizes_.cbegin(); it != sizes_.cend(); ++it) {
        QWidget* child = it.key()->dockAreaWidget();
        // The outermost splitter that this column or row is an item of.
        for (QWidget* w = child ? child->parentWidget() : nullptr; w; w = w->parentWidget()) {
            auto* s = qobject_cast<ads::CDockSplitter*>(w);
            if (!s) break;
            const int at = s->indexOf(child);
            const int viewAt = [&] {
                for (int i = 0; i < s->count(); ++i)
                    if (s->widget(i)->isAncestorOf(view_)) return i;
                return -1;
            }();
            if (viewAt >= 0 && at != viewAt) {
                QList<int> sizes = s->sizes();
                sizes[viewAt] = qMax(200, sizes[viewAt] + sizes[at] - it.value());
                sizes[at] = it.value();
                s->setSizes(sizes);
                break;
            }
            child = s;
        }
    }
}

void DockLayout::restoreWindow() {
    if (const QByteArray g = QSettings().value(kGeometryKey).toByteArray(); !g.isEmpty()) window_->restoreGeometry(g);
}

void DockLayout::finish() {
    applySizes();
    standard_ = manager_->saveState(kLayoutVersion);
    if (const QByteArray d = QSettings().value(kStateKey).toByteArray(); !d.isEmpty() && !manager_->restoreState(d, kLayoutVersion))
        manager_->restoreState(standard_, kLayoutVersion);
}

void DockLayout::save() const {
    QSettings s;
    s.setValue(kGeometryKey, window_->saveGeometry());
    s.setValue(kStateKey, manager_->saveState(kLayoutVersion));
}

void DockLayout::reset() {
    manager_->restoreState(standard_, kLayoutVersion);
    applySizes();  // the standard arrangement was recorded at the starting window size
}

void DockLayout::fillMenu(QMenu* menu) const {
    for (Panel* p : panels_)
        if (p->features().testFlag(Panel::DockWidgetClosable)) menu->addAction(p->toggleViewAction());
    menu->addSeparator();
    menu->addAction(tr("Reset the Layout"), this, [this] { const_cast<DockLayout*>(this)->reset(); });
}

}  // namespace modeler::app
