// The coding assistants installed on this computer: finding them, asking for
// their version and login, signing in, and running one for a chat. The
// conversation itself is in modeler/assist/chat.h; this is the process.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/assist/chat.h"
#include "modeler/assist/client_context.h"

#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

namespace modeler::app {

namespace aiclients {

inline constexpr assist::AiClient kAll[] = {assist::AiClient::Claude, assist::AiClient::OpenCode, assist::AiClient::Codex};

QString name(assist::AiClient c);
// Full path of the installed program, or empty.
QString program(assist::AiClient c);
assist::AiClient preferred();  // the remembered one, else the first installed
void setPreferred(assist::AiClient c);

struct State {
    bool installed = false;
    QString version;
    enum class Login { Unknown, Yes, No } login = Login::Unknown;
};
// Runs the program's own version and login-status commands; only "signed in
// or not" is read from the answer. `done` runs later, unless `context` is gone.
void probe(assist::AiClient c, QObject* context, std::function<void(State)> done);

// Models of the client that take no pictures; empty when it cannot tell.
// Asked once per run of the window.
void modelsWithoutPictures(assist::AiClient c, QObject* context, std::function<void(QStringList)> done);

void openInstallPage(assist::AiClient c);
// The client's own login in a terminal of the system. False: no terminal found.
bool openLogin(assist::AiClient c);

// Self-test: niveleer-cli plays Claude Code (tools/cli/fake_chat.cpp), the
// other two count as "found" and "missing"; no real program is run.
void useFake(const QString& cliPath);
bool fake();

}  // namespace aiclients

// One running client.
class AiSession : public QObject {
    Q_OBJECT
public:
    explicit AiSession(QObject* parent = nullptr);
    ~AiSession() override;

    // Writes the session files and starts the program. False with `error`.
    bool start(const assist::ClientSessionSpec& spec, QString* error);
    void send(const QString& text, const std::vector<assist::ChatImage>& images);
    void interrupt();
    void answer(const QString& permissionId, bool allow, bool forChat);
    void setModel(const QString& id);
    void stop();  // ends the program and everything it started
    bool running() const { return process_ && process_->state() != QProcess::NotRunning; }
    bool busy() const { return chat_ && chat_->busy(); }

signals:
    void event(const modeler::assist::ChatEvent& e);
    void raw(const QString& line);   // for the debug view: "> sent", "< received", "! errors"
    void ended(const QString& why);  // by itself, not through stop(); its last words

private:
    void pump(const std::vector<assist::ChatEvent>& events);
    void flush();
    void readOutput();
    QProcess* process_ = nullptr;
    std::unique_ptr<assist::ChatProtocol> chat_;
    QByteArray buffer_, errors_;
    void* job_ = nullptr;  // Windows: the group that ends together
};

}  // namespace modeler::app
