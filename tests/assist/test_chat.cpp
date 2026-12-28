// The chat protocols on recorded sessions (transcripts/*.jsonl: the client's
// side only, with names, paths and identifiers replaced), the permission
// policy, errors and the cutting of messages.
// SPDX-License-Identifier: MIT
#include "modeler/assist/chat.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>

using namespace modeler::assist;
using Type = ChatEvent::Type;
using Kind = ChatTool::Kind;

namespace {

struct Player {
    std::unique_ptr<ChatProtocol> chat;
    std::vector<ChatEvent> events;
    std::vector<Json> sent;
    std::function<void(const ChatEvent&)> on = [](const ChatEvent&) {};

    void collect() {
        for (const auto& l : chat->takeOutput()) sent.push_back(Json::parse(l));
    }
    void play(const std::string& name) {
        std::ifstream in(std::filesystem::path(TRANSCRIPTS_DIR) / name, std::ios::binary);
        REQUIRE(in);
        for (std::string line; std::getline(in, line);) {
            for (auto& e : chat->feed(line)) {
                events.push_back(e);
                on(e);
            }
            collect();
        }
    }
    int count(Type t) const {
        return static_cast<int>(std::count_if(events.begin(), events.end(), [&](const auto& e) { return e.type == t; }));
    }
    const ChatEvent* find(Type t, int n = 0) const {
        for (const auto& e : events)
            if (e.type == t && n-- == 0) return &e;
        return nullptr;
    }
    std::string text() const {
        std::string s;
        for (const auto& e : events)
            if (e.type == Type::Text) s += e.text;
        return s;
    }
    int sentWith(const std::string& needle) const {
        return static_cast<int>(std::count_if(sent.begin(), sent.end(), [&](const Json& j) { return j.dump().find(needle) != std::string::npos; }));
    }
};

Player start(AiClient c, const std::string& firstMessage, const std::string& model = {}) {
    Player p;
    ChatOptions o;
    o.sessionDir = "C:/work/sess";
    o.cliPath = "C:/Niveleer/niveleer-cli.exe";
    o.liveEndpoint = "pipe";
    o.model = model;
    p.chat = makeChatProtocol(c, o);
    p.chat->start();
    p.chat->send(firstMessage, {ChatImage{"image/png", "abc"}});
    p.collect();
    return p;
}

}  // namespace

TEST_CASE("Claude Code: a denied command") {
    Player p = start(AiClient::Claude, "hello");
    CHECK(p.sent.size() == 1);  // the message waits for the client
    p.on = [&](const ChatEvent& e) {
        if (e.type == Type::Permission) p.chat->answer(e.id, false);
    };
    p.play("claude-denied-command.jsonl");
    REQUIRE(p.count(Type::Permission) == 1);
    const ChatTool& t = p.find(Type::Permission)->tool;
    CHECK(t.kind == Kind::Command);
    CHECK(t.target == "echo hi > ../x.txt");
    CHECK(p.sentWith("\"behavior\":\"deny\"") == 1);
    CHECK(p.sentWith("\"data\":\"YWJj\"") == 1);  // the picture
    REQUIRE(p.find(Type::Models));
    CHECK(p.find(Type::Models)->models.size() == 3);
    CHECK(p.text().rfind("The command was declined", 0) == 0);
    CHECK(p.text().find("The command was declined", 5) == std::string::npos);  // the whole message does not repeat the stream
    CHECK(p.count(Type::TurnEnd) == 1);
    CHECK(p.count(Type::Error) == 0);
    CHECK(!p.chat->busy());
    CHECK(p.find(Type::Ready, 1)->text == "00000000-0000-0000-0000-000000000001");
}

TEST_CASE("Claude Code: Niveleer's tools need no question; stopping a turn") {
    Player p = start(AiClient::Claude, "status");
    int turns = 0;
    bool stopped = false;
    p.on = [&](const ChatEvent& e) {
        if (e.type == Type::TurnEnd && ++turns == 1) p.chat->send("count", {});
        if (e.type == Type::Text && turns == 1 && !stopped) stopped = true, p.chat->interrupt();
    };
    p.play("claude-tools-stop.jsonl");
    CHECK(p.count(Type::Permission) == 0);
    CHECK(p.sentWith("\"behavior\":\"allow\"") == 1);
    CHECK(p.sentWith("\"interrupt\"") == 1);
    REQUIRE(p.count(Type::TurnEnd) == 2);
    CHECK(p.find(Type::TurnEnd, 0)->problem == ChatProblem::None);
    CHECK(p.find(Type::TurnEnd, 1)->problem == ChatProblem::Stopped);
    CHECK(p.count(Type::Error) == 0);  // stopping is not an error
    const auto failed = std::find_if(p.events.begin(), p.events.end(), [](const auto& e) {
        return e.type == Type::Tool && e.tool.status == ChatTool::Status::Failed;
    });
    REQUIRE(failed != p.events.end());
    CHECK(failed->tool.kind == Kind::Niveleer);
    CHECK(failed->tool.name == "status");
    CHECK(failed->tool.error.find("part.mdl") != std::string::npos);
}

TEST_CASE("Claude Code: no login is an error, not an answer") {
    Player p = start(AiClient::Claude, "hi");
    p.play("claude-not-logged-in.jsonl");
    CHECK(p.text().empty());
    REQUIRE(p.count(Type::Error) == 1);
    CHECK(p.find(Type::Error)->problem == ChatProblem::NotLoggedIn);
    CHECK(p.count(Type::TurnEnd) == 1);
}

TEST_CASE("opencode: questions of both kinds") {
    Player p = start(AiClient::OpenCode, "status, then a command");
    p.on = [&](const ChatEvent& e) {
        if (e.type == Type::Permission) p.chat->answer(e.id, false);
    };
    p.play("opencode-denied.jsonl");
    REQUIRE(p.count(Type::Permission) == 1);  // the shell; niveleer_status is answered at once
    CHECK(p.find(Type::Permission)->tool.kind == Kind::Command);
    CHECK(p.find(Type::Permission)->tool.target == "echo hi > ../y.txt");
    CHECK(p.sentWith("\"optionId\":\"once\"") == 1);
    CHECK(p.sentWith("\"optionId\":\"reject\"") == 1);
    CHECK(p.sentWith("\"optionId\":\"always\"") == 0);
    CHECK(p.sentWith("NIVELEER_LIVE") == 1);
    CHECK(p.count(Type::Thinking) >= 1);
    CHECK(p.count(Type::TurnEnd) == 1);
    CHECK(p.find(Type::Ready)->text == "ses_1");
}

TEST_CASE("opencode: the chosen model, a file outside the folder, stop") {
    Player p = start(AiClient::OpenCode, "write", "opencode/nemotron-3.5-super-vl-free");
    int turns = 0;
    bool stopped = false;
    p.on = [&](const ChatEvent& e) {
        if (e.type == Type::Permission) p.chat->answer(e.id, false);
        if (e.type == Type::TurnEnd && ++turns == 1) p.chat->send("count", {});
        if (e.type == Type::Text && turns == 1 && !stopped) stopped = true, p.chat->interrupt();
    };
    p.play("opencode-write-stop.jsonl");
    CHECK(p.sentWith("session/set_config_option") == 1);
    REQUIRE(p.find(Type::Models));
    CHECK(p.find(Type::Models)->text == "opencode/big-pickle");
    REQUIRE(p.count(Type::Permission) == 1);
    const ChatTool& t = p.find(Type::Permission)->tool;
    CHECK(t.kind == Kind::Write);
    CHECK(t.target.find("y.txt") != std::string::npos);
    CHECK(p.sentWith("session/cancel") == 1);
    REQUIRE(p.count(Type::TurnEnd) == 2);
    CHECK(p.find(Type::TurnEnd, 1)->problem == ChatProblem::Stopped);
}

TEST_CASE("opencode: one answer covers the folder and the file of the same edit") {
    Player p = start(AiClient::OpenCode, "write");
    auto feed = [&](const char* line) {
        for (auto& e : p.chat->feed(line)) p.events.push_back(e);
        p.collect();
    };
    const std::string options = R"("options":[{"optionId":"once","kind":"allow_once"},{"optionId":"reject","kind":"reject_once"}])";
    feed(R"({"id":1,"result":{}})");
    feed(R"({"id":2,"result":{"sessionId":"s"}})");
    feed(R"({"method":"session/update","params":{"update":{"sessionUpdate":"tool_call","toolCallId":"c1","title":"write","kind":"edit","rawInput":{}}}})");
    feed((R"({"id":7,"method":"session/request_permission","params":{"toolCall":{"toolCallId":"c1","title":"C:/work","kind":"other","rawInput":{"filepath":"C:/work/y.txt","parentDir":"C:/work"}},)" + options + "}}").c_str());
    REQUIRE(p.count(Type::Permission) == 1);
    p.chat->answer(p.find(Type::Permission)->id, true);
    const std::string edit = R"({"id":%,"method":"session/request_permission","params":{"toolCall":{"toolCallId":"c1","title":"write","kind":"edit","locations":[{"path":"@"}],"rawInput":{"filePath":"@"}},)" + options + "}}";
    auto ask = [&](const std::string& id, const std::string& file) {
        std::string s = edit;
        s.replace(s.find('%'), 1, id);
        while (s.find('@') != std::string::npos) s.replace(s.find('@'), 1, file);
        feed(s.c_str());
    };
#if defined(_WIN32)  // the paths are absolute only there
    ask("8", "../y.txt");
    CHECK(p.count(Type::Permission) == 1);
#endif
    ask("9", "../z.txt");  // another file is another question
    CHECK(p.count(Type::Permission) >= 2);
}

TEST_CASE("Codex: a transcript written by hand") {
    Player p = start(AiClient::Codex, "hello");
    int turns = 0;
    p.on = [&](const ChatEvent& e) {
        if (e.type == Type::Permission) p.chat->answer(e.id, true);
        if (e.type == Type::TurnEnd && ++turns == 1) p.chat->send("again", {});
    };
    p.play("codex-by-hand.jsonl");
    CHECK(p.text() == "All good.");
    CHECK(p.find(Type::Models)->text == "m1");
    REQUIRE(p.count(Type::Permission) == 1);
    CHECK(p.find(Type::Permission)->tool.target == "git status");
    CHECK(p.sentWith("\"decision\":\"accept\"") == 1);
    REQUIRE(p.count(Type::Error) == 1);
    CHECK(p.find(Type::Error)->problem == ChatProblem::Limit);
    CHECK(p.count(Type::TurnEnd) == 2);
}

TEST_CASE("Allowed for this chat holds for the same request only; stopping before the client is ready") {
    Player p = start(AiClient::Claude, "x");
    auto ask = [&](const std::string& id, const std::string& command) {
        const Json j = {{"type", "control_request"}, {"request_id", id},
                        {"request", {{"subtype", "can_use_tool"}, {"tool_name", "Bash"}, {"tool_use_id", "t"}, {"input", {{"command", command}}}}}};
        for (auto& e : p.chat->feed(j.dump())) p.events.push_back(e);
        p.collect();
    };
    ask("a", "git status");
    p.chat->answer("a", true, true);
    ask("b", "git status");
    CHECK(p.count(Type::Permission) == 1);
    ask("c", "git status; del *");
    CHECK(p.count(Type::Permission) == 2);
    const auto events = p.chat->interrupt();
    REQUIRE(!events.empty());
    CHECK(events.back().type == Type::TurnEnd);
    CHECK(events.back().problem == ChatProblem::Stopped);
    CHECK(p.chat->feed("not json").empty());
    CHECK(p.chat->feed(R"({"type":"stream_event"})").empty());  // a shape we do not know
}

TEST_CASE("What needs no question") {
    const auto dir = std::filesystem::temp_directory_path() /
                     ("niveleer-chat-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(dir);
    const std::string root = dir.string();
    auto tool = [](Kind k, const std::string& name, Json input, std::vector<std::string> paths = {}) {
        ChatTool t;
        t.kind = k;
        t.name = name;
        t.input = std::move(input);
        t.paths = std::move(paths);
        return t;
    };
    CHECK(allowedAtOnce(tool(Kind::Niveleer, "inspect", Json::object()), root));
    CHECK(allowedAtOnce(tool(Kind::Niveleer, "apply", Json::parse(R"({"ops":[{"op":"add","type":"box"}]})")), root));
    CHECK(allowedAtOnce(tool(Kind::Niveleer, "export", {{"path", root + "/part.stl"}}), root));
    CHECK(allowedAtOnce(tool(Kind::Niveleer, "export", {{"path", "part.stl"}}), root));
    CHECK(!allowedAtOnce(tool(Kind::Niveleer, "export", {{"path", "../part.stl"}}), root));
    CHECK(!allowedAtOnce(tool(Kind::Niveleer, "apply", {{"document", root + "/../x.mdl"}}), root));
    CHECK(!allowedAtOnce(tool(Kind::Niveleer, "apply", Json::parse(R"({"ops":[{"op":"import","params":{"file":"/etc/x.step"}}]})")), root));
    CHECK(allowedAtOnce(tool(Kind::Write, "Write", {}, {root + "/ops.json"}), root));
    CHECK(!allowedAtOnce(tool(Kind::Write, "Write", {}, {root + "/ops.json", root + "/../x"}), root));
    CHECK(!allowedAtOnce(tool(Kind::Write, "Write", {}, {root + "/.claude/settings.json"}), root));
    CHECK(!allowedAtOnce(tool(Kind::Write, "Write", {}, {root + "/opencode.json"}), root));
    CHECK(!allowedAtOnce(tool(Kind::Write, "Write", {}, {root + "x/file"}), root));  // only the same beginning
    CHECK(!allowedAtOnce(tool(Kind::Write, "Write", {}), root));                     // no file named
    CHECK(!allowedAtOnce(tool(Kind::Command, "Bash", {{"command", "dir"}}), root));
    CHECK(!allowedAtOnce(tool(Kind::Web, "WebFetch", {{"url", "https://example.com"}}), root));
    CHECK(isNiveleerTool("apply"));
    CHECK(!isNiveleerTool("bash"));
    std::filesystem::remove_all(dir);
}

TEST_CASE("Errors in the clients' words") {
    CHECK(problemOf("Not logged in \xC2\xB7 Please run /login") == ChatProblem::NotLoggedIn);
    CHECK(problemOf("Invalid API key") == ChatProblem::NotLoggedIn);
    CHECK(problemOf("Claude usage limit reached") == ChatProblem::Limit);
    CHECK(problemOf("getaddrinfo ENOTFOUND api.example.com") == ChatProblem::Offline);
    CHECK(problemOf("Something else") == ChatProblem::Other);
}

TEST_CASE("Messages are cut into prose and code") {
    const auto p = splitMarkdown("Text\n\n```cpp\nint a;\n\nint b;\n```\nMore `x`\n~~~\nraw ``` here\n~~~");
    REQUIRE(p.size() == 4);
    CHECK(!p[0].code);
    CHECK(p[0].text == "Text");
    CHECK(p[1].code);
    CHECK(p[1].language == "cpp");
    CHECK(p[1].text == "int a;\n\nint b;");
    CHECK(p[2].text == "More `x`");
    CHECK(p[3].text == "raw ``` here");
    const auto open = splitMarkdown("A\n```\nhalf");
    REQUIRE(open.size() == 2);
    CHECK(open[1].code);
    CHECK(open[1].text == "half");
    CHECK(splitMarkdown("").empty());
    CHECK(splitMarkdown("1. a\n   ```\n   x\n     y\n   ```")[1].text == "x\n  y");
    CHECK(isModelReference("f3"));
    CHECK(isModelReference("f12.b1|f3:zmax"));
    CHECK(!isModelReference("f"));
    CHECK(!isModelReference("f3x"));
    CHECK(!isModelReference("fillet"));
    CHECK(!isModelReference("f3|"));
}

TEST_CASE("Models that take no pictures are known by their list") {
    const std::string list =
        "opencode/a\r\n{\r\n  \"capabilities\": {\r\n    \"input\": {\r\n      \"image\": false\r\n    }\r\n  }\r\n}\r\n"
        "opencode/b\n{\n  \"capabilities\": {\n    \"input\": {\n      \"image\": true\n    }\n  }\n}\n"
        "local/c\n{\n  \"name\": \"no word about pictures\"\n}\n"
        "x/d\n{\n  \"capabilities\": {\n    \"input\": {\n      \"image\": false\n    }\n  }\n}\n";
    CHECK(modelsWithoutPictures(list) == std::set<std::string>{"opencode/a", "x/d"});
    CHECK(modelsWithoutPictures("no such command").empty());
    CHECK(modelsWithoutPictures("a/b\n{\nbroken\n}\n").empty());
}
