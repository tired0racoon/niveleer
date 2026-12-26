// Side panel while a sketch is edited: drawing tools, constraints, the solver
// status and the list of constraints and dimensions.
// SPDX-License-Identifier: MIT
#pragma once

#include "sketch_editor.h"

#include <QWidget>

#include <map>
#include <string>

class QAbstractButton;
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
    static QString constraintText(const sketch::Constraint& k);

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

    SketchEditor* editor_;
    QLabel* title_ = nullptr;
    QLabel* hint_ = nullptr;
    QLabel* status_ = nullptr;
    QListWidget* list_ = nullptr;
    QToolButton* construction_ = nullptr;
    QAbstractButton* finish_ = nullptr;
    std::map<SketchEditor::Tool, QToolButton*> tools_;
    std::map<std::string, QToolButton*> constraints_;
};

}  // namespace modeler::app
