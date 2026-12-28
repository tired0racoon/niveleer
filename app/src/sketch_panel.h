// Side panel while a sketch is edited: whether its shape is fixed, the tool in
// use with a picture of what to click, snapping and construction mode, and the
// list of dimensions and constraints. The tools, the constraints, what is shown
// and Finish and Cancel are on the toolbar.
//
// Every tool and option is a QAction made here, shown on the Sketch tab of the
// toolbar and found by the command search; the actions are enabled only while a
// sketch is edited.
// SPDX-License-Identifier: MIT
#pragma once

#include "sketch_editor.h"

#include <QWidget>

#include <map>
#include <string>

class QAbstractButton;
class QAction;
class QActionGroup;
class QLabel;
class QListWidget;
class QToolButton;

namespace modeler::app {

namespace ui {
class FigureView;
class HelpText;
class StatusCard;
}  // namespace ui

class SketchPanel : public QWidget {
    Q_OBJECT
public:
    SketchPanel(SketchEditor* editor, QWidget* parent = nullptr);

    void start(const QString& title);
    void refresh();
    static QString constraintText(const sketch::Constraint& k, bool items = true);  // items: which ones it holds

    // The shared actions. Tools: one checked at a time. Constraint types as
    // in sketch::Constraint ("horizontal", ...). Options: "constraints",
    // "dimensions", "points", "snap", "construction", "section" (check
    // actions) and "look-at".
    QAction* toolAction(SketchEditor::Tool tool) const;
    QAction* constraintAction(const std::string& type) const;
    QAction* optionAction(const QString& name) const;
    QAbstractButton* optionBox(const QString& name) const;  // its card in the panel: "snap", "construction"
    QAction* finishAction() const { return finishAct_; }
    QAction* cancelAction() const { return cancelAct_; }
    // All of them with a key for the command search ("line", "c-horizontal", "show-points", ...).
    std::vector<std::pair<QString, QAction*>> actions() const;

signals:
    void finished();
    void cancelled();

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    // Word-wrapped labels need more height than a scroll area offers by
    // default; keeps the minimum height at what the width requires.
    void fitHeight();
    void updateHint();
    void createActions();
    void sessionChanged(bool active);
    void setSection(bool on);
    void syncOptions();
    void showMessage(const QString& text, bool error);

    SketchEditor* editor_;
    QLabel* title_ = nullptr;
    ui::StatusCard* state_ = nullptr;
    QLabel* message_ = nullptr;
    QLabel* toolName_ = nullptr;
    ui::FigureView* toolPicture_ = nullptr;
    ui::HelpText* hint_ = nullptr;
    QLabel* listTitle_ = nullptr;
    QListWidget* list_ = nullptr;
    QLabel* empty_ = nullptr;
    QToolButton* del_ = nullptr;

    QActionGroup* toolGroup_ = nullptr;
    std::map<SketchEditor::Tool, QAction*> toolActs_;
    std::vector<std::pair<std::string, QAction*>> constraintActs_;  // in toolbar order
    std::vector<std::pair<QString, QAction*>> optionActs_;
    std::map<QString, QAbstractButton*> optionBoxes_;
    QAction* finishAct_ = nullptr;
    QAction* cancelAct_ = nullptr;
};

}  // namespace modeler::app
