// SPDX-License-Identifier: MIT
// Windows back end: a pseudo console (ConPTY, Windows 10 1809 and later).
//
// Threads: a reader drains the console's output pipe into a buffer and posts one
// queued notification per batch; a waiter waits for the program to exit, lets the
// console flush, closes it (which ends the reader) and posts finished(). The program
// runs in a job object, so ending it also ends the programs it started.
#include "terminal/pty.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QMetaObject>
#include <QRegularExpression>
#include <QTimer>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <vector>

#ifndef PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE
#define PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE 0x00020016
#endif

namespace modeler::app::terminal {

namespace {

using PseudoConsole = void*;
using CreatePseudoConsoleFn = HRESULT(WINAPI*)(COORD, HANDLE, HANDLE, DWORD, PseudoConsole*);
using ResizePseudoConsoleFn = HRESULT(WINAPI*)(PseudoConsole, COORD);
using ClosePseudoConsoleFn = void(WINAPI*)(PseudoConsole);

struct ConPtyApi {
    CreatePseudoConsoleFn create = nullptr;
    ResizePseudoConsoleFn resize = nullptr;
    ClosePseudoConsoleFn close = nullptr;
    bool ok() const { return create && resize && close; }
};

const ConPtyApi& api() {
    static const ConPtyApi a = [] {
        ConPtyApi r;
        if (HMODULE k = GetModuleHandleW(L"kernel32.dll")) {
            r.create = reinterpret_cast<CreatePseudoConsoleFn>(GetProcAddress(k, "CreatePseudoConsole"));
            r.resize = reinterpret_cast<ResizePseudoConsoleFn>(GetProcAddress(k, "ResizePseudoConsole"));
            r.close = reinterpret_cast<ClosePseudoConsoleFn>(GetProcAddress(k, "ClosePseudoConsole"));
        }
        return r;
    }();
    return a;
}

QString lastErrorText(const char* what) {
    const DWORD code = GetLastError();
    wchar_t* buf = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, code, 0, reinterpret_cast<wchar_t*>(&buf), 0, nullptr);
    QString msg = buf ? QString::fromWCharArray(buf).trimmed() : QString();
    if (buf) LocalFree(buf);
    return QStringLiteral("%1 failed (%2): %3").arg(QLatin1String(what)).arg(code).arg(msg);
}

// Quoting for programs that parse their command line with the C runtime rules.
QString quoteArg(const QString& arg) {
    if (!arg.isEmpty() && !arg.contains(QRegularExpression(QStringLiteral("[\\s\"]")))) return arg;
    QString out = QStringLiteral("\"");
    int backslashes = 0;
    for (const QChar c : arg) {
        if (c == QLatin1Char('\\')) {
            ++backslashes;
            continue;
        }
        if (c == QLatin1Char('"')) out += QString(backslashes * 2 + 1, QLatin1Char('\\'));
        else out += QString(backslashes, QLatin1Char('\\'));
        backslashes = 0;
        out += c;
    }
    out += QString(backslashes * 2, QLatin1Char('\\'));
    out += QLatin1Char('"');
    return out;
}

// Quoting for arguments that cmd.exe reads (batch files, npm shims).
QString quoteCmdArg(const QString& arg) {
    static const QString special = QStringLiteral(" \t&|<>()^%!,;=\"");
    bool needs = arg.isEmpty();
    for (const QChar c : arg) needs |= special.contains(c);
    if (!needs) return arg;
    QString inner = arg;
    inner.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + inner + QLatin1Char('"');
}

qint64 nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

}  // namespace

struct Pty::Impl {
    Pty* q = nullptr;
    PseudoConsole pc = nullptr;
    std::mutex pcMutex;  // guards pc: it is closed from the waiter or from terminate()
    HANDLE inWrite = nullptr;
    HANDLE outRead = nullptr;
    HANDLE process = nullptr;
    HANDLE job = nullptr;
    DWORD pid = 0;
    std::thread reader, waiter, closer;
    std::mutex bufferMutex;
    QByteArray buffer;
    bool notifyPending = false;
    std::atomic<bool> running{false};
    std::atomic<qint64> lastRead{0};
    std::atomic<int> exitCode{-1};

    void closeConsole() {
        PseudoConsole p = nullptr;
        {
            std::lock_guard<std::mutex> lock(pcMutex);
            std::swap(p, pc);
        }
        if (p) api().close(p);
    }

    void readLoop() {
        std::vector<char> chunk(64 * 1024);
        DWORD n = 0;
        while (ReadFile(outRead, chunk.data(), DWORD(chunk.size()), &n, nullptr) && n > 0) {
            lastRead = nowMs();
            bool post = false;
            {
                std::lock_guard<std::mutex> lock(bufferMutex);
                buffer.append(chunk.data(), qsizetype(n));
                post = !notifyPending;
                notifyPending = true;
            }
            if (post) {
                QMetaObject::invokeMethod(
                    q,
                    [this] {
                        {
                            std::lock_guard<std::mutex> lock(bufferMutex);
                            notifyPending = false;
                        }
                        emit q->dataAvailable();
                    },
                    Qt::QueuedConnection);
            }
        }
    }

    void waitLoop() {
        WaitForSingleObject(process, INFINITE);
        DWORD code = 0;
        if (GetExitCodeProcess(process, &code)) exitCode = int(code);
        // The console may still be rendering the program's last output: wait until
        // the pipe has been quiet for a moment (at most one second), then close it.
        const qint64 start = nowMs();
        while (nowMs() - start < 1000 && nowMs() - lastRead < 120) Sleep(20);
        closeConsole();
        if (reader.joinable()) reader.join();
        QMetaObject::invokeMethod(
            q,
            [this] {
                if (closer.joinable()) closer.join();
                running = false;
                emit q->dataAvailable();
                emit q->finished(exitCode);
            },
            Qt::QueuedConnection);
    }

    void releaseHandles() {
        for (HANDLE* h : {&inWrite, &outRead, &process, &job}) {
            if (*h) CloseHandle(*h);
            *h = nullptr;
        }
    }
};

Pty::Pty(QObject* parent) : QObject(parent), d(std::make_unique<Impl>()) {
    d->q = this;
}

Pty::~Pty() {
    if (d->process) {
        if (WaitForSingleObject(d->process, 0) == WAIT_TIMEOUT) {
            // Polite first: closing the console sends CTRL_CLOSE_EVENT. The close runs on a
            // helper because it can wait for the console to finish.
            if (!d->closer.joinable()) d->closer = std::thread([this] { d->closeConsole(); });
            if (WaitForSingleObject(d->process, 300) == WAIT_TIMEOUT) {
                if (d->job) TerminateJobObject(d->job, 1);
                else TerminateProcess(d->process, 1);
            }
        }
        if (d->waiter.joinable()) d->waiter.join();
        if (d->closer.joinable()) d->closer.join();
    }
    d->closeConsole();
    if (d->reader.joinable()) d->reader.join();
    d->releaseHandles();
}

bool Pty::start(const QString& program, const QStringList& args, const QString& workDir,
                const QProcessEnvironment& envIn, int cols, int rows, QString* error) {
    auto fail = [&](const QString& msg) {
        if (error) *error = msg;
        return false;
    };
    if (d->running) return fail(QStringLiteral("A program is already running in this terminal."));
    if (d->process) {  // a previous program has ended: release what it left
        if (d->waiter.joinable()) d->waiter.join();
        if (d->closer.joinable()) d->closer.join();
        if (d->reader.joinable()) d->reader.join();
        d->releaseHandles();
        std::lock_guard<std::mutex> lock(d->bufferMutex);
        d->buffer.clear();
    }
    if (!api().ok()) return fail(QStringLiteral("This version of Windows has no pseudo console (Windows 10 1809 or later is needed)."));

    QProcessEnvironment env = envIn.isEmpty() ? QProcessEnvironment::systemEnvironment() : envIn;
    if (!env.contains(QStringLiteral("TERM"))) env.insert(QStringLiteral("TERM"), QStringLiteral("xterm-256color"));
    if (!env.contains(QStringLiteral("COLORTERM"))) env.insert(QStringLiteral("COLORTERM"), QStringLiteral("truecolor"));

    const QString resolved = findProgram(program, env);
    if (resolved.isEmpty()) return fail(QStringLiteral("Program not found: %1").arg(program));

    QString application = resolved;
    QString commandLine;
    const QString suffix = QFileInfo(resolved).suffix().toLower();
    if (suffix == QLatin1String("cmd") || suffix == QLatin1String("bat")) {
        // Batch files (npm installs command-line tools as .cmd shims) run through cmd.exe.
        QString comspec = env.value(QStringLiteral("ComSpec"));
        if (comspec.isEmpty() || !QFileInfo::exists(comspec)) comspec = findProgram(QStringLiteral("cmd.exe"), env);
        if (comspec.isEmpty()) return fail(QStringLiteral("cmd.exe was not found to run %1").arg(resolved));
        application = comspec;
        QString inner = quoteCmdArg(resolved);
        for (const QString& a : args) inner += QLatin1Char(' ') + quoteCmdArg(a);
        commandLine = quoteArg(comspec) + QStringLiteral(" /d /s /c \"") + inner + QLatin1Char('"');
    } else {
        commandLine = quoteArg(resolved);
        for (const QString& a : args) commandLine += QLatin1Char(' ') + quoteArg(a);
    }

    // Environment block: sorted (case-insensitively), each "name=value\0", ending "\0".
    QStringList vars = env.toStringList();
    std::sort(vars.begin(), vars.end(), [](const QString& a, const QString& b) {
        return a.section(QLatin1Char('='), 0, 0).compare(b.section(QLatin1Char('='), 0, 0), Qt::CaseInsensitive) < 0;
    });
    std::wstring envBlock;
    for (const QString& v : vars) {
        envBlock += v.toStdWString();
        envBlock.push_back(L'\0');
    }
    envBlock.push_back(L'\0');

    HANDLE inRead = nullptr, outWrite = nullptr;
    if (!CreatePipe(&inRead, &d->inWrite, nullptr, 0)) return fail(lastErrorText("CreatePipe"));
    if (!CreatePipe(&d->outRead, &outWrite, nullptr, 0)) {
        CloseHandle(inRead);
        d->releaseHandles();
        return fail(lastErrorText("CreatePipe"));
    }
    const COORD size{SHORT(std::clamp(cols, 1, 32767)), SHORT(std::clamp(rows, 1, 32767))};
    HRESULT hr = api().create(size, inRead, outWrite, 0, &d->pc);
    if (FAILED(hr)) {
        CloseHandle(inRead);
        CloseHandle(outWrite);
        d->releaseHandles();
        return fail(QStringLiteral("CreatePseudoConsole failed (0x%1)").arg(quint32(hr), 8, 16, QLatin1Char('0')));
    }

    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<char> attrStorage(attrSize);
    auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrStorage.data());
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    // Explicitly no standard handles: otherwise a program started from a process whose
    // output is redirected (a test runner) inherits those instead of the console.
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = nullptr;
    si.StartupInfo.hStdOutput = nullptr;
    si.StartupInfo.hStdError = nullptr;
    bool ok = InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize) &&
              UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, d->pc, sizeof(d->pc),
                                        nullptr, nullptr);
    if (!ok) {
        const QString msg = lastErrorText("UpdateProcThreadAttribute");
        CloseHandle(inRead);
        CloseHandle(outWrite);
        d->closeConsole();
        d->releaseHandles();
        return fail(msg);
    }
    si.lpAttributeList = attrs;

    std::wstring cmd = commandLine.toStdWString();
    const std::wstring app = QDir::toNativeSeparators(application).toStdWString();
    const std::wstring cwd = QDir::toNativeSeparators(workDir).toStdWString();
    PROCESS_INFORMATION pi{};
    ok = CreateProcessW(app.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                        EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED,
                        envBlock.data(), workDir.isEmpty() ? nullptr : cwd.c_str(), &si.StartupInfo, &pi);
    const QString createError = ok ? QString() : lastErrorText("CreateProcess");
    DeleteProcThreadAttributeList(attrs);
    // The console owns its ends of the pipes now.
    CloseHandle(inRead);
    CloseHandle(outWrite);
    if (!ok) {
        d->closeConsole();
        d->releaseHandles();
        return fail(createError);
    }

    d->job = CreateJobObjectW(nullptr, nullptr);
    if (d->job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(d->job, JobObjectExtendedLimitInformation, &limits, sizeof limits);
        if (!AssignProcessToJobObject(d->job, pi.hProcess)) {
            CloseHandle(d->job);
            d->job = nullptr;
        }
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    d->process = pi.hProcess;
    d->pid = pi.dwProcessId;
    d->exitCode = -1;
    d->lastRead = nowMs();
    d->running = true;
    d->reader = std::thread([this] { d->readLoop(); });
    d->waiter = std::thread([this] { d->waitLoop(); });
    return true;
}

bool Pty::isRunning() const {
    return d->running;
}

qint64 Pty::processId() const {
    return d->pid;
}

void Pty::write(const QByteArray& data) {
    if (!d->running || !d->inWrite) return;
    const char* p = data.constData();
    qsizetype left = data.size();
    while (left > 0) {
        DWORD written = 0;
        if (!WriteFile(d->inWrite, p, DWORD(std::min<qsizetype>(left, 1 << 20)), &written, nullptr)) return;
        p += written;
        left -= qsizetype(written);
    }
}

void Pty::resize(int cols, int rows) {
    std::lock_guard<std::mutex> lock(d->pcMutex);
    if (d->pc) api().resize(d->pc, COORD{SHORT(std::clamp(cols, 1, 32767)), SHORT(std::clamp(rows, 1, 32767))});
}

void Pty::terminate(int graceMs) {
    if (!d->running || !d->process) return;
    if (!d->closer.joinable()) d->closer = std::thread([this] { d->closeConsole(); });
    QTimer::singleShot(std::max(0, graceMs), this, [this] {
        if (d->running && d->process && WaitForSingleObject(d->process, 0) == WAIT_TIMEOUT) {
            if (d->job) TerminateJobObject(d->job, 1);
            else TerminateProcess(d->process, 1);
        }
    });
}

QByteArray Pty::readAll() {
    std::lock_guard<std::mutex> lock(d->bufferMutex);
    QByteArray out;
    out.swap(d->buffer);
    return out;
}

int Pty::exitCode() const {
    return d->exitCode;
}

}  // namespace modeler::app::terminal
