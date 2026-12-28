// The page of the right-hand panel when no command runs: what is selected,
// with its picture, name, size, colour, material and visibility, and the
// commands that apply to it. With nothing selected it shows, in pictures, how
// to select. MainWindow fills it (main_window_selection.cpp).
// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QList>
#include <QString>
#include <QWidget>

#include <array>
#include <optional>
#include <string>
#include <utility>

class QAction;
class QComboBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QToolButton;

namespace modeler::app {

namespace ui {
class FigureView;
}

class SelectionPanel : public QWidget {
    Q_OBJECT
public:
    struct Info {
        int count = 0;
        std::string figure;                          // a picture of panel_figures.h: "pick-face", ...
        std::optional<std::array<double, 3>> size;   // of the bodies, mm: drawn as a box with its dimensions
        QString title;                               // the name, or what is selected
        QString kind;                                // a line under it: "Face, cylinder R5"
        bool canRename = false;                      // one body: the title is a field
        QList<std::pair<QString, QString>> facts;    // "Volume", "12.5 cm3"
        bool isBody = false;                         // colour, material and visibility apply
        QColor color;                                // invalid: its usual look
        QString material;                            // render preset of all of them, or empty
    };

    explicit SelectionPanel(QWidget* parent = nullptr);
    void show(const Info& info);
    void setActions(const QList<QAction*>& actions);
    QLineEdit* nameEdit() const { return name_; }

signals:
    void renamed(const QString& name);
    void colorChosen(const QColor& color);  // invalid: back to the usual look
    void materialChosen(const QString& preset);
    void hideRequested();

private:
    void fillFacts(const QList<std::pair<QString, QString>>& facts);

    ui::FigureView* figure_;
    QLineEdit* name_;
    QLabel* title_;
    QLabel* kind_;
    QToolButton* hide_;
    QWidget* facts_;
    QWidget* look_;
    QList<QToolButton*> colors_;
    QToolButton* otherColor_ = nullptr;
    QComboBox* material_ = nullptr;
    QLabel* actionsTitle_;
    QWidget* actions_;
    QWidget* tips_;
    QColor color_;
};

}  // namespace modeler::app
