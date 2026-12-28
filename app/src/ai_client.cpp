// SPDX-License-Identifier: MIT
#include "ai_client.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <signal.h>
#include <unistd.h>
#endif

namespace modeler::app {

using assist::AiClient;

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

QString g_fake;

// A clean environment: Niveleer may itself have been started from a session
// of one of the clients, whose variables would confuse the new one.
QProcessEnvironment environment() {
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    for (const QString& k : env.keys())
        if (k.compare("CLAUDECODE", Qt::CaseInsensitive) == 0 || k.startsWith("CLAUDE_CODE_ENTRYPOINT", Qt::CaseInsensitive) ||
            k.startsWith("CLAUDE_CODE_SSE_PORT", Qt::CaseInsensitive) || k.startsWith("CLAUDE_CODE_SESSION", Qt::CaseInsensitive) ||
            k.startsWith("CLAUDE_CODE_CHILD", Qt::CaseInsensitive) || k.startsWith("CLAUDE_CODE_PARENT", Qt::CaseInsensitive))
            env.remove(k);
    return env;
}

}  // namespace

namespace aiclients {

QString name(AiClient c) { return QString::fromLatin1(assist::clientDisplayName(c)); }

QString program(AiClient c) {
    if (!g_fake.isEmpty()) return c == AiClient::Codex ? QString() : g_fake;
    const QString n = QString::fromLatin1(assist::clientProgramName(c));
    QString p = QStandardPaths::findExecutable(n);
    if (p.isEmpty()) {
        // Started from the desktop, the program may not see what the shell adds to PATH.
        const QString home = QDir::homePath();
        p = QStandardPaths::findExecutable(n, {home + "/.local/bin", home + "/.opencode/bin", home + "/.npm-global/bin",
                                               home + "/.bun/bin", "/usr/local/bin", "/opt/homebrew/bin",
                                               QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/../Roaming/npm"});
    }
    return p.isEmpty() ? p : QDir::toNativeSeparators(QFileInfo(p).absoluteFilePath());
}

AiClient preferred() {
    const AiClient c = assist::clientFromKey(QSettings().value("aiChat/client", "claude").toString().toStdString());
    if (!program(c).isEmpty()) return c;
    for (AiClient other : kAll)
        if (!program(other).isEmpty()) return other;
    return c;
}

void setPreferred(AiClient c) { QSettings().setValue("aiChat/client", assist::clientKey(c)); }

namespace {

void run(const QString& program, const QStringList& args, QObject* context, std::function<void(int, QByteArray)> done) {
    auto* p = new QProcess(context);
    p->setProcessEnvironment(environment());
    p->setStandardInputFile(QProcess::nullDevice());
    p->setWorkingDirectory(QDir::tempPath());
    auto finished = std::make_shared<bool>(false);
    auto finish = [p, finished, done](int code) {
        if (std::exchange(*finished, true)) return;
        done(code, p->readAllStandardOutput());
        p->deleteLater();
    };
    QObject::connect(p, &QProcess::finished, p, [finish](int code, QProcess::ExitStatus s) { finish(s == QProcess::NormalExit ? code : -1); });
    QObject::connect(p, &QProcess::errorOccurred, p, [finish](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) finish(-1);
    });
    QTimer::singleShot(15000, p, [p] { p->kill(); });
    p->start(program, args, QIODevice::ReadOnly);
}

}  // namespace

void probe(AiClient c, QObject* context, std::function<void(State)> done) {
    State s;
    const QString path = program(c);
    s.installed = !path.isEmpty();
    if (!s.installed || fake()) {
        s.version = s.installed ? "1.0" : "";
        s.login = c == AiClient::Claude ? State::Login::Yes : c == AiClient::OpenCode ? State::Login::No : State::Login::Unknown;
        QMetaObject::invokeMethod(context, [done, s] { done(s); }, Qt::QueuedConnection);
        return;
    }
    run(path, {"--version"}, context, [=](int, const QByteArray& out) {
        State v = s;
        v.version = QRegularExpression(R"(\d+(\.\d+)+)").match(QString::fromUtf8(out)).captured();
        // opencode works with free models without a login, and has no cheap check.
        if (c == AiClient::OpenCode) return done(v);
        const QStringList args = c == AiClient::Claude ? QStringList{"auth", "status"} : QStringList{"login", "status"};
        run(path, args, context, [=](int code, const QByteArray& answer) {
            State r = v;
            if (c == AiClient::Claude) {
                // Only this one field: the answer also names the account.
                const QJsonValue on = QJsonDocument::fromJson(answer).object().value("loggedIn");
                if (on.isBool()) r.login = on.toBool() ? State::Login::Yes : State::Login::No;
            } else if (code >= 0) {
                r.login = code == 0 ? State::Login::Yes : State::Login::No;
            }
            done(r);
        });
    });
}

void modelsWithoutPictures(AiClient c, QObject* context, std::function<void(QStringList)> done) {
    if (fake()) return done({"fake-blind"});
    static QStringList known;  // of opencode: the others' models all take pictures
    if (c != AiClient::OpenCode || program(c).isEmpty() || !known.isEmpty()) return done(c == AiClient::OpenCode ? known : QStringList());
    run(program(c), {"models", "--verbose"}, context, [done](int, const QByteArray& out) {
        for (const auto& id : assist::modelsWithoutPictures(out.toStdString())) known << qs(id);
        done(known);
    });
}

void openInstallPage(AiClient c) { QDesktopServices::openUrl(QUrl(QString::fromLatin1(assist::clientInstallUrl(c)))); }

bool openLogin(AiClient c) {
    if (fake()) return true;
    const QString path = program(c);
    if (path.isEmpty()) return false;
    QStringList args;
    for (const auto& a : assist::clientLoginArgs(c)) args << qs(a);
    QProcess p;
    p.setProcessEnvironment(environment());
    p.setWorkingDirectory(QDir::homePath());
#if defined(Q_OS_WIN)
    // cmd keeps the window open, so that the result can be read.
    p.setProgram(qEnvironmentVariable("ComSpec", "cmd.exe"));
    p.setNativeArguments(QString("/k \"\"%1\" %2\"").arg(path, args.join(' ')));
    p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* a) { a->flags |= CREATE_NEW_CONSOLE; });
    return p.startDetached();
#elif defined(Q_OS_MACOS)
    QString line = "'" + QString(path).replace("'", "'\\''") + "' " + args.join(' ');
    line.replace('\\', "\\\\").replace('"', "\\\"");
    p.setProgram("osascript");
    p.setArguments({"-e", QString("tell application \"Terminal\" to do script \"%1\"").arg(line), "-e",
                    "tell application \"Terminal\" to activate"});
    return p.startDetached();
#else
    const QPair<const char*, const char*> terminals[] = {
        {"x-terminal-emulator", "-e"}, {"gnome-terminal", "--"}, {"konsole", "-e"}, {"xfce4-terminal", "-x"}, {"xterm", "-e"}};
    for (const auto& [t, flag] : terminals) {
        const QString exe = QStandardPaths::findExecutable(t);
        if (exe.isEmpty()) continue;
        p.setProgram(exe);
        p.setArguments(QStringList{flag, path} + args);
        return p.startDetached();
    }
    return false;
#endif
}

void useFake(const QString& cliPath) { g_fake = cliPath; }
bool fake() { return !g_fake.isEmpty(); }

}  // namespace aiclients

// ----- AiSession -----

AiSession::AiSession(QObject* parent) : QObject(parent) {}
AiSession::~AiSession() { stop(); }

bool AiSession::start(const assist::ClientSessionSpec& spec, QString* error) {
    stop();
    const assist::ClientLaunch launch = assist::prepareClientSession(spec);
    try {
        assist::writeClientFiles(spec.workspaceDir, launch.files);
    } catch (const std::exception& e) {
        *error = QString::fromUtf8(e.what());
        return false;
    }
    assist::ChatOptions options;
    options.sessionDir = spec.workspaceDir;
    options.cliPath = spec.cliPath;
    options.liveEndpoint = spec.liveEndpoint;
    options.model = spec.model;
    options.resumeId = spec.resumeId;
    chat_ = assist::makeChatProtocol(spec.client, options);
    buffer_.clear();
    errors_.clear();

    process_ = new QProcess(this);
    QProcessEnvironment env = environment();
    for (const auto& [k, v] : launch.env) env.insert(qs(k), qs(v));
    process_->setProcessEnvironment(env);
    process_->setWorkingDirectory(qs(spec.workspaceDir));
    QStringList args;
    for (const auto& a : launch.args) args << qs(a);
    if (aiclients::fake()) args = args.contains("--resume") ? QStringList{"fake-chat", "--resume"} : QStringList{"fake-chat"};
    process_->setProgram(qs(launch.program));
    process_->setArguments(args);
#ifndef Q_OS_WIN
    process_->setChildProcessModifier([] { ::setpgid(0, 0); });
#endif
    connect(process_, &QProcess::readyReadStandardOutput, this, &AiSession::readOutput);
    connect(process_, &QProcess::readyReadStandardError, this, [this] {
        const QByteArray text = process_->readAllStandardError();
        errors_ = (errors_ + text).right(4000);
        for (const QByteArray& l : text.split('\n'))
            if (!l.trimmed().isEmpty()) emit raw("! " + QString::fromUtf8(l.trimmed()));
    });
    connect(process_, &QProcess::finished, this, [this](int code) {
        readOutput();
        emit raw(QString("# exit %1").arg(code));
        QString why = QString::fromUtf8(errors_.trimmed());
        if (why.isEmpty()) why = QString("exit code %1").arg(code);
        process_->deleteLater();
        process_ = nullptr;
        emit ended(why);
    });
    emit raw("# " + QDir::toNativeSeparators(qs(launch.program)) + " " + args.join(' '));
    process_->start();
    if (!process_->waitForStarted(10000)) {
        *error = process_->errorString();
        process_->disconnect(this);
        delete process_;
        process_ = nullptr;
        return false;
    }
#ifdef Q_OS_WIN
    // The client may be a script that starts another program: all of them end together.
    if (HANDLE job = CreateJobObjectW(nullptr, nullptr)) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof info);
        if (HANDLE h = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, DWORD(process_->processId()))) {
            AssignProcessToJobObject(job, h);
            CloseHandle(h);
        }
        job_ = job;
    }
#endif
    chat_->start();
    flush();
    return true;
}

void AiSession::readOutput() {
    if (!process_) return;
    buffer_ += process_->readAllStandardOutput();
    // An event may end this session (its handler calls stop()).
    QPointer<QProcess> alive = process_;
    for (qsizetype nl; alive && (nl = buffer_.indexOf('\n')) >= 0;) {
        const QByteArray line = buffer_.left(nl).trimmed();
        buffer_.remove(0, nl + 1);
        if (line.isEmpty()) continue;
        emit raw("< " + QString::fromUtf8(line.left(2000)));
        pump(chat_->feed(line.toStdString()));
    }
}

void AiSession::pump(const std::vector<assist::ChatEvent>& events) {
    flush();
    for (const auto& e : events) emit event(e);
    flush();
}

void AiSession::flush() {
    if (!chat_) return;
    for (const std::string& line : chat_->takeOutput()) {
        emit raw("> " + QString::fromStdString(line).left(2000));
        if (running()) {
            process_->write(line.data(), qint64(line.size()));
            process_->write("\n");
        }
    }
}

void AiSession::send(const QString& text, const std::vector<assist::ChatImage>& images) {
    if (!chat_) return;
    chat_->send(text.toStdString(), images);
    flush();
}

void AiSession::interrupt() {
    if (chat_) pump(chat_->interrupt());
}

void AiSession::answer(const QString& id, bool allow, bool forChat) {
    if (!chat_) return;
    chat_->answer(id.toStdString(), allow, forChat);
    flush();
}

void AiSession::setModel(const QString& id) {
    if (!chat_) return;
    chat_->setModel(id.toStdString());
    flush();
}

void AiSession::stop() {
    if (process_) {
        process_->disconnect(this);
        // Asked politely first: the end of its input is the end of the chat.
        process_->closeWriteChannel();
        if (!process_->waitForFinished(300)) {
#ifndef Q_OS_WIN
            ::kill(-pid_t(process_->processId()), SIGKILL);
#endif
            process_->kill();
        }
    }
#ifdef Q_OS_WIN
    if (job_) CloseHandle(static_cast<HANDLE>(job_));  // ends what is left of the group
    job_ = nullptr;
#endif
    if (process_) {
        process_->waitForFinished(1000);
        process_->deleteLater();
        process_ = nullptr;
    }
}

}  // namespace modeler::app
