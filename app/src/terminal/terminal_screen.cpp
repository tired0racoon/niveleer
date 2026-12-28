// SPDX-License-Identifier: MIT
#include "terminal/terminal_screen.h"

#include <algorithm>
#include <cstring>

namespace modeler::app::terminal {

namespace {

constexpr char32_t kWideRightHalf = char32_t(0xFFFFFFFFu);  // libvterm marks the right half of a wide char

VTermColor rgbColor(const QColor& c, std::uint8_t flags = 0) {
    VTermColor v;
    vterm_color_rgb(&v, std::uint8_t(c.red()), std::uint8_t(c.green()), std::uint8_t(c.blue()));
    v.type |= flags;
    return v;
}

double luminance(const QColor& c) {
    return 0.2126 * c.redF() + 0.7152 * c.greenF() + 0.0722 * c.blueF();
}

}  // namespace

Palette Palette::forBackground(const QColor& background, const QColor& foreground, const QColor& selection) {
    Palette p;
    p.background = background;
    p.foreground = foreground;
    p.cursor = foreground;
    p.selection = selection;
    const bool dark = luminance(background) < 0.5;
    // The 16 standard colours, tuned so every one stays readable on the theme's
    // background (yellow and white are darkened on light backgrounds, blue and
    // black lightened on dark ones).
    static const char* const darkSet[16] = {
        "#3c3c3c", "#e05252", "#4ec27a", "#d7c34a", "#4f8fe6", "#c678dd", "#3fb8c8", "#d0d0d0",
        "#7a7a7a", "#ff6b6b", "#6bdc94", "#f0e070", "#79aaf5", "#dd96ee", "#66d4e0", "#ffffff"};
    static const char* const lightSet[16] = {
        "#000000", "#c4262e", "#1d7f2f", "#8a6d00", "#1f5fc4", "#9c2fae", "#0b7d8f", "#5a5a5a",
        "#7a7a7a", "#e0383f", "#2a9c40", "#a88500", "#3b7be0", "#b84cc8", "#1495a8", "#1a1a1a"};
    for (int i = 0; i < 16; ++i) p.ansi[std::size_t(i)] = QColor(dark ? darkSet[i] : lightSet[i]);
    return p;
}

TerminalScreen::TerminalScreen(int rows, int cols, int scrollbackLimit)
    : rows_(std::max(1, rows)), cols_(std::max(1, cols)), limit_(std::max(0, scrollbackLimit)) {
    vt_ = vterm_new(rows_, cols_);
    vterm_set_utf8(vt_, 1);
    vterm_output_set_callback(vt_, &TerminalScreen::cbOutput, this);
    state_ = vterm_obtain_state(vt_);
    screen_ = vterm_obtain_screen(vt_);
    static const VTermScreenCallbacks callbacks = {
        &TerminalScreen::cbDamage,      nullptr /* moverect: repaint through damage */,
        &TerminalScreen::cbMoveCursor,  &TerminalScreen::cbSetTermProp,
        &TerminalScreen::cbBell,        nullptr /* resize */,
        &TerminalScreen::cbPushLine,    &TerminalScreen::cbPopLine,
        &TerminalScreen::cbClearScrollback};
    vterm_screen_set_callbacks(screen_, &callbacks, this);
    vterm_screen_set_damage_merge(screen_, VTERM_DAMAGE_SCROLL);
    vterm_screen_enable_altscreen(screen_, 1);
    vterm_screen_enable_reflow(screen_, true);
    vterm_screen_reset(screen_, 1);
    setPalette(Palette::forBackground(QColor(255, 255, 255), QColor(0, 0, 0), QColor(160, 200, 255)));
}

TerminalScreen::~TerminalScreen() {
    vterm_free(vt_);
}

void TerminalScreen::feed(const char* bytes, std::size_t len) {
    if (len) vterm_input_write(vt_, bytes, len);
}

void TerminalScreen::flushDamage() {
    vterm_screen_flush_damage(screen_);
}

void TerminalScreen::resize(int rows, int cols) {
    rows = std::max(1, rows);
    cols = std::max(1, cols);
    if (rows == rows_ && cols == cols_) return;
    rows_ = rows;
    cols_ = cols;
    vterm_set_size(vt_, rows, cols);
    vterm_screen_flush_damage(screen_);
}

void TerminalScreen::setPalette(const Palette& palette) {
    palette_ = palette;
    const VTermColor fg = rgbColor(palette.foreground);
    const VTermColor bg = rgbColor(palette.background);
    vterm_screen_set_default_colors(screen_, &fg, &bg);
    for (int i = 0; i < 16; ++i) {
        const VTermColor c = rgbColor(palette.ansi[std::size_t(i)]);
        vterm_state_set_palette_color(state_, i, &c);
    }
}

QColor TerminalScreen::resolve(const VTermColor& color, bool foreground) const {
    if (foreground && VTERM_COLOR_IS_DEFAULT_FG(&color)) return palette_.foreground;
    if (!foreground && VTERM_COLOR_IS_DEFAULT_BG(&color)) return palette_.background;
    if (VTERM_COLOR_IS_INDEXED(&color)) {
        const int idx = color.indexed.idx;
        if (idx < 16) return palette_.ansi[std::size_t(idx)];
        if (idx < 232) {  // the 6x6x6 colour cube with the usual xterm levels
            static const int level[6] = {0, 95, 135, 175, 215, 255};
            const int i = idx - 16;
            return QColor(level[i / 36], level[(i / 6) % 6], level[i % 6]);
        }
        const int grey = 8 + 10 * (idx - 232);  // 24 greys
        return QColor(grey, grey, grey);
    }
    return QColor(color.rgb.red, color.rgb.green, color.rgb.blue);
}

Cell TerminalScreen::toCell(const VTermScreenCell& c) {
    Cell out;
    for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL; ++i) {
        out.ch[i] = c.chars[i];
        if (!c.chars[i]) break;
    }
    out.width = c.chars[0] == kWideRightHalf ? 0 : std::uint8_t(c.width);
    out.bold = c.attrs.bold;
    out.italic = c.attrs.italic;
    out.underline = c.attrs.underline != VTERM_UNDERLINE_OFF;
    out.reverse = c.attrs.reverse;
    out.strike = c.attrs.strike;
    out.blink = c.attrs.blink;
    out.conceal = c.attrs.conceal;
    out.fg = c.fg;
    out.bg = c.bg;
    return out;
}

bool TerminalScreen::cell(std::int64_t line, int col, Cell* out) const {
    if (col < 0 || line < dropped_) return false;
    const std::int64_t top = screenTop();
    if (line < top) {
        const auto& l = scrollback_[std::size_t(line - dropped_)];
        if (col < int(l.size())) {
            *out = l[std::size_t(col)];
        } else {
            *out = Cell{};
            out->fg.type = VTERM_COLOR_DEFAULT_FG;
            out->bg.type = VTERM_COLOR_DEFAULT_BG;
        }
        return col < cols_ || col < int(l.size());
    }
    const int row = int(line - top);
    if (row >= rows_ || col >= cols_) return false;
    VTermScreenCell c;
    std::memset(&c, 0, sizeof c);
    if (!vterm_screen_get_cell(screen_, VTermPos{row, col}, &c)) return false;
    *out = toCell(c);
    return true;
}

int TerminalScreen::lineLength(std::int64_t line) const {
    if (line < dropped_) return 0;
    const std::int64_t top = screenTop();
    if (line < top) return int(scrollback_[std::size_t(line - dropped_)].size());
    const int row = int(line - top);
    if (row >= rows_) return 0;
    for (int col = cols_; col > 0; --col) {
        if (!vterm_screen_is_eol(screen_, VTermPos{row, col - 1})) return col;
    }
    return 0;
}

QString TerminalScreen::lineText(std::int64_t line, int fromCol, int toCol) const {
    const int len = lineLength(line);
    if (toCol < 0 || toCol > len) toCol = len;
    QString text;
    Cell c;
    for (int col = std::max(0, fromCol); col < toCol; ++col) {
        if (!cell(line, col, &c)) break;
        if (c.width == 0) continue;
        if (!c.ch[0]) {
            text += QLatin1Char(' ');
            continue;
        }
        for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && c.ch[i]; ++i) {
            const char32_t ch = c.ch[i];
            text += QString::fromUcs4(&ch, 1);
        }
    }
    return text;
}

bool TerminalScreen::lineContinues(std::int64_t line) const {
    const std::int64_t top = screenTop();
    if (line < top) {
        if (line < dropped_) return false;
        return scrollbackWrapped_[std::size_t(line - dropped_)];
    }
    const int next = int(line - top) + 1;
    if (next >= rows_) return false;
    const VTermLineInfo* info = vterm_state_get_lineinfo(state_, next);
    return info && info->continuation;
}

QString TerminalScreen::screenText() const {
    QStringList lines;
    for (int row = 0; row < rows_; ++row) lines << lineText(screenTop() + row);
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) lines.removeLast();
    for (QString& l : lines) {
        while (l.endsWith(QLatin1Char(' '))) l.chop(1);
    }
    return lines.join(QLatin1Char('\n'));
}

void TerminalScreen::clearScrollback() {
    dropped_ += std::int64_t(scrollback_.size());
    scrollback_.clear();
    scrollbackWrapped_.clear();
}

void TerminalScreen::key(VTermKey key, VTermModifier mod) {
    vterm_keyboard_key(vt_, key, mod);
}

void TerminalScreen::unichar(char32_t ch, VTermModifier mod) {
    vterm_keyboard_unichar(vt_, std::uint32_t(ch), mod);
}

void TerminalScreen::startPaste() {
    vterm_keyboard_start_paste(vt_);
}

void TerminalScreen::endPaste() {
    vterm_keyboard_end_paste(vt_);
}

void TerminalScreen::mouseMove(int row, int col, VTermModifier mod) {
    vterm_mouse_move(vt_, row, col, mod);
}

void TerminalScreen::mouseButton(int button, bool pressed, VTermModifier mod) {
    vterm_mouse_button(vt_, button, pressed, mod);
}

// ---- libvterm callbacks ----------------------------------------------------

int TerminalScreen::cbDamage(VTermRect rect, void* user) {
    auto* self = static_cast<TerminalScreen*>(user);
    if (self->onDamage) self->onDamage(rect.start_row, rect.end_row);
    return 1;
}

int TerminalScreen::cbMoveCursor(VTermPos pos, VTermPos oldpos, int visible, void* user) {
    auto* self = static_cast<TerminalScreen*>(user);
    (void)visible;
    self->cursor_ = pos;
    if (self->onDamage) {
        self->onDamage(oldpos.row, oldpos.row + 1);
        self->onDamage(pos.row, pos.row + 1);
    }
    if (self->onCursorMoved) self->onCursorMoved();
    return 1;
}

int TerminalScreen::cbSetTermProp(VTermProp prop, VTermValue* val, void* user) {
    auto* self = static_cast<TerminalScreen*>(user);
    switch (prop) {
    case VTERM_PROP_CURSORVISIBLE: self->cursorVisible_ = val->boolean; break;
    case VTERM_PROP_CURSORBLINK: self->cursorBlink_ = val->boolean; break;
    case VTERM_PROP_CURSORSHAPE: self->cursorShape_ = val->number; break;
    case VTERM_PROP_ALTSCREEN: self->altScreen_ = val->boolean; break;
    case VTERM_PROP_REVERSE: self->reverse_ = val->boolean; break;
    case VTERM_PROP_MOUSE: self->mouseMode_ = val->number; break;
    case VTERM_PROP_TITLE: {
        if (val->string.initial) self->titleBuffer_.clear();
        self->titleBuffer_.append(val->string.str, qsizetype(val->string.len));
        if (val->string.final) {
            self->title_ = QString::fromUtf8(self->titleBuffer_);
            self->titleBuffer_.clear();
            if (self->onTitle) self->onTitle(self->title_);
        }
        return 1;
    }
    default: return 1;
    }
    if (self->onPropertyChanged) self->onPropertyChanged();
    return 1;
}

int TerminalScreen::cbBell(void* user) {
    auto* self = static_cast<TerminalScreen*>(user);
    if (self->onBell) self->onBell();
    return 1;
}

int TerminalScreen::cbPushLine(int cols, const VTermScreenCell* cells, void* user) {
    auto* self = static_cast<TerminalScreen*>(user);
    if (self->limit_ == 0) return 1;
    // Trailing blank cells with the default background are not stored.
    int len = cols;
    while (len > 0 && !cells[len - 1].chars[0] && VTERM_COLOR_IS_DEFAULT_BG(&cells[len - 1].bg)) --len;
    std::vector<Cell> line;
    line.reserve(std::size_t(len));
    for (int i = 0; i < len; ++i) line.push_back(toCell(cells[i]));
    self->scrollback_.push_back(std::move(line));
    self->scrollbackWrapped_.push_back(false);
    if (int(self->scrollback_.size()) > self->limit_) {
        self->scrollback_.pop_front();
        self->scrollbackWrapped_.pop_front();
        ++self->dropped_;
    }
    if (self->onScrolledIn) self->onScrolledIn();
    return 1;
}

int TerminalScreen::cbPopLine(int cols, VTermScreenCell* cells, void* user) {
    auto* self = static_cast<TerminalScreen*>(user);
    if (self->scrollback_.empty()) return 0;
    const std::vector<Cell> line = std::move(self->scrollback_.back());
    self->scrollback_.pop_back();
    self->scrollbackWrapped_.pop_back();
    for (int i = 0; i < cols; ++i) {
        VTermScreenCell& c = cells[i];
        std::memset(&c, 0, sizeof c);
        if (i < int(line.size())) {
            const Cell& s = line[std::size_t(i)];
            for (int k = 0; k < VTERM_MAX_CHARS_PER_CELL; ++k) c.chars[k] = std::uint32_t(s.ch[k]);
            if (s.width == 0) c.chars[0] = std::uint32_t(kWideRightHalf);
            c.width = char(s.width == 0 ? 1 : s.width);
            c.attrs.bold = s.bold;
            c.attrs.italic = s.italic;
            c.attrs.underline = s.underline ? VTERM_UNDERLINE_SINGLE : VTERM_UNDERLINE_OFF;
            c.attrs.reverse = s.reverse;
            c.attrs.strike = s.strike;
            c.attrs.blink = s.blink;
            c.attrs.conceal = s.conceal;
            c.fg = s.fg;
            c.bg = s.bg;
        } else {
            c.width = 1;
            c.fg = rgbColor(self->palette_.foreground, VTERM_COLOR_DEFAULT_FG);
            c.bg = rgbColor(self->palette_.background, VTERM_COLOR_DEFAULT_BG);
        }
    }
    return 1;
}

int TerminalScreen::cbClearScrollback(void* user) {
    static_cast<TerminalScreen*>(user)->clearScrollback();
    return 1;
}

void TerminalScreen::cbOutput(const char* s, std::size_t len, void* user) {
    auto* self = static_cast<TerminalScreen*>(user);
    if (self->onOutput) self->onOutput(s, len);
}

}  // namespace modeler::app::terminal
