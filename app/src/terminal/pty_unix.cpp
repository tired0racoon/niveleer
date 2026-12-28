// SPDX-License-Identifier: MIT
// Linux and macOS back end: forkpty. The child is a session leader with the pty as
// its controlling terminal; reads go through a QSocketNotifier on the master side,
// window size changes through TIOCSWINSZ (the kernel sends SIGWINCH).
#include "terminal/pty.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QSocketNotifier>
#include <QTimer>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <vector>

#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <util.h>
#elif defined(__FreeBSD__)
#include <libutil.h>
#else
#include <pty.h>
#endif

namespace modeler::app::terminal {

struct Pty::Impl {
    Pty* q = nullptr;
    int master = -1;
    pid_t pid = -1;
    bool running = false;
    int exitCode = -1;
    QByteArray buffer;
    QByteArray pendingWrite;
    QSocketNotifier* readNotifier = nullptr;
    QSocketNotifier* writeNotifier = nullptr;
    QTimer* reapTimer = nullptr;

    // Reads what is there; false at end of file (all slave ends closed).
    bool drain() {
        char chunk[65536];
        bool got = false;
        for (;;) {
            const ssize_t n = ::read(master, chunk, sizeof chunk);
            if (n > 0) {
                buffer.append(chunk, qsizetype(n));
                got = true;
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
            if (got) emit q->dataAvailable();
            return false;  // 0 or EIO: the other side is closed
        }
        if (got) emit q->dataAvailable();
        return true;
    }

    bool tryReap(bool block) {
        if (pid <= 0) return true;
        int status = 0;
        pid_t r;
        do {
            r = ::waitpid(pid, &status, block ? 0 : WNOHANG);
        } while (r < 0 && errno == EINTR);
        if (r == 0) return false;
        if (r == pid) {
            if (WIFEXITED(status)) exitCode = WEXITSTATUS(status);
            else if (WIFSIGNALED(status)) exitCode = 128 + WTERMSIG(status);
        }
        pid = -1;
        return true;
    }

    void finish() {
        if (!running) return;
        if (master >= 0) drain();
        running = false;
        if (readNotifier) readNotifier->setEnabled(false);
        if (writeNotifier) writeNotifier->setEnabled(false);
        if (reapTimer) reapTimer->stop();
        if (master >= 0) {
            ::close(master);  // remaining programs on this terminal get SIGHUP
            master = -1;
        }
        emit q->finished(exitCode);
    }

    void flushWrites() {
        while (!pendingWrite.isEmpty() && master >= 0) {
            const ssize_t n = ::write(master, pendingWrite.constData(), size_t(pendingWrite.size()));
            if (n > 0) {
                pendingWrite.remove(0, qsizetype(n));
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
            pendingWrite.clear();
            break;
        }
        if (writeNotifier) writeNotifier->setEnabled(!pendingWrite.isEmpty());
    }

    void signalGroup(int sig) {
        if (pid > 0) {
            ::kill(-pid, sig);
            ::kill(pid, sig);
        }
    }
};

Pty::Pty(QObject* parent) : QObject(parent), d(std::make_unique<Impl>()) {
    d->q = this;
}

Pty::~Pty() {
    if (d->pid > 0) {
        d->signalGroup(SIGHUP);
        bool reaped = false;
        for (int i = 0; i < 30 && !(reaped = d->tryReap(false)); ++i) ::usleep(10000);
        if (!reaped) {
            d->signalGroup(SIGKILL);
            d->tryReap(true);
        }
    }
    delete d->readNotifier;
    delete d->writeNotifier;
    if (d->master >= 0) ::close(d->master);
}

bool Pty::start(const QString& program, const QStringList& args, const QString& workDir,
                const QProcessEnvironment& envIn, int cols, int rows, QString* error) {
    auto fail = [&](const QString& msg) {
        if (error) *error = msg;
        return false;
    };
    if (d->running) return fail(QStringLiteral("A program is already running in this terminal."));
    if (d->pid > 0) d->tryReap(true);

    QProcessEnvironment env = envIn.isEmpty() ? QProcessEnvironment::systemEnvironment() : envIn;
    env.insert(QStringLiteral("TERM"), QStringLiteral("xterm-256color"));
    if (!env.contains(QStringLiteral("COLORTERM"))) env.insert(QStringLiteral("COLORTERM"), QStringLiteral("truecolor"));

    const QString resolved = findProgram(program, env);
    if (resolved.isEmpty()) return fail(QStringLiteral("Program not found: %1").arg(program));

    // Everything the child needs is prepared before fork: no allocation after it.
    std::vector<QByteArray> argStore;
    argStore.push_back(QFile::encodeName(resolved));
    for (const QString& a : args) argStore.push_back(a.toLocal8Bit());
    std::vector<char*> argv;
    for (QByteArray& a : argStore) argv.push_back(a.data());
    argv.push_back(nullptr);
    std::vector<QByteArray> envStore;
    for (const QString& v : env.toStringList()) envStore.push_back(v.toLocal8Bit());
    std::vector<char*> envp;
    for (QByteArray& v : envStore) envp.push_back(v.data());
    envp.push_back(nullptr);
    const QByteArray cwd = QFile::encodeName(workDir);

    struct winsize ws {};
    ws.ws_col = (unsigned short)std::max(1, cols);
    ws.ws_row = (unsigned short)std::max(1, rows);
    int master = -1;
    const pid_t pid = ::forkpty(&master, nullptr, nullptr, &ws);
    if (pid < 0) return fail(QStringLiteral("forkpty failed: %1").arg(QString::fromLocal8Bit(std::strerror(errno))));
    if (pid == 0) {
        // Child: forkpty already made it a session leader with the pty as its terminal.
        if (!cwd.isEmpty() && ::chdir(cwd.constData()) != 0) _exit(126);
        for (int sig : {SIGINT, SIGQUIT, SIGTERM, SIGPIPE, SIGCHLD, SIGHUP, SIGWINCH, SIGTSTP, SIGTTIN, SIGTTOU})
            ::signal(sig, SIG_DFL);
        sigset_t none;
        sigemptyset(&none);
        ::sigprocmask(SIG_SETMASK, &none, nullptr);
        ::execve(argv[0], argv.data(), envp.data());
        _exit(127);
    }

    ::fcntl(master, F_SETFL, ::fcntl(master, F_GETFL) | O_NONBLOCK);
    ::fcntl(master, F_SETFD, FD_CLOEXEC);
    d->master = master;
    d->pid = pid;
    d->running = true;
    d->exitCode = -1;
    d->buffer.clear();
    d->pendingWrite.clear();
    delete d->readNotifier;
    delete d->writeNotifier;
    d->readNotifier = new QSocketNotifier(master, QSocketNotifier::Read, this);
    connect(d->readNotifier, &QSocketNotifier::activated, this, [this] {
        if (!d->drain()) {
            // All terminal ends are closed; the program is exiting.
            d->readNotifier->setEnabled(false);
            if (d->tryReap(false)) d->finish();
        }
    });
    d->writeNotifier = new QSocketNotifier(master, QSocketNotifier::Write, this);
    d->writeNotifier->setEnabled(false);
    connect(d->writeNotifier, &QSocketNotifier::activated, this, [this] { d->flushWrites(); });
    if (!d->reapTimer) {
        // Also notices a program that exits while something it started keeps the terminal open.
        d->reapTimer = new QTimer(this);
        d->reapTimer->setInterval(100);
        connect(d->reapTimer, &QTimer::timeout, this, [this] {
            if (d->running && d->tryReap(false)) d->finish();
        });
    }
    d->reapTimer->start();
    return true;
}

bool Pty::isRunning() const {
    return d->running;
}

qint64 Pty::processId() const {
    return d->pid;
}

void Pty::write(const QByteArray& data) {
    if (!d->running || d->master < 0 || data.isEmpty()) return;
    d->pendingWrite.append(data);
    d->flushWrites();
}

void Pty::resize(int cols, int rows) {
    if (d->master < 0) return;
    struct winsize ws {};
    ws.ws_col = (unsigned short)std::max(1, cols);
    ws.ws_row = (unsigned short)std::max(1, rows);
    ::ioctl(d->master, TIOCSWINSZ, &ws);
}

void Pty::terminate(int graceMs) {
    if (!d->running) return;
    d->signalGroup(SIGHUP);
    QTimer::singleShot(std::max(0, graceMs), this, [this] {
        if (d->running && d->pid > 0) d->signalGroup(SIGKILL);
    });
}

QByteArray Pty::readAll() {
    QByteArray out;
    out.swap(d->buffer);
    return out;
}

int Pty::exitCode() const {
    return d->exitCode;
}

}  // namespace modeler::app::terminal
