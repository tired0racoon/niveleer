// SPDX-License-Identifier: MIT
#include "terminal/terminal_view.h"

#include "terminal/pty.h"
#include "terminal/terminal_screen.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTimer>
#include <QUrl>
#include <QWheelEvent>

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <vector>

namespace modeler::app {

using terminal::Cell;
using terminal::TerminalScreen;

namespace {

constexpr int kPad = 4;                   // pixels around the cell grid
constexpr int kFeedSliceMs = 12;          // output parsed per event-loop turn
constexpr int kFeedChunk = 16 * 1024;
constexpr int kRepaintMs = 12;            // repaints are coalesced to about 80 per second
constexpr int kScrollbackLines = 10000;

QFont pickMonospaceFont(double pt) {
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    const QStringList families = QFontDatabase::families();
    for (const char* name : {"Cascadia Mono", "Consolas", "JetBrains Mono", "DejaVu Sans Mono", "Ubuntu Mono",
                             "Liberation Mono", "Noto Sans Mono", "SF Mono", "Menlo", "Monaco"}) {
        if (families.contains(QLatin1String(name))) {
            font = QFont(QLatin1String(name));
            break;
        }
    }
    font.setStyleHint(QFont::Monospace, QFont::PreferDefault);
    font.setFixedPitch(true);
    font.setKerning(false);
    font.setPointSizeF(pt);
    return font;
}

VTermModifier toVtermMods(Qt::KeyboardModifiers m) {
    int r = VTERM_MOD_NONE;
    if (m & Qt::ShiftModifier) r |= VTERM_MOD_SHIFT;
    if (m & Qt::AltModifier) r |= VTERM_MOD_ALT;
    if (m & Qt::ControlModifier) r |= VTERM_MOD_CTRL;
    return VTermModifier(r);
}

bool isWordChar(char32_t c) {
    if (!c) return false;
    if (c > 0x7f) return true;
    return std::isalnum(int(c)) || QStringLiteral("-_./~:@%+=?&#").contains(QChar(char16_t(c)));
}

const QRegularExpression& urlPattern() {
    static const QRegularExpression re(QStringLiteral(R"((https?|ftp|file)://[^\s<>"'`]+[^\s<>"'`.,;:!?)\]])"));
    return re;
}

}  // namespace

struct TerminalView::Impl {
    TerminalView* q;
    TerminalScreen screen{24, 80, kScrollbackLines};
    terminal::Pty* pty = nullptr;
    QScrollBar* bar = nullptr;
    QTimer repaintTimer, blinkTimer, feedTimer;

    double pointSize = 10.0;
    QFont fonts[4];  // regular, bold, italic, bold italic: letter spacing makes each advance exactly one cell
    int cellW = 8, cellH = 16, ascent = 12;

    QByteArray pending;      // output not parsed yet
    int dirtyFirst = INT_MAX, dirtyLast = -1;
    bool fullDirty = true;
    int scrollOffset = 0;    // lines scrolled back from the live screen

    bool selecting = false, hasSelection = false;
    std::int64_t anchorLine = 0, curLine = 0;
    int anchorCol = 0, curCol = 0;
    bool mouseReported = false;  // a press went to the program

    bool blinkOn = true;
    QString preedit;
    bool started = false;
    bool finishedPending = false;
    int finishCode = 0;

    explicit Impl(TerminalView* view) : q(view) {}

    int textWidth() const { return std::max(0, q->width() - bar->sizeHint().width()); }

    void applyFont() {
        for (int i = 0; i < 4; ++i) {
            QFont f = pickMonospaceFont(pointSize);
            f.setBold(i & 1);
            f.setItalic(i & 2);
            fonts[i] = f;
        }
        const QFontMetricsF fm(fonts[0]);
        cellW = std::max(1, int(std::ceil(fm.horizontalAdvance(QLatin1Char('M')) - 0.05)));
        cellH = std::max(1, int(std::ceil(fm.lineSpacing())));
        ascent = int(std::round(fm.ascent() + (cellH - fm.lineSpacing()) / 2));
        for (QFont& f : fonts) {
            const QFontMetricsF m(f);
            f.setLetterSpacing(QFont::AbsoluteSpacing, cellW - m.horizontalAdvance(QLatin1Char('M')));
        }
        updateGridSize();
        fullDirty = true;
        q->update();
        q->updateMicroFocus();
    }

    void applyPalette() {
        const QPalette pal = q->palette();
        QColor sel = pal.color(QPalette::Highlight);
        sel.setAlpha(255);
        const QColor bg = pal.color(QPalette::Base);
        // A softer selection than the full highlight keeps coloured text readable.
        const QColor soft = QColor::fromRgbF(float(bg.redF() * 0.55 + sel.redF() * 0.45),
                                             float(bg.greenF() * 0.55 + sel.greenF() * 0.45),
                                             float(bg.blueF() * 0.55 + sel.blueF() * 0.45));
        screen.setPalette(terminal::Palette::forBackground(bg, pal.color(QPalette::Text), soft));
        fullDirty = true;
        q->update();
    }

    void updateGridSize() {
        const int cols = std::max(2, (textWidth() - 2 * kPad) / cellW);
        const int rows = std::max(1, (q->height() - 2 * kPad) / cellH);
        if (cols != screen.cols() || rows != screen.rows()) {
            screen.resize(rows, cols);
            if (pty) pty->resize(cols, rows);
            hasSelection = false;
            fullDirty = true;
        }
        updateScrollBar();
    }

    void updateScrollBar() {
        const QSignalBlocker block(bar);
        const int sb = screen.scrollbackSize();
        scrollOffset = std::clamp(scrollOffset, 0, sb);
        bar->setRange(0, sb);
        bar->setPageStep(screen.rows());
        bar->setValue(sb - scrollOffset);
    }

    void markDirty(int first, int last) {
        dirtyFirst = std::min(dirtyFirst, first);
        dirtyLast = std::max(dirtyLast, last);
        scheduleRepaint();
    }

    void scheduleRepaint() {
        if (!repaintTimer.isActive()) repaintTimer.start(kRepaintMs);
    }

    void repaintNow() {
        updateScrollBar();
        if (fullDirty || scrollOffset != 0) {
            q->update();
        } else if (dirtyLast >= dirtyFirst) {
            q->update(QRect(0, kPad + dirtyFirst * cellH, textWidth(), (dirtyLast - dirtyFirst) * cellH));
        }
        fullDirty = false;
        dirtyFirst = INT_MAX;
        dirtyLast = -1;
    }

    // Parses queued output for a bounded time so a flood (a 10 MB listing) never
    // freezes the window; the rest continues on the next event-loop turn.
    void feed() {
        QElapsedTimer t;
        t.start();
        qsizetype pos = 0;
        while (pos < pending.size() && t.elapsed() < kFeedSliceMs) {
            const qsizetype n = std::min<qsizetype>(kFeedChunk, pending.size() - pos);
            screen.feed(pending.constData() + pos, std::size_t(n));
            pos += n;
        }
        pending.remove(0, pos);
        screen.flushDamage();
        if (!pending.isEmpty()) {
            feedTimer.start(0);
        } else if (finishedPending) {
            finishedPending = false;
            repaintNow();
            emit q->finished(finishCode);
        }
    }

    void onData() {
        pending.append(pty->readAll());
        if (!feedTimer.isActive()) feed();
    }

    // ---- coordinates --------------------------------------------------------

    std::int64_t lineAtRow(int row) const { return screen.screenTop() - scrollOffset + row; }

    void cellAt(QPoint p, std::int64_t* line, int* col, bool roundToEdge) const {
        const int x = p.x() - kPad;
        int c = roundToEdge ? (x + cellW / 2) / cellW : x / cellW;
        if (x < 0) c = 0;
        *col = std::clamp(c, 0, screen.cols());
        const int row = std::clamp((p.y() - kPad) / cellH, 0, screen.rows() - 1);
        *line = lineAtRow(p.y() < kPad ? 0 : row);
    }

    void ordered(std::int64_t* l0, int* c0, std::int64_t* l1, int* c1) const {
        *l0 = anchorLine;
        *c0 = anchorCol;
        *l1 = curLine;
        *c1 = curCol;
        if (*l1 < *l0 || (*l1 == *l0 && *c1 < *c0)) {
            std::swap(*l0, *l1);
            std::swap(*c0, *c1);
        }
    }

    bool selected(std::int64_t line, int col) const {
        if (!hasSelection) return false;
        std::int64_t l0, l1;
        int c0, c1;
        ordered(&l0, &c0, &l1, &c1);
        if (line < l0 || line > l1) return false;
        if (line == l0 && col < c0) return false;
        if (line == l1 && col >= c1) return false;
        return true;
    }

    QString selectedText() const {
        if (!hasSelection) return {};
        std::int64_t l0, l1;
        int c0, c1;
        ordered(&l0, &c0, &l1, &c1);
        QString out;
        for (std::int64_t line = std::max(l0, screen.firstLine()); line <= l1; ++line) {
            QString text = screen.lineText(line, line == l0 ? c0 : 0, line == l1 ? c1 : -1);
            const bool wraps = line != l1 && screen.lineContinues(line);
            if (!wraps) {
                while (text.endsWith(QLatin1Char(' '))) text.chop(1);
            }
            out += text;
            if (line != l1 && !wraps) out += QLatin1Char('\n');
        }
        return out;
    }

    QString urlAt(QPoint p) const {
        std::int64_t line;
        int col;
        cellAt(p, &line, &col, false);
        // Join wrapped lines so long links work too.
        std::int64_t first = line;
        while (first > screen.firstLine() && screen.lineContinues(first - 1)) --first;
        QString text;
        int offset = -1;
        for (std::int64_t l = first;; ++l) {
            if (l == line) offset = int(text.size()) + int(screen.lineText(l, 0, col).size());
            QString t = screen.lineText(l);
            if (screen.lineContinues(l)) t = t.leftJustified(screen.cols(), QLatin1Char(' '));
            text += t;
            if (!screen.lineContinues(l) || l > line + 8) break;
        }
        auto it = urlPattern().globalMatch(text);
        while (it.hasNext()) {
            const auto m = it.next();
            if (offset >= m.capturedStart() && offset < m.capturedEnd()) return m.captured();
        }
        return {};
    }

    // ---- input --------------------------------------------------------------

    void toBottom() {
        if (scrollOffset != 0) {
            scrollOffset = 0;
            fullDirty = true;
            repaintNow();
        }
    }

    void restartBlink() {
        blinkOn = true;
        if (q->hasFocus()) blinkTimer.start();
        markDirty(screen.cursor().row, screen.cursor().row + 1);
    }

    void paste() {
        const QString text = QApplication::clipboard()->text();
        if (!text.isEmpty()) q->sendText(text);
    }

    void copy() {
        const QString text = selectedText();
        if (!text.isEmpty()) QApplication::clipboard()->setText(text);
    }

    bool handleKey(QKeyEvent* e) {
        const Qt::KeyboardModifiers m = e->modifiers();
        const bool ctrl = m & Qt::ControlModifier, shift = m & Qt::ShiftModifier, alt = m & Qt::AltModifier;
        const int key = e->key();

        // Copy and paste live on Ctrl+Shift so plain Ctrl+C still interrupts the program.
        if (ctrl && shift && key == Qt::Key_C) {
            copy();
            return true;
        }
        if ((ctrl && shift && key == Qt::Key_V) || (shift && key == Qt::Key_Insert) ||
            (ctrl && !shift && !alt && key == Qt::Key_V)) {
            paste();
            return true;
        }
        if (ctrl && shift && key == Qt::Key_A) {
            q->selectAllText();
            return true;
        }
        if (shift && !ctrl && (key == Qt::Key_PageUp || key == Qt::Key_PageDown) && !screen.altScreen()) {
            scrollBy(key == Qt::Key_PageUp ? screen.rows() - 1 : -(screen.rows() - 1));
            return true;
        }

        const VTermModifier mod = toVtermMods(m & ~Qt::KeypadModifier);
        VTermKey vk = VTERM_KEY_NONE;
        switch (key) {
        case Qt::Key_Return:
        case Qt::Key_Enter:
            // Shift+Enter is sent as Alt+Enter, the common "new line" key of chat-style programs.
            q->sendKeys(shift || alt ? QByteArray("\x1b\r") : QByteArray("\r"));
            return true;
        case Qt::Key_Backspace:
            q->sendKeys(ctrl ? QByteArray("\x08") : alt ? QByteArray("\x1b\x7f") : QByteArray("\x7f"));
            return true;
        case Qt::Key_Escape: q->sendKeys(QByteArray("\x1b")); return true;
        case Qt::Key_Tab: vk = VTERM_KEY_TAB; break;
        case Qt::Key_Backtab:
            screen.key(VTERM_KEY_TAB, VTermModifier(mod | VTERM_MOD_SHIFT));
            return true;
        case Qt::Key_Up: vk = VTERM_KEY_UP; break;
        case Qt::Key_Down: vk = VTERM_KEY_DOWN; break;
        case Qt::Key_Left: vk = VTERM_KEY_LEFT; break;
        case Qt::Key_Right: vk = VTERM_KEY_RIGHT; break;
        case Qt::Key_Insert: vk = VTERM_KEY_INS; break;
        case Qt::Key_Delete: vk = VTERM_KEY_DEL; break;
        case Qt::Key_Home: vk = VTERM_KEY_HOME; break;
        case Qt::Key_End: vk = VTERM_KEY_END; break;
        case Qt::Key_PageUp: vk = VTERM_KEY_PAGEUP; break;
        case Qt::Key_PageDown: vk = VTERM_KEY_PAGEDOWN; break;
        default:
            if (key >= Qt::Key_F1 && key <= Qt::Key_F35) vk = VTermKey(VTERM_KEY_FUNCTION(key - Qt::Key_F1 + 1));
            break;
        }
        if (vk != VTERM_KEY_NONE) {
            screen.key(vk, mod);
            return true;
        }

        // Ctrl+letter and the other classic control keys become control bytes.
        if (ctrl && !(alt && !e->text().isEmpty() && e->text().at(0).isPrint())) {
            char byte = 0;
            if (key >= Qt::Key_A && key <= Qt::Key_Z) byte = char(key - Qt::Key_A + 1);
            else if (key == Qt::Key_Space || key == Qt::Key_At || key == Qt::Key_2) byte = 0;
            else if (key == Qt::Key_BracketLeft) byte = 0x1b;
            else if (key == Qt::Key_Backslash) byte = 0x1c;
            else if (key == Qt::Key_BracketRight) byte = 0x1d;
            else if (key == Qt::Key_AsciiCircum || key == Qt::Key_6) byte = 0x1e;
            else if (key == Qt::Key_Underscore || key == Qt::Key_Minus || key == Qt::Key_Slash) byte = 0x1f;
            else byte = -1;
            if (byte >= 0) {
                QByteArray out;
                if (alt) out += '\x1b';
                out += byte;
                q->sendKeys(out);
                return true;
            }
        }

        const QString text = e->text();
        if (text.isEmpty()) return false;
        // AltGr arrives as Ctrl+Alt with printable text: send the text as typed.
        const bool altGr = ctrl && alt;
        const auto ucs = text.toUcs4();
        for (const char32_t c : ucs) {
            if (c < 0x20 || c == 0x7f) {
                q->sendKeys(QByteArray(1, char(c)));
                continue;
            }
            screen.unichar(c, (alt && !altGr) ? VTERM_MOD_ALT : VTERM_MOD_NONE);
        }
        return true;
    }

    void scrollBy(int lines) {
        const int before = scrollOffset;
        scrollOffset = std::clamp(scrollOffset + lines, 0, screen.scrollbackSize());
        if (scrollOffset != before) {
            fullDirty = true;
            repaintNow();
        }
    }

    bool reportMouse(Qt::KeyboardModifiers m) const {
        return started && screen.mouseMode() != VTERM_PROP_MOUSE_NONE && !(m & Qt::ShiftModifier);
    }

    static int vtermButton(Qt::MouseButton b) {
        switch (b) {
        case Qt::LeftButton: return 1;
        case Qt::MiddleButton: return 2;
        case Qt::RightButton: return 3;
        default: return 0;
        }
    }

    void mouseCell(QPoint p, int* row, int* col) const {
        *col = std::clamp((p.x() - kPad) / cellW, 0, screen.cols() - 1);
        *row = std::clamp((p.y() - kPad) / cellH, 0, screen.rows() - 1);
    }

    // ---- painting -----------------------------------------------------------

    void paintRow(QPainter& p, int row, const QRect& clip) {
        const std::int64_t line = lineAtRow(row);
        const int y = kPad + row * cellH;
        const int cols = screen.cols();
        const auto& pal = screen.palette();
        const bool reverseAll = screen.reverseVideo();

        struct Drawn {
            Cell cell;
            QColor fg, bg;
            bool sel;
        };
        std::vector<Drawn> cells(static_cast<std::size_t>(cols));
        for (int col = 0; col < cols; ++col) {
            Drawn& dc = cells[std::size_t(col)];
            if (!screen.cell(line, col, &dc.cell)) {
                dc.cell = Cell{};
                dc.cell.fg.type = VTERM_COLOR_DEFAULT_FG;
                dc.cell.bg.type = VTERM_COLOR_DEFAULT_BG;
            }
            dc.fg = screen.resolve(dc.cell.fg, true);
            dc.bg = screen.resolve(dc.cell.bg, false);
            if (dc.cell.reverse != reverseAll) std::swap(dc.fg, dc.bg);
            if (dc.cell.conceal) dc.fg = dc.bg;
            dc.sel = selected(line, col);
            if (dc.sel) dc.bg = pal.selection;
        }
        // Backgrounds, merged into runs.
        for (int col = 0; col < cols;) {
            const QColor bg = cells[std::size_t(col)].bg;
            int end = col + 1;
            while (end < cols && cells[std::size_t(end)].bg == bg) ++end;
            if (bg != pal.background) p.fillRect(QRect(kPad + col * cellW, y, (end - col) * cellW, cellH), bg);
            col = end;
        }
        // Text: plain ASCII in runs (each run is one drawText), everything else per cell.
        auto fontIndex = [](const Cell& c) { return (c.bold ? 1 : 0) | (c.italic ? 2 : 0); };
        auto drawDecorations = [&](const Drawn& dc, int x, int w) {
            if (dc.cell.underline) p.fillRect(QRect(x, y + ascent + 1, w, std::max(1, cellH / 14)), dc.fg);
            if (dc.cell.strike) p.fillRect(QRect(x, y + cellH / 2, w, std::max(1, cellH / 14)), dc.fg);
        };
        for (int col = 0; col < cols;) {
            const Drawn& dc = cells[std::size_t(col)];
            const int x = kPad + col * cellW;
            if (x > clip.right()) break;
            if (dc.cell.width == 0) {
                ++col;
                continue;
            }
            const char32_t ch = dc.cell.ch[0];
            const bool ascii = ch >= 0x20 && ch < 0x7f && !dc.cell.ch[1];
            if (ascii || !ch) {
                int end = col;
                QString run;
                while (end < cols) {
                    const Drawn& e = cells[std::size_t(end)];
                    const char32_t c = e.cell.ch[0];
                    if (e.cell.width != 1 || e.cell.ch[1] || (c && (c < 0x20 || c >= 0x7f)) || e.fg != dc.fg ||
                        fontIndex(e.cell) != fontIndex(dc.cell) || e.cell.underline != dc.cell.underline ||
                        e.cell.strike != dc.cell.strike)
                        break;
                    run += c ? QChar(char16_t(c)) : QLatin1Char(' ');
                    ++end;
                }
                if (end == col) {  // cannot happen, but never loop forever
                    ++col;
                    continue;
                }
                if (!run.trimmed().isEmpty()) {
                    p.setFont(fonts[fontIndex(dc.cell)]);
                    p.setPen(dc.fg);
                    p.drawText(QPointF(x, y + ascent), run);
                }
                drawDecorations(dc, x, (end - col) * cellW);
                col = end;
                continue;
            }
            QString text;
            for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && dc.cell.ch[i]; ++i) {
                const char32_t c = dc.cell.ch[i];
                text += QString::fromUcs4(&c, 1);
            }
            const int w = std::max(1, int(dc.cell.width)) * cellW;
            p.setFont(fonts[fontIndex(dc.cell)]);
            p.setPen(dc.fg);
            p.save();
            p.setClipRect(QRect(x, y, w, cellH), Qt::IntersectClip);
            p.drawText(QPointF(x, y + ascent), text);
            p.restore();
            drawDecorations(dc, x, w);
            col += std::max(1, int(dc.cell.width));
        }
    }

    void paintCursor(QPainter& p) {
        if (!started && !screen.cursorVisible()) return;
        const VTermPos c = screen.cursor();
        const int row = c.row + scrollOffset;
        if (row < 0 || row >= screen.rows() || !screen.cursorVisible()) return;
        const bool focused = q->hasFocus();
        if (focused && screen.cursorBlink() && !blinkOn && preedit.isEmpty()) return;
        Cell cell;
        const std::int64_t line = screen.screenTop() + c.row;
        const bool have = screen.cell(line, c.col, &cell);
        const int w = (have && cell.width == 2 ? 2 : 1) * cellW;
        const QRect r(kPad + c.col * cellW, kPad + row * cellH, w, cellH);
        const QColor color = screen.palette().cursor;
        if (!preedit.isEmpty()) {
            const QFontMetricsF fm(fonts[0]);
            const int pw = std::max(cellW, int(std::ceil(fm.horizontalAdvance(preedit))));
            const QRect pr(r.x(), r.y(), pw, cellH);
            p.fillRect(pr, screen.palette().background);
            p.setFont(fonts[0]);
            p.setPen(screen.palette().foreground);
            p.drawText(QPointF(pr.x(), pr.y() + ascent), preedit);
            p.fillRect(QRect(pr.x(), pr.bottom() - 1, pw, 2), color);
            return;
        }
        if (!focused) {
            p.setPen(QPen(color, 1));
            p.setBrush(Qt::NoBrush);
            p.drawRect(r.adjusted(0, 0, -1, -1));
            return;
        }
        switch (screen.cursorShape()) {
        case VTERM_PROP_CURSORSHAPE_UNDERLINE: p.fillRect(QRect(r.x(), r.bottom() - 1, w, 2), color); break;
        case VTERM_PROP_CURSORSHAPE_BAR_LEFT: p.fillRect(QRect(r.x(), r.y(), 2, cellH), color); break;
        default: {
            p.fillRect(r, color);
            if (have && cell.ch[0] && cell.width != 0) {
                QString text;
                for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && cell.ch[i]; ++i) {
                    const char32_t ch = cell.ch[i];
                    text += QString::fromUcs4(&ch, 1);
                }
                p.setFont(fonts[(cell.bold ? 1 : 0) | (cell.italic ? 2 : 0)]);
                p.setPen(screen.palette().background);
                p.drawText(QPointF(r.x(), r.y() + ascent), text);
            }
        }
        }
    }
};

// ---- TerminalView -----------------------------------------------------------

TerminalView::TerminalView(QWidget* parent) : QWidget(parent), d(std::make_unique<Impl>(this)) {
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMouseTracking(true);
    setCursor(Qt::IBeamCursor);
    setMinimumSize(120, 60);

    d->bar = new QScrollBar(Qt::Vertical, this);
    d->bar->setCursor(Qt::ArrowCursor);
    d->bar->setFocusPolicy(Qt::NoFocus);
    connect(d->bar, &QScrollBar::valueChanged, this, [this](int v) {
        d->scrollOffset = std::clamp(d->screen.scrollbackSize() - v, 0, d->screen.scrollbackSize());
        d->fullDirty = true;
        update();
    });

    d->pty = new terminal::Pty(this);
    connect(d->pty, &terminal::Pty::dataAvailable, this, [this] { d->onData(); });
    connect(d->pty, &terminal::Pty::finished, this, [this](int code) {
        d->onData();
        d->finishCode = code;
        d->finishedPending = true;
        if (!d->feedTimer.isActive()) d->feed();
    });

    d->repaintTimer.setSingleShot(true);
    connect(&d->repaintTimer, &QTimer::timeout, this, [this] { d->repaintNow(); });
    d->feedTimer.setSingleShot(true);
    connect(&d->feedTimer, &QTimer::timeout, this, [this] { d->feed(); });
    d->blinkTimer.setInterval(QApplication::cursorFlashTime() > 0 ? QApplication::cursorFlashTime() / 2 : 530);
    connect(&d->blinkTimer, &QTimer::timeout, this, [this] {
        d->blinkOn = !d->blinkOn;
        d->markDirty(d->screen.cursor().row, d->screen.cursor().row + 1);
    });

    TerminalScreen& s = d->screen;
    s.onOutput = [this](const char* bytes, std::size_t len) {
        if (d->pty->isRunning()) d->pty->write(QByteArray(bytes, qsizetype(len)));
    };
    s.onDamage = [this](int first, int last) { d->markDirty(first, last); };
    s.onScrolledIn = [this] {
        if (d->scrollOffset > 0) d->scrollOffset = std::min(d->scrollOffset + 1, d->screen.scrollbackSize());
        d->fullDirty = true;
        d->scheduleRepaint();
    };
    s.onCursorMoved = [this] { updateMicroFocus(); };
    s.onPropertyChanged = [this] { d->markDirty(d->screen.cursor().row, d->screen.cursor().row + 1); };
    s.onTitle = [this](const QString& t) { emit titleChanged(t); };
    s.onBell = [] { QApplication::beep(); };

    d->applyPalette();
    d->applyFont();
}

TerminalView::~TerminalView() {
    // The pty is a child QObject; deleting it here (before Impl goes) ends the program and
    // joins its threads while the callbacks that reference Impl are still valid.
    disconnect(d->pty, nullptr, this, nullptr);
    delete d->pty;
    d->pty = nullptr;
    d->screen.onOutput = nullptr;
}

bool TerminalView::start(const QString& program, const QStringList& args, const QString& workDir,
                         const QProcessEnvironment& env, QString* error) {
    d->updateGridSize();
    QString err;
    if (!d->pty->start(program, args, workDir, env, d->screen.cols(), d->screen.rows(), &err)) {
        if (error) *error = err;
        return false;
    }
    d->started = true;
    d->finishedPending = false;
    d->pending.clear();
    return true;
}

bool TerminalView::isRunning() const {
    return d->pty && d->pty->isRunning();
}

void TerminalView::sendText(const QString& text) {
    if (!isRunning() || text.isEmpty()) return;
    QString t = text;
    t.replace(QStringLiteral("\r\n"), QStringLiteral("\r"));
    t.replace(QLatin1Char('\n'), QLatin1Char('\r'));
    d->toBottom();
    d->screen.startPaste();  // ESC[200~ when the program asked for bracketed paste
    d->pty->write(t.toUtf8());
    d->screen.endPaste();
}

void TerminalView::sendKeys(const QByteArray& raw) {
    if (!isRunning() || raw.isEmpty()) return;
    d->toBottom();
    d->pty->write(raw);
}

void TerminalView::terminate() {
    if (d->pty) d->pty->terminate();
}

QString TerminalView::screenText() const {
    return d->screen.screenText();
}

void TerminalView::setFontPointSize(double pt) {
    pt = std::clamp(pt, 5.0, 48.0);
    if (std::abs(pt - d->pointSize) < 0.01) return;
    d->pointSize = pt;
    d->applyFont();
}

QString TerminalView::findProgram(const QString& name) {
    return terminal::Pty::findProgram(name);
}

void TerminalView::selectAllText() {
    d->anchorLine = d->screen.firstLine();
    d->anchorCol = 0;
    d->curLine = d->screen.screenTop() + d->screen.rows() - 1;
    d->curCol = d->screen.cols();
    d->hasSelection = true;
    update();
}

// ---- events -----------------------------------------------------------------

bool TerminalView::event(QEvent* e) {
    switch (e->type()) {
    case QEvent::ShortcutOverride: {
        // While the terminal has the keyboard, keys go to the program, not to the
        // application's shortcuts (Ctrl+Tab still moves between docks).
        auto* ke = static_cast<QKeyEvent*>(e);
        if (isRunning() && (ke->key() != Qt::Key_Tab || !(ke->modifiers() & Qt::ControlModifier))) {
            e->accept();
            return true;
        }
        break;
    }
    case QEvent::KeyPress: {
        auto* ke = static_cast<QKeyEvent*>(e);
        if (ke->key() == Qt::Key_Tab || ke->key() == Qt::Key_Backtab) {
            if (!(ke->modifiers() & Qt::ControlModifier)) {
                keyPressEvent(ke);
                return true;
            }
        }
        break;
    }
    default: break;
    }
    return QWidget::event(e);
}

void TerminalView::paintEvent(QPaintEvent* event) {
    QPainter p(this);
    const QRect clip = event->rect();
    p.fillRect(clip, d->screen.palette().background);
    const int first = std::max(0, (clip.top() - kPad) / d->cellH);
    const int last = std::min(d->screen.rows() - 1, (clip.bottom() - kPad) / d->cellH);
    for (int row = first; row <= last; ++row) d->paintRow(p, row, clip);
    d->paintCursor(p);
}

void TerminalView::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    const int bw = d->bar->sizeHint().width();
    d->bar->setGeometry(width() - bw, 0, bw, height());
    d->updateGridSize();
    update();
}

void TerminalView::keyPressEvent(QKeyEvent* event) {
    if (!isRunning()) {
        // Nothing to type into: still allow copying.
        if ((event->modifiers() & Qt::ControlModifier) && (event->modifiers() & Qt::ShiftModifier) &&
            event->key() == Qt::Key_C)
            d->copy();
        event->accept();
        return;
    }
    const bool scrollKey = (event->modifiers() & Qt::ShiftModifier) &&
                           (event->key() == Qt::Key_PageUp || event->key() == Qt::Key_PageDown);
    const bool clipboardKey = (event->modifiers() & Qt::ControlModifier) && (event->modifiers() & Qt::ShiftModifier) &&
                              (event->key() == Qt::Key_C || event->key() == Qt::Key_A);
    if (!scrollKey && !clipboardKey) d->toBottom();
    if (d->handleKey(event)) {
        event->accept();
        d->restartBlink();
        return;
    }
    QWidget::keyPressEvent(event);
}

void TerminalView::inputMethodEvent(QInputMethodEvent* event) {
    if (!event->commitString().isEmpty() && isRunning()) {
        d->toBottom();
        for (const char32_t c : event->commitString().toUcs4()) d->screen.unichar(c, VTERM_MOD_NONE);
    }
    d->preedit = event->preeditString();
    d->markDirty(d->screen.cursor().row, d->screen.cursor().row + 1);
    event->accept();
}

QVariant TerminalView::inputMethodQuery(Qt::InputMethodQuery query) const {
    const VTermPos c = d->screen.cursor();
    const QRect r(kPad + c.col * d->cellW, kPad + (c.row + d->scrollOffset) * d->cellH, d->cellW, d->cellH);
    switch (query) {
    case Qt::ImCursorRectangle:
    case Qt::ImAnchorRectangle: return r;
    case Qt::ImFont: return d->fonts[0];
    case Qt::ImEnabled: return true;
    case Qt::ImCursorPosition:
    case Qt::ImAnchorPosition: return 0;
    case Qt::ImSurroundingText:
    case Qt::ImCurrentSelection: return QString();
    case Qt::ImHints: return int(Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase);
    default: return QWidget::inputMethodQuery(query);
    }
}

void TerminalView::mousePressEvent(QMouseEvent* event) {
    setFocus(Qt::MouseFocusReason);
    const QPoint pos = event->position().toPoint();
    if ((event->modifiers() & Qt::ControlModifier) && event->button() == Qt::LeftButton) {
        const QString url = d->urlAt(pos);
        if (!url.isEmpty()) {
            QDesktopServices::openUrl(QUrl(url));
            event->accept();
            return;
        }
    }
    if (d->reportMouse(event->modifiers()) && Impl::vtermButton(event->button())) {
        int row, col;
        d->mouseCell(pos, &row, &col);
        const VTermModifier mod = toVtermMods(event->modifiers());
        d->screen.mouseMove(row, col, mod);
        d->screen.mouseButton(Impl::vtermButton(event->button()), true, mod);
        d->mouseReported = true;
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        std::int64_t line;
        int col;
        d->cellAt(pos, &line, &col, true);
        if ((event->modifiers() & Qt::ShiftModifier) && d->hasSelection) {
            d->curLine = line;
            d->curCol = col;
        } else {
            d->anchorLine = d->curLine = line;
            d->anchorCol = d->curCol = col;
            d->hasSelection = false;
        }
        d->selecting = true;
        update();
    } else if (event->button() == Qt::MiddleButton) {
        const QString sel = QApplication::clipboard()->text(QClipboard::Selection);
        sendText(sel.isEmpty() ? d->selectedText() : sel);
    }
    event->accept();
}

void TerminalView::mouseMoveEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();
    if (d->mouseReported || (d->reportMouse(event->modifiers()) && !d->selecting)) {
        if (d->screen.mouseMode() >= VTERM_PROP_MOUSE_DRAG || d->mouseReported) {
            int row, col;
            d->mouseCell(pos, &row, &col);
            d->screen.mouseMove(row, col, toVtermMods(event->modifiers()));
        }
        return;
    }
    if (d->selecting && (event->buttons() & Qt::LeftButton)) {
        // Dragging past the top or bottom edge scrolls the history.
        if (pos.y() < 0) d->scrollBy(1);
        else if (pos.y() > height()) d->scrollBy(-1);
        std::int64_t line;
        int col;
        d->cellAt(pos, &line, &col, true);
        if (line != d->curLine || col != d->curCol) {
            d->curLine = line;
            d->curCol = col;
            d->hasSelection = d->curLine != d->anchorLine || d->curCol != d->anchorCol;
            update();
        }
        return;
    }
    // Ctrl over a link shows the hand.
    const bool link = (event->modifiers() & Qt::ControlModifier) && !d->urlAt(pos).isEmpty();
    setCursor(link ? Qt::PointingHandCursor : Qt::IBeamCursor);
}

void TerminalView::mouseReleaseEvent(QMouseEvent* event) {
    if (d->mouseReported) {
        int row, col;
        d->mouseCell(event->position().toPoint(), &row, &col);
        d->screen.mouseMove(row, col, toVtermMods(event->modifiers()));
        if (const int b = Impl::vtermButton(event->button())) d->screen.mouseButton(b, false, toVtermMods(event->modifiers()));
        if (!event->buttons()) d->mouseReported = false;
        return;
    }
    if (event->button() == Qt::LeftButton && d->selecting) {
        d->selecting = false;
        if (d->hasSelection && QApplication::clipboard()->supportsSelection())
            QApplication::clipboard()->setText(d->selectedText(), QClipboard::Selection);
    }
}

void TerminalView::mouseDoubleClickEvent(QMouseEvent* event) {
    if (d->reportMouse(event->modifiers()) || event->button() != Qt::LeftButton) {
        mousePressEvent(event);
        return;
    }
    // Selects the word under the mouse (paths and links count as one word).
    std::int64_t line;
    int col;
    d->cellAt(event->position().toPoint(), &line, &col, false);
    Cell c;
    auto wordAt = [&](int x) { return d->screen.cell(line, x, &c) && (isWordChar(c.ch[0]) || c.width == 0); };
    if (!wordAt(col)) return;
    int a = col, b = col + 1;
    while (a > 0 && wordAt(a - 1)) --a;
    while (b < d->screen.cols() && wordAt(b)) ++b;
    d->anchorLine = d->curLine = line;
    d->anchorCol = a;
    d->curCol = b;
    d->hasSelection = true;
    d->selecting = false;
    update();
}

void TerminalView::wheelEvent(QWheelEvent* event) {
    const int delta = event->angleDelta().y();
    if (event->modifiers() & Qt::ControlModifier) {
        if (delta) setFontPointSize(d->pointSize + (delta > 0 ? 1 : -1));
        event->accept();
        return;
    }
    const int notches = delta / 40;  // three lines per standard notch of 120
    if (!notches) {
        event->accept();
        return;
    }
    if (d->reportMouse(event->modifiers())) {
        int row, col;
        d->mouseCell(event->position().toPoint(), &row, &col);
        const VTermModifier mod = toVtermMods(event->modifiers());
        d->screen.mouseMove(row, col, mod);
        for (int i = 0; i < std::abs(notches); ++i) d->screen.mouseButton(notches > 0 ? 4 : 5, true, mod);
    } else if (d->screen.altScreen() && isRunning()) {
        // Full-screen programs without mouse support scroll with the arrow keys.
        for (int i = 0; i < std::abs(notches); ++i) d->screen.key(notches > 0 ? VTERM_KEY_UP : VTERM_KEY_DOWN, VTERM_MOD_NONE);
    } else {
        d->scrollBy(notches);
    }
    event->accept();
}

void TerminalView::contextMenuEvent(QContextMenuEvent* event) {
    if (d->reportMouse(event->modifiers()) && event->reason() == QContextMenuEvent::Mouse) return;
    QMenu menu(this);
    const QString url = d->urlAt(event->pos());
    if (!url.isEmpty()) {
        menu.addAction(tr("Open Link"), this, [url] { QDesktopServices::openUrl(QUrl(url)); });
        menu.addAction(tr("Copy Link"), this, [url] { QApplication::clipboard()->setText(url); });
        menu.addSeparator();
    }
    QAction* copy = menu.addAction(tr("Copy"), this, [this] { d->copy(); });
    copy->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C));
    copy->setEnabled(d->hasSelection);
    QAction* paste = menu.addAction(tr("Paste"), this, [this] { d->paste(); });
    paste->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_V));
    paste->setEnabled(isRunning() && !QApplication::clipboard()->text().isEmpty());
    menu.addAction(tr("Select All"), this, [this] { selectAllText(); })->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_A));
    menu.addSeparator();
    menu.addAction(tr("Clear Scrollback"), this, [this] {
        d->screen.clearScrollback();
        d->scrollOffset = 0;
        d->hasSelection = false;
        d->fullDirty = true;
        d->repaintNow();
    });
    menu.addSeparator();
    menu.addAction(tr("Larger Text"), this, [this] { setFontPointSize(d->pointSize + 1); });
    menu.addAction(tr("Smaller Text"), this, [this] { setFontPointSize(d->pointSize - 1); });
    menu.exec(event->globalPos());
}

void TerminalView::focusInEvent(QFocusEvent* event) {
    QWidget::focusInEvent(event);
    d->restartBlink();
}

void TerminalView::focusOutEvent(QFocusEvent* event) {
    QWidget::focusOutEvent(event);
    d->blinkTimer.stop();
    d->blinkOn = true;
    d->markDirty(d->screen.cursor().row, d->screen.cursor().row + 1);
}

bool TerminalView::focusNextPrevChild(bool) {
    return false;  // Tab belongs to the program
}

void TerminalView::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) d->applyPalette();

}

}  // namespace modeler::app
