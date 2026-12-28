// SPDX-License-Identifier: MIT
#include "ai_chat.h"

#include "ai_icons.h"
#include "ai_text.h"
#include "icons.h"
#include "panel_kit.h"
#include "theme.h"

#include <QAbstractTextDocumentLayout>
#include <QActionGroup>
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QDateTime>
#include <QDir>
#include <QDragEnterEvent>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLocale>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace modeler::app {

using assist::AiClient;
using assist::ChatEvent;
using assist::ChatProblem;
using assist::ChatTool;
using theme::Role;

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }
std::string ss(const QString& s) { return s.toStdString(); }

constexpr int kPictureSide = 1568;   // larger pictures cost more and show no more
constexpr int kMaxPictures = 8;
constexpr int kPageWidth = 760;      // lines of text stay readable in a wide panel

QToolButton* flatButton(const QString& icon, const QString& tip, QWidget* parent) {
    auto* b = new QToolButton(parent);
    b->setAutoRaise(true);
    b->setIconSize({20, 20});
    b->setToolTip(tip);
    b->setIcon(aiIcon(icon));
    QObject::connect(theme::Notifier::instance(), &theme::Notifier::changed, b, [b, icon] { b->setIcon(aiIcon(icon)); });
    return b;
}

QImage scaledForChat(QImage im) {
    if (std::max(im.width(), im.height()) > kPictureSide)
        im = im.scaled(kPictureSide, kPictureSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return im;
}

assist::ChatImage encoded(const QImage& im) {
    QByteArray bytes;
    QBuffer b(&bytes);
    b.open(QIODevice::WriteOnly);
    im.save(&b, "PNG");
    assist::ChatImage out;
    if (bytes.size() > 1500000) {  // a photo
        bytes.clear();
        b.seek(0);
        QImage flat(im.size(), QImage::Format_RGB32);
        flat.fill(Qt::white);
        QPainter p(&flat);
        p.drawImage(0, 0, im);
        p.end();
        flat.save(&b, "JPG", 88);
        out.mime = "image/jpeg";
    }
    out.bytes = bytes.toStdString();
    return out;
}

QList<QImage> picturesOf(const QMimeData* d) {
    QList<QImage> out;
    if (d->hasUrls())
        for (const QUrl& u : d->urls()) {
            if (!u.isLocalFile()) continue;
            QImageReader r(u.toLocalFile());
            r.setAutoTransform(true);
            if (QImage im = r.read(); !im.isNull()) out << im;
        }
    if (out.isEmpty() && d->hasImage())
        if (QImage im = qvariant_cast<QImage>(d->imageData()); !im.isNull()) out << im;
    return out;
}

// What the assistant is doing, for a person who does not know its tools.
struct Words {
    QString text, icon;
};

QString shortened(QString s, int n = 70) {
    s = s.simplified();
    return s.size() > n ? s.left(n - 1) + QChar(0x2026) : s;
}

Words wordsOf(const ChatTool& t) {
    using K = ChatTool::Kind;
    const QString target = qs(t.target);
    const QString file = QFileInfo(QDir::fromNativeSeparators(target)).fileName();
    switch (t.kind) {
        case K::Niveleer:
            if (t.name == "inspect" || t.name == "status") return {AiChat::tr("Reading the model"), "read"};
            if (t.name == "guide" || t.name == "types") return {AiChat::tr("Looking up how it is built"), "guide"};
            if (t.name == "render" || t.name == "screenshot") return {AiChat::tr("Looking at the model"), "look"};
            if (t.name == "select") return {AiChat::tr("Pointing at it in the view"), "point"};
            if (t.name == "apply") return {AiChat::tr("Editing the model"), "edit"};
            if (t.name == "export") return {AiChat::tr("Saving to a file"), "save"};
            return {AiChat::tr("Working with the model"), "edit"};
        case K::Command: return {target.isEmpty() ? AiChat::tr("Running a command") : AiChat::tr("Running: %1").arg(shortened(target)), "command"};
        case K::Read: return {file.isEmpty() ? AiChat::tr("Reading a file") : AiChat::tr("Reading %1").arg(file), "file"};
        case K::Write: return {file.isEmpty() ? AiChat::tr("Writing a file") : AiChat::tr("Writing %1").arg(file), "file"};
        case K::Search: return {AiChat::tr("Searching"), "search"};
        case K::Web: return {target.isEmpty() ? AiChat::tr("Looking on the web") : AiChat::tr("Looking on the web: %1").arg(shortened(target, 50)), "web"};
        case K::Other: return {AiChat::tr("Using a tool: %1").arg(shortened(qs(t.name), 40)), "command"};
    }
    return {};
}

// ----- Pictures of the empty page -----

void isoBox(QPainter& p, QPointF o, double w, double d, double h, const QColor& c) {
    // o: the front bottom corner; w to the right, d to the left.
    const QPointF x(0.87, -0.5), y(-0.87, -0.5), z(0, -1);
    p.setPen(QPen(theme::color(Role::Base), 0.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(c.darker(115));
    p.drawPolygon(QPolygonF({o, o + x * w, o + x * w + z * h, o + z * h}));
    p.setBrush(c);
    p.drawPolygon(QPolygonF({o, o + y * d, o + y * d + z * h, o + z * h}));
    p.setBrush(c.lighter(125));
    p.drawPolygon(QPolygonF({o + z * h, o + x * w + z * h, o + x * w + y * d + z * h, o + y * d + z * h}));
}

ui::Figure figure(const QString& what) {
    return [what](QPainter& p, const QRectF& r, bool) {
        const QColor grey = theme::color(Role::Subtle), accent = theme::color(Role::Accent);
        const QPointF c(r.center().x(), r.bottom() - 4);
        if (what == "box") {
            isoBox(p, c, 24, 24, 14, grey);
            isoBox(p, c + QPointF(0, -21), 24, 24, 4, accent);
        } else if (what == "bracket") {
            isoBox(p, c + QPointF(-4, 0), 30, 18, 5, grey);
            isoBox(p, c + QPointF(-4, 0) + QPointF(-0.87, -0.5) * 14 + QPointF(0, -5), 30, 4, 22, grey);
            p.setBrush(accent);
            p.drawEllipse(c + QPointF(2.5, -26), 3.2, 4);
        } else if (what == "photo") {
            paintAiIcon(p, QRectF(r.left() + 2, r.center().y() - 14, 30, 30), "picture");
            ui::draw::arrow(p, {r.left() + 36, r.center().y()}, {r.left() + 50, r.center().y()}, ui::draw::accent(), false);
            isoBox(p, {r.right() - 15, r.bottom() - 8}, 14, 14, 14, accent);
        } else if (what == "round") {
            QPainterPath path;
            path.moveTo(r.left() + 14, r.bottom() - 3);
            path.lineTo(r.left() + 14, r.top() + 24);
            path.quadTo(r.left() + 14, r.top() + 4, r.left() + 34, r.top() + 4);
            path.lineTo(r.right() - 6, r.top() + 4);
            path.lineTo(r.right() - 6, r.bottom() - 3);
            path.closeSubpath();
            p.setPen(Qt::NoPen);
            p.setBrush(grey);
            p.drawPath(path);
            p.setPen(QPen(accent, 3, Qt::SolidLine, Qt::RoundCap));
            p.setBrush(Qt::NoBrush);
            QPainterPath arc;
            arc.moveTo(r.left() + 14, r.top() + 24);
            arc.quadTo(r.left() + 14, r.top() + 4, r.left() + 34, r.top() + 4);
            p.drawPath(arc);
        } else if (what == "hole") {
            isoBox(p, c, 30, 30, 9, grey);
            p.setPen(Qt::NoPen);
            p.setBrush(accent);
            p.drawEllipse(c + QPointF(0, -24), 11, 6.3);
        } else if (what == "explain") {
            isoBox(p, c + QPointF(-12, 0), 20, 20, 16, grey);
            paintAiIcon(p, QRectF(r.right() - 34, r.top() - 2, 28, 28), "assistant");
        } else if (what == "print") {
            p.setPen(QPen(grey, 3));
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRectF(c.x() - 26, r.top() + 2, 52, r.height() - 6));
            p.setPen(Qt::NoPen);
            for (int i = 0; i < 4; ++i) {
                p.setBrush(i == 3 ? accent : grey);
                p.drawRect(QRectF(c.x() - 13, c.y() - 9 - i * 6, 26, 4.6));
            }
            p.setBrush(accent);
            p.drawPolygon(QPolygonF({c + QPointF(-4, -37), c + QPointF(4, -37), c + QPointF(0, -31)}));
        } else if (what == "names") {
            isoBox(p, c + QPointF(-14, -4), 17, 17, 18, grey);
            p.setPen(QPen(accent, 1.5));
            p.setBrush(theme::color(Role::AccentSoft));
            const QRectF tag(c.x() + 2, r.top() + 10, 34, 16);
            p.drawRoundedRect(tag, 3, 3);
            p.setPen(QPen(accent, 2.4, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(tag.left() + 7, tag.center().y(), tag.right() - 7, tag.center().y());
        } else if (what == "improve") {
            isoBox(p, c + QPointF(-6, 0), 22, 22, 18, grey);
            paintAiIcon(p, QRectF(r.right() - 34, r.top() - 1, 26, 26), "edit");
        }
    };
}

QFrame* card(const char* border, QWidget* parent) {
    auto* f = new QFrame(parent);
    f->setObjectName("chatCard");
    theme::style(f, QString("QFrame#chatCard { background: {base}; border: 1px solid %1; border-radius: 7px; }").arg(border));
    return f;
}

QLabel* wrapped(const QString& text, QWidget* parent, const char* style = "color: {text};") {
    auto* l = new QLabel(text, parent);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    l->setMinimumWidth(1);
    theme::style(l, style);
    return l;
}

void deleteLayout(QLayout* l) {
    while (QLayoutItem* i = l->takeAt(0)) {
        if (QWidget* w = i->widget()) w->hide(), w->deleteLater();
        delete i;
    }
}

}  // namespace

// ----- Lines and cards of the conversation -----

// "Reading the model" with an icon; the state at the right.
class ToolLine : public QWidget {
public:
    ToolLine(const Words& words, QWidget* parent) : QWidget(parent) {
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(2, 0, 2, 0);
        row->setSpacing(7);
        icon_ = new QLabel(this);
        row->addWidget(icon_, 0, Qt::AlignTop);
        text_ = wrapped({}, this, "color: {muted};");
        row->addWidget(text_, 1);
        mark_ = new QLabel(this);
        row->addWidget(mark_, 0, Qt::AlignTop);
        connect(theme::Notifier::instance(), &theme::Notifier::changed, this, [this] { show(words_, status_); });
        show(words, ChatTool::Status::Running);
    }
    void show(const Words& words, ChatTool::Status status) {
        words_ = words;
        status_ = status;
        icon_->setPixmap(aiIcon(words.icon).pixmap(16, 16));
        text_->setText(count_ > 1 ? QString("%1  ×%2").arg(words.text).arg(count_) : words.text);
        if (status == ChatTool::Status::Running) mark_->clear();
        else mark_->setPixmap(aiIcon(status == ChatTool::Status::Done ? "done" : "failed").pixmap(12, 12));
        QWidget::show();
    }
    void again() { ++count_; }
    const Words& words() const { return words_; }
    ChatTool::Status status() const { return status_; }

private:
    QLabel *icon_, *text_, *mark_;
    Words words_;
    ChatTool::Status status_ = ChatTool::Status::Running;
    int count_ = 1;
};

// The assistant's thoughts: one small line, opened by a click.
class ThoughtLine : public QWidget {
public:
    explicit ThoughtLine(QWidget* parent) : QWidget(parent) {
        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(2);
        button_ = new QToolButton(this);
        button_->setAutoRaise(true);
        button_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button_->setArrowType(Qt::RightArrow);
        button_->setText(AiChat::tr("Thinking"));
        button_->setCursor(Qt::PointingHandCursor);
        theme::style(button_, "QToolButton { color: {subtle}; border: none; padding: 0; }");
        v->addWidget(button_, 0, Qt::AlignLeft);
        body_ = new QWidget(this);
        auto* b = new QVBoxLayout(body_);
        b->setContentsMargins(18, 0, 0, 0);
        text_ = new ChatText(body_);
        theme::style(text_, "QTextBrowser { background: transparent; color: {muted}; }");
        b->addWidget(text_);
        body_->hide();
        v->addWidget(body_);
        connect(button_, &QToolButton::clicked, this, [this] {
            body_->setVisible(body_->isHidden());
            button_->setArrowType(body_->isHidden() ? Qt::RightArrow : Qt::DownArrow);
            if (!body_->isHidden()) text_->setMarkdownText(thoughts_);
        });
        hide();
        clock_.start();
    }
    void append(const QString& t) {
        thoughts_ += t;
        if (thoughts_.trimmed().isEmpty()) return;  // some clients say only that they think
        show();
        if (!body_->isHidden()) text_->setMarkdownText(thoughts_);
    }
    void finish() {
        if (thoughts_.trimmed().isEmpty()) return deleteLater();
        button_->setText(AiChat::tr("Thought for %1 s").arg(std::max<qint64>(1, qRound64(clock_.elapsed() / 1000.0))));
    }

private:
    QToolButton* button_;
    QWidget* body_;
    ChatText* text_;
    QString thoughts_;
    QElapsedTimer clock_;
};

// One edit of the model: what it looks like now, what was done, Undo.
class ChangeCard : public QFrame {
public:
    ChangeCard(const AiChange& c, const AiChatHost& host, QWidget* parent) : QFrame(parent), step_(c.step), host_(host) {
        setObjectName("chatCard");
        theme::style(this, "QFrame#chatCard { background: {base}; border: 1px solid {border}; border-radius: 7px; }");
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(6, 6, 8, 6);
        row->setSpacing(9);
        if (!c.picture.isNull()) row->addWidget(new ChatPicture(c.picture, {96, 72}, this), 0, Qt::AlignTop);
        auto* right = new QVBoxLayout;
        right->setSpacing(3);
        auto* head = new QHBoxLayout;
        head->setSpacing(6);
        auto* icon = new QLabel(this);
        icon->setPixmap((c.feature.isEmpty() ? aiIcon("edit") : icons::featureIcon(ss(c.feature))).pixmap(18, 18));
        head->addWidget(icon, 0, Qt::AlignTop);
        title_ = wrapped(c.title, this);
        head->addWidget(title_, 1);
        right->addLayout(head);
        why_ = wrapped({}, this, "color: {muted};");
        why_->hide();
        right->addWidget(why_);
        right->addStretch(1);
        undo_ = new QPushButton(aiIcon("undo"), AiChat::tr("Undo"), this);
        undo_->setCursor(Qt::PointingHandCursor);
        undo_->setToolTip(AiChat::tr("Takes back exactly this change"));
        connect(undo_, &QPushButton::clicked, this, [this] {
            const QString why = host_.undoStep ? host_.undoStep(step_) : QString();
            if (!why.isEmpty()) why_->setText(why), why_->show();
            follow();
        });
        right->addWidget(undo_, 0, Qt::AlignLeft);
        row->addLayout(right, 1);
        follow();
    }
    // The model changed: is this step still in it?
    void follow() {
        const int state = step_ && host_.stepState ? host_.stepState(step_) : -2;
        if (state == state_) return;
        state_ = state;
        undo_->setVisible(state >= 0);
        why_->setVisible(state == -1);
        if (state == -1) why_->setText(AiChat::tr("Undone. Ctrl+Y brings it back."));
        QFont f = title_->font();
        f.setStrikeOut(state == -1);
        title_->setFont(f);
    }
    QPushButton* undoButton() const { return undo_; }
    QString why() const { return why_->isHidden() ? QString() : why_->text(); }

private:
    quint64 step_;
    const AiChatHost& host_;
    QLabel *title_, *why_;
    QPushButton* undo_;
    int state_ = -3;
};

// The input's frame shows the accent while the user writes.
namespace {

class Dots : public QWidget {
public:
    explicit Dots(QWidget* parent) : QWidget(parent) {
        setFixedHeight(18);
        timer_.setInterval(120);
        connect(&timer_, &QTimer::timeout, this, [this] { ++phase_, update(); });
    }

protected:
    void showEvent(QShowEvent*) override { timer_.start(); }
    void hideEvent(QHideEvent*) override { timer_.stop(); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 3; ++i) {
            QColor c = theme::color(Role::Accent);
            c.setAlphaF(0.25f + 0.75f * float(std::max(0.0, std::sin((phase_ - i * 2) * 0.55))));
            p.setBrush(c);
            p.drawEllipse(QPointF(9 + i * 11, height() / 2.0), 3.4, 3.4);
        }
    }

private:
    QTimer timer_;
    int phase_ = 0;
};

}  // namespace

// ----- ChatInput -----

ChatInput::ChatInput(QWidget* parent) : QPlainTextEdit(parent) {
    setFrameShape(QFrame::NoFrame);
    setTabChangesFocus(true);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    document()->setDocumentMargin(2);
    theme::style(this, "QPlainTextEdit { background: transparent; color: {text}; }");
    connect(document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged, this, &ChatInput::grow);
    grow();
}

void ChatInput::grow() {
    // The layout of a plain text document counts lines, not pixels.
    int lines = 0;
    for (QTextBlock b = document()->begin(); b.isValid(); b = b.next()) lines += std::max(1, b.layout()->lineCount());
    const int h = int(std::ceil(QFontMetricsF(font()).lineSpacing() * std::clamp(lines, 1, 9))) + 6;
    if (h != height()) setFixedHeight(h);
}

void ChatInput::resizeEvent(QResizeEvent* e) {
    QPlainTextEdit::resizeEvent(e);
    grow();
}

void ChatInput::keyPressEvent(QKeyEvent* e) {
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && !(e->modifiers() & (Qt::ShiftModifier | Qt::AltModifier))) {
        emit submitted();
        return;
    }
    QPlainTextEdit::keyPressEvent(e);
}

bool ChatInput::canInsertFromMimeData(const QMimeData* d) const {
    return d->hasImage() || d->hasUrls() || QPlainTextEdit::canInsertFromMimeData(d);
}

void ChatInput::insertFromMimeData(const QMimeData* d) {
    // Text wins over the picture of it that office programs put beside it.
    if (d->hasText() && !d->hasUrls()) return QPlainTextEdit::insertFromMimeData(d);
    const QList<QImage> images = picturesOf(d);
    if (!images.isEmpty()) emit pictures(images);
    else if (d->hasUrls() && std::any_of(d->urls().begin(), d->urls().end(), [](const QUrl& u) { return u.isLocalFile(); }))
        emit rejected(tr("Only pictures can be attached"));
    else QPlainTextEdit::insertFromMimeData(d);
}

// ----- AiChat: the page -----

AiChat::AiChat(AiChatHost host, QWidget* parent)
    : QWidget(parent), host_(std::move(host)), client_(aiclients::preferred()), session_(new AiSession(this)) {
    setAcceptDrops(true);
    setMinimumWidth(280);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(buildTop());

    banner_ = new QFrame(this);
    banner_->setObjectName("chatBanner");
    theme::style(banner_, "QFrame#chatBanner { background: {hintBg}; border: 1px solid {hintBorder}; border-radius: 5px; }");
    auto* bl = new QHBoxLayout(banner_);
    bl->setContentsMargins(8, 5, 5, 5);
    auto* warn = new QLabel(banner_);
    warn->setPixmap(aiIcon("warning").pixmap(18, 18));
    bl->addWidget(warn);
    bl->addWidget(wrapped(tr("Assistants are switched off: they cannot see this window."), banner_), 1);
    auto* on = new QPushButton(tr("Switch On"), banner_);
    connect(on, &QPushButton::clicked, this, [this] {
        if (host_.enableAssistant) host_.enableAssistant();
        refreshState();
    });
    bl->addWidget(on);
    auto* bannerRow = new QVBoxLayout;
    bannerRow->setContentsMargins(8, 0, 8, 4);
    bannerRow->addWidget(banner_);
    v->addLayout(bannerRow);

    scroll_ = new QScrollArea(this);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* host2 = new QWidget;
    auto* center = new QHBoxLayout(host2);
    center->setContentsMargins(0, 0, 0, 0);
    center->addStretch(1);
    page_ = new QWidget(host2);
    page_->setMaximumWidth(kPageWidth);
    center->addWidget(page_, 1000);
    center->addStretch(1);
    list_ = new QVBoxLayout(page_);
    list_->setContentsMargins(12, 8, 12, 8);
    list_->setSpacing(10);
    activity_ = new Dots(page_);
    activity_->hide();
    list_->addWidget(activity_);
    list_->addStretch(1);
    scroll_->setWidget(host2);
    v->addWidget(scroll_, 1);
    // The newest text stays in view until the user scrolls up to read.
    connect(scroll_->verticalScrollBar(), &QScrollBar::rangeChanged, this, [this](int, int max) {
        if (atEnd_) scroll_->verticalScrollBar()->setValue(max);
    });
    connect(scroll_->verticalScrollBar(), &QScrollBar::actionTriggered, this, [this] {
        QTimer::singleShot(0, this, [this] { atEnd_ = scroll_->verticalScrollBar()->value() >= scroll_->verticalScrollBar()->maximum() - 12; });
    });

    log_ = new QPlainTextEdit(this);
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(2000);
    log_->setLineWrapMode(QPlainTextEdit::NoWrap);
    log_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    log_->setFixedHeight(150);
    log_->hide();
    connect(session_, &AiSession::raw, log_, &QPlainTextEdit::appendPlainText);
    v->addWidget(log_);

    v->addWidget(buildComposer());

    connect(session_, &AiSession::event, this, &AiChat::onEvent);
    connect(session_, &AiSession::ended, this, &AiChat::onEnded);
    connect(theme::Notifier::instance(), &theme::Notifier::changed, this, [this] {
        updateClientButton();
        updateButtons();
        updateChips();
        if (empty_) fillEmptyPage();
    });
    setDebug(QSettings().value("aiChat/debug", false).toBool());
    if (host_.sessionsRoot) {
        // Not at once: the window opens first.
        QTimer::singleShot(5000, this, [this] {
            assist::cleanSessions(ss(host_.sessionsRoot()), QDateTime::currentSecsSinceEpoch());
        });
    }
    fillEmptyPage();
    refreshState();
}

AiChat::~AiChat() { shutdown(); }

QWidget* AiChat::buildTop() {
    auto* bar = new QWidget(this);
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(8, 6, 6, 6);
    row->setSpacing(2);
    clientButton_ = new QToolButton(bar);
    clientButton_->setAutoRaise(true);
    clientButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    clientButton_->setIconSize({20, 20});
    clientButton_->setPopupMode(QToolButton::InstantPopup);
    theme::style(clientButton_, "QToolButton::menu-indicator { image: none; width: 0; }");  // the arrow stands beside the name
    clientButton_->setToolTip(tr("Which assistant answers, and with which model"));
    clientMenu_ = new QMenu(clientButton_);
    clientMenu_->setToolTipsVisible(true);
    connect(clientMenu_, &QMenu::aboutToShow, this, &AiChat::fillClientMenu);
    clientButton_->setMenu(clientMenu_);
    row->addWidget(clientButton_);
    row->addStretch(1);
    auto* fresh = flatButton("new", tr("New chat"), bar);
    connect(fresh, &QToolButton::clicked, this, [this] {
        newChat();
        input_->setFocus();
    });
    row->addWidget(fresh);
    historyButton_ = flatButton("history", tr("Earlier chats"), bar);
    historyButton_->setPopupMode(QToolButton::InstantPopup);
    theme::style(historyButton_, "QToolButton::menu-indicator { image: none; }");
    historyMenu_ = new QMenu(historyButton_);
    connect(historyMenu_, &QMenu::aboutToShow, this, &AiChat::fillHistoryMenu);
    historyButton_->setMenu(historyMenu_);
    row->addWidget(historyButton_);
    auto* more = flatButton("more", tr("More"), bar);
    more->setPopupMode(QToolButton::InstantPopup);
    theme::style(more, "QToolButton::menu-indicator { image: none; }");
    auto* menu = new QMenu(more);
    menu->addAction(aiIcon("assistant"), tr("AI Assistant Settings..."), this, [this] {
        if (host_.openSettings) host_.openSettings();
    });
    menu->addSeparator();
    QAction* debug = menu->addAction(tr("Debug: Show the Raw Messages"));
    debug->setCheckable(true);
    connect(menu, &QMenu::aboutToShow, debug, [this, debug] { debug->setChecked(debug_); });
    connect(debug, &QAction::triggered, this, [this](bool on) {
        QSettings().setValue("aiChat/debug", on);
        setDebug(on);
    });
    more->setMenu(menu);
    row->addWidget(more);
    return bar;
}

QWidget* AiChat::buildComposer() {
    auto* outer = new QWidget(this);
    auto* ov = new QHBoxLayout(outer);
    ov->setContentsMargins(8, 4, 8, 8);
    ov->addStretch(1);
    composer_ = new QFrame(outer);
    composer_->setObjectName("chatComposer");
    composer_->setMaximumWidth(kPageWidth);
    theme::style(composer_, "QFrame#chatComposer { background: {base}; border: 1px solid {border}; border-radius: 9px; }");
    ov->addWidget(composer_, 1000);
    ov->addStretch(1);
    auto* v = new QVBoxLayout(composer_);
    v->setContentsMargins(8, 7, 6, 5);
    v->setSpacing(4);
    chips_ = new QWidget(composer_);
    ui::flowRow(chips_);
    v->addWidget(chips_);
    blindNote_ = new QFrame(composer_);
    blindNote_->setObjectName("blindNote");
    theme::style(blindNote_, "QFrame#blindNote { background: {accentSoft}; border-radius: 5px; }");
    auto* bn = new QHBoxLayout(blindNote_);
    bn->setContentsMargins(6, 3, 4, 3);
    auto* bnIcon = new QLabel(blindNote_);
    bnIcon->setPixmap(aiIcon("warning").pixmap(16, 16));
    bn->addWidget(bnIcon);
    auto* bnText = new QLabel(tr("This model does not see pictures and will guess."), blindNote_);
    bnText->setWordWrap(true);
    bn->addWidget(bnText, 1);
    auto* bnPick = new QPushButton(tr("Choose a Model..."), blindNote_);
    connect(bnPick, &QPushButton::clicked, this, [this] { clientButton_->showMenu(); });
    bn->addWidget(bnPick);
    blindNote_->hide();
    v->addWidget(blindNote_);
    input_ = new ChatInput(composer_);
    input_->setPlaceholderText(tr("What shall we do?"));
    connect(input_, &ChatInput::submitted, this, &AiChat::send);
    connect(input_, &ChatInput::pictures, this, [this](const QList<QImage>& images) {
        for (const QImage& i : images) attach(i);
    });
    connect(input_, &ChatInput::rejected, this, [this](const QString& why) {
        if (host_.message) host_.message(why);
    });
    connect(input_, &QPlainTextEdit::textChanged, this, &AiChat::updateButtons);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
        const bool on = now == input_;
        if (composer_->property("on").toBool() == on) return;
        composer_->setProperty("on", on);
        theme::style(composer_, QString("QFrame#chatComposer { background: {base}; border: 1px solid %1; border-radius: 9px; }")
                                    .arg(on ? "{accent}" : "{border}"));
    });
    v->addWidget(input_);
    auto* row = new QHBoxLayout;
    row->setSpacing(2);
    auto* picture = flatButton("picture", tr("Attach pictures. You can also paste them or drop them here"), composer_);
    connect(picture, &QToolButton::clicked, this, [this] {
        QStringList masks;
        for (const QByteArray& f : QImageReader::supportedImageFormats()) masks << "*." + QString::fromLatin1(f);
        for (const QString& file : QFileDialog::getOpenFileNames(this, tr("Attach Pictures"), {}, tr("Pictures (%1)").arg(masks.join(' ')))) {
            QImageReader r(file);
            r.setAutoTransform(true);
            attach(r.read());
        }
        input_->setFocus();
    });
    row->addWidget(picture);
    auto* view = flatButton("view", tr("Attach a picture of the current view"), composer_);
    connect(view, &QToolButton::clicked, this, [this] {
        if (host_.viewPicture) attach(host_.viewPicture());
        input_->setFocus();
    });
    row->addWidget(view);
    row->addStretch(1);
    sendButton_ = new QToolButton(composer_);
    sendButton_->setIconSize({18, 18});
    sendButton_->setFixedSize(32, 30);
    sendButton_->setCursor(Qt::PointingHandCursor);
    theme::style(sendButton_, "QToolButton { background: {accent}; border: none; border-radius: 7px; } "
                              "QToolButton:hover { background: {info}; } QToolButton:disabled { background: {border}; }");
    connect(sendButton_, &QToolButton::clicked, this, [this] { busy_ ? interrupt() : send(); });
    row->addWidget(sendButton_);
    v->addLayout(row);
    return outer;
}

void AiChat::add(QWidget* w) {
    if (empty_) {
        empty_->hide();
        empty_->deleteLater();
        empty_ = nullptr;
    }
    list_->insertWidget(list_->count() - 2, w);  // before the dots and the stretch
}

void AiChat::clearMessages() {
    while (list_->count() > 2) {
        QLayoutItem* i = list_->takeAt(0);
        if (QWidget* w = i->widget()) w->hide(), w->deleteLater();
        delete i;
    }
    empty_ = nullptr;
    answer_ = nullptr;
    answerId_.clear();
    answerEntry_ = -1;
    tools_.clear();
    questions_.clear();
    changes_.clear();
}

void AiChat::fillEmptyPage() {
    if (!entries_.isEmpty()) return;
    clearMessages();
    empty_ = new QWidget(page_);
    auto* v = new QVBoxLayout(empty_);
    v->setContentsMargins(0, 18, 0, 0);
    v->setSpacing(10);
    bool any = false;
    for (AiClient c : aiclients::kAll) any |= !aiclients::program(c).isEmpty();
    if (!any) {
        // Nothing to talk to yet: what to get, one button each.
        v->addWidget(ui::sectionTitle(tr("Connect an assistant"), empty_));
        for (AiClient c : aiclients::kAll) {
            auto* s = new ui::StatusCard(aiClientIcon(c), aiclients::name(c), empty_);
            s->setState(ui::StatusCard::State::Off, tr("Not installed"));
            s->setButton(tr("Install..."));
            connect(s->button(), &QPushButton::clicked, this, [c] { aiclients::openInstallPage(c); });
            v->addWidget(s);
        }
        v->addWidget(ui::note(tr("Install one, sign in to it once, then come back here."), empty_));
        list_->insertWidget(0, empty_);
        return;
    }
    auto* title = new QLabel(tr("What shall we make?"), empty_);
    title->setAlignment(Qt::AlignCenter);
    title->setWordWrap(true);
    QFont f = title->font();
    f.setPointSizeF(f.pointSizeF() * 1.35);
    f.setBold(true);
    title->setFont(f);
    v->addWidget(title);

    struct Suggestion {
        QString figure, caption, prompt;
    };
    const QString kind = host_.selectionKind ? host_.selectionKind() : QString();
    QList<Suggestion> list;
    if (kind == "edge") {
        list = {{"round", tr("Round it"), tr("Round these edges by 3 mm.")},
                {"explain", tr("What is this?"), tr("What did I select, and what is it for in this part?")},
                {"improve", tr("Improve it"), tr("What would you improve here for 3D printing?")}};
    } else if (!kind.isEmpty()) {
        list = {{"hole", tr("A hole here"), tr("Make a hole for an M4 screw in the middle of this face.")},
                {"explain", tr("What is this?"), tr("What did I select, and what is it for in this part?")},
                {"round", tr("Soften the edges"), tr("Round the edges around what I selected by 2 mm.")}};
    } else if (host_.hasBodies && host_.hasBodies()) {
        list = {{"print", tr("Ready to print?"), tr("Check this design for 3D printing: walls, overhangs, holes, size. What should I change?")},
                {"names", tr("Name the parts"), tr("Give every body a clear name.")},
                {"improve", tr("Improve it"), tr("Look at the design and suggest three improvements. Do not change anything yet.")}};
    } else {
        list = {{"box", tr("A box with a lid"), tr("Make a box 80 x 50 x 30 mm with a lid, walls 2 mm.")},
                {"bracket", tr("A bracket"), tr("Make an L-shaped bracket 60 x 40 x 40 mm, 4 mm thick, with two M4 holes on each side.")},
                {"photo", tr("From a picture"), QString()}};
    }
    auto* cards = new QWidget(empty_);
    QLayout* flow = ui::flowRow(cards);
    QList<QWidget*> all;
    int height = 0;
    for (const Suggestion& s : list) {
        auto* c = new ui::ChoiceCard(s.caption, figure(s.figure), cards);
        c->setCheckable(false);
        c->setToolTip(s.prompt.isEmpty() ? tr("Attach a photo or a drawing and say what to make of it") : s.prompt);
        const QString prompt = s.prompt;
        connect(c, &QAbstractButton::clicked, this, [this, prompt] {
            if (prompt.isEmpty()) {
                const QString file = QFileDialog::getOpenFileName(this, tr("Attach Pictures"), {}, tr("Pictures (%1)").arg("*.png *.jpg *.jpeg *.webp *.bmp"));
                QImageReader r(file);
                r.setAutoTransform(true);
                if (!file.isEmpty()) attach(r.read());
                if (attached_.isEmpty()) return;
                input_->setPlainText(tr("Make a model of what the picture shows. The longest side is 80 mm."));
            } else {
                input_->setPlainText(prompt);
            }
            // Not sent yet: the sizes are the user's to change.
            input_->moveCursor(QTextCursor::End);
            input_->setFocus();
        });
        flow->addWidget(c);
        all << c;
        height = std::max(height, c->sizeHint().height());
    }
    for (QWidget* c : all) c->setMinimumHeight(height);
    auto* row = new QHBoxLayout;
    row->addStretch(1);
    cards->setMinimumWidth(ui::kFigureSize.width() + 8);
    cards->setMaximumWidth(3 * 100 + 2 * ui::kGap);
    row->addWidget(cards, 100);
    row->addStretch(1);
    v->addLayout(row);
    list_->insertWidget(0, empty_);
}

void AiChat::updateButtons() {
    const bool can = !input_->toPlainText().trimmed().isEmpty() || !attached_.isEmpty();
    sendButton_->setIcon(aiIcon(busy_ ? "stop" : "send"));
    sendButton_->setToolTip(busy_ ? tr("Stop") : tr("Send (Enter). Shift+Enter starts a new line"));
    sendButton_->setEnabled(busy_ || can);
}

void AiChat::updateClientButton() {
    clientButton_->setIcon(aiClientIcon(client_));
    const QString id = model(client_);
    QString name;
    for (const QJsonValue& m : QJsonDocument::fromJson(QSettings().value(QString("aiChat/models/%1").arg(assist::clientKey(client_))).toByteArray()).array())
        if (m["id"].toString() == id) name = m["name"].toString();
    QString text = aiclients::name(client_);
    if (!id.isEmpty() && id != "default" && !name.isEmpty()) text += " · " + name;
    clientButton_->setText(QFontMetrics(clientButton_->font()).elidedText(text, Qt::ElideRight, std::max(40, width() - 170)) + QString::fromUtf8("  \u25BE"));
}

void AiChat::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    QTimer::singleShot(0, this, &AiChat::updateClientButton);
}

void AiChat::updateChips() {
    QLayout* l = chips_->layout();
    deleteLayout(l);
    auto chip = [&](const QIcon& icon, const QString& text, const QString& tip, std::function<void()> remove) {
        auto* f = new QFrame(chips_);
        f->setObjectName("chip");
        theme::style(f, "QFrame#chip { background: {accentSoft}; border-radius: 5px; }");
        auto* r = new QHBoxLayout(f);
        r->setContentsMargins(6, 2, 2, 2);
        r->setSpacing(5);
        auto* pic = new QLabel(f);
        pic->setPixmap(icon.pixmap(16, 16));
        r->addWidget(pic);
        auto* t = new QLabel(QFontMetrics(font()).elidedText(text, Qt::ElideRight, 200), f);
        r->addWidget(t);
        f->setToolTip(tip);
        auto* x = flatButton("close", tr("Remove"), f);
        x->setIconSize({10, 10});
        connect(x, &QToolButton::clicked, this, remove, Qt::QueuedConnection);
        r->addWidget(x);
        l->addWidget(f);
        f->show();
    };
    const QString label = !chipOff_ && host_.selectionLabel ? host_.selectionLabel() : QString();
    if (!label.isEmpty())
        chip(aiIcon("point"), label, tr("The assistant sees what is selected in the view"), [this] {
            chipOff_ = true;
            updateChips();
        });
    for (int i = 0; i < attached_.size(); ++i) {
        auto* f = new QWidget(chips_);
        auto* r = new QHBoxLayout(f);
        r->setContentsMargins(0, 0, 0, 0);
        r->setSpacing(0);
        r->addWidget(new ChatPicture(attached_[i], {72, 48}, f));
        auto* x = flatButton("close", tr("Remove"), f);
        x->setIconSize({10, 10});
        connect(x, &QToolButton::clicked, this, [this, i] {
            if (i < attached_.size()) attached_.removeAt(i);
            updateChips();
            updateButtons();
        }, Qt::QueuedConnection);
        r->addWidget(x, 0, Qt::AlignTop);
        l->addWidget(f);
        f->show();
    }
    chips_->setVisible(l->count() > 0);
    updateBlindNote();
}

void AiChat::updateBlindNote() {
    QString id = model(client_);
    if (id.isEmpty() || id == "default") id = QSettings().value(QString("aiChat/default/%1").arg(assist::clientKey(client_))).toString();
    blindNote_->setVisible((!attached_.isEmpty() || sentPictures_) && blind_.contains(id));
}

void AiChat::loadBlindModels() {
    aiclients::modelsWithoutPictures(client_, this, [this, c = client_](const QStringList& ids) {
        if (c != client_) return;
        blind_ = ids;
        updateBlindNote();
    });
}

void AiChat::scrollDown(bool always) {
    if (always) atEnd_ = true;
    if (atEnd_) scroll_->verticalScrollBar()->setValue(scroll_->verticalScrollBar()->maximum());
}

void AiChat::setDebug(bool on) {
    debug_ = on;
    log_->setVisible(on);
}

void AiChat::refreshState() {
    banner_->setVisible(host_.assistantEnabled && !host_.assistantEnabled());
    if (entries_.isEmpty()) {
        if (aiclients::program(client_).isEmpty()) client_ = aiclients::preferred();
        fillEmptyPage();
    }
    updateClientButton();
    updateButtons();
    updateChips();
}

void AiChat::selectionChanged() {
    chipOff_ = false;
    updateChips();
    if (empty_) fillEmptyPage();
}

void AiChat::modelChanged() {
    for (const auto& c : changes_)
        if (c) c->follow();
    if (empty_ && isVisible()) fillEmptyPage();
}

// ----- Clients, models, earlier chats -----

QString AiChat::model(AiClient c) { return QSettings().value(QString("aiChat/model/%1").arg(assist::clientKey(c))).toString(); }
void AiChat::setModel(AiClient c, const QString& id) { QSettings().setValue(QString("aiChat/model/%1").arg(assist::clientKey(c)), id); }

void AiChat::setClient(AiClient c) {
    aiclients::setPreferred(c);
    if (c == client_) return;
    newChat();
    client_ = c;
    blind_.clear();
    refreshState();
}

void AiChat::fillClientMenu() {
    clientMenu_->clear();
    if (blind_.isEmpty()) loadBlindModels();
    clientMenu_->addSection(tr("Assistant"));
    auto* group = new QActionGroup(clientMenu_);
    for (AiClient c : aiclients::kAll) {
        const bool there = !aiclients::program(c).isEmpty();
        QAction* a = clientMenu_->addAction(aiClientIcon(c), there ? aiclients::name(c) : tr("%1: install...").arg(aiclients::name(c)));
        if (!there) {
            connect(a, &QAction::triggered, this, [c] { aiclients::openInstallPage(c); });
            continue;
        }
        a->setCheckable(true);
        a->setChecked(c == client_);
        if (c != client_ && !entries_.isEmpty()) a->setToolTip(tr("Starts a new chat"));
        group->addAction(a);
        connect(a, &QAction::triggered, this, [this, c] { setClient(c); });
    }
    clientMenu_->addSection(tr("Model"));
    const QJsonArray models =
        QJsonDocument::fromJson(QSettings().value(QString("aiChat/models/%1").arg(assist::clientKey(client_))).toByteArray()).array();
    if (models.isEmpty()) {
        clientMenu_->addAction(tr("The list appears after the first message"))->setEnabled(false);
        return;
    }
    const QString current = model(client_);
    auto* modelGroup = new QActionGroup(clientMenu_);
    // "Provider/Model" goes into a menu per provider when there are many.
    QHash<QString, QMenu*> providers;
    for (const QJsonValue& m : models) {
        const QString id = m["id"].toString();
        QString name = m["name"].toString();
        QMenu* menu = clientMenu_;
        if (const int slash = name.indexOf('/'); slash > 0 && models.size() > 12) {
            const QString provider = name.left(slash);
            if (!providers.contains(provider)) providers[provider] = clientMenu_->addMenu(provider), providers[provider]->setToolTipsVisible(true);
            menu = providers[provider];
            name = name.mid(slash + 1);
        }
        QAction* a = menu->addAction(name);
        a->setToolTip(blind_.contains(id) ? tr("Does not see pictures") : m["description"].toString());
        if (!blind_.isEmpty() && !blind_.contains(id)) a->setIcon(aiIcon("picture"));  // the ones that see
        a->setCheckable(true);
        a->setChecked(id == current || (current.isEmpty() && id == "default"));
        modelGroup->addAction(a);
        connect(a, &QAction::triggered, this, [this, id] {
            setModel(client_, id);
            if (session_->running()) session_->setModel(id);
            sentPictures_ = false;
            updateClientButton();
            updateBlindNote();
        });
    }
}

void AiChat::fillHistoryMenu() {
    historyMenu_->clear();
    struct Chat {
        QString folder, title, document;
        AiClient client;
        qint64 when;
    };
    QList<Chat> chats;
    const QDir root(host_.sessionsRoot ? host_.sessionsRoot() : QString());
    for (const QFileInfo& d : root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
        QFile f(QDir(d.filePath()).filePath(assist::kChatFile));
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QJsonObject j = QJsonDocument::fromJson(f.readAll()).object();
        if (j["entries"].toArray().isEmpty()) continue;
        chats.push_back({d.filePath(), j["title"].toString(), j["document"].toString(),
                         assist::clientFromKey(ss(j["client"].toString())), qint64(j["updated"].toDouble())});
    }
    std::sort(chats.begin(), chats.end(), [](const Chat& a, const Chat& b) { return a.when > b.when; });
    if (chats.isEmpty()) {
        historyMenu_->addAction(tr("No earlier chats"))->setEnabled(false);
        return;
    }
    const QLocale locale;
    for (const Chat& c : chats.mid(0, 20)) {
        const QDateTime t = QDateTime::fromSecsSinceEpoch(c.when);
        const QString when = t.date() == QDate::currentDate() ? locale.toString(t.time(), QLocale::ShortFormat)
                                                               : locale.toString(t.date(), "d MMM");
        QString text = shortened(c.title, 44).replace('&', "&&");
        if (!c.document.isEmpty()) text += " · " + shortened(c.document, 20).replace('&', "&&");
        QAction* a = historyMenu_->addAction(aiClientIcon(c.client), text + "\t" + when, this, [this, c] { openChat(c.folder); });
        if (c.folder == dir_) a->setEnabled(false);
    }
}

void AiChat::newChat() {
    sentPictures_ = startingOver_ = false;
    if (busy_) save();
    session_->stop();
    setBusy(false);
    entries_.clear();
    dir_.clear();
    sessionId_.clear();
    title_.clear();
    startedDocument_.clear();
    answered_ = resumed_ = false;
    last_ = {};
    log_->clear();
    fillEmptyPage();
    updateChips();
}

// ----- The record -----

QString AiChat::storeImage(const QImage& image) {
    if (dir_.isEmpty() || image.isNull()) return {};
    QDir dir(dir_);
    dir.mkpath("chat-images");
    for (int n = 1;; ++n) {
        const QString name = QString("%1.png").arg(n);
        const QString path = dir.filePath("chat-images/" + name);
        if (QFileInfo::exists(path)) continue;
        return image.save(path, "PNG") ? name : QString();
    }
}

QImage AiChat::loadImage(const QString& name) const {
    // Only a plain name: the file may have been edited.
    return QFileInfo(name).fileName() == name ? QImage(QDir(dir_).filePath("chat-images/" + name)) : QImage();
}

void AiChat::save() {
    if (dir_.isEmpty() || entries_.isEmpty()) return;
    if (answer_ && answerEntry_ >= 0) entries_[answerEntry_].text = answer_->text();
    QJsonArray list;
    for (const Entry& e : entries_) {
        QJsonObject o{{"role", e.role}, {"text", e.text}};
        if (!e.extra.isEmpty()) o["extra"] = e.extra;
        if (!e.images.isEmpty()) o["images"] = QJsonArray::fromStringList(e.images);
        list << o;
    }
    const QJsonObject j{{"version", 1}, {"client", assist::clientKey(client_)}, {"session", sessionId_}, {"title", title_},
                        {"document", startedDocument_}, {"updated", double(QDateTime::currentSecsSinceEpoch())}, {"entries", list}};
    QSaveFile f(QDir(dir_).filePath(assist::kChatFile));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(j).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

bool AiChat::openChat(const QString& folder) {
    QFile f(QDir(folder).filePath(assist::kChatFile));
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QJsonObject j = QJsonDocument::fromJson(f.readAll()).object();
    if (j["version"].toInt() != 1) return false;
    newChat();
    dir_ = folder;
    client_ = assist::clientFromKey(ss(j["client"].toString()));
    blind_.clear();
    sessionId_ = j["session"].toString();
    title_ = j["title"].toString();
    startedDocument_ = j["document"].toString();
    answered_ = !sessionId_.isEmpty();
    for (const QJsonValue& v : j["entries"].toArray()) {
        Entry e{v["role"].toString(), v["text"].toString(), v["extra"].toString(), {}};
        QList<QImage> images;
        for (const QJsonValue& i : v["images"].toArray()) {
            e.images << i.toString();
            if (QImage im = loadImage(i.toString()); !im.isNull()) images << im;
        }
        if (e.role == "user") {
            addUser(e.text, e.extra, images);
        } else if (e.role == "assistant") {
            addAnswer()->setText(e.text);
        } else if (e.role == "change") {
            // Its undo step belonged to another time.
            auto* c = new ChangeCard({e.text, e.extra, 0, images.value(0)}, host_, page_);
            add(c);
        } else if (e.role == "tool") {
            auto* t = new ToolLine({e.text, e.extra}, page_);
            t->show({e.text, e.extra}, ChatTool::Status::Done);
            add(t);
        }
        entries_ << e;
    }
    updateClientButton();
    scrollDown(true);
    return true;
}

QString AiChat::transcript() const {
    QString s;
    for (int i = 0; i < entries_.size(); ++i)
        s += entries_[i].role + ": " + (i == answerEntry_ && answer_ ? answer_->text() : entries_[i].text) + "\n";
    return s;
}

// ----- Sending -----

void AiChat::ask() {
    chipOff_ = false;
    updateChips();
    if (host_.selectionLabel && host_.selectionLabel().isEmpty() && host_.message)
        host_.message(tr("Select a body, a face or an edge in the view, then ask about it."));
    input_->setFocus();
}

void AiChat::attach(const QImage& image) {
    if (image.isNull()) return;
    if (attached_.size() >= kMaxPictures) {
        if (host_.message) host_.message(tr("Up to %n pictures in one message", nullptr, kMaxPictures));
        return;
    }
    attached_ << scaledForChat(image);
    loadBlindModels();
    updateChips();
    updateButtons();
}

void AiChat::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasImage() || e->mimeData()->hasUrls()) e->acceptProposedAction();
}

void AiChat::dropEvent(QDropEvent* e) {
    const QList<QImage> images = picturesOf(e->mimeData());
    for (const QImage& i : images) attach(i);
    if (images.isEmpty() && host_.message) host_.message(ChatInput::tr("Only pictures can be attached"));
    e->acceptProposedAction();
}

void AiChat::send() {
    const QString text = input_->toPlainText().trimmed();
    if (busy_ || (text.isEmpty() && attached_.isEmpty())) return;
    if (host_.assistantEnabled && !host_.assistantEnabled()) {
        refreshState();  // the banner has the switch
        return;
    }
    const QString document = host_.documentName ? host_.documentName() : QString();
    if (dir_.isEmpty()) {
        try {
            dir_ = qs(assist::makeSessionFolder(ss(host_.sessionsRoot()), ss(document)));
        } catch (const std::exception& e) {
            showProblem(ChatProblem::Other, tr("Cannot make a folder for the chat: %1").arg(QString::fromUtf8(e.what())), 0);
            return;
        }
        title_ = shortened(text.isEmpty() ? tr("Picture") : text, 60);
        startedDocument_ = document;
        toldDocument_ = document;
    }
    Prompt p;
    const QString chip = !chipOff_ && host_.selectionLabel ? host_.selectionLabel() : QString();
    if (!chip.isEmpty()) p.text = host_.selectionPrompt().trimmed() + "\n\n";
    // The instructions name the design the client was started with.
    if (session_->running() && document != toldDocument_) {
        p.text.prepend(QString("(The open design is now: %1)\n").arg(document));
        toldDocument_ = document;
    }
    p.text += text;
    Entry e{"user", text, chip, {}};
    for (const QImage& i : attached_) {
        p.images.push_back(encoded(i));
        if (const QString name = storeImage(i); !name.isEmpty()) e.images << name;
    }
    addUser(text, chip, attached_);
    entries_ << e;
    input_->clear();
    sentPictures_ = !attached_.isEmpty();
    attached_.clear();
    updateChips();
    deliver(p);
}

bool AiChat::ensureSession(QString* error) {
    if (session_->running()) return true;
    const QString program = aiclients::program(client_);
    if (program.isEmpty()) {
        showProblem(ChatProblem::NotInstalled, {}, 0);
        return false;
    }
    assist::ClientSessionSpec spec;
    spec.client = client_;
    spec.program = ss(program);
    spec.cliPath = ss(QDir::fromNativeSeparators(host_.cliPath()));
    spec.workspaceDir = ss(QDir::toNativeSeparators(dir_));
    toldDocument_ = host_.documentName();
    spec.documentName = ss(toldDocument_);
    spec.documentPath = ss(QDir::toNativeSeparators(host_.documentPath()));
    spec.liveEndpoint = ss(host_.liveEndpoint());
    spec.model = ss(model(client_));
    resumed_ = answered_ && !sessionId_.isEmpty();
    if (resumed_) spec.resumeId = ss(sessionId_);
    if (!session_->start(spec, error)) {
        showProblem(ChatProblem::Other, tr("%1 did not start: %2").arg(aiclients::name(client_), *error), 0);
        return false;
    }
    return true;
}

void AiChat::deliver(const Prompt& p) {
    last_ = p;
    if (problem_) problem_->deleteLater();
    setBusy(true);
    scrollDown(true);
    QString error;
    if (!ensureSession(&error)) return setBusy(false);
    session_->send(p.text, p.images);
    save();
}

void AiChat::retry() {
    if (busy_ || (last_.text.isEmpty() && last_.images.empty())) return;
    session_->stop();  // a new login is read when the program starts
    deliver(last_);
}

void AiChat::interrupt() {
    if (busy_) session_->interrupt();
}

void AiChat::shutdown() {
    if (busy_) save();
    session_->disconnect(this);
    session_->stop();
}

void AiChat::setBusy(bool on) {
    busy_ = on;
    activity_->setVisible(on);
    updateButtons();
}

// ----- Receiving -----

// The text, thought or tool line that was growing is complete.
void AiChat::endBlocks() {
    if (answer_) {
        answer_->finish();
        if (answerEntry_ >= 0) entries_[answerEntry_].text = answer_->text();
        answer_ = nullptr;
        answerEntry_ = -1;
        answerId_.clear();
    }
    if (thought_) thought_->finish(), thought_ = nullptr;
}

ChatAnswer* AiChat::addAnswer() {
    auto* a = new ChatAnswer(page_);
    connect(a, &ChatAnswer::reference, this, &AiChat::onReference);
    add(a);
    return a;
}

void AiChat::addUser(const QString& text, const QString& chip, const QList<QImage>& images) {
    // At the right, as wide as its text.
    class Bubble : public QWidget {
    public:
        Bubble(QWidget* parent) : QWidget(parent) {
            auto* row = new QHBoxLayout(this);
            row->setContentsMargins(0, 4, 0, 0);
            row->addStretch(1);
            frame = new QFrame(this);
            frame->setObjectName("bubble");
            theme::style(frame, "QFrame#bubble { background: {accentSoft}; border-radius: 9px; }");
            row->addWidget(frame);
        }
        void resizeEvent(QResizeEvent* e) override {
            QWidget::resizeEvent(e);
            if (!text) return;
            const int most = int(width() * 0.88) - 20;
            text->setFixedWidth(std::clamp(int(std::ceil(text->idealWidth())) + 2, 20, std::max(40, most)));
        }
        QFrame* frame;
        ChatText* text = nullptr;
    };
    auto* b = new Bubble(page_);
    auto* v = new QVBoxLayout(b->frame);
    v->setContentsMargins(10, 7, 10, 7);
    v->setSpacing(5);
    if (!chip.isEmpty()) {
        auto* row = new QHBoxLayout;
        row->setSpacing(5);
        auto* pic = new QLabel(b->frame);
        pic->setPixmap(aiIcon("point").pixmap(14, 14));
        row->addWidget(pic);
        auto* l = new QLabel(QFontMetrics(font()).elidedText(chip, Qt::ElideRight, 210), b->frame);
        theme::style(l, "color: {muted};");
        row->addWidget(l, 1);
        v->addLayout(row);
    }
    // Two in a row fit the narrowest panel.
    for (int i = 0; i < images.size(); i += 2) {
        auto* row = new QHBoxLayout;
        for (int k = i; k < std::min<int>(i + 2, images.size()); ++k)
            row->addWidget(new ChatPicture(images[k], images.size() == 1 ? QSize(220, 160) : QSize(110, 84), b->frame));
        row->addStretch(1);
        v->addLayout(row);
    }
    if (!text.isEmpty()) {
        b->text = new ChatText(b->frame);
        b->text->setPlain(text);
        v->addWidget(b->text);
    }
    add(b);
}

void AiChat::onEvent(const ChatEvent& e) {
    using T = ChatEvent::Type;
    switch (e.type) {
        case T::Ready:
            if (!e.text.empty()) sessionId_ = qs(e.text);
            break;
        case T::Models: {
            QJsonArray list;
            for (const auto& m : e.models)
                list << QJsonObject{{"id", qs(m.id)}, {"name", qs(m.name)}, {"description", qs(m.description)}};
            QSettings().setValue(QString("aiChat/models/%1").arg(assist::clientKey(client_)), QJsonDocument(list).toJson(QJsonDocument::Compact));
            // The client's own choice, while the user has made none.
            if (model(client_).isEmpty()) QSettings().setValue(QString("aiChat/default/%1").arg(assist::clientKey(client_)), qs(e.text));
            updateClientButton();
            updateBlindNote();
            break;
        }
        case T::Text: {
            if (e.text.empty()) break;
            if (!answer_ || answerId_ != qs(e.id)) {
                endBlocks();
                answer_ = addAnswer();
                answerId_ = qs(e.id);
                answerEntry_ = int(entries_.size());
                entries_ << Entry{"assistant", {}, {}, {}};
            }
            answer_->append(qs(e.text));
            break;
        }
        case T::Thinking:
            if (!thought_) {
                endBlocks();
                thought_ = new ThoughtLine(page_);
                add(thought_);
            }
            thought_->append(qs(e.text));
            break;
        case T::Tool: showTool(e.tool); break;
        case T::Permission: showQuestion(qs(e.id), e.tool); break;
        case T::Withdrawn:
            if (QWidget* w = questions_.take(qs(e.id))) w->hide(), w->deleteLater();
            break;
        case T::Error: {
            // The earlier session is gone: go on in a new one instead of failing.
            if (resumed_ && e.problem == ChatProblem::Other && qs(e.text).contains("No conversation found", Qt::CaseInsensitive)) {
                startOver();
                break;
            }
            endBlocks();
            showProblem(e.problem, qs(e.text), e.resetsAt);
            if (!session_->busy()) setBusy(false);
            break;
        }
        case T::TurnEnd: {
            if (startingOver_) break;
            endBlocks();
            for (const auto& t : tools_)
                if (t && t->status() == ChatTool::Status::Running) t->show(t->words(), ChatTool::Status::Failed);
            tools_.clear();
            if (e.problem == ChatProblem::Stopped) add(wrapped(tr("Stopped"), page_, "color: {subtle};"));
            // Only a session with an answer can be resumed later.
            if (!entries_.isEmpty() && entries_.last().role != "user") answered_ = true;
            setBusy(false);
            save();
            break;
        }
    }
    if (atEnd_) QTimer::singleShot(0, this, [this] { scrollDown(); });
}

// The same message again in a new session; the panel stays busy meanwhile.
void AiChat::startOver() {
    answered_ = resumed_ = false;
    sessionId_.clear();
    startingOver_ = true;
    QTimer::singleShot(0, this, [this] {
        if (!std::exchange(startingOver_, false)) return;  // a new chat was opened
        session_->stop();
        deliver(last_);
    });
}

void AiChat::onEnded(const QString& why) {
    if (!busy_ || startingOver_) return;  // between turns: the next message starts it again
    endBlocks();
    for (const auto& q : std::exchange(questions_, {}))
        if (q) q->deleteLater();
    if (resumed_ && why.contains("No conversation found", Qt::CaseInsensitive)) {
        return startOver();
    }
    setBusy(false);
    // The program has usually told the reason already.
    if (!problem_) {
        ChatProblem p = assist::problemOf(ss(why));
        showProblem(p, tr("%1 ended unexpectedly. %2").arg(aiclients::name(client_), shortened(why, 300)), 0);
    }
    save();
}

void AiChat::showTool(const ChatTool& tool) {
    const QString id = qs(tool.id);
    const Words words = wordsOf(tool);
    if (const auto it = tools_.constFind(id); it != tools_.constEnd()) {
        ToolLine* line = it.value();
        if (!line) return;
        const bool failed = tool.status == ChatTool::Status::Failed;
        Words w = words;
        if (failed && tool.kind == ChatTool::Kind::Niveleer && tool.name == "apply") w.text = tr("This edit did not work, the model is unchanged");
        line->show(w, tool.status);
        if (failed) line->setToolTip(qs(tool.error).left(600));
        if (tool.status != ChatTool::Status::Running) {
            if (tool.status == ChatTool::Status::Done && (entries_.isEmpty() || entries_.last().role != "tool" || entries_.last().text != words.text))
                entries_ << Entry{"tool", words.text, words.icon, {}};
            tools_.remove(id);
        }
        return;
    }
    if (tool.status != ChatTool::Status::Running) return;
    endBlocks();
    // The same thing again is one line with a count.
    QWidget* before = nullptr;
    for (int i = list_->count() - 3; i >= 0 && !before; --i)
        if (QWidget* w = list_->itemAt(i)->widget(); w && !w->isHidden()) before = w;
    ToolLine* line = dynamic_cast<ToolLine*>(before);
    if (line && line->status() == ChatTool::Status::Done && line->words().text == words.text) {
        line->again();
        line->show(words, ChatTool::Status::Running);
    } else {
        line = new ToolLine(words, page_);
        line->setProperty("tool", qs(tool.name));
        add(line);
    }
    tools_[id] = line;
}

void AiChat::modelEdited(const AiChange& change) {
    // The card says it better than the line.
    for (auto it = tools_.begin(); it != tools_.end();) {
        if (it.value() && it.value()->property("tool").toString() == "apply") {
            it.value()->hide();
            it.value()->deleteLater();
            it = tools_.erase(it);
        } else {
            ++it;
        }
    }
    endBlocks();
    auto* c = new ChangeCard(change, host_, page_);
    changes_ << c;
    add(c);
    Entry e{"change", change.title, change.feature, {}};
    if (const QString name = storeImage(change.picture); !name.isEmpty()) e.images << name;
    entries_ << e;
    for (const auto& other : changes_)
        if (other) other->follow();
}

void AiChat::showQuestion(const QString& id, const ChatTool& tool) {
    using K = ChatTool::Kind;
    endBlocks();
    QString title, icon, target = qs(tool.target);
    switch (tool.kind) {
        case K::Command: title = tr("Run a command on this computer?"), icon = "command"; break;
        case K::Read: title = tr("Read a file outside the chat's folder?"), icon = "file"; break;
        case K::Write: title = tr("Write a file on this computer?"), icon = "file"; break;
        case K::Web: title = tr("Open a page on the web?"), icon = "web"; break;
        case K::Search: title = tr("Search the files on this computer?"), icon = "search"; break;
        case K::Niveleer:
            title = tool.name == "export" ? tr("Save a file here?") : tr("Work with a file on this computer?");
            icon = "save";
            target = qs(tool.input.value("path", tool.input.value("document", std::string())));
            break;
        case K::Other: title = tr("Use the tool \"%1\"?").arg(shortened(qs(tool.name), 40)), icon = "command"; break;
    }
    if (target.isEmpty()) target = qs(tool.input.dump(2, ' ', false, assist::Json::error_handler_t::replace));
    if (tool.paths.size() > 1) {
        target.clear();
        for (const auto& p : tool.paths) target += (target.isEmpty() ? "" : "\n") + qs(p);
    }
    auto* f = card("{warning}", page_);
    auto* v = new QVBoxLayout(f);
    v->setContentsMargins(10, 8, 10, 10);
    v->setSpacing(7);
    auto* head = new QHBoxLayout;
    auto* pic = new QLabel(f);
    pic->setPixmap(aiIcon(icon).pixmap(20, 20));
    head->addWidget(pic, 0, Qt::AlignTop);
    head->addWidget(wrapped(title, f, "color: {text}; font-weight: bold;"), 1);
    v->addLayout(head);
    // All of it, as it is: this is what the user agrees to.
    auto* what = new ChatText(f);
    what->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    theme::style(what, "QTextBrowser { background: {panel}; color: {text}; }");
    what->setPlain(target);
    v->addWidget(what);
    auto* buttons = new QWidget(f);
    QLayout* flow = ui::flowRow(buttons);
    auto answer = [this, id, f, title, target, icon](bool allow, bool forChat) {
        if (!questions_.contains(id)) return;
        questions_.remove(id);
        f->hide();
        f->deleteLater();
        if (!allow) {
            auto* line = new ToolLine({tr("Not allowed: %1").arg(shortened(target)), icon}, page_);
            line->show(line->words(), ChatTool::Status::Failed);
            add(line);
        }
        session_->answer(id, allow, forChat);
    };
    auto* once = new QPushButton(tr("Allow Once"), buttons);
    ui::makePrimary(once);
    once->setObjectName("allow-once");
    connect(once, &QPushButton::clicked, this, [answer] { answer(true, false); });
    flow->addWidget(once);
    auto* chat = new QPushButton(tr("Allow for This Chat"), buttons);
    chat->setObjectName("allow-chat");
    chat->setToolTip(tr("Exactly this request is not asked about again in this chat"));
    connect(chat, &QPushButton::clicked, this, [answer] { answer(true, true); });
    flow->addWidget(chat);
    auto* deny = new QPushButton(tr("Deny"), buttons);
    deny->setObjectName("deny");
    connect(deny, &QPushButton::clicked, this, [answer] { answer(false, false); });
    flow->addWidget(deny);
    v->addWidget(buttons);
    questions_[id] = f;
    add(f);
}

void AiChat::showProblem(ChatProblem problem, const QString& text, qint64 resetsAt) {
    if (problem_) problem_->deleteLater();
    const QString name = aiclients::name(client_);
    QString icon = "warning", title = tr("Something went wrong"), line = shortened(text, 300), button = tr("Try Again");
    switch (problem) {
        case ChatProblem::NotInstalled:
            icon = "assistant", title = tr("%1 is not installed").arg(name), line = tr("Install it, sign in to it once, then try again.");
            button = tr("Install...");
            break;
        case ChatProblem::NotLoggedIn:
            icon = "key", title = tr("Sign in to %1").arg(name);
            line = tr("A terminal opens with its own sign-in. Niveleer does not see your password.");
            button = tr("Sign In...");
            break;
        case ChatProblem::Limit: {
            icon = "clock", title = tr("The limit of your %1 plan is reached").arg(name);
            const QDateTime t = QDateTime::fromSecsSinceEpoch(resetsAt);
            if (resetsAt > 0)
                line = tr("It works again at %1. Another assistant can go on now.")
                           .arg(t.date() == QDate::currentDate() ? QLocale().toString(t.time(), QLocale::ShortFormat)
                                                                 : QLocale().toString(t, QLocale::ShortFormat));
            break;
        }
        case ChatProblem::Offline:
            icon = "offline", title = tr("No connection"), line = tr("%1 cannot reach its service. Check the internet connection.").arg(name);
            break;
        default: break;
    }
    auto* f = card(problem == ChatProblem::Other || problem == ChatProblem::Offline ? "{error}" : "{warning}", page_);
    auto* row = new QHBoxLayout(f);
    row->setContentsMargins(10, 9, 10, 10);
    row->setSpacing(10);
    auto* pic = new QLabel(f);
    pic->setPixmap(aiIcon(icon).pixmap(28, 28));
    row->addWidget(pic, 0, Qt::AlignTop);
    auto* v = new QVBoxLayout;
    v->setSpacing(4);
    v->addWidget(wrapped(title, f, "color: {text}; font-weight: bold;"));
    if (!line.isEmpty()) v->addWidget(wrapped(line, f, "color: {strong};"));
    auto* buttons = new QWidget(f);
    QLayout* flow = ui::flowRow(buttons);
    auto* fix = new QPushButton(button, buttons);
    fix->setObjectName("fix");
    ui::makePrimary(fix);
    flow->addWidget(fix);
    if (problem == ChatProblem::NotLoggedIn || problem == ChatProblem::NotInstalled) {
        auto* again = new QPushButton(tr("Try Again"), buttons);
        connect(again, &QPushButton::clicked, this, &AiChat::retry, Qt::QueuedConnection);
        flow->addWidget(again);
        connect(fix, &QPushButton::clicked, this, [this, problem] {
            if (problem == ChatProblem::NotInstalled) aiclients::openInstallPage(client_);
            else if (!aiclients::openLogin(client_) && host_.message)
                host_.message(tr("No terminal was found. Run \"%1\" in one yourself.")
                                  .arg(QString("%1 %2").arg(assist::clientProgramName(client_),
                                                            qs(assist::clientLoginArgs(client_).front()))));
        });
    } else {
        connect(fix, &QPushButton::clicked, this, &AiChat::retry, Qt::QueuedConnection);
    }
    v->addWidget(buttons);
    row->addLayout(v, 1);
    f->setToolTip(text.left(1000));
    problem_ = f;
    add(f);
}

void AiChat::onReference(const QString& ref) {
    if ((!host_.selectReference || !host_.selectReference(ref)) && host_.message)
        host_.message(tr("%1 is not in the design any more").arg(ref));
}

}  // namespace modeler::app
