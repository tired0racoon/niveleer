// The window layout: panels around the 3D view that dock to any side, split a
// side, share tabs or float (Qt Advanced Docking System, LGPL 2.1, linked
// dynamically). Every panel is added here, so all of them behave the same,
// the arrangement is remembered between sessions and can be reset.
// SPDX-License-Identifier: MIT
#pragma once

#include <DockManager.h>
#include <DockWidget.h>

#include <QHash>
#include <QObject>

class QMainWindow;
class QMenu;

namespace modeler::app {

class DockLayout : public QObject {
    Q_OBJECT
public:
    using Panel = ads::CDockWidget;
    enum class Place {
        Left, Right, Bottom,  // a new column or row along that side of the window
        Below,                // under `relative`, in the same column
        Tab,                  // a tab beside `relative`
    };

    DockLayout(QMainWindow* window, QWidget* centralView);

    // `id` names the panel in the saved layout: never reuse or translate it.
    // `size` is the starting width of a column (height of a row), in pixels.
    Panel* add(QWidget* content, const QString& id, const QString& title, Place place, Panel* relative = nullptr,
               int size = 0);
    // A panel that is always there (the command panel): moves, floats, never closes.
    static void setPermanent(Panel* panel);

    // Opens the panel where it was last and brings its tab to the front.
    static void open(Panel* panel);
    static void close(Panel* panel);
    // Open, perhaps behind another tab.
    static bool isOpen(const Panel* panel) { return panel && !panel->isClosed(); }
    // On screen now: open and, in a tab group, the front tab.
    static bool isShown(const Panel* panel);

    // When the window is first shown, with every panel added: remembers the
    // standard arrangement and restores the user's.
    void finish();
    // The window's place and size from the last session (before it is shown).
    void restoreWindow();
    void save() const;
    void reset();

    // One checkable entry per panel, then "Reset the Layout".
    void fillMenu(QMenu* menu) const;
    ads::CDockManager* manager() const { return manager_; }

private:
    void applySizes();
    void setIcons();

    QMainWindow* window_;
    ads::CDockManager* manager_;
    Panel* view_ = nullptr;
    QList<Panel*> panels_;
    QHash<Panel*, int> sizes_;
    QByteArray standard_;
};

}  // namespace modeler::app
