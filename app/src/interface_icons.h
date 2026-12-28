// Small line icons of the interface itself (sketch options, browser eye,
// search, finish and cancel), drawn in code in the colours of the theme in
// effect. Original artwork of this project (MIT).
// SPDX-License-Identifier: MIT
#pragma once

#include <QIcon>
#include <QString>

class QTreeWidgetItem;

namespace modeler::app {

// "show-constraints", "show-dimensions", "show-points", "snap", "look-at",
// "section-plane", "search", "eye", "eye-off", "finish", "cancel",
// "dock-close", "dock-float", "dock-menu".
QIcon uiIcon(const QString& name);

// The eye in the second column of a browser row, and the row's text faded
// while hidden (main_window_ui.cpp). Rows with Qt::UserRole + 10 set keep
// their colour (the sketch being edited).
void setBrowserEye(QTreeWidgetItem* item, bool visible);
constexpr int kBrowserEditingRole = Qt::UserRole + 10;

}  // namespace modeler::app
