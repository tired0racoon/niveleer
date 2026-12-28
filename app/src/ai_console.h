// The AI console: a dock with terminal tabs running coding assistants
// (Claude Code, Codex, opencode or any command) next to the 3D view. Each
// session starts in its own workspace folder that teaches the client
// Niveleer (instructions, the niveleer-modeling skill, MCP settings; see
// modeler/assist/client_context.h) and points it at THIS window through
// NIVELEER_LIVE. "Ask AI about the selection" pastes the picked references
// into the session so that the user only has to finish the question.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/assist/client_context.h"

#include <QIcon>
#include <QString>
#include <QWidget>

#include <functional>
#include <map>
#include <vector>

class QLabel;
class QMenu;
class QStackedWidget;
class QTabWidget;
class QTimer;
class QToolButton;
class QPushButton;

namespace modeler::app {

class TerminalView;

// What the console needs from the window.
struct AiConsoleHost {
    std::function<bool()> interactive;         // false in the self-test: no message boxes
    std::function<bool()> assistantEnabled;    // the AI Assistant switch
    std::function<void()> enableAssistant;
    std::function<QString()> liveEndpoint;     // NIVELEER_LIVE for a new session
    std::function<QString()> documentName;     // "Bracket"
    std::function<QString()> documentPath;     // empty: not saved
    std::function<QString()> selectionText;    // "Selection: ..." or empty
    std::function<QString()> cliPath;          // niveleer-cli
    std::function<void()> raise;               // show and raise the dock
    std::function<void(const QString&)> message;  // status bar
};

class AiConsole : public QWidget {
    Q_OBJECT
public:
    explicit AiConsole(AiConsoleHost host, QWidget* parent = nullptr);
    ~AiConsole() override;

    // Starts a session in a new tab. Custom: `customCommand` is the command
    // line (empty: ask). False with `error` when it cannot start.
    bool startSession(assist::AiClient client, const QString& customCommand = {}, QString* error = nullptr);
    void startDefault();          // the default client, or the first installed one
    // Pastes the selection line into the current session (starting one first)
    // and gives the terminal the keyboard.
    void askAboutSelection();
    void restartCurrent();        // a fresh start with regenerated context
    void stopCurrent();
    void stopAll();
    void refreshState();          // the assistant switch, installed clients, buttons

    static assist::AiMode mode(assist::AiClient client);  // remembered per client
    static void setMode(assist::AiClient client, assist::AiMode mode);
    static assist::AiClient defaultClient();
    static void setDefaultClient(assist::AiClient client);
    // Full path of the installed client, or empty.
    static QString programFor(assist::AiClient client);
    static QIcon consoleIcon();   // drawn in code: a terminal window with a spark

    // For the self-test.
    int sessionCount() const;
    TerminalView* currentTerminal() const;
    QString currentWorkspace() const;
    bool pendingPaste() const { return !pendingText_.isEmpty(); }

private:
    struct Session {
        assist::AiClient client = assist::AiClient::Claude;
        assist::AiMode mode = assist::AiMode::Skill;
        QString customCommand;
        QString dir;
        TerminalView* view = nullptr;
        bool ended = false;
    };
    Session* current();
    Session* sessionOf(QWidget* page);
    bool launch(Session& s, QWidget* page, QString* error);
    void closeTab(int index);
    void fillNewMenu();
    void updateButtons();
    void applyFontSize();
    void pasteWhenReady();
    void showError(const QString& text);

    AiConsoleHost host_;
    QTabWidget* tabs_ = nullptr;
    QStackedWidget* stack_ = nullptr;   // the start page or the tabs
    QWidget* startPage_ = nullptr;
    QWidget* startButtons_ = nullptr;
    QWidget* banner_ = nullptr;
    QLabel* bannerText_ = nullptr;
    QLabel* status_ = nullptr;
    QToolButton* newButton_ = nullptr;
    QMenu* newMenu_ = nullptr;
    QToolButton* askButton_ = nullptr;
    QToolButton* restartButton_ = nullptr;
    QToolButton* stopButton_ = nullptr;
    QToolButton* modeButton_ = nullptr;
    std::map<QWidget*, Session> sessions_;  // by tab page
    QString pendingText_;
    QString lastScreen_;
    int quietTicks_ = 0, waitTicks_ = 0;
    QTimer* pasteTimer_ = nullptr;
};

}  // namespace modeler::app
