// SPDX-License-Identifier: MIT
#include "panel_kit.h"

#include "theme.h"

#include <QApplication>
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QPainter>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>
#include <QtMath>

#include <algorithm>

namespace modeler::app::ui {

using theme::Role;

namespace draw {

QPen outline(double w) { return QPen(theme::color(Role::Strong), w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin); }
QPen faint(double w) {
    QColor c = theme::color(Role::Subtle);
    c.setAlpha(170);
    return QPen(c, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
}
QPen accent(double w) { return QPen(theme::color(Role::Accent), w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin); }
QBrush body() {
    QColor c = theme::color(Role::Strong);
    c.setAlpha(38);
    return c;
}
QBrush highlight() { return theme::color(Role::AccentSoft); }

void arrow(QPainter& p, QPointF a, QPointF b, const QPen& pen, bool bothEnds) {
    p.save();
    p.setPen(pen);
    p.drawLine(a, b);
    p.setBrush(pen.color());
    p.setPen(Qt::NoPen);
    const double len = std::hypot(b.x() - a.x(), b.y() - a.y());
    const double head = std::min(6.0, len / 3);
    auto tip = [&](QPointF at, QPointF from) {
        const double t = std::atan2(at.y() - from.y(), at.x() - from.x());
        QPolygonF h{at};
        for (double s : {2.7, -2.7}) h << at + QPointF(std::cos(t + s), std::sin(t + s)) * head;
        p.drawPolygon(h);
    };
    if (len > 1) {
        tip(b, a);
        if (bothEnds) tip(a, b);
    }
    p.restore();
}

void label(QPainter& p, const QRectF& r, const QString& text, bool active) {
    p.save();
    QFont f = p.font();
    f.setPixelSize(10);
    f.setBold(active);
    p.setFont(f);
    p.setPen(theme::color(active ? Role::Accent : Role::Muted));
    p.drawText(r, Qt::AlignCenter, text);
    p.restore();
}

}  // namespace draw

// ----- FigureView, FigureField -----

FigureView::FigureView(Figure figure, QWidget* focusOf, QWidget* parent, QSize size)
    : QWidget(parent), figure_(std::move(figure)), focusOf_(focusOf), size_(size) {
    setFixedSize(size);
    if (focusOf_)
        connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
            const bool on = now && (now == focusOf_ || focusOf_->isAncestorOf(now));
            if (on != active_) active_ = on, update();
        });
    connect(theme::Notifier::instance(), &theme::Notifier::changed, this, qOverload<>(&QWidget::update));
}

void FigureView::setFigure(Figure figure) {
    figure_ = std::move(figure);
    update();
}

void FigureView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(theme::color(active_ ? Role::Accent : Role::Border), active_ ? 1.5 : 1.0));
    p.setBrush(theme::color(Role::Base));
    p.drawRoundedRect(QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75), 4, 4);
    if (figure_) figure_(p, QRectF(rect()).adjusted(6, 5, -6, -5), active_);
}

FigureField::FigureField(const QString& caption, Figure figure, QWidget* editor, QWidget* parent) : QWidget(parent) {
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(kGap + 2);
    figure_ = new FigureView(std::move(figure), editor, this);
    row->addWidget(figure_, 0, Qt::AlignTop);
    auto* right = new QVBoxLayout;
    right->setSpacing(3);
    auto* text = new QLabel(caption, this);
    text->setWordWrap(true);
    text->setBuddy(editor);
    theme::style(text, "color: {strong};");
    right->addWidget(text);
    right->addWidget(editor);
    right->addStretch(1);
    row->addLayout(right, 1);
    figure_->setToolTip(editor->toolTip());
}

// ----- Choices -----

// Lays its items out in rows, wrapping like words.
class FlowLayout : public QLayout {
public:
    explicit FlowLayout(QWidget* parent) : QLayout(parent) { setContentsMargins(0, 0, 0, 0); }
    ~FlowLayout() override {
        while (QLayoutItem* i = takeAt(0)) delete i;
    }
    void addItem(QLayoutItem* item) override { items_ << item; }
    int count() const override { return int(items_.size()); }
    QLayoutItem* itemAt(int i) const override { return items_.value(i); }
    QLayoutItem* takeAt(int i) override { return i >= 0 && i < items_.size() ? items_.takeAt(i) : nullptr; }
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override { return place(QRect(0, 0, w, 0), false); }
    QSize sizeHint() const override { return minimumSize(); }
    QSize minimumSize() const override {
        QSize s;
        for (const QLayoutItem* i : items_) s = s.expandedTo(i->minimumSize());
        return s;
    }
    void setGeometry(const QRect& r) override {
        QLayout::setGeometry(r);
        place(r, true);
    }

private:
    int place(const QRect& r, bool apply) const {
        int x = r.x(), y = r.y(), row = 0;
        for (QLayoutItem* i : items_) {
            if (i->isEmpty()) continue;
            const QSize s = i->sizeHint();
            if (x > r.x() && x + s.width() > r.right() + 1) x = r.x(), y += row + kGap, row = 0;
            if (apply) i->setGeometry({QPoint(x, y), s});
            x += s.width() + kGap;
            row = std::max(row, s.height());
        }
        return y + row - r.y();
    }
    QList<QLayoutItem*> items_;
};

ChoiceCard::ChoiceCard(const QString& caption, Figure figure, QWidget* parent)
    : QAbstractButton(parent), figure_(std::move(figure)) {
    setText(caption);
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    connect(theme::Notifier::instance(), &theme::Notifier::changed, this, qOverload<>(&QWidget::update));
}

QSize ChoiceCard::sizeHint() const {
    const QRect t = fontMetrics().boundingRect(QRect(0, 0, 92, 60), Qt::AlignHCenter | Qt::TextWordWrap, text());
    return {100, kFigureSize.height() + 8 + t.height() + 8};
}

void ChoiceCard::enterEvent(QEnterEvent* e) {
    QAbstractButton::enterEvent(e);
    update();
}

void ChoiceCard::leaveEvent(QEvent* e) {
    QAbstractButton::leaveEvent(e);
    update();
}

void ChoiceCard::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) p.setOpacity(0.45);
    const bool on = isChecked(), hot = isEnabled() && (underMouse() || hasFocus());
    p.setPen(QPen(theme::color(on ? Role::Accent : hot ? Role::Muted : Role::Border), on ? 2.0 : 1.0));
    p.setBrush(theme::color(on ? Role::AccentSoft : Role::Base));
    p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 6, 6);
    if (figure_) figure_(p, QRectF(8, 7, width() - 16, kFigureSize.height() - 8), on);
    p.setPen(theme::color(on ? Role::Text : Role::Strong));
    p.drawText(QRect(4, kFigureSize.height() + 4, width() - 8, height() - kFigureSize.height() - 8),
               Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, text());
}

ChoiceCards::ChoiceCards(QWidget* parent) : QWidget(parent), group_(new QButtonGroup(this)), flow_(new FlowLayout(this)) {
    QSizePolicy sp(QSizePolicy::Preferred, QSizePolicy::Preferred);
    sp.setHeightForWidth(true);
    setSizePolicy(sp);
    connect(group_, &QButtonGroup::buttonClicked, this, [this](QAbstractButton* b) { emit chosen(b->objectName()); });
}

ChoiceCard* ChoiceCards::add(const QString& id, const QString& caption, Figure figure, const QString& tip) {
    auto* c = new ChoiceCard(caption, std::move(figure), this);
    c->setObjectName(id);
    c->setToolTip(tip);
    group_->addButton(c);
    flow_->addWidget(c);
    if (group_->buttons().size() == 1) c->setChecked(true);
    return c;
}

QString ChoiceCards::current() const { return group_->checkedButton() ? group_->checkedButton()->objectName() : QString(); }

void ChoiceCards::setCurrent(const QString& id) {
    for (QAbstractButton* b : group_->buttons())
        if (b->objectName() == id) b->setChecked(true);
}

// ----- StatusCard -----

StatusCard::StatusCard(const QIcon& icon, const QString& title, QWidget* parent) : QFrame(parent) {
    setObjectName("statusCard");
    theme::style(this, "QFrame#statusCard { background: {base}; border: 1px solid {border}; border-radius: 6px; }");
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(10, 8, 10, 8);
    row->setSpacing(10);
    auto* pic = new QLabel(this);
    pic->setPixmap(icon.pixmap(32, 32));
    row->addWidget(pic);
    auto* text = new QVBoxLayout;
    text->setSpacing(2);
    auto* name = new QLabel(title, this);
    theme::style(name, "color: {text}; font-weight: bold;");
    text->addWidget(name);
    auto* line = new QHBoxLayout;
    line->setSpacing(5);
    dot_ = new QLabel(QString(QChar(0x25CF)), this);
    state_ = new QLabel(this);
    state_->setWordWrap(true);
    theme::style(state_, "color: {muted};");
    line->addWidget(dot_, 0, Qt::AlignTop);
    line->addWidget(state_, 1);
    text->addLayout(line);
    row->addLayout(text, 1);
    extra_ = new QHBoxLayout;
    extra_->setSpacing(4);
    row->addLayout(extra_);
    button_ = new QPushButton(this);
    button_->hide();
    row->addWidget(button_);
    setState(State::Off, {});
}

void StatusCard::setState(State state, const QString& text) {
    const char* c = state == State::Ready ? "{success}" : state == State::Problem ? "{error}" : state == State::Busy ? "{warning}" : "{subtle}";
    theme::style(dot_, QString("color: %1;").arg(c));
    state_->setText(text);
}

void StatusCard::setButton(const QString& text, bool primary) {
    button_->setText(text);
    button_->setVisible(!text.isEmpty());
    if (primary) makePrimary(button_);
    else theme::style(button_, "");
}

// ----- Small pieces -----

QLabel* sectionTitle(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setContentsMargins(0, kSectionGap - kGap, 0, 0);
    theme::style(l, "color: {strong}; font-weight: bold;");
    return l;
}

QLabel* note(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setWordWrap(true);
    theme::style(l, "color: {muted};");
    return l;
}

void makePrimary(QPushButton* b) {
    b->setCursor(Qt::PointingHandCursor);
    theme::style(b, "QPushButton { background: {accent}; color: {base}; font-weight: bold; border: none; border-radius: 5px; "
                    "padding: 6px 14px; } QPushButton:hover { background: {info}; } "
                    "QPushButton:disabled { background: {border}; color: {subtle}; }");
}

QVBoxLayout* column(QWidget* host) {
    auto* outer = new QHBoxLayout(host);
    outer->setContentsMargins(kMargin, kMargin, kMargin, kMargin);
    auto* inner = new QWidget(host);
    inner->setMaximumWidth(kColumnWidth);
    outer->addWidget(inner, 100);
    outer->addStretch(1);
    auto* v = new QVBoxLayout(inner);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(kGap);
    return v;
}

QLayout* flowRow(QWidget* host) {
    QSizePolicy sp(QSizePolicy::Preferred, QSizePolicy::Preferred);
    sp.setHeightForWidth(true);
    host->setSizePolicy(sp);
    return new FlowLayout(host);
}

}  // namespace modeler::app::ui
