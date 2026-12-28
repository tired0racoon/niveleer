// SPDX-License-Identifier: MIT
// The terminal model behind TerminalView: libvterm's screen plus a scrollback
// buffer, colours and keyboard encoding. No widget and no process here, so tests
// can feed escape sequences and read cells directly.
#pragma once

#include <vterm.h>

#include <QByteArray>
#include <QColor>
#include <QString>
#include <QStringList>

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <vector>

namespace modeler::app::terminal {

// One terminal cell, compact enough for a long scrollback.
struct Cell {
    char32_t ch[VTERM_MAX_CHARS_PER_CELL] = {};  // base character and combining marks; 0 = empty
    std::uint8_t width = 1;                     // 2 for the left half of a wide character, 0 for its right half
    bool bold = false, italic = false, underline = false, reverse = false, strike = false,
         blink = false, conceal = false;
    VTermColor fg{}, bg{};
};

struct Palette {
    QColor foreground, background, cursor, selection;
    std::array<QColor, 16> ansi;
    static Palette forBackground(const QColor& background, const QColor& foreground,
                                 const QColor& selection);
};

class TerminalScreen {
public:
    TerminalScreen(int rows, int cols, int scrollbackLimit = 10000);
    ~TerminalScreen();
    TerminalScreen(const TerminalScreen&) = delete;
    TerminalScreen& operator=(const TerminalScreen&) = delete;

    // Feeds program output. Damage, scrollback and property callbacks fire from here.
    void feed(const char* bytes, std::size_t len);
    void feed(const QByteArray& bytes) { feed(bytes.constData(), std::size_t(bytes.size())); }
    void flushDamage();

    void resize(int rows, int cols);
    int rows() const { return rows_; }
    int cols() const { return cols_; }

    // Lines are numbered absolutely: scrollback lines first (oldest first), then the
    // screen rows. Numbers stay valid while new lines scroll in; lines dropped from the
    // front of a full scrollback get numbers below firstLine().
    std::int64_t firstLine() const { return dropped_; }
    std::int64_t screenTop() const { return dropped_ + std::int64_t(scrollback_.size()); }
    int scrollbackSize() const { return int(scrollback_.size()); }
    // A cell of an absolute line; false when the line or column does not exist.
    bool cell(std::int64_t line, int col, Cell* out) const;
    int lineLength(std::int64_t line) const;  // cells up to the last non-blank one
    QString lineText(std::int64_t line, int fromCol = 0, int toCol = -1) const;
    bool lineContinues(std::int64_t line) const;  // wrapped onto the next line
    QString screenText() const;                   // visible screen, rows trimmed, trailing blank rows dropped
    void clearScrollback();

    VTermPos cursor() const { return cursor_; }
    bool cursorVisible() const { return cursorVisible_; }
    bool cursorBlink() const { return cursorBlink_; }
    int cursorShape() const { return cursorShape_; }  // VTERM_PROP_CURSORSHAPE_*
    bool altScreen() const { return altScreen_; }
    bool reverseVideo() const { return reverse_; }
    int mouseMode() const { return mouseMode_; }      // VTERM_PROP_MOUSE_*
    QString title() const { return title_; }

    void setPalette(const Palette& palette);
    const Palette& palette() const { return palette_; }
    QColor resolve(const VTermColor& color, bool foreground) const;

    // Keyboard and mouse input encoded for the program (delivered through onOutput).
    void key(VTermKey key, VTermModifier mod);
    void unichar(char32_t ch, VTermModifier mod);
    void startPaste();
    void endPaste();
    void mouseMove(int row, int col, VTermModifier mod);
    void mouseButton(int button, bool pressed, VTermModifier mod);

    // Callbacks. Rows in onDamage are screen rows [firstRow, lastRow).
    std::function<void(const char*, std::size_t)> onOutput;
    std::function<void(int firstRow, int lastRow)> onDamage;
    std::function<void()> onScrolledIn;       // a line moved into the scrollback
    std::function<void()> onCursorMoved;
    std::function<void()> onPropertyChanged;  // cursor shape/visibility, alt screen, mouse mode
    std::function<void(const QString&)> onTitle;
    std::function<void()> onBell;

private:
    static int cbDamage(VTermRect rect, void* user);
    static int cbMoveCursor(VTermPos pos, VTermPos oldpos, int visible, void* user);
    static int cbSetTermProp(VTermProp prop, VTermValue* val, void* user);
    static int cbBell(void* user);
    static int cbPushLine(int cols, const VTermScreenCell* cells, void* user);
    static int cbPopLine(int cols, VTermScreenCell* cells, void* user);
    static int cbClearScrollback(void* user);
    static void cbOutput(const char* s, std::size_t len, void* user);
    static Cell toCell(const VTermScreenCell& c);

    VTerm* vt_ = nullptr;
    VTermScreen* screen_ = nullptr;
    VTermState* state_ = nullptr;
    int rows_, cols_;
    int limit_;
    std::deque<std::vector<Cell>> scrollback_;
    std::deque<bool> scrollbackWrapped_;
    std::int64_t dropped_ = 0;
    VTermPos cursor_{0, 0};
    bool cursorVisible_ = true, cursorBlink_ = true, altScreen_ = false, reverse_ = false;
    int cursorShape_ = VTERM_PROP_CURSORSHAPE_BLOCK;
    int mouseMode_ = VTERM_PROP_MOUSE_NONE;
    QString title_;
    QByteArray titleBuffer_;
    Palette palette_;
};

}  // namespace modeler::app::terminal
