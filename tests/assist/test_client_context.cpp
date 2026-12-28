// What a client gets when a chat starts: files and command lines, quoting of
// Windows paths, session folders and their cleaning, the selection line.
// SPDX-License-Identifier: MIT
#include "modeler/assist/client_context.h"
#include "modeler/assist/live.h"

#include <nlohmann/json.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace modeler::assist;
using nlohmann::json;

namespace {

const std::string kCli = R"(C:\Program Files\Niveleer "beta"\niveleer-cli.exe)";
const std::string kPipe = R"(\\.\pipe\niveleer-live-me-42)";

ClientSessionSpec spec(AiClient c) {
    ClientSessionSpec s;
    s.client = c;
    s.cliPath = kCli;
    s.workspaceDir = R"(C:\Users\Me\AppData\Local\Niveleer\ai-sessions\bracket-1)";
    s.documentName = "Bracket";
    s.documentPath = R"(D:\My Designs\bracket.mdl)";
    s.liveEndpoint = kPipe;
    return s;
}

const ClientFile* file(const ClientLaunch& l, const std::string& path) {
    for (const auto& f : l.files)
        if (f.path == path) return &f;
    return nullptr;
}

std::string env(const ClientLaunch& l, const std::string& key) {
    for (const auto& [k, v] : l.env)
        if (k == key) return v;
    return {};
}

// A tiny TOML value reader for what tomlString writes: '...' or "..." with escapes.
std::string readToml(const std::string& v) {
    REQUIRE(v.size() >= 2);
    if (v.front() == '\'') {
        REQUIRE(v.back() == '\'');
        return v.substr(1, v.size() - 2);
    }
    REQUIRE(v.front() == '"');
    REQUIRE(v.back() == '"');
    std::string out;
    for (std::size_t i = 1; i + 1 < v.size(); ++i) {
        if (v[i] != '\\') {
            out += v[i];
            continue;
        }
        const char e = v[++i];
        if (e == 'n') out += '\n';
        else if (e == 't') out += '\t';
        else if (e == 'r') out += '\r';
        else if (e == 'u') {
            out += static_cast<char>(std::stoi(v.substr(i + 1, 4), nullptr, 16));
            i += 4;
        } else out += e;
    }
    return out;
}

}  // namespace

TEST_CASE("tomlString keeps Windows paths intact") {
    for (const std::string& s : {kCli, kPipe, std::string("a'b\\c\"d\te\n"), std::string("plain"),
                                 std::string("C:\\Users\\\xD0\x90\xD0\xBD\xD1\x8F\\x")})
        CHECK(readToml(tomlString(s)) == s);
    CHECK(tomlString(kPipe) == "'" + kPipe + "'");  // literal: no escapes needed
    CHECK(tomlString("it's") == R"("it's")");        // a quote forces a basic string
    CHECK(tomlString(R"(a\b'c)") == R"("a\\b'c")");
}

TEST_CASE("Claude Code session: instructions, only our server, questions to the window") {
    auto s = spec(AiClient::Claude);
    s.model = "small";
    s.resumeId = "abc";
    const auto l = prepareClientSession(s);
    CHECK(l.program == "claude");
    CHECK(env(l, "NIVELEER_LIVE") == kPipe);
    REQUIRE(file(l, "CLAUDE.md"));
    const std::string md = file(l, "CLAUDE.md")->content;
    for (const char* part : {"# Niveleer session", "Bracket", R"(D:\My Designs\bracket.mdl)", "THIS window", "AI: ", "Never delete",
                             "# Building models in Niveleer"})
        CHECK(md.find(part) != std::string::npos);
    REQUIRE(file(l, "mcp.json"));
    const auto mcp = json::parse(file(l, "mcp.json")->content)["mcpServers"]["niveleer"];
    CHECK(mcp["command"] == kCli);
    CHECK(mcp["args"] == json::array({"mcp"}));
    CHECK(mcp["env"]["NIVELEER_LIVE"] == kPipe);
    CHECK(file(l, ".claude/settings.local.json") == nullptr);  // nothing is approved beforehand
    auto after = [&](const std::string& flag) {
        const auto it = std::find(l.args.begin(), l.args.end(), flag);
        REQUIRE(it != l.args.end());
        return *(it + 1);
    };
    CHECK(after("--permission-prompt-tool") == "stdio");
    CHECK(after("--setting-sources") == "project");
    CHECK(after("--model") == "small");
    CHECK(after("--resume") == "abc");
    CHECK(after("--mcp-config").find("bracket-1/mcp.json") != std::string::npos);
    s.model = "default";
    s.documentPath.clear();
    s.resumeId.clear();
    const auto plain = prepareClientSession(s);
    CHECK(std::find(plain.args.begin(), plain.args.end(), "--model") == plain.args.end());
    CHECK(std::find(plain.args.begin(), plain.args.end(), "--resume") == plain.args.end());
    CHECK(file(plain, "CLAUDE.md")->content.find("not saved yet") != std::string::npos);
}

TEST_CASE("No client is started with its questions switched off") {
    for (AiClient c : {AiClient::Claude, AiClient::OpenCode, AiClient::Codex}) {
        const auto l = prepareClientSession(spec(c));
        for (const auto& a : l.args)
            for (const char* bad : {"skip-permissions", "bypass", "yolo", "never", "full-access"}) CHECK(a.find(bad) == std::string::npos);
        CHECK(clientFromKey(clientKey(c)) == c);
        CHECK(std::string(clientInstallUrl(c)).rfind("https://", 0) == 0);
        CHECK(!clientLoginArgs(c).empty());
    }
}

TEST_CASE("opencode session: the window is asked about everything that changes something") {
    const auto l = prepareClientSession(spec(AiClient::OpenCode));
    CHECK(l.args == std::vector<std::string>{"acp"});
    CHECK(file(l, "AGENTS.md") != nullptr);
    REQUIRE(file(l, "opencode.json"));
    const auto p = json::parse(file(l, "opencode.json")->content)["permission"];
    for (const char* t : {"*", "bash", "edit", "webfetch", "external_directory", "niveleer_*"}) CHECK(p[t] == "ask");
}

TEST_CASE("Codex session: AGENTS.md and -c settings in TOML") {
    auto l = prepareClientSession(spec(AiClient::Codex));
    CHECK(l.program == "codex");
    CHECK(file(l, "AGENTS.md") != nullptr);
    REQUIRE(l.args.size() == 7);
    REQUIRE(l.args[1].rfind("mcp_servers.niveleer.command=", 0) == 0);
    CHECK(readToml(l.args[1].substr(l.args[1].find('=') + 1)) == kCli);
    CHECK(l.args[3] == "mcp_servers.niveleer.args=['mcp']");
    CHECK(l.args[5] == "mcp_servers.niveleer.env={NIVELEER_LIVE='" + kPipe + "'}");
    CHECK(l.args[6] == "app-server");
    // No double quotes in the arguments unless the value needs them (.cmd wrappers).
    auto s = spec(AiClient::Codex);
    s.cliPath = R"(C:\Tools\niveleer-cli.exe)";
    for (const auto& a : prepareClientSession(s).args) CHECK(a.find('"') == std::string::npos);
}

TEST_CASE("Session folders: names, written files, cleaning") {
    namespace fs = std::filesystem;
    const std::string root = (fs::temp_directory_path() /
                              ("niveleer ai sessions " + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
                                 .generic_string();
    const std::string a = makeSessionFolder(root, "My bracket (v2)");
    CHECK(a == root + "/My-bracket-v2-1");
    CHECK(makeSessionFolder(root, "My bracket (v2)") == root + "/My-bracket-v2-2");
    CHECK(makeSessionFolder(root, "") == root + "/design-1");
    CHECK(makeSessionFolder(root, "\xD0\x9A\xD1\x80\xD1\x8B\xD1\x88\xD0\xBA\xD0\xB0") ==
          root + "/\xD0\x9A\xD1\x80\xD1\x8B\xD1\x88\xD0\xBA\xD0\xB0-1");
    CHECK(!sessionsRoot().empty());

    const auto l = prepareClientSession(spec(AiClient::Claude));
    writeClientFiles(a, l.files);
    for (const auto& f : l.files) {
        std::ifstream in(fs::path(a) / f.path, std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        CHECK(ss.str() == f.content);
    }

    auto touch = [](const std::string& path) { std::ofstream(path) << "x"; };
    const std::string chat = makeSessionFolder(root, "chat"), work = makeSessionFolder(root, "work"), other = root + "/other";
    writeClientFiles(chat, l.files);
    touch(chat + "/" + kChatFile);
    writeClientFiles(work, l.files);
    touch(work + "/house.mdl");  // the assistant's or the user's work
    fs::create_directories(other);
    touch(other + "/CLAUDE.md");  // not ours
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    const std::int64_t day = 24 * 3600;
    CHECK(cleanSessions(root, now) == 0);  // just made
    CHECK(cleanSessions(root, now + 2 * day) == 1);
    CHECK(!fs::exists(a));      // never used
    CHECK(fs::exists(chat));
    CHECK(cleanSessions(root, now + (kKeepSessionDays + 1) * day) == 1);
    CHECK(!fs::exists(chat));
    CHECK(fs::exists(work + "/house.mdl"));
    CHECK(fs::exists(other + "/CLAUDE.md"));
    CHECK(cleanSessions(root + "/missing", now) == 0);
    fs::remove_all(root);
}

TEST_CASE("The per-window live endpoint differs from the shared one") {
    const std::string user = userLiveEndpoint(), window = windowLiveEndpoint();
    CHECK(window != user);
    CHECK(window.find("niveleer-live-") != std::string::npos);
}

TEST_CASE("The selection line lists references for the user to finish the question") {
    CHECK(selectionPrompt({}).empty());
    const std::string s = selectionPrompt({{"f3.b1|f3:zmax", "face", "plane, +Z, area 1200 mm\xC2\xB2"}, {"f3.b1", "body", ""}});
    CHECK(s == "Selection: f3.b1|f3:zmax face (plane, +Z, area 1200 mm\xC2\xB2); f3.b1 body. ");
    std::vector<SelectionItem> many(15, SelectionItem{"f1.b1|f1:e1", "edge", ""});
    const std::string m = selectionPrompt(many, 12);
    CHECK(m.find("and 3 more") != std::string::npos);
}
