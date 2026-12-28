// The building blocks of panels and dialogs, so they all look and behave the
// same: a drawing beside every value, picture cards for a choice, a card for
// a thing with a state, section titles, one column width.
//
// Rule (.claude/skills/niveleer-visual-guidance): the picture says it first,
// the text confirms it.
// SPDX-License-Identifier: MIT
#pragma once

#include <QAbstractButton>
#include <QFrame>
#include <QList>
#include <QString>
#include <QWidget>

#include <functional>

class QHBoxLayout;
class QLabel;
class QLayout;
class QListView;
class QPushButton;
class QScrollArea;
class QSlider;
class QToolButton;
class QVBoxLayout;

namespace modeler::app::ui {

// ----- Metrics (pixels at 100 % scale) -----
constexpr int kGap = 6;           // between related items
constexpr int kSectionGap = 14;   // above a section title
constexpr int kMargin = 10;       // of a panel or a dialog page
constexpr int kColumnWidth = 460; // a form never gets wider: long fields are hard to read
constexpr int kNumberWidth = 120; // of a field that holds one number
constexpr QSize kFigureSize{92, 58};

// Draws a picture into `rect`. `active`: its field has the focus or its card
// is chosen: draw what it changes in Accent, the rest in Muted or Strong.
using Figure = std::function<void(QPainter& p, const QRectF& rect, bool active)>;

// Pens and fills shared by all drawings, in the colours of the theme.
namespace draw {
QPen outline(double width = 1.2);        // the part
QPen faint(double width = 1.0);          // other dimensions, context
QPen accent(double width = 1.6);         // what the value or the choice changes
QBrush body();                           // material of the part
QBrush highlight();                      // soft accent fill
void arrow(QPainter& p, QPointF a, QPointF b, const QPen& pen, bool bothEnds = true);  // a dimension line
void label(QPainter& p, const QRectF& r, const QString& text, bool active);
}  // namespace draw

// A picture. `focusOf`: gets the accent frame while that field, or a widget
// inside it, has the focus.
class FigureView : public QWidget {
    Q_OBJECT
public:
    explicit FigureView(Figure figure, QWidget* focusOf = nullptr, QWidget* parent = nullptr, QSize size = kFigureSize);
    QSize sizeHint() const override { return size_; }
    void setFigure(Figure figure);

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    Figure figure_;
    QWidget* focusOf_;
    QSize size_;
    bool active_ = false;
};

// Picture at the left; caption above the editor at the right. The picture
// repaints when you call update() on it (connect it to the value's signal).
class FigureField : public QWidget {
    Q_OBJECT
public:
    FigureField(const QString& caption, Figure figure, QWidget* editor, QWidget* parent = nullptr);
    FigureView* figure() const { return figure_; }
    void setCaption(const QString& caption);

private:
    FigureView* figure_;
    QLabel* caption_;
};

// One of a few choices, shown as a card with a picture and a short caption.
class ChoiceCard : public QAbstractButton {
    Q_OBJECT
public:
    ChoiceCard(const QString& caption, Figure figure, QWidget* parent = nullptr);
    QSize sizeHint() const override;
    int heightForWidth(int w) const override;
    void setCompact(bool on);  // see ChoiceCards::setCompact

protected:
    void paintEvent(QPaintEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    int figureHeight() const;
    int captionHeight(int w) const;
    Figure figure_;
    bool compact_ = false;
};

// A row of cards that wraps in a narrow panel; exactly one is chosen.
// Replaces a combo box or radio buttons of up to about six choices.
class ChoiceCards : public QWidget {
    Q_OBJECT
public:
    explicit ChoiceCards(QWidget* parent = nullptr);
    ChoiceCard* add(const QString& id, const QString& caption, Figure figure, const QString& tip = {});
    QString current() const;
    void setCurrent(const QString& id);  // does not emit chosen()
    // For a form in a panel: smaller cards of one width that share the row, so
    // three or four fit beside each other in a panel 300 px wide.
    void setCompact(bool on);
    // Cards that switch on and off one by one (options, not a choice); call it
    // before add() and use each card's toggled().
    void setExclusive(bool on);
    QList<ChoiceCard*> cards() const;

signals:
    void chosen(const QString& id);  // by the user

private:
    class QButtonGroup* group_;
    class FlowLayout* flow_;
};

// A thing with a state: picture or icon, name, state line with a coloured dot,
// one main button. For connections, programs, devices.
class StatusCard : public QFrame {
    Q_OBJECT
public:
    enum class State { Off, Busy, Ready, Problem };
    StatusCard(const QIcon& icon, const QString& title, QWidget* parent = nullptr);
    void setTitle(const QString& title);
    void setState(State state, const QString& text);
    QPushButton* button() const { return button_; }  // hidden until it has a text
    void setButton(const QString& text, bool primary = false);
    QHBoxLayout* extra() const { return extra_; }    // more small buttons, before the main one

private:
    QLabel *name_, *dot_, *state_;
    QPushButton* button_;
    QHBoxLayout* extra_;
};

// The first sentence of an explanation, with a "?" that opens the rest.
class HelpText : public QWidget {
    Q_OBJECT
public:
    explicit HelpText(QWidget* parent = nullptr);
    void setText(const QString& text);
    QString text() const { return full_; }

private:
    void show(bool all);
    QLabel* label_;
    QToolButton* more_;
    QString first_, full_;
};

// A part of a form that folds away behind its title ("More"). The state is
// remembered under `settingsKey` when it has one.
class FoldSection : public QWidget {
    Q_OBJECT
public:
    explicit FoldSection(const QString& title, const QString& settingsKey = {}, QWidget* parent = nullptr);
    QVBoxLayout* body() const { return body_; }
    bool isOpen() const;
    void setOpen(bool open);  // does not change what is remembered

private:
    QToolButton* head_;
    QWidget* host_;
    QVBoxLayout* body_;
};

// The heading of a panel: its icon and name, and what belongs beside them.
QHBoxLayout* panelHeader(const QIcon& icon, const QString& title, QWidget* parent = nullptr);
// A slider with its value written at the right.
QWidget* sliderRow(QSlider* slider, QLabel* value, QWidget* parent = nullptr);
// Lays any widgets out in rows that wrap; with `equal` all get one width, at most that.
QLayout* wrapping(QWidget* host, int equal = 0);
// A page that scrolls up and down, on the background of what is around it.
QScrollArea* scrolling(QWidget* page, QWidget* parent = nullptr);
// A list of pictures: the picked one gets the frame of a chosen card.
void makePictureList(QListView* list);
QIcon pictureIcon(const QPixmap& picture);  // not tinted when picked
// The look of a picture button with its name below (materials, patterns, scenes).
void makeTile(QToolButton* button, QSize icon);
// Its name, in two lines when it is long, never cut off.
void setTileText(QToolButton* button, const QString& text);
// A small icon button without a frame.
QToolButton* iconButton(const QIcon& icon, const QString& tip, QWidget* parent = nullptr);
// Gives a field that holds one number its standard width.
template <class Field>
Field* number(Field* field) {
    field->setFixedWidth(kNumberWidth);
    return field;
}

// A section title: small, bold, with space above.
QLabel* sectionTitle(const QString& text, QWidget* parent = nullptr);
// A short grey explanation.
QLabel* note(const QString& text, QWidget* parent = nullptr);
// The one button that finishes the job; use at most one per panel.
void makePrimary(QPushButton* button);
// A column with the standard margins that stays at most kColumnWidth wide
// however wide the panel is; add rows to the returned layout.
QVBoxLayout* column(QWidget* host);

// Lays its items out in rows, wrapping like words.
class FlowLayout;
// Puts such a layout into `host` (whose height then follows its width), for
// buttons or chips that must also fit a narrow panel.
QLayout* flowRow(QWidget* host);

}  // namespace modeler::app::ui
