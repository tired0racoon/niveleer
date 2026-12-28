// SPDX-License-Identifier: MIT
#include "ribbon.h"

#include <QAction>
#include <QMenu>
#include <QPainter>
#include <QSettings>
#include <QStyleOptionToolButton>
#include <algorithm>

#include "theme.h"

namespace modeler::app {

namespace {

constexpr int kLargeIcon = 30, kSmallIcon = 18;
constexpr int kContent = 70;    // height of the buttons of a group
constexpr int kRowHeight = 23;  // three rows
constexpr int kSide = 5;        // left and right of a group
constexpr int kArrow = 13;

// The background of a button under the mouse, pressed or checked.
void paintState(QPainter& p, const QRect& r, bool hover, bool down, bool checked) {
    if (!hover && !down && !checked) return;
    p.setPen(checked ? theme::color(theme::Role::Accent) : theme::color(theme::Role::HintBorder));
    p.setBrush(theme::color(down ? theme::Role::HintBorder : theme::Role::AccentSoft));
    p.drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
}

void paintArrow(QPainter& p, QPointF c, const QColor& color) {
    p.setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPolyline(QPolygonF({c + QPointF(-3, -1.5), c + QPointF(0, 1.5), c + QPointF(3, -1.5)}));
}

QColor textColor(const QWidget* w) {
    return w->isEnabled() ? theme::color(theme::Role::Text)
                          : w->palette().color(QPalette::Disabled, QPalette::ButtonText);
}

// The button of a folded group: its picture, title and an arrow below.
class FoldedButton : public QToolButton {
public:
    using QToolButton::QToolButton;
    QSize sizeHint() const override {
        return {std::max(48, fontMetrics().horizontalAdvance(text()) + 10), kContent};
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        paintState(p, rect(), underMouse(), isDown(), false);
        icon().paint(&p, QRect((width() - 26) / 2, 4, 26, 26));
        p.setPen(textColor(this));
        p.drawText(QRect(0, 34, width(), fontMetrics().height()), Qt::AlignCenter, text());
        paintArrow(p, QPointF(width() / 2.0, 60), theme::color(theme::Role::Muted));
    }
};

}  // namespace

// ----- RibbonButton -----

RibbonButton::RibbonButton(const QList<QAction*>& actions, const QString& settingsKey, QWidget* parent)
    : QToolButton(parent), actions_(actions), key_(settingsKey) {
    setProperty("ribbon", true);
    setAutoRaise(true);
    setAttribute(Qt::WA_Hover);
    QAction* first = actions_.front();
    if (actions_.size() > 1) {
        const QString last = QSettings().value(key_).toString();
        for (QAction* a : actions_)
            if (!last.isEmpty() && a->objectName() == last) first = a;
        auto* menu = new QMenu(this);
        for (QAction* a : actions_) {
            menu->addAction(a);
            connect(a, &QAction::triggered, this, [this, a] {
                if (defaultAction() == a) return;
                setDefaultAction(a);
                QSettings().setValue(key_, a->objectName());
                update();
            });
        }
        setMenu(menu);
    }
    setDefaultAction(first);
    if (hasArrow())
        setPopupMode(first->property("printPopup").toString() == "instant" ? InstantPopup : MenuButtonPopup);
    choose();
}

bool RibbonButton::hasArrow() const {
    return menu() != nullptr || (defaultAction() && defaultAction()->menu());
}

bool RibbonButton::available() const {
    return std::any_of(actions_.begin(), actions_.end(), [](QAction* a) { return a->isVisible(); });
}

// The command it runs must be one that is there.
void RibbonButton::choose() {
    if (defaultAction() && defaultAction()->isVisible()) return;
    for (QAction* a : actions_)
        if (a->isVisible()) {
            setDefaultAction(a);
            return;
        }
}

void RibbonButton::setLook(Look look) {
    choose();
    look_ = look;
    updateGeometry();
    update();
}

QString RibbonButton::caption() const { return defaultAction() ? defaultAction()->iconText() : text(); }

QStringList RibbonButton::captionLines(const QString& text) const {
    const QFontMetrics fm = fontMetrics();
    QStringList best{text};
    int width = fm.horizontalAdvance(text);
    if (width <= 56) return best;
    for (qsizetype i = 1; i + 1 < text.size(); ++i) {
        const bool space = text[i] == ' ', slash = text[i] == '/' || text[i] == '-';
        if (!space && !slash) continue;
        const QString a = text.left(space ? i : i + 1), b = text.mid(i + 1);
        const int w = std::max(fm.horizontalAdvance(a), fm.horizontalAdvance(b));
        if (w < width) best = {a, b}, width = w;
    }
    return best;
}

int RibbonButton::widthFor(Look look) const {
    const int arrow = hasArrow() ? kArrow : 0;
    if (look == Look::Glyph) return 28 + arrow;
    int text = 0;
    // Wide enough for the longest name of the item, so it never changes size.
    for (QAction* a : actions_) {
        if (look == Look::Row)
            text = std::max(text, fontMetrics().horizontalAdvance(a->iconText()));
        else
            for (const QString& l : captionLines(a->iconText()))
                text = std::max(text, fontMetrics().horizontalAdvance(l));
    }
    if (look == Look::Row) return 4 + kSmallIcon + 5 + text + 6 + arrow;
    return std::max(46, text + 10) + arrow;
}

QSize RibbonButton::sizeHint() const {
    return {widthFor(look_), look_ == Look::Large ? kContent : kRowHeight};
}

void RibbonButton::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool hover = isEnabled() && underMouse();
    paintState(p, rect(), hover, isDown(), isChecked());
    if (hasFocus() && !isDown()) {
        p.setPen(QPen(theme::color(theme::Role::Accent), 1, Qt::DotLine));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5), 3, 3);
    }
    const int arrow = hasArrow() ? kArrow : 0;
    const int w = width() - arrow;
    const QIcon::Mode mode = isEnabled() ? QIcon::Normal : QIcon::Disabled;
    const QColor ink = textColor(this);
    p.setPen(ink);
    if (look_ == Look::Large) {
        icon().paint(&p, QRect((w - kLargeIcon) / 2 + (arrow ? 2 : 0), 4, kLargeIcon, kLargeIcon),
                     Qt::AlignCenter, mode);
        const int lineHeight = 14;
        int y = 37;
        for (const QString& l : captionLines(caption())) {
            p.drawText(QRect(arrow ? 2 : 0, y, w, lineHeight), Qt::AlignCenter | Qt::TextDontClip, l);
            y += lineHeight;
        }
    } else {
        icon().paint(&p,
                     QRect(look_ == Look::Glyph ? (w - kSmallIcon) / 2 : 4, (height() - kSmallIcon) / 2,
                           kSmallIcon, kSmallIcon),
                     Qt::AlignCenter, mode);
        if (look_ == Look::Row)
            p.drawText(QRect(4 + kSmallIcon + 5, 0, width(), height()), Qt::AlignVCenter | Qt::AlignLeft,
                       caption());
    }
    if (arrow) {
        // Over its own half when the button runs a command and also opens a menu.
        if (hover && popupMode() == MenuButtonPopup) {
            p.setPen(theme::color(theme::Role::HintBorder));
            p.drawLine(QPointF(w + 0.5, 4), QPointF(w + 0.5, height() - 4));
        }
        paintArrow(
            p, QPointF(w + arrow / 2.0 - 0.5, look_ == Look::Large ? 4 + kLargeIcon / 2.0 : height() / 2.0),
            isEnabled() ? theme::color(theme::Role::Muted) : ink);
    }
}

// ----- RibbonGroup -----

RibbonGroup::RibbonGroup(const QString& id, const QString& title, const QIcon& icon, const QList<Item>& items,
                         bool glyphs, QWidget* parent)
    : QWidget(parent), title_(title), glyphs_(glyphs) {
    setObjectName("toolbarGroup");
    setProperty("groupId", id);
    setProperty("groupTitle", title);
    int i = 0;
    for (const Item& item : items) {
        auto* b = new RibbonButton(item.actions, "ui/toolbar/" + id + "/" + QString::number(i++), this);
        buttons_ << b;
        looks_ << item.look;
    }
    folded_ = new FoldedButton(this);
    folded_->setText(title);
    folded_->setIcon(icon);
    folded_->setToolTip(title);
    folded_->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(folded_);
    for (QAction* a : actions()) menu->addAction(a);
    folded_->setMenu(menu);
}

QList<QAction*> RibbonGroup::actions() const {
    QList<QAction*> out;
    for (RibbonButton* b : buttons_) out << b->commands();
    return out;
}

bool RibbonGroup::available() const {
    return std::any_of(buttons_.begin(), buttons_.end(), [](RibbonButton* b) { return b->available(); });
}

RibbonButton::Look RibbonGroup::lookAt(int index, Step step) const {
    if (step == Glyphs) return RibbonButton::Look::Glyph;
    return step == Full ? looks_[index] : RibbonButton::Look::Row;
}

// Places the buttons (or only measures) and returns the width of the group.
int RibbonGroup::arrange(Step step, bool apply) const {
    int x = kSide, column = 0, row = 0;
    QList<QPair<RibbonButton*, QRect>> places;
    if (step != Menu)
        for (int i = 0; i < buttons_.size(); ++i) {
            RibbonButton* b = buttons_[i];
            if (!b->available()) continue;
            const auto look = lookAt(i, step);
            const int w = b->widthFor(look);
            if (look == RibbonButton::Look::Large || row == 3) x += column, column = 0, row = 0;
            if (look == RibbonButton::Look::Large) {
                places << qMakePair(b, QRect(x, 0, w, kContent));
                x += w + 1;
                continue;
            }
            places << qMakePair(b, QRect(x, row++ * kRowHeight, w, kRowHeight));
            column = std::max(column, w + 1);
        }
    x += column;
    QFont small = font();
    small.setPointSizeF(8);
    int width = step == Menu
                    ? 2 * kSide + folded_->sizeHint().width()
                    : std::max(x - 1 + kSide, QFontMetrics(small).horizontalAdvance(title_) + 2 * kSide);
    if (!apply) return width;
    // Under a title wider than the buttons they stand in the middle.
    const int shift = step == Menu ? 0 : std::max(0, (width - (x - 1 + kSide)) / 2);
    for (RibbonButton* b : buttons_) b->hide();
    folded_->setVisible(step == Menu);
    if (step == Menu) folded_->setGeometry(QRect(QPoint(kSide, 2), folded_->sizeHint()));
    for (const auto& [b, r] : places) {
        b->setLook(r.height() == kContent ? RibbonButton::Look::Large
                   : step == Glyphs       ? RibbonButton::Look::Glyph
                                          : RibbonButton::Look::Row);
        b->setGeometry(r.translated(shift, 2));
        b->show();
    }
    return width;
}

int RibbonGroup::widthAt(Step step) const {
    if (step == Glyphs && !glyphs_) return -1;
    if (step == Menu && actions().size() < 2) return -1;
    return arrange(step, false);
}

void RibbonGroup::setStep(Step step) {
    step_ = step;
    resize(arrange(step, true), kHeight);
}

void RibbonGroup::paintEvent(QPaintEvent*) {
    QPainter p(this);
    QFont small = font();
    small.setPointSizeF(8);
    p.setFont(small);
    p.setPen(theme::color(theme::Role::Subtle));
    if (step_ != Menu) p.drawText(QRect(0, kHeight - 16, width(), 14), Qt::AlignCenter, title_);
    p.setPen(theme::color(theme::Role::Border));
    p.drawLine(width() - 1, 5, width() - 1, kHeight - 5);
}

// ----- RibbonPage -----

RibbonPage::RibbonPage(const QString& id, QWidget* parent) : QWidget(parent) {
    setObjectName("ribbonPage");
    setProperty("tabId", id);
    setFixedHeight(RibbonGroup::kHeight);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

RibbonGroup* RibbonPage::add(RibbonGroup* group) {
    group->setParent(this);
    groups_ << group;
    return group;
}

int RibbonPage::narrowest() const {
    int sum = 0;
    for (const RibbonGroup* g : groups_) {
        if (!g->available()) continue;
        int w = g->widthAt(RibbonGroup::Full);
        for (int s = 1; s < RibbonGroup::kSteps; ++s)
            if (const int at = g->widthAt(RibbonGroup::Step(s)); at > 0) w = std::min(w, at);
        sum += w;
    }
    return sum;
}

bool RibbonPage::refresh() {
    for (RibbonGroup* g : groups_) g->setVisible(g->available());
    fit();
    return std::any_of(groups_.begin(), groups_.end(), [](RibbonGroup* g) { return g->available(); });
}

void RibbonPage::fit() {
    QList<RibbonGroup*> shown;
    QList<int> widths;
    QList<RibbonGroup::Step> steps;
    int sum = 0;
    for (RibbonGroup* g : groups_)
        if (g->available()) {
            shown << g;
            steps << RibbonGroup::Full;
            widths << g->widthAt(RibbonGroup::Full);
            sum += widths.back();
        }
    for (int s = 1; s < RibbonGroup::kSteps; ++s)
        for (qsizetype i = shown.size() - 1; i >= 0 && sum > width(); --i) {
            const int w = shown[i]->widthAt(RibbonGroup::Step(s));
            if (w < 0 || w >= widths[i]) continue;
            sum += w - widths[i];
            widths[i] = w;
            steps[i] = RibbonGroup::Step(s);
        }
    // The last group to give way may have freed more than was needed: whatever
    // fits opens again, from the left.
    for (qsizetype i = 0; i < shown.size(); ++i)
        for (int s = 0; s < steps[i]; ++s) {
            const int w = shown[i]->widthAt(RibbonGroup::Step(s));
            if (w < 0 || sum - widths[i] + w > width()) continue;
            sum += w - widths[i];
            widths[i] = w;
            steps[i] = RibbonGroup::Step(s);
        }
    int x = 0;
    for (qsizetype i = 0; i < shown.size(); ++i) {
        shown[i]->setStep(steps[i]);
        shown[i]->move(x, 0);
        x += widths[i];
    }
}

void RibbonPage::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    fit();
}

}  // namespace modeler::app
