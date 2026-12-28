// The toolbar tabs: pages of captioned groups of command buttons. A page that
// does not fit gives way step by step, from its right end: large buttons
// become rows of small ones with the name beside them, then whole groups
// become one button with a menu. Nothing is cut off and nothing is lost.
// SPDX-License-Identifier: MIT
#pragma once

#include <QList>
#include <QToolButton>
#include <QWidget>

class QAction;
class QMenu;

namespace modeler::app {

// A button of one command, or of several related ones: then it runs the one
// used last (remembered between sessions) and its arrow lists them all.
class RibbonButton : public QToolButton {
    Q_OBJECT
public:
    // Large: picture above the name, which may take two lines. Row: small
    // picture and name. Glyph: small picture alone, for well-known signs.
    enum class Look { Large, Row, Glyph };

    RibbonButton(const QList<QAction*>& actions, const QString& settingsKey, QWidget* parent);
    const QList<QAction*>& commands() const { return actions_; }
    bool available() const;  // one of its commands is there (its plugin is on)
    void setLook(Look look);
    int widthFor(Look look) const;
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    void choose();
    QString caption() const;
    QStringList captionLines(const QString& text) const;  // one or two
    bool hasArrow() const;

    QList<QAction*> actions_;
    QString key_;
    Look look_ = Look::Large;
};

class RibbonGroup : public QWidget {
    Q_OBJECT
public:
    struct Item {
        QList<QAction*> actions;
        RibbonButton::Look look;
    };
    enum Step { Full, Rows, Glyphs, Menu, kSteps };

    // `glyphs`: the buttons are known by their pictures, so their names may go.
    RibbonGroup(const QString& id, const QString& title, const QIcon& icon, const QList<Item>& items, bool glyphs,
                QWidget* parent);
    bool available() const;
    int widthAt(Step step) const;  // -1: this step does not apply
    void setStep(Step step);
    Step step() const { return step_; }
    QList<QAction*> actions() const;

    static constexpr int kHeight = 88;

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    int arrange(Step step, bool apply) const;
    RibbonButton::Look lookAt(int index, Step step) const;

    QString title_;
    QList<RibbonButton*> buttons_;
    QList<RibbonButton::Look> looks_;
    bool glyphs_;
    QToolButton* folded_;  // the whole group as one button
    Step step_ = Full;
};

class RibbonPage : public QWidget {
    Q_OBJECT
public:
    explicit RibbonPage(const QString& id, QWidget* parent = nullptr);
    RibbonGroup* add(RibbonGroup* group);
    const QList<RibbonGroup*>& groups() const { return groups_; }
    // Shows what is available and fits it into the width. False: nothing to show.
    bool refresh();
    // Every group folded as far as it goes: what the page needs at least.
    int narrowest() const;

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void fit();
    QList<RibbonGroup*> groups_;
};

}  // namespace modeler::app
