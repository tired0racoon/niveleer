// The chat with an AI assistant beside the 3D view. It runs the user's own
// Claude Code, opencode or Codex (ai_client.h) in a folder that teaches it
// Niveleer and gives it the tools of THIS window. Messages are native
// widgets: formatted text, pictures, a card with an Undo button for every
// edit of the model, a question for everything that leaves the model.
//
// Each chat lives in its session folder (chat.json and chat-images/), so an
// earlier one can be opened and continued.
// SPDX-License-Identifier: MIT
#pragma once

#include "ai_client.h"

#include <QHash>
#include <QImage>
#include <QPlainTextEdit>
#include <QPointer>
#include <QWidget>

#include <functional>

class QFrame;
class QLabel;
class QMenu;
class QPushButton;
class QScrollArea;
class QToolButton;
class QVBoxLayout;

namespace modeler::app {

class ChatAnswer;
class ToolLine;
class ThoughtLine;
class ChangeCard;

// What the chat needs from the window.
struct AiChatHost {
    std::function<bool()> assistantEnabled;     // the AI Assistant switch
    std::function<void()> enableAssistant;
    std::function<QString()> liveEndpoint;      // this window, for the client's tools
    std::function<QString()> cliPath;           // niveleer-cli
    std::function<QString()> sessionsRoot;
    std::function<QString()> documentName;      // "Bracket"
    std::function<QString()> documentPath;      // empty: not saved
    std::function<bool()> hasBodies;
    std::function<QString()> selectionPrompt;   // "Selection: ..." for the assistant, or empty
    std::function<QString()> selectionLabel;    // "Face of Bracket" for the user
    std::function<QString()> selectionKind;     // "face", "edge", "body", "other" or empty
    std::function<QImage()> viewPicture;
    std::function<bool(const QString&)> selectReference;
    // Undoes exactly that step; the answer says why it cannot, empty: done.
    std::function<QString(quint64)> undoStep;
    // Newer steps on top of it; -1 undone; -2 no longer known.
    std::function<int(quint64)> stepState;
    std::function<void()> openSettings;
    std::function<void(const QString&)> message;  // status bar
};

// An edit of the model made by the assistant.
struct AiChange {
    QString title;    // "Added: Fillet 3 mm"
    QString feature;  // its type, for the icon
    quint64 step = 0;
    QImage picture;
};

// The input: grows with its text, takes pictures, Enter sends.
class ChatInput : public QPlainTextEdit {
    Q_OBJECT
public:
    explicit ChatInput(QWidget* parent = nullptr);
    void insertFromMimeData(const QMimeData* d) override;  // public: the self-test pastes without the clipboard

signals:
    void submitted();
    void pictures(const QList<QImage>& images);
    void rejected(const QString& why);

protected:
    void keyPressEvent(QKeyEvent* e) override;
    bool canInsertFromMimeData(const QMimeData* d) const override;
    void resizeEvent(QResizeEvent* e) override;

private:
    void grow();
};

class AiChat : public QWidget {
    Q_OBJECT
public:
    explicit AiChat(AiChatHost host, QWidget* parent = nullptr);
    ~AiChat() override;

    void newChat();
    void ask();                           // about the selection: shows it and takes the keyboard
    void send();                          // what is in the input
    void attach(const QImage& image);
    void interrupt();
    void selectionChanged();
    void modelEdited(const AiChange& change);  // by a request of this chat
    void modelChanged();                  // anything: the Undo buttons follow
    void refreshState();                  // the switch, the installed clients, the empty page
    void shutdown();                      // the window closes
    void setClient(assist::AiClient client);  // starts a new chat when one is open
    void setDebug(bool on);
    bool openChat(const QString& folder);

    assist::AiClient client() const { return client_; }
    static QString model(assist::AiClient client);  // the remembered choice
    static void setModel(assist::AiClient client, const QString& id);

    // For the self-test.
    ChatInput* input() const { return input_; }
    bool busy() const { return busy_; }
    QString folder() const { return dir_; }
    QString transcript() const;  // "user: ...\nassistant: ...\n"

protected:
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;

private:
    struct Entry {
        QString role;       // "user", "assistant", "tool", "change", "note"
        QString text;
        QString extra;      // user: the selection chip; tool, change: the icon
        QStringList images; // file names in chat-images/
    };
    struct Prompt {
        QString text;
        std::vector<assist::ChatImage> images;
    };

    // The page
    QWidget* buildTop();
    QWidget* buildComposer();
    void add(QWidget* w);
    void clearMessages();
    void fillEmptyPage();
    void updateButtons();
    void updateClientButton();
    void updateChips();
    void scrollDown(bool always = false);
    void fillClientMenu();
    void fillHistoryMenu();

    // The conversation
    void onEvent(const assist::ChatEvent& e);
    void onEnded(const QString& why);
    bool ensureSession(QString* error);
    void deliver(const Prompt& p);
    void retry();
    void endBlocks();
    void setBusy(bool on);
    void showTool(const assist::ChatTool& tool);
    void showQuestion(const QString& id, const assist::ChatTool& tool);
    void showProblem(assist::ChatProblem problem, const QString& text, qint64 resetsAt);
    void addUser(const QString& text, const QString& chip, const QList<QImage>& images);
    ChatAnswer* addAnswer();
    void onReference(const QString& ref);

    // The record
    void updateBlindNote();
    void loadBlindModels();
    void startOver();
    void save();
    QString storeImage(const QImage& image);
    QImage loadImage(const QString& name) const;

    AiChatHost host_;
    assist::AiClient client_;
    AiSession* session_;
    QString dir_, sessionId_, title_, startedDocument_, toldDocument_;
    QList<Entry> entries_;
    Prompt last_;
    bool busy_ = false, answered_ = false, resumed_ = false, chipOff_ = false, debug_ = false, sentPictures_ = false, startingOver_ = false;

    QToolButton *clientButton_, *historyButton_;
    QMenu *clientMenu_, *historyMenu_;
    QFrame* banner_;
    QScrollArea* scroll_;
    QWidget *page_, *empty_ = nullptr, *activity_;
    QVBoxLayout* list_;
    QPlainTextEdit* log_;
    QFrame* composer_;
    QWidget* chips_;
    QFrame* blindNote_;  // "this model does not see pictures"
    QStringList blind_;  // such models of the client
    ChatInput* input_;
    QToolButton* sendButton_;
    QList<QImage> attached_;
    bool atEnd_ = true;

    // Of the running turn
    ChatAnswer* answer_ = nullptr;
    QString answerId_;
    int answerEntry_ = -1;
    QPointer<ThoughtLine> thought_;
    QHash<QString, QPointer<ToolLine>> tools_;
    QHash<QString, QPointer<QWidget>> questions_;
    QList<QPointer<ChangeCard>> changes_;
    QPointer<QWidget> problem_;
};

}  // namespace modeler::app
