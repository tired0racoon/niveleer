// Small line signs of the interface itself (browser eye, search, finish and
// cancel, the buttons of docked panels), drawn in code in the colours of the
// theme in effect. Commands have solid icons instead: icons.h. Original
// artwork of this project (MIT).
// SPDX-License-Identifier: MIT
#pragma once

#include <QIcon>
#include <QString>

class QTreeWidgetItem;

namespace modeler::app {

// "search", "eye", "eye-off", "finish", "finish-bright", "cancel",
// "dock-close", "dock-float", "dock-menu"; other names are those of icons.h.
QIcon uiIcon(const QString& name);

// The eye in the second column of a browser row, and the row's text faded
// while hidden (main_window_ui.cpp). Rows with Qt::UserRole + 10 set keep
// their colour (the sketch being edited).
void setBrowserEye(QTreeWidgetItem* item, bool visible);
constexpr int kBrowserEditingRole = Qt::UserRole + 10;

}  // namespace modeler::app
