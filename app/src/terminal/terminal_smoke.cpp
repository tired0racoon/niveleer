// SPDX-License-Identifier: MIT
#include "terminal/terminal_smoke.h"

#include "smoke_kit.h"
#include "terminal/terminal_view.h"

#include <QCoreApplication>
#include <QDialog>
#include <QElapsedTimer>
#include <QThread>
#include <QVBoxLayout>

#include <functional>
#include <memory>
#include <stdexcept>

namespace modeler::app {

namespace {

bool waitFor(const std::function<bool()>& done, int ms) {
    QElapsedTimer t;
    t.start();
    while (!done()) {
        if (t.elapsed() > ms) return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    return true;
}

// A short colourful demo: the 16 colours, bold/italic/underline/inverse, 256 colours,
// true colour and wide characters.
QStringList demoCommand(QString* program) {
    const QString e = QStringLiteral("\x1b");
    QStringList lines{
        QStringLiteral("Niveleer terminal OK"),
        e + "[31mred " + e + "[32mgreen " + e + "[33myellow " + e + "[34mblue " + e + "[35mmagenta " + e +
            "[36mcyan " + e + "[90mgrey" + e + "[0m",
        e + "[1mbold" + e + "[0m " + e + "[3mitalic" + e + "[0m " + e + "[4munderline" + e + "[0m " + e +
            "[7minverse" + e + "[0m " + e + "[9mstrike" + e + "[0m",
        e + "[38;5;208m256-colour orange " + e + "[38;2;40;160;220mtrue colour " + e + "[48;5;22m" + e +
            "[97m on green " + e + "[0m",
        QStringLiteral("Unicode: \u041f\u0440\u0438\u0432\u0435\u0442, \u4e16\u754c, \u2500\u2500\u2524 \u2714"),
    };
#ifdef Q_OS_WIN
    *program = QStringLiteral("cmd");
    QString script;
    for (const QString& l : lines) script += (script.isEmpty() ? "echo " : " & echo ") + l;
    return {QStringLiteral("/c"), script};
#else
    *program = QStringLiteral("/bin/sh");
    QString script = QStringLiteral("printf '%s\\n'");
    for (const QString& l : lines) script += " '" + l + "'";
    return {QStringLiteral("-c"), script};
#endif
}

}  // namespace

void smokeTerminal(SmokeKit& kit) {
    kit.step("terminal: a program runs in the terminal widget, with colours and Unicode", [&] {
        auto dlg = std::make_unique<QDialog>();
        dlg->setWindowTitle(QStringLiteral("Terminal"));
        auto* lay = new QVBoxLayout(dlg.get());
        lay->setContentsMargins(0, 0, 0, 0);
        auto* term = new TerminalView(dlg.get());
        lay->addWidget(term);
        dlg->resize(760, 300);
        dlg->show();
        kit.pump();
        int exitCode = -1000;
        QObject::connect(term, &TerminalView::finished, term, [&](int code) { exitCode = code; });
        QString program, error;
        const QStringList args = demoCommand(&program);
        if (TerminalView::findProgram(program).isEmpty()) throw std::runtime_error("shell not found for the terminal test");
        if (!term->start(program, args, QString(), QProcessEnvironment::systemEnvironment(), &error))
            throw std::runtime_error(("terminal start failed: " + error).toStdString());
        if (!waitFor([&] { return exitCode != -1000; }, 15000)) throw std::runtime_error("terminal program did not finish");
        const QString text = term->screenText();
        if (!text.contains(QStringLiteral("Niveleer terminal OK")) || !text.contains(QStringLiteral("true colour")))
            throw std::runtime_error(("terminal output is missing: " + text).toStdString());
        if (!text.contains(QStringLiteral("\u4e16\u754c"))) throw std::runtime_error("terminal lost wide characters");
        if (kit.out) *kit.out << "     terminal output: " << text.count(QLatin1Char('\n')) + 1 << " lines, exit " << exitCode << "\n";
        term->setFocus();
        kit.pump();
        const bool dark = term->palette().color(QPalette::Base).lightness() < 128;
        kit.shotWidget(dlg.get(), dark ? "terminal-dark" : "terminal-light");
    });

    kit.step("terminal: an interactive shell takes typed commands and exits", [&] {
        auto dlg = std::make_unique<QDialog>();
        auto* lay = new QVBoxLayout(dlg.get());
        lay->setContentsMargins(0, 0, 0, 0);
        auto* term = new TerminalView(dlg.get());
        lay->addWidget(term);
        dlg->resize(640, 260);
        dlg->show();
        kit.pump();
        bool finished = false;
        QObject::connect(term, &TerminalView::finished, term, [&](int) { finished = true; });
        QString error;
#ifdef Q_OS_WIN
        const QString shell = QStringLiteral("cmd");
        const QStringList args{QStringLiteral("/q"), QStringLiteral("/k"), QStringLiteral("prompt $G$S")};
#else
        const QString shell = QStringLiteral("/bin/sh");
        const QStringList args;
#endif
        if (!term->start(shell, args, QString(), QProcessEnvironment::systemEnvironment(), &error))
            throw std::runtime_error(("shell start failed: " + error).toStdString());
        waitFor([&] { return !term->screenText().isEmpty(); }, 5000);
        term->sendText(QStringLiteral("echo typed-%1\n").arg(6 * 7));
        if (!waitFor([&] { return term->screenText().contains(QStringLiteral("typed-42")); }, 8000))
            throw std::runtime_error(("typed command gave no output: " + term->screenText()).toStdString());
        term->sendKeys("exit\r");
        if (!waitFor([&] { return finished; }, 8000)) {
            term->terminate();
            throw std::runtime_error("shell did not exit");
        }
        if (term->isRunning()) throw std::runtime_error("terminal still reports a running program");
    });
}

}  // namespace modeler::app
