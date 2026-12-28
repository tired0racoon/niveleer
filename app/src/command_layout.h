// Where every command lives: one table that the toolbar tabs and the menu bar
// are both made from, so they cannot drift apart. The tabs follow the stages
// of the work: Model, Parts, Print, Show, View (and Sketch while sketching).
//
// To add a command: create its action in MainWindow::actions_ and put its key
// into the table in command_layout.cpp; its icon has the key as its name
// (icons.h). A plugin command that the table does not name goes to its own
// group on the Parts or Print tab by itself.
// SPDX-License-Identifier: MIT
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace modeler::app {

struct CommandButton {
    QStringList keys;    // several: one button for related commands, with a menu
    bool large = false;  // picture above the name; otherwise a row
};

struct CommandGroup {
    QString id;      // never translated: the settings and the tests use it
    QString title;
    QString icon;    // of the group when it is folded and of its submenu
    QList<CommandButton> buttons;
    bool glyphs = false;  // known by their pictures: names may go when narrow
    QStringList keys() const {
        QStringList out;
        for (const CommandButton& b : buttons) out << b.keys;
        return out;
    }
};

struct CommandTab {
    QString id;
    QString title;
    QString menu;  // title in the menu bar, with its mnemonic
    QList<CommandGroup> groups;
};

}  // namespace modeler::app
