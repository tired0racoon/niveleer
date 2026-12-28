// SPDX-License-Identifier: MIT
#include "ai_text.h"

#include "ai_icons.h"
#include "theme.h"

#include "modeler/assist/chat.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QDialog>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QScreen>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextFrame>
#include <QTextTable>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <memory>

namespace modeler::app {

using theme::Role;

// ----- ChatText -----

ChatText::ChatText(QWidget* parent) : QTextBrowser(parent) {
    setFrameShape(QFrame::NoFrame);
    setOpenLinks(false);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFocusPolicy(Qt::ClickFocus);
    document()->setDocumentMargin(0);
    theme::style(this, "QTextBrowser { background: transparent; color: {text}; }");
    viewport()->setAutoFillBackground(false);
    connect(this, &QTextBrowser::anchorClicked, this, [this](const QUrl& url) {
        if (url.scheme() == "ref") emit reference(QUrl::fromPercentEncoding(url.path(QUrl::FullyEncoded).toUtf8()));
        else if (url.scheme() == "https" || url.scheme() == "http") QDesktopServices::openUrl(url);
    });
    connect(this, &QTextBrowser::highlighted, this, [this](const QUrl& url) {
        setToolTip(url.isEmpty() ? QString() : url.scheme() == "ref" ? tr("Show in the model") : url.toDisplayString());
    });
    connect(theme::Notifier::instance(), &theme::Notifier::changed, this, &ChatText::render);
    document()->setIndentWidth(22);
}

QVariant ChatText::loadResource(int, const QUrl&) { return {}; }

void ChatText::setMarkdownText(const QString& s) {
    if (markdown_ && s == source_) return;
    markdown_ = true;
    source_ = s;
    render();
}

void ChatText::setPlain(const QString& s) {
    markdown_ = false;
    source_ = s;
    render();
}

void ChatText::render() {
    if (markdown_) {
        document()->setMarkdown(source_, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML);
        format();
    } else {
        setPlainText(source_);
    }
    updateHeight();
}

// The importer gives bare structure: sizes, spacing and colours come from here.
void ChatText::format() {
    QTextDocument* doc = document();
    QTextCursor all(doc);
    all.beginEditBlock();
    const double base = font().pointSizeF() > 0 ? font().pointSizeF() : 9;
    const QString mono = QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
    struct Span {
        int from, to;
        QTextCharFormat format;
    };
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
        QTextCursor c(b);
        QTextBlockFormat bf = b.blockFormat();
        const bool first = b == doc->begin();
        const bool inTable = c.currentTable() != nullptr;
        const int level = bf.headingLevel();
        const int quote = bf.intProperty(QTextFormat::BlockQuoteLevel);
        bf.setTopMargin(level ? (first ? 0 : 10) : 0);
        bf.setBottomMargin(inTable ? 0 : level ? 4 : b.textList() ? 3 : 7);
        if (!b.next().isValid()) bf.setBottomMargin(0);
        bf.setLineHeight(115, QTextBlockFormat::ProportionalHeight);
        if (quote) bf.setLeftMargin(12 * quote);
        c.setBlockFormat(bf);
        QVector<Span> spans;
        for (auto it = b.begin(); !it.atEnd(); ++it) {
            const QTextFragment f = it.fragment();
            QTextCharFormat cf = f.charFormat();
            const bool code = cf.fontFixedPitch() || cf.fontFamilies().toStringList().contains("monospace");
            if (level) {
                cf.setProperty(QTextFormat::FontSizeAdjustment, 0);
                cf.setFontPointSize(base * (level == 1 ? 1.3 : level == 2 ? 1.18 : 1.06));
                cf.setFontWeight(QFont::Bold);
            }
            if (quote) cf.setForeground(theme::color(Role::Muted));
            if (code) {
                cf.setFontFamilies({mono});
                cf.setBackground(theme::color(Role::Panel));
                cf.setForeground(theme::color(Role::Strong));
                const QString word = f.text().trimmed();
                if (assist::isModelReference(word.toStdString())) {
                    cf.setAnchor(true);
                    cf.setAnchorHref("ref:" + QString::fromLatin1(QUrl::toPercentEncoding(word)));
                }
            }
            if (cf.isAnchor()) {
                cf.setForeground(theme::color(Role::Accent));
                cf.setFontUnderline(!code);
            }
            spans.push_back({f.position(), f.position() + f.length(), cf});
        }
        for (const Span& s : spans) {
            QTextCursor sc(doc);
            sc.setPosition(s.from);
            sc.setPosition(s.to, QTextCursor::KeepAnchor);
            sc.setCharFormat(s.format);
        }
    }
    const auto frames = doc->rootFrame()->childFrames();
    for (QTextFrame* f : frames)
        if (auto* t = qobject_cast<QTextTable*>(f)) {
            QTextTableFormat tf = t->format();
            tf.setBorder(1);
            tf.setBorderCollapse(true);
            tf.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
            tf.setBorderBrush(theme::color(Role::Border));
            tf.setCellPadding(4);
            tf.setCellSpacing(0);
            tf.setTopMargin(2);
            tf.setBottomMargin(8);
            t->setFormat(tf);
            for (int col = 0; col < t->columns(); ++col) {
                QTextTableCell cell = t->cellAt(0, col);
                QTextCharFormat cf = cell.format();
                cf.setBackground(theme::color(Role::Panel));
                cell.setFormat(cf);
            }
        }
    all.endEditBlock();
}

double ChatText::idealWidth() const {
    const auto copy = std::unique_ptr<QTextDocument>(document()->clone());
    copy->setTextWidth(-1);
    return copy->idealWidth();
}

void ChatText::updateHeight() {
    document()->setTextWidth(viewport()->width());
    const int h = std::max(1, int(std::ceil(document()->size().height())));
    if (h != height()) setFixedHeight(h);
}

void ChatText::resizeEvent(QResizeEvent* e) {
    QTextBrowser::resizeEvent(e);
    updateHeight();
}

void ChatText::wheelEvent(QWheelEvent* e) { e->ignore(); }  // the list of messages scrolls

void ChatText::contextMenuEvent(QContextMenuEvent* e) {
    QMenu menu(this);
    QAction* copy = menu.addAction(tr("Copy"), this, &QTextEdit::copy);
    copy->setEnabled(textCursor().hasSelection());
    menu.addAction(tr("Copy the Message"), this, [this] { QApplication::clipboard()->setText(source_); });
    menu.exec(e->globalPos());
}

// ----- ChatCode -----

ChatCode::ChatCode(QWidget* parent) : QFrame(parent) {
    setObjectName("chatCode");
    theme::style(this, "QFrame#chatCode { background: {panel}; border: 1px solid {border}; border-radius: 5px; }");
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(8, 3, 4, 6);
    v->setSpacing(2);
    auto* row = new QHBoxLayout;
    language_ = new QLabel(this);
    theme::style(language_, "color: {muted}; font-size: 8pt;");
    row->addWidget(language_, 1);
    auto* copy = new QToolButton(this);
    copy->setAutoRaise(true);
    copy->setIcon(aiIcon("copy"));
    copy->setIconSize({14, 14});
    copy->setToolTip(tr("Copy"));
    connect(copy, &QToolButton::clicked, this, [this, copy] {
        QApplication::clipboard()->setText(code_);
        copy->setIcon(aiIcon("done"));
        QTimer::singleShot(1500, copy, [copy] { copy->setIcon(aiIcon("copy")); });
    });
    row->addWidget(copy);
    v->addLayout(row);
    view_ = new QPlainTextEdit(this);
    view_->setReadOnly(true);
    view_->setFrameShape(QFrame::NoFrame);
    view_->setLineWrapMode(QPlainTextEdit::NoWrap);
    view_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    view_->document()->setDocumentMargin(0);
    theme::style(view_, "QPlainTextEdit { background: transparent; color: {text}; }");
    v->addWidget(view_);
}

void ChatCode::setCode(const QString& language, const QString& code) {
    language_->setText(language.isEmpty() ? tr("text") : language);
    if (code == code_ && !code.isEmpty()) return;
    code_ = code;
    view_->setPlainText(code);
    updateHeight();
}

void ChatCode::updateHeight() {
    const int lines = std::max(1, view_->blockCount());
    const QFontMetricsF fm(view_->font());
    qreal widest = 0;
    for (QTextBlock b = view_->document()->begin(); b.isValid(); b = b.next()) widest = std::max(widest, fm.horizontalAdvance(b.text()));
    const int bar = widest > width() - layout()->contentsMargins().left() - layout()->contentsMargins().right() - 4 ? view_->horizontalScrollBar()->sizeHint().height() : 0;
    view_->setFixedHeight(int(std::ceil(fm.lineSpacing() * lines)) + 6 + bar);
}

void ChatCode::resizeEvent(QResizeEvent* e) {
    QFrame::resizeEvent(e);
    updateHeight();
}

// ----- ChatAnswer -----

ChatAnswer::ChatAnswer(QWidget* parent) : QWidget(parent) {
    layout_ = new QVBoxLayout(this);
    layout_->setContentsMargins(0, 0, 0, 0);
    layout_->setSpacing(7);
    timer_ = new QTimer(this);
    timer_->setInterval(33);
    connect(timer_, &QTimer::timeout, this, [this] {
        // Faster when more waits, so the text never falls behind.
        const qsizetype left = text_.size() - shown_;
        if (left <= 0) return timer_->stop();
        shown_ += std::max<qsizetype>(3, left / 5);
        if (shown_ > text_.size()) shown_ = text_.size();
        if (shown_ < text_.size() && text_[shown_ - 1].isHighSurrogate()) ++shown_;
        QElapsedTimer t;
        t.start();
        render();
        // A long answer takes longer to lay out: leave time for the rest of the window.
        timer_->setInterval(std::clamp(int(t.elapsed()) * 4, 33, 400));
    });
}

void ChatAnswer::append(const QString& text) {
    text_ += text;
    if (!timer_->isActive()) timer_->start();
}

void ChatAnswer::finish() {
    timer_->stop();
    if (shown_ == text_.size() && !parts_.isEmpty()) return;
    shown_ = text_.size();
    render();
}

void ChatAnswer::setText(const QString& text) {
    text_ = text;
    shown_ = 0;
    finish();
}

void ChatAnswer::render() {
    const auto parts = assist::splitMarkdown(text_.left(shown_).toStdString());
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const int n = int(i);
        const bool code = parts[i].code;
        QWidget* w = n < parts_.size() ? parts_[n] : nullptr;
        // A part changes its kind only while its first characters arrive.
        if (w && (qobject_cast<ChatCode*>(w) != nullptr) != code) {
            for (int k = parts_.size() - 1; k >= n; --k) delete parts_.takeAt(k);
            w = nullptr;
        }
        if (!w) {
            if (code) {
                w = new ChatCode(this);
            } else {
                auto* t = new ChatText(this);
                connect(t, &ChatText::reference, this, &ChatAnswer::reference);
                w = t;
            }
            parts_.push_back(w);
            layout_->addWidget(w);
            w->show();
        }
        if (code) static_cast<ChatCode*>(w)->setCode(QString::fromStdString(parts[i].language), QString::fromStdString(parts[i].text));
        else static_cast<ChatText*>(w)->setMarkdownText(QString::fromStdString(parts[i].text));
    }
    while (parts_.size() > int(parts.size())) delete parts_.takeLast();
    emit grew();
}

// ----- ChatPicture -----

ChatPicture::ChatPicture(const QImage& image, QSize size, QWidget* parent) : QLabel(parent), image_(image) {
    const qreal dpr = devicePixelRatioF();
    const QImage small = image.scaled(size * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPixmap pm(small.size());
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(pm.rect()), 5 * dpr, 5 * dpr);
    p.setClipPath(clip);
    p.drawImage(0, 0, small);
    p.end();
    pm.setDevicePixelRatio(dpr);
    setPixmap(pm);
    setFixedSize(pm.deviceIndependentSize().toSize());
    setCursor(Qt::PointingHandCursor);
    setToolTip(tr("Click to enlarge"));
}

void ChatPicture::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton && rect().contains(e->pos())) showLarge(image_, window());
}

void ChatPicture::showLarge(const QImage& image, QWidget* parent) {
    // Closes with Esc or a click on the picture.
    class Viewer : public QDialog {
    public:
        using QDialog::QDialog;
        void mouseReleaseEvent(QMouseEvent*) override { accept(); }
    };
    auto* d = new Viewer(parent);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(tr("Picture"));
    auto* v = new QVBoxLayout(d);
    v->setContentsMargins(0, 0, 0, 0);
    auto* l = new QLabel(d);
    const qreal dpr = d->devicePixelRatioF();
    const QSize room = (parent ? parent->screen() : QApplication::primaryScreen())->availableSize() * 0.85;
    QImage im = image;
    if (im.width() > room.width() * dpr || im.height() > room.height() * dpr)
        im = im.scaled(room * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPixmap pm = QPixmap::fromImage(im);
    pm.setDevicePixelRatio(dpr);
    l->setPixmap(pm);
    v->addWidget(l);
    v->setSizeConstraint(QLayout::SetFixedSize);
    d->open();
}

}  // namespace modeler::app
