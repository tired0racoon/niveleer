// Command search: a field at the right of the toolbar tabs (Ctrl+K) that
// finds any command by a part of its name, in the language of the interface
// or in English (or Russian), or by words of its tip. Typing letters out of
// order or with one missing still finds it ("filet", "extr"). A list shows
// the icon, name, group and shortcut; arrows and Enter or a click run the
// command, which then works on the current selection like any other way of
// starting it.
//
// The commands are read when searching, so actions added later (packages,
// plugins) are found too; disabled and hidden actions are left out.
// SPDX-License-Identifier: MIT
#pragma once

#include <QLineEdit>
#include <QPointer>

#include <functional>
#include <vector>

class QAction;
class QAbstractItemView;
class QCompleter;
class QStandardItemModel;

namespace modeler::app {

class CommandSearch : public QLineEdit {
    Q_OBJECT
public:
    struct Entry {
        QAction* action = nullptr;
        QString group;  // where the command lives (toolbar group or menu)
    };
    using Source = std::function<std::vector<Entry>()>;

    explicit CommandSearch(Source source, QWidget* parent = nullptr);

    // Ranked matches (best first) among the enabled, visible commands.
    std::vector<Entry> find(const QString& query) const;
    // Focuses the field with its text selected (Ctrl+K).
    void activate();
    // Types `text` and shows the list of matches.
    void setQuery(const QString& text);
    // The highlighted command (the first match when nothing is highlighted).
    QAction* currentAction() const;
    // Runs it, clears the field and leaves it; false when nothing matches.
    bool runCurrent();
    QAbstractItemView* popup() const;

    // Texts of a command the search compares with the query, lower case.
    // Names (in both languages, the English text, the key) and, in `tips`, the words of its tips.
    static QStringList searchTexts(const QAction* action, QStringList* tips = nullptr);

signals:
    void commandRun(QAction* action);

protected:
    bool event(QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    void updateList();
    void run(QAction* action);
    void leave();

    Source source_;
    QCompleter* completer_ = nullptr;
    QStandardItemModel* model_ = nullptr;
    std::vector<QPointer<QAction>> shown_;  // rows of the list
};

}  // namespace modeler::app
