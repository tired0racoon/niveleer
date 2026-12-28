// The chat with a coding assistant, without its window: one interface over
// the protocols the clients speak on stdin and stdout, one JSON message per
// line. The window runs the process, feeds its lines in and writes the lines
// that come out; no Qt here, so the tests replay recorded sessions.
//
//   Claude Code  claude -p --input-format stream-json ...   stream-json with control messages
//   opencode     opencode acp                               Agent Client Protocol (JSON-RPC)
//   Codex        codex app-server                           JSON-RPC. UNTESTED: written from the
//                                                           protocol's description, never run
//                                                           against the real program.
//
// Permissions: Niveleer's own tools and files inside the session folder are
// allowed at once; everything else that a client asks about goes to the user.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/assist/assist.h"
#include "modeler/assist/client_context.h"

#include <memory>
#include <set>
#include <string>
#include <vector>

namespace modeler::assist {

struct ChatImage {
    std::string mime = "image/png";
    std::string bytes;
};

struct ChatModel {
    std::string id, name, description;
};

// What an assistant does or wants to do, in the same terms for all clients.
struct ChatTool {
    enum class Kind { Niveleer, Command, Read, Write, Search, Web, Other };
    enum class Status { Running, Done, Failed };
    std::string id;
    std::string name;                // Niveleer: "apply"; others: the client's name for it
    Kind kind = Kind::Other;
    Status status = Status::Running;
    std::string target;              // the command line, file, address or search text
    std::vector<std::string> paths;  // every file it names
    Json input = Json::object();
    std::string error;               // Failed: why
};

enum class ChatProblem { None, NotInstalled, NotLoggedIn, Limit, Offline, Stopped, Other };

struct ChatEvent {
    enum class Type {
        Ready,       // text: the session id to resume later
        Models,      // models; text: the current one's id ("" unknown)
        Text,        // id: the block, text: more of it
        Thinking,    // the assistant is thinking; text: more of it, may be empty
        Tool,        // tool: new, or a new state of the one with the same id
        Permission,  // id: for answer(), tool: what it wants to do
        Withdrawn,   // id: that question no longer needs an answer
        TurnEnd,     // problem: None, or Stopped by the user
        Error,       // problem, text; a TurnEnd follows when a turn was running
    };
    Type type;
    std::string id, text;
    ChatTool tool;
    std::vector<ChatModel> models;
    ChatProblem problem = ChatProblem::None;
    long long resetsAt = 0;          // Limit: Unix time when it ends, 0 unknown
};

struct ChatOptions {
    std::string sessionDir;  // the client's working folder, absolute
    std::string cliPath;     // niveleer-cli, which is the MCP server too
    std::string liveEndpoint;
    std::string model;       // empty: the client's own choice
    std::string resumeId;    // an earlier session
};

class ChatProtocol {
public:
    explicit ChatProtocol(ChatOptions options) : options_(std::move(options)) {}
    virtual ~ChatProtocol() = default;

    virtual void start() = 0;  // the process runs: the first messages
    // One line of the client's output. Lines that are not messages are ignored.
    std::vector<ChatEvent> feed(const std::string& line);
    // Kept until the client is ready when it is still starting.
    void send(const std::string& text, const std::vector<ChatImage>& images);
    // Stops the turn. The events are those that need no word from the client.
    std::vector<ChatEvent> interrupt();
    virtual void setModel(const std::string& id) = 0;
    // `forChat`: the same request is allowed for the rest of this chat.
    void answer(const std::string& permissionId, bool allow, bool forChat = false);
    // Lines for the client's input, without the line end.
    std::vector<std::string> takeOutput();
    bool busy() const { return busy_; }  // a turn is running

protected:
    virtual void handle(const Json& message) = 0;
    virtual void stop() = 0;  // the running turn
    virtual void prompt(const std::string& text, const std::vector<ChatImage>& images) = 0;
    virtual void reply(const std::string& permissionId, bool allow) = 0;

    void write(const Json& message);
    void emitEvent(ChatEvent e) { events_.push_back(std::move(e)); }
    void ready(const std::string& sessionId);  // sends what waits
    void ask(const std::string& permissionId, const ChatTool& tool);
    void endTurn(ChatProblem problem = ChatProblem::None);
    void problem(ChatProblem kind, const std::string& text, long long resetsAt = 0);

    ChatOptions options_;
    bool ready_ = false, busy_ = false;

private:
    struct Prompt {
        std::string text;
        std::vector<ChatImage> images;
    };
    std::vector<Prompt> waiting_;
    std::vector<std::string> out_;
    std::vector<ChatEvent> events_;
    std::vector<std::pair<std::string, std::string>> asked_;  // permission id, its key
    std::set<std::string> allowed_;
};

std::unique_ptr<ChatProtocol> makeChatProtocol(AiClient client, ChatOptions options);

// True when the request needs no question: a tool of Niveleer that names no
// file outside the session folder, or a file inside it that is not one of the
// client's settings.
bool allowedAtOnce(const ChatTool& tool, const std::string& sessionDir);
// Two requests with the same key are the same request.
std::string permissionKey(const ChatTool& tool);
// `path` (absolute, or relative to `dir`) is inside `dir`, with links followed.
bool insideFolder(const std::string& path, const std::string& dir);
// A tool of the niveleer MCP server under its own name ("apply").
bool isNiveleerTool(const std::string& name);

// What went wrong, from the client's own words.
ChatProblem problemOf(const std::string& message);

// A message cut into prose and code blocks, so that code gets its own frame.
// An unfinished block at the end (while streaming) counts as code.
struct MarkdownPart {
    bool code = false;
    std::string language;
    std::string text;
};
std::vector<MarkdownPart> splitMarkdown(const std::string& text);
// "f3", "f3.b1", "f3.b1|f3:zmax": something in the model, not an ordinary word.
bool isModelReference(const std::string& text);
// The ids of `opencode models --verbose` that take no pictures. opencode sends
// such a model an error text in place of the picture, and the model guesses.
std::set<std::string> modelsWithoutPictures(const std::string& verboseList);

}  // namespace modeler::assist
