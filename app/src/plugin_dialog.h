// The plugin manager: lists the plugins with what they add, switches them on
// and off at once, installs plugin files and removes installed ones.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/pluginhost/plugin_manager.h"

#include <QDialog>

class QLabel;
class QPushButton;
class QTreeWidget;

namespace modeler::app {

class PluginDialog final : public QDialog {
    Q_OBJECT
public:
    // installDir: where installed plugins go (the user's own plugin folder).
    PluginDialog(pluginhost::PluginManager& plugins, QString installDir, QWidget* parent);

    // What a plugin adds, in words ("Import: STEP, IGES · Export: ...").
    static QString provides(const pluginhost::PluginRecord& r);
    bool installFile(const QString& path, QString* error = nullptr);

signals:
    void pluginsChanged();  // switched, installed or removed: menus and buttons may change

private:
    void fill();
    void showDetails();
    void install();
    void remove();

    pluginhost::PluginManager& plugins_;
    QString installDir_;
    QTreeWidget* list_ = nullptr;
    QLabel* details_ = nullptr;
    QPushButton* removeButton_ = nullptr;
    bool filling_ = false;
};

}  // namespace modeler::app
