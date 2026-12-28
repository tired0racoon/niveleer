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
#include <QRegularExpression>
#include <QListView>
#include <QScrollArea>
#include <QSettings>
#include <QSlider>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtMath>

#include <algorithm>
#include <cmath>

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
    caption_ = new QLabel(caption, this);
    caption_->setWordWrap(true);
    caption_->setBuddy(editor);
    theme::style(caption_, "color: {strong}; font-weight: 600;");
    right->addWidget(caption_);
    // A field with a width of its own keeps it, whatever the panel's.
    if (editor->maximumWidth() < QWIDGETSIZE_MAX) right->addWidget(editor, 0, Qt::AlignLeft);
    else right->addWidget(editor);
    right->addStretch(1);
    row->addLayout(right, 1);
    figure_->setToolTip(editor->toolTip());
}

void FigureField::setCaption(const QString& caption) { caption_->setText(caption); }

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
    // All items as wide as each other, sharing the row, up to `max` wide.
    void setEqual(int max) {
        equal_ = max;
        invalidate();
    }

private:
    int placeEqual(const QRect& r, bool apply) const {
        QList<QLayoutItem*> shown;
        int least = 1;
        for (QLayoutItem* i : items_)
            if (!i->isEmpty()) shown << i, least = std::max(least, i->minimumSize().width());
        if (shown.isEmpty()) return 0;
        const int n = int(shown.size());
        int cols = std::clamp((r.width() + kGap) / (least + kGap), 1, n);
        const int rows = (n + cols - 1) / cols;
        cols = (n + rows - 1) / rows;  // 2 + 2 rather than 3 + 1
        const int w = std::min(equal_, (r.width() - (cols - 1) * kGap) / cols);
        int y = r.y();
        for (int row = 0; row < rows; ++row) {
            int height = 0;
            for (int i = row * cols; i < std::min(n, (row + 1) * cols); ++i) height = std::max(height, shown[i]->hasHeightForWidth() ? shown[i]->heightForWidth(w) : shown[i]->sizeHint().height());
            for (int i = row * cols; apply && i < std::min(n, (row + 1) * cols); ++i)
                shown[i]->setGeometry({r.x() + (i % cols) * (w + kGap), y, w, height});
            y += height + kGap;
        }
        return y - kGap - r.y();
    }
    int equal_ = 0;

    int place(const QRect& r, bool apply) const {
        if (equal_) return placeEqual(r, apply);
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

int ChoiceCard::figureHeight() const { return compact_ ? 46 : kFigureSize.height(); }

int ChoiceCard::captionHeight(int w) const {
    if (text().isEmpty()) return 0;
    return fontMetrics().boundingRect(QRect(0, 0, w - 8, 200), Qt::AlignHCenter | Qt::TextWordWrap, text()).height();
}

QSize ChoiceCard::sizeHint() const {
    if (!compact_) return {100, heightForWidth(100)};
    int w = 62;
    for (const QString& word : text().split(' ')) w = std::max(w, fontMetrics().horizontalAdvance(word) + 12);
    return {w, heightForWidth(w)};
}

int ChoiceCard::heightForWidth(int w) const { return figureHeight() + captionHeight(w) + (compact_ ? 10 : 16); }

void ChoiceCard::setCompact(bool on) {
    compact_ = on;
    QSizePolicy sp(on ? QSizePolicy::Preferred : QSizePolicy::Fixed, on ? QSizePolicy::Preferred : QSizePolicy::Fixed);
    sp.setHeightForWidth(on);
    setSizePolicy(sp);
    setMinimumWidth(on ? sizeHint().width() : 0);  // the height follows from the width in use
    updateGeometry();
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
    if (figure_) figure_(p, QRectF(6, 6, width() - 12, figureHeight() - 8), on);
    p.setPen(theme::color(on ? Role::Text : Role::Strong));
    p.drawText(QRect(4, figureHeight() + (compact_ ? 1 : 4), width() - 8, height() - figureHeight() - 4),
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
    if (group_->exclusive() && group_->buttons().size() == 1) c->setChecked(true);
    return c;
}

QString ChoiceCards::current() const { return group_->checkedButton() ? group_->checkedButton()->objectName() : QString(); }

void ChoiceCards::setCurrent(const QString& id) {
    for (QAbstractButton* b : group_->buttons())
        if (b->objectName() == id) b->setChecked(true);
}

void ChoiceCards::setCompact(bool on) {
    for (ChoiceCard* c : cards()) c->setCompact(on);
    flow_->setEqual(on ? 112 : 0);
}

void ChoiceCards::setExclusive(bool on) { group_->setExclusive(on); }

QList<ChoiceCard*> ChoiceCards::cards() const { return findChildren<ChoiceCard*>(Qt::FindDirectChildrenOnly); }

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
    name_ = new QLabel(title, this);
    name_->setWordWrap(true);
    theme::style(name_, "color: {text}; font-weight: bold;");
    text->addWidget(name_);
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

void StatusCard::setTitle(const QString& title) { name_->setText(title); }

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

// ----- HelpText, FoldSection -----

HelpText::HelpText(QWidget* parent) : QWidget(parent), label_(new QLabel(this)), more_(new QToolButton(this)) {
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(kGap);
    label_->setWordWrap(true);
    theme::style(label_, "color: {muted};");
    row->addWidget(label_, 1);
    more_->setText("?");
    more_->setCheckable(true);
    more_->setFixedSize(20, 20);
    more_->setCursor(Qt::PointingHandCursor);
    theme::style(more_, "QToolButton { border: 1px solid {border}; border-radius: 10px; background: {base}; color: {muted}; font-weight: bold; } "
                        "QToolButton:hover, QToolButton:checked { border-color: {accent}; color: {accent}; }");
    row->addWidget(more_, 0, Qt::AlignTop);
    connect(more_, &QToolButton::toggled, this, &HelpText::show);
}

void HelpText::setText(const QString& text) {
    full_ = text;
    // Up to the first full stop that a new sentence follows.
    static const QRegularExpression end("[.!?]\\s+(?=[\\p{Lu}\\d\"\\x{ab}])", QRegularExpression::UseUnicodePropertiesOption);
    const auto m = end.match(text);
    first_ = m.hasMatch() ? text.left(m.capturedStart() + 1) : text;
    more_->setVisible(first_.size() < full_.size());
    more_->setToolTip(full_);
    more_->setChecked(false);
    show(false);
}

void HelpText::show(bool all) { label_->setText(all ? full_ : first_); }

FoldSection::FoldSection(const QString& title, const QString& settingsKey, QWidget* parent)
    : QWidget(parent), head_(new QToolButton(this)), host_(new QWidget(this)), body_(new QVBoxLayout(host_)) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, kGap, 0, 0);
    v->setSpacing(kGap);
    head_->setText(title);
    head_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    head_->setArrowType(Qt::RightArrow);
    head_->setIconSize({9, 9});
    head_->setCheckable(true);
    head_->setAutoRaise(true);
    head_->setCursor(Qt::PointingHandCursor);
    theme::style(head_, "QToolButton { border: none; background: transparent; color: {strong}; font-weight: bold; padding: 2px 0; } "
                        "QToolButton:hover { color: {accent}; }");
    v->addWidget(head_, 0, Qt::AlignLeft);
    body_->setContentsMargins(0, 0, 0, 0);
    body_->setSpacing(kGap);
    v->addWidget(host_);
    connect(head_, &QToolButton::toggled, this, [this](bool on) {
        head_->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
        host_->setVisible(on);
    });
    // Only the user's own click is remembered.
    connect(head_, &QToolButton::clicked, this, [settingsKey](bool on) {
        if (!settingsKey.isEmpty()) QSettings().setValue(settingsKey, on);
    });
    host_->hide();
    if (!settingsKey.isEmpty()) setOpen(QSettings().value(settingsKey, false).toBool());
}

bool FoldSection::isOpen() const { return head_->isChecked(); }
void FoldSection::setOpen(bool open) { head_->setChecked(open); }

QHBoxLayout* panelHeader(const QIcon& icon, const QString& title, QWidget* parent) {
    auto* row = new QHBoxLayout;
    row->setSpacing(kGap + 4);
    auto* pic = new QLabel(parent);
    pic->setPixmap(icon.pixmap(28, 28));
    row->addWidget(pic);
    auto* l = new QLabel(title, parent);
    l->setWordWrap(true);
    QFont f = l->font();
    f.setPointSizeF(f.pointSizeF() * 1.15);
    f.setBold(true);
    l->setFont(f);
    row->addWidget(l, 1);
    return row;
}

QWidget* sliderRow(QSlider* slider, QLabel* value, QWidget* parent) {
    auto* w = new QWidget(parent);
    auto* row = new QHBoxLayout(w);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(kGap + 2);
    slider->setMinimumWidth(80);
    slider->setMaximumWidth(220);
    row->addWidget(slider, 1);
    value->setMinimumWidth(value->fontMetrics().horizontalAdvance("300 %"));
    row->addWidget(value);
    row->addStretch(0);
    return w;
}

QLayout* wrapping(QWidget* host, int equal) {
    auto* flow = new FlowLayout(host);
    if (equal) flow->setEqual(equal);
    QSizePolicy sp(QSizePolicy::Preferred, QSizePolicy::Preferred);
    sp.setHeightForWidth(true);
    host->setSizePolicy(sp);
    return flow;
}

QScrollArea* scrolling(QWidget* page, QWidget* parent) {
    auto* s = new QScrollArea(parent);
    s->setWidgetResizable(true);
    s->setFrameShape(QFrame::NoFrame);
    s->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    s->setWidget(page);
    s->viewport()->setAutoFillBackground(false);
    page->setAutoFillBackground(false);
    return s;
}

void makePictureList(QListView* list) {
    theme::style(list, "QListView { background: {base}; border: 1px solid {border}; border-radius: 6px; outline: none; } "
                       "QListView::item { border: 1px solid transparent; border-radius: 6px; padding: 3px; color: {strong}; } "
                       "QListView::item:hover { border-color: {border}; } "
                       "QListView::item:selected { background: {accentSoft}; border: 2px solid {accent}; color: {text}; }");
}

QIcon pictureIcon(const QPixmap& picture) {
    QIcon i(picture);
    i.addPixmap(picture, QIcon::Selected);
    return i;
}

void setTileText(QToolButton* b, const QString& text) {
    const QFontMetrics fm(b->font());
    QString shown = text;
    if (fm.horizontalAdvance(text) > 72) {  // break where the two lines come out most alike
        int best = -1;
        for (int i = 1; i + 1 < text.size(); ++i)
            if ((text[i] == ' ' || text[i] == '/') && (best < 0 || std::abs(2 * i - text.size()) < std::abs(2 * best - text.size()))) best = i;
        if (best > 0) shown = (text[best] == '/' ? text.left(best + 1) : text.left(best)) + '\n' + text.mid(best + 1);
    }
    b->setText(shown);
    b->setMinimumWidth(std::max({b->minimumWidth(), 72, fm.size(Qt::TextShowMnemonic, shown).width() + 10}));
}

void makeTile(QToolButton* b, QSize icon) {
    b->setIconSize(icon);
    b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    b->setCheckable(true);
    b->setAutoRaise(true);
    b->setCursor(Qt::PointingHandCursor);
    QFont f = b->font();
    f.setPointSizeF(f.pointSizeF() * 0.9);
    b->setFont(f);
    b->setMinimumWidth(icon.width() + 8);
    theme::style(b, "QToolButton { border: 1px solid transparent; border-radius: 6px; padding: 3px 1px; } "
                    "QToolButton:hover { border-color: {border}; background: {base}; } "
                    "QToolButton:checked { border: 2px solid {accent}; background: {accentSoft}; }");
}

QToolButton* iconButton(const QIcon& icon, const QString& tip, QWidget* parent) {
    auto* b = new QToolButton(parent);
    b->setIcon(icon);
    b->setIconSize({18, 18});
    b->setToolTip(tip);
    b->setAutoRaise(true);
    b->setCursor(Qt::PointingHandCursor);
    return b;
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
