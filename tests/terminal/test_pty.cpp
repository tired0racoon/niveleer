// SPDX-License-Identifier: MIT
// Real programs in a pseudo terminal (ConPTY on Windows, forkpty elsewhere).
#include "terminal/pty.h"
#include "terminal/terminal_screen.h"
#include "terminal/terminal_view.h"

#include <catch2/catch_test_macros.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QThread>

#include <cstdio>
#include <functional>
#include <memory>

using modeler::app::TerminalView;
using modeler::app::terminal::Pty;
using modeler::app::terminal::TerminalScreen;

namespace {

bool waitFor(const std::function<bool()>& done, int ms = 15000) {
    QElapsedTimer t;
    t.start();
    while (!done()) {
        if (t.elapsed() > ms) return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(2);
    }
    return true;
}

// A pty whose output goes into a TerminalScreen.
struct Session {
    Pty pty;
    TerminalScreen screen;
    bool finished = false;
    int exitCode = -1000;
    Session(int cols, int rows) : screen(rows, cols) {
        QObject::connect(&pty, &Pty::dataAvailable, &pty, [this] {
            screen.feed(pty.readAll());
            screen.flushDamage();
        });
        QObject::connect(&pty, &Pty::finished, &pty, [this](int code) {
            screen.feed(pty.readAll());
            finished = true;
            exitCode = code;
        });
        screen.onOutput = [this](const char* b, std::size_t n) { pty.write(QByteArray(b, qsizetype(n))); };
    }
    bool start(const QString& program, const QStringList& args) {
        QString error;
        const bool ok = pty.start(program, args, QString(), QProcessEnvironment(), screen.cols(), screen.rows(), &error);
        if (!ok) UNSCOPED_INFO("start failed: " << error.toStdString());
        return ok;
    }
    bool shows(const QString& text, int ms = 15000) {
        const bool ok = waitFor([&] { return screen.screenText().contains(text); }, ms);
        if (!ok) UNSCOPED_INFO("screen:\n" << screen.screenText().toStdString());
        return ok;
    }
};

#ifdef Q_OS_WIN
const QString kShell = QStringLiteral("cmd");
QStringList runArgs(const QString& script) { return {QStringLiteral("/c"), script}; }
const QStringList kInteractive{QStringLiteral("/q"), QStringLiteral("/k"), QStringLiteral("prompt $G$S")};
#else
const QString kShell = QStringLiteral("/bin/sh");
QStringList runArgs(const QString& script) { return {QStringLiteral("-c"), script}; }
const QStringList kInteractive;
#endif

}  // namespace

TEST_CASE("findProgram resolves names like which, with PATHEXT on Windows", "[terminal]") {
#ifdef Q_OS_WIN
    const QString cmd = Pty::findProgram(QStringLiteral("cmd"));
    REQUIRE_FALSE(cmd.isEmpty());
    CHECK(cmd.endsWith(QStringLiteral("cmd.exe"), Qt::CaseInsensitive));
    CHECK(QFileInfo(cmd).isAbsolute());
    CHECK(Pty::findProgram(QStringLiteral("CMD.EXE")).compare(cmd, Qt::CaseInsensitive) == 0);
    CHECK_FALSE(Pty::findProgram(cmd).isEmpty());  // a full path is taken as it is
    // A .cmd shim (how npm installs command-line tools) is found by its bare name.
    const QString dir = QDir::temp().filePath(QStringLiteral("niveleer-terminal-test-%1").arg(QCoreApplication::applicationPid()));
    QDir().mkpath(dir);
    QFile shim(dir + QStringLiteral("/fake-tool.cmd"));
    REQUIRE(shim.open(QIODevice::WriteOnly));
    shim.write("@echo shim says %1\r\n");
    shim.close();
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("PATH"), QDir::toNativeSeparators(dir) + QLatin1Char(';') + env.value(QStringLiteral("PATH")));
    const QString found = Pty::findProgram(QStringLiteral("fake-tool"), env);
    CHECK(found.endsWith(QStringLiteral("fake-tool.cmd"), Qt::CaseInsensitive));
    {
        Session s(80, 10);
        QString error;
        REQUIRE(s.pty.start(QStringLiteral("fake-tool"), {QStringLiteral("hi there")}, QString(), env, 80, 10, &error));
        CHECK(s.shows(QStringLiteral("shim says \"hi there\"")));
        CHECK(waitFor([&] { return s.finished; }));
    }
    QDir(dir).removeRecursively();
#else
    const QString sh = Pty::findProgram(QStringLiteral("sh"));
    REQUIRE_FALSE(sh.isEmpty());
    CHECK(QFileInfo(sh).isExecutable());
#endif
    CHECK(Pty::findProgram(QStringLiteral("no-such-program-niveleer-xyz")).isEmpty());
    CHECK(TerminalView::findProgram(QStringLiteral("no-such-program-niveleer-xyz")).isEmpty());
}

TEST_CASE("pty: a short command prints and exits with its code", "[terminal]") {
    Session s(80, 24);
#ifdef Q_OS_WIN
    REQUIRE(s.start(kShell, runArgs(QStringLiteral("echo hello & exit 3"))));
#else
    REQUIRE(s.start(kShell, runArgs(QStringLiteral("printf 'hello\\n'; exit 3"))));
#endif
    CHECK(s.shows(QStringLiteral("hello")));
    REQUIRE(waitFor([&] { return s.finished; }));
    CHECK(s.exitCode == 3);
    CHECK_FALSE(s.pty.isRunning());
}

TEST_CASE("pty: Unicode and colours come through", "[terminal]") {
    Session s(80, 24);
    const QString word = QString::fromUtf8("\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82 \xe4\xb8\x96\xe7\x95\x8c");
#ifdef Q_OS_WIN
    REQUIRE(s.start(kShell, runArgs(QStringLiteral("echo \x1b[31m") + word + QStringLiteral("\x1b[0m"))));
#else
    REQUIRE(s.start(kShell, runArgs(QStringLiteral("printf '\\033[31m%s\\033[0m\\n' '") + word + QStringLiteral("'"))));
#endif
    REQUIRE(s.shows(word));
    REQUIRE(waitFor([&] { return s.finished; }));
    const int row = s.screen.screenText().split(QLatin1Char('\n')).indexOf(word);
    REQUIRE(row >= 0);
    modeler::app::terminal::Cell c;
    REQUIRE(s.screen.cell(s.screen.screenTop() + row, 0, &c));
    CHECK(s.screen.resolve(c.fg, true) == s.screen.palette().ansi[1]);
}

TEST_CASE("pty: the terminal size reaches the program, also after a resize", "[terminal]") {
    Session s(100, 30);
    REQUIRE(s.start(kShell, kInteractive));
#ifdef Q_OS_WIN
    const QByteArray query = "mode con\r";
    const QString before = QStringLiteral("100"), after = QStringLiteral("123");
#else
    const QByteArray query = "stty size\n";
    const QString before = QStringLiteral("30 100"), after = QStringLiteral("40 123");
#endif
    s.pty.write(query);
    CHECK(s.shows(before));
    s.screen.resize(40, 123);
    s.pty.resize(123, 40);
    QThread::msleep(100);
    s.pty.write(query);
    CHECK(s.shows(after));
    s.pty.write("exit\r");
    CHECK(waitFor([&] { return s.finished; }));
}

TEST_CASE("pty: an interactive shell takes typed input; terminate ends a stuck program", "[terminal]") {
    Session s(80, 24);
    REQUIRE(s.start(kShell, kInteractive));
    s.pty.write("echo abc-$((6*7))-def\r");
#ifdef Q_OS_WIN
    CHECK(s.shows(QStringLiteral("abc-$((6*7))-def")));
#else
    CHECK(s.shows(QStringLiteral("abc-42-def")));
#endif
    // A program that never exits by itself.
#ifdef Q_OS_WIN
    s.pty.write("ping -n 60 127.0.0.1\r");
#else
    s.pty.write("sleep 60\r");
#endif
    QThread::msleep(300);
    QElapsedTimer t;
    t.start();
    s.pty.terminate(800);
    REQUIRE(waitFor([&] { return s.finished; }, 10000));
    CHECK(t.elapsed() < 8000);
}

TEST_CASE("pty: destroying a running session does not hang", "[terminal]") {
    QElapsedTimer t;
    t.start();
    {
        auto s = std::make_unique<Session>(80, 24);
        REQUIRE(s->start(kShell, kInteractive));
        QThread::msleep(300);
    }
    CHECK(t.elapsed() < 5000);
}

TEST_CASE("pty: fast output arrives completely", "[terminal]") {
    Session s(100, 30);
#ifdef Q_OS_WIN
    REQUIRE(s.start(kShell, runArgs(QStringLiteral("for /l %i in (1,1,3000) do @echo line %i of many"))));
#else
    REQUIRE(s.start(kShell, runArgs(QStringLiteral("i=1; while [ $i -le 3000 ]; do echo \"line $i of many\"; i=$((i+1)); done"))));
#endif
    REQUIRE(waitFor([&] { return s.finished; }, 60000));
    CHECK(s.screen.screenText().contains(QStringLiteral("line 3000 of many")));
    CHECK(s.screen.scrollbackSize() > 2900);
}

TEST_CASE("terminal view: runs a program, shows its output and reports the end", "[terminal]") {
    TerminalView view;
    view.resize(640, 300);
    view.show();
    int code = -1000;
    QString title;
    QObject::connect(&view, &TerminalView::finished, &view, [&](int c) { code = c; });
    QObject::connect(&view, &TerminalView::titleChanged, &view, [&](const QString& t) { title = t; });
    QString error;
#ifdef Q_OS_WIN
    REQUIRE(view.start(kShell, runArgs(QStringLiteral("title view-title& echo view says hello")), QString(),
                       QProcessEnvironment::systemEnvironment(), &error));
#else
    REQUIRE(view.start(kShell, runArgs(QStringLiteral("printf '\\033]0;view-title\\007view says hello\\n'")), QString(),
                       QProcessEnvironment::systemEnvironment(), &error));
#endif
    CHECK(view.isRunning());
    REQUIRE(waitFor([&] { return code != -1000; }));
    CHECK(code == 0);
    CHECK(view.screenText().contains(QStringLiteral("view says hello")));
    CHECK(title.contains(QStringLiteral("view-title")));
    CHECK_FALSE(view.isRunning());
    QString err2;
    CHECK_FALSE(view.start(QStringLiteral("no-such-program-niveleer-xyz"), {}, QString(), QProcessEnvironment(), &err2));
    CHECK_FALSE(err2.isEmpty());
}

// Manual harness (hidden; run with the tag "[.manual]"): starts the program named in
// NIVELEER_TERMINAL_TRY ("program arg1 arg2"), types NIVELEER_TERMINAL_KEYS (a "|" is
// Enter) after a pause, prints the screen, then ends the program. For example:
//   set NIVELEER_TERMINAL_TRY=powershell -NoLogo& modeler_terminal_tests "[.manual]"
TEST_CASE("manual: try a program in the terminal", "[.manual]") {
    const QStringList parts = qEnvironmentVariable("NIVELEER_TERMINAL_TRY").split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (parts.isEmpty()) SKIP("NIVELEER_TERMINAL_TRY is not set");
    const int seconds = qEnvironmentVariableIntValue("NIVELEER_TERMINAL_SECONDS") > 0
                            ? qEnvironmentVariableIntValue("NIVELEER_TERMINAL_SECONDS")
                            : 6;
    Session s(110, 32);
    REQUIRE(s.start(parts.first(), parts.mid(1)));
    waitFor([] { return false; }, seconds * 1000);
    QString keys = qEnvironmentVariable("NIVELEER_TERMINAL_KEYS");
    if (!keys.isEmpty()) {
        keys.replace(QLatin1Char('|'), QLatin1Char('\r'));
        s.pty.write(keys.toUtf8());
        waitFor([] { return false; }, seconds * 1000);
    }
    std::printf("---- screen (%d x %d, alt screen %d, scrollback %d) ----\n%s\n----\n", s.screen.cols(), s.screen.rows(),
                int(s.screen.altScreen()), s.screen.scrollbackSize(), s.screen.screenText().toUtf8().constData());
    QElapsedTimer t;
    t.start();
    s.pty.terminate(1000);
    CHECK(waitFor([&] { return s.finished; }, 10000));
    std::printf("ended in %lld ms, exit code %d\n", static_cast<long long>(t.elapsed()), s.exitCode);
}
