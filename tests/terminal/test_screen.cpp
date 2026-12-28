// SPDX-License-Identifier: MIT
// The libvterm model without a process: escape sequences in, cells out.
#include "terminal/terminal_screen.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using modeler::app::terminal::Cell;
using modeler::app::terminal::Palette;
using modeler::app::terminal::TerminalScreen;

namespace {

void feed(TerminalScreen& s, const std::string& bytes) {
    s.feed(bytes.data(), bytes.size());
    s.flushDamage();
}

Cell cellAt(const TerminalScreen& s, int row, int col) {
    Cell c;
    REQUIRE(s.cell(s.screenTop() + row, col, &c));
    return c;
}

}  // namespace

TEST_CASE("terminal screen: plain text, carriage return and line feed", "[terminal]") {
    TerminalScreen s(5, 20);
    feed(s, "hello\r\nworld");
    CHECK(s.screenText() == QStringLiteral("hello\nworld"));
    CHECK(s.cursor().row == 1);
    CHECK(s.cursor().col == 5);
}

TEST_CASE("terminal screen: 16, 256 and true colours, text attributes", "[terminal]") {
    TerminalScreen s(4, 40);
    s.setPalette(Palette::forBackground(QColor(30, 30, 30), QColor(220, 220, 220), QColor(60, 80, 120)));
    feed(s, "\x1b[31mR\x1b[38;5;208mO\x1b[38;2;1;2;3mT\x1b[0;1;3;4;7mB\x1b[0m\x1b[44mG\x1b[0mD");
    const Palette& p = s.palette();
    CHECK(s.resolve(cellAt(s, 0, 0).fg, true) == p.ansi[1]);
    CHECK(s.resolve(cellAt(s, 0, 1).fg, true) == QColor(0xff, 0x87, 0x00));  // xterm 256-colour cube index 208
    CHECK(s.resolve(cellAt(s, 0, 2).fg, true) == QColor(1, 2, 3));
    const Cell b = cellAt(s, 0, 3);
    CHECK(b.bold);
    CHECK(b.italic);
    CHECK(b.underline);
    CHECK(b.reverse);
    CHECK(s.resolve(cellAt(s, 0, 4).bg, false) == p.ansi[4]);
    const Cell d = cellAt(s, 0, 5);
    CHECK(s.resolve(d.fg, true) == p.foreground);
    CHECK(s.resolve(d.bg, false) == p.background);
    CHECK_FALSE(d.bold);
}

TEST_CASE("terminal screen: the palette follows a light or dark background", "[terminal]") {
    const Palette dark = Palette::forBackground(QColor(20, 20, 20), Qt::white, Qt::blue);
    const Palette light = Palette::forBackground(Qt::white, Qt::black, Qt::blue);
    // Yellow must stay readable: light on dark backgrounds, dark on light ones.
    CHECK(dark.ansi[3].lightness() > 128);
    CHECK(light.ansi[3].lightness() < 128);
    // "Bright white" is emphasis: the strongest text colour on either background.
    CHECK(light.ansi[15].lightness() < 64);
    CHECK(dark.ansi[15].lightness() > 200);
}

TEST_CASE("terminal screen: wide characters and combining marks", "[terminal]") {
    TerminalScreen s(3, 20);
    feed(s, "\xe4\xb8\x96\xe7\x95\x8c!");               // 世界!
    CHECK(cellAt(s, 0, 0).width == 2);
    CHECK(cellAt(s, 0, 1).width == 0);
    CHECK(cellAt(s, 0, 2).width == 2);
    CHECK(cellAt(s, 0, 4).ch[0] == U'!');
    CHECK(s.screenText() == QString::fromUtf8("\xe4\xb8\x96\xe7\x95\x8c!"));
    feed(s, "\r\ne\xcc\x81 \xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82");  // é (e + U+0301), Привет
    const Cell e = cellAt(s, 1, 0);
    CHECK(e.ch[0] == U'e');
    CHECK(e.ch[1] == char32_t(0x301));
    CHECK(s.lineText(s.screenTop() + 1) == QString::fromUtf8("e\xcc\x81 \xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82"));
}

TEST_CASE("terminal screen: scrollback keeps lines that scroll off", "[terminal]") {
    TerminalScreen s(10, 30, 50);
    std::string out;
    for (int i = 0; i < 100; ++i) out += "line " + std::to_string(i) + "\r\n";
    feed(s, out);
    CHECK(s.scrollbackSize() == 50);  // limited
    CHECK(s.firstLine() == 41);       // 91 lines scrolled off, 41 of them dropped
    CHECK(s.lineText(s.firstLine()) == QStringLiteral("line 41"));
    CHECK(s.lineText(s.screenTop() - 1) == QStringLiteral("line 90"));
    CHECK(s.lineText(s.screenTop()) == QStringLiteral("line 91"));
    s.clearScrollback();
    CHECK(s.scrollbackSize() == 0);
    CHECK(s.lineText(s.screenTop()) == QStringLiteral("line 91"));
}

TEST_CASE("terminal screen: resize keeps the text and reflows long lines", "[terminal]") {
    TerminalScreen s(5, 10);
    feed(s, "abcdefghijKLMNO\r\nxyz");
    CHECK(s.lineText(s.screenTop()) == QStringLiteral("abcdefghij"));
    CHECK(s.lineContinues(s.screenTop()));
    s.resize(5, 20);
    CHECK(s.cols() == 20);
    CHECK(s.screenText().contains(QStringLiteral("abcdefghijKLMNO")));
    CHECK(s.screenText().contains(QStringLiteral("xyz")));
    s.resize(3, 6);
    CHECK(s.rows() == 3);
    CHECK(s.cols() == 6);
}

TEST_CASE("terminal screen: alternate screen, title, cursor shape", "[terminal]") {
    TerminalScreen s(5, 20);
    QString title;
    s.onTitle = [&](const QString& t) { title = t; };
    feed(s, "main");
    feed(s, "\x1b[?1049h\x1b[Halt");
    CHECK(s.altScreen());
    CHECK(s.screenText() == QStringLiteral("alt"));
    feed(s, "\x1b[?1049l");
    CHECK_FALSE(s.altScreen());
    CHECK(s.screenText() == QStringLiteral("main"));
    feed(s, "\x1b]0;my title\x07");
    CHECK(title == QStringLiteral("my title"));
    feed(s, "\x1b[6 q");  // steady bar
    CHECK(s.cursorShape() == VTERM_PROP_CURSORSHAPE_BAR_LEFT);
}

TEST_CASE("terminal screen: keys and bracketed paste are encoded for the program", "[terminal]") {
    TerminalScreen s(5, 20);
    std::string sent;
    s.onOutput = [&](const char* b, std::size_t n) { sent.append(b, n); };
    s.key(VTERM_KEY_UP, VTERM_MOD_NONE);
    CHECK(sent == "\x1b[A");
    sent.clear();
    s.key(VTERM_KEY_RIGHT, VTERM_MOD_CTRL);
    CHECK(sent == "\x1b[1;5C");
    sent.clear();
    s.key(VTermKey(VTERM_KEY_FUNCTION(5)), VTERM_MOD_NONE);
    CHECK(sent == "\x1b[15~");
    sent.clear();
    s.key(VTERM_KEY_TAB, VTERM_MOD_SHIFT);
    CHECK(sent == "\x1b[Z");
    sent.clear();
    s.unichar(U'x', VTERM_MOD_ALT);
    CHECK(sent == "\x1bx");
    sent.clear();
    s.startPaste();  // not asked for yet: nothing
    CHECK(sent.empty());
    feed(s, "\x1b[?2004h");
    s.startPaste();
    s.endPaste();
    CHECK(sent == "\x1b[200~\x1b[201~");
    sent.clear();
    feed(s, "\x1b[?1h");  // application cursor keys
    s.key(VTERM_KEY_UP, VTERM_MOD_NONE);
    CHECK(sent == "\x1bOA");
}

TEST_CASE("terminal screen: a flood of output is parsed quickly", "[terminal]") {
    TerminalScreen s(40, 120);
    std::string line(100, 'x');
    line += "\r\n";
    std::string out;
    for (int i = 0; i < 20000; ++i) out += line;  // about 2 MB
    feed(s, out);
    CHECK(s.scrollbackSize() > 9000);
}
