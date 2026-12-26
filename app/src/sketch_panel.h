// Side panel while a sketch is edited: the sketch options (what is shown,
// snapping, construction mode, Look At, section), drawing tools,
// constraints, the solver status, the list of constraints and dimensions,
// and big Finish and Cancel buttons.
//
// Every tool and option is a QAction, shared with the Sketch tab of the
// toolbar and found by the command search; the actions are enabled only
// while a sketch is edited.
// SPDX-License-Identifier: MIT
#pragma once

#include "sketch_editor.h"

#include <QWidget>

#include <map>
#include <string>

class QAbstractButton;
class QAction;
class QActionGroup;
class QCheckBox;
class QLabel;
class QListWidget;
class QToolButton;

namespace modeler::app {

class SketchPanel : public QWidget {
    Q_OBJECT
public:
    SketchPanel(SketchEditor* editor, QWidget* parent = nullptr);

    void start(const QString& title);
    void refresh();
    QToolButton* toolButton(SketchEditor::Tool tool) const;
    QToolButton* constraintButton(const std::string& type) const;
    QAbstractButton* finishButton() const { return finish_; }
    QAbstractButton* cancelButton() const { return cancel_; }
    static QString constraintText(const sketch::Constraint& k);

    // The shared actions. Tools: one checked at a time. Constraint types as
    // in sketch::Constraint ("horizontal", ...). Options: "constraints",
    // "dimensions", "points", "snap", "construction", "section" (check
    // actions) and "look-at".
    QAction* toolAction(SketchEditor::Tool tool) const;
    QAction* constraintAction(const std::string& type) const;
    QAction* optionAction(const QString& name) const;
    QCheckBox* optionBox(const QString& name) const;  // its check box in the panel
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

    SketchEditor* editor_;
    QLabel* title_ = nullptr;
    QLabel* hint_ = nullptr;
    QLabel* status_ = nullptr;
    QListWidget* list_ = nullptr;
    QToolButton* construction_ = nullptr;
    QAbstractButton* finish_ = nullptr;
    QAbstractButton* cancel_ = nullptr;
    std::map<SketchEditor::Tool, QToolButton*> tools_;
    std::map<std::string, QToolButton*> constraints_;

    QActionGroup* toolGroup_ = nullptr;
    std::map<SketchEditor::Tool, QAction*> toolActs_;
    std::vector<std::pair<std::string, QAction*>> constraintActs_;  // in toolbar order
    std::vector<std::pair<QString, QAction*>> optionActs_;
    std::map<QString, QCheckBox*> optionBoxes_;
    QAction* finishAct_ = nullptr;
    QAction* cancelAct_ = nullptr;
};

}  // namespace modeler::app
