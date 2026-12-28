// The AI console's session context: files and command lines for each client,
// quoting of Windows paths, opencode's two settings layouts, folder names and
// the selection line.
// SPDX-License-Identifier: MIT
#include "modeler/assist/client_context.h"
#include "modeler/assist/live.h"

#include <nlohmann/json.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace modeler::assist;
using nlohmann::json;

namespace {

const std::string kCli = R"(C:\Program Files\Niveleer "beta"\niveleer-cli.exe)";
const std::string kPipe = R"(\\.\pipe\niveleer-live-me-42)";

ClientSessionSpec spec(AiClient c, AiMode m) {
    ClientSessionSpec s;
    s.client = c;
    s.mode = m;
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

TEST_CASE("jsonString and tomlString keep Windows paths intact") {
    for (const std::string& s : {kCli, kPipe, std::string("a'b\\c\"d\te\n"), std::string("plain"),
                                 std::string("C:\\Users\\\xD0\x90\xD0\xBD\xD1\x8F\\x")}) {
        CHECK(json::parse(jsonString(s)).get<std::string>() == s);
        CHECK(readToml(tomlString(s)) == s);
    }
    CHECK(tomlString(kPipe) == "'" + kPipe + "'");               // literal: no escapes needed
    CHECK(tomlString("it's").front() == '"');                       // a quote forces a basic string
    CHECK(tomlString("it's") == R"("it's")");
    CHECK(tomlString(R"(a\b'c)") == R"("a\\b'c")");
}

TEST_CASE("Claude Code session: CLAUDE.md, skill, .mcp.json and the document folder") {
    const auto l = prepareClientSession(spec(AiClient::Claude, AiMode::Both));
    CHECK(l.program == "claude");
    REQUIRE(l.args.size() == 2);
    CHECK(l.args[0] == "--add-dir");
    CHECK(l.args[1] == "D:/My Designs");
    CHECK(env(l, "NIVELEER_LIVE") == kPipe);
    CHECK(env(l, "NIVELEER_CLI") == kCli);
    REQUIRE(file(l, "CLAUDE.md"));
    const std::string md = file(l, "CLAUDE.md")->content;
    CHECK(md.find("Bracket") != std::string::npos);
    CHECK(md.find(R"(D:\My Designs\bracket.mdl)") != std::string::npos);
    CHECK(md.find("THIS Niveleer window") != std::string::npos);
    CHECK(md.find("AI: ") != std::string::npos);
    CHECK(md.find("millimetres") != std::string::npos);
    CHECK(md.find("Never delete") != std::string::npos);
    REQUIRE(file(l, ".claude/skills/niveleer-modeling/SKILL.md"));
    CHECK(file(l, ".claude/skills/niveleer-modeling/SKILL.md")->content.find("name: niveleer-modeling") != std::string::npos);
    REQUIRE(file(l, ".mcp.json"));
    const auto mcp = json::parse(file(l, ".mcp.json")->content);
    CHECK(mcp["mcpServers"]["niveleer"]["command"] == kCli);
    CHECK(mcp["mcpServers"]["niveleer"]["args"] == json::array({"mcp"}));
    REQUIRE(file(l, ".claude/settings.local.json"));
    const auto settings = json::parse(file(l, ".claude/settings.local.json")->content);
    CHECK(settings["enabledMcpjsonServers"] == json::array({"niveleer"}));
    // No secrets and no endpoint in the files: the window's endpoint goes through the environment.
    for (const auto& f : l.files) CHECK(f.content.find("niveleer-live-me-42") == std::string::npos);
}

TEST_CASE("Claude Code session in skill mode has no MCP files; unsaved design adds no folder") {
    auto s = spec(AiClient::Claude, AiMode::Skill);
    s.documentPath.clear();
    const auto l = prepareClientSession(s);
    CHECK(l.args.empty());
    CHECK(file(l, ".mcp.json") == nullptr);
    CHECK(file(l, ".claude/settings.local.json") == nullptr);
    CHECK(file(l, ".claude/skills/niveleer-modeling/SKILL.md") != nullptr);
    CHECK(file(l, "CLAUDE.md")->content.find("not saved yet") != std::string::npos);
    CHECK(file(l, "CLAUDE.md")->content.find("MCP server") == std::string::npos);
}

TEST_CASE("Codex session: AGENTS.md, .agents skill and -c settings in TOML") {
    auto l = prepareClientSession(spec(AiClient::Codex, AiMode::Mcp));
    CHECK(l.program == "codex");
    CHECK(file(l, "AGENTS.md") != nullptr);
    CHECK(file(l, ".agents/skills/niveleer-modeling/SKILL.md") == nullptr);  // MCP only
    REQUIRE(l.args.size() == 6);
    CHECK(l.args[0] == "-c");
    const std::string cmd = l.args[1];
    REQUIRE(cmd.rfind("mcp_servers.niveleer.command=", 0) == 0);
    CHECK(readToml(cmd.substr(cmd.find('=') + 1)) == kCli);
    CHECK(l.args[3] == "mcp_servers.niveleer.args=['mcp']");
    CHECK(l.args[5] == "mcp_servers.niveleer.env={NIVELEER_LIVE='" + kPipe + "'}");
    // No double quotes in the arguments unless the value needs them (.cmd wrappers).
    auto s = spec(AiClient::Codex, AiMode::Both);
    s.cliPath = R"(C:\Tools\niveleer-cli.exe)";
    l = prepareClientSession(s);
    for (const auto& a : l.args) CHECK(a.find('"') == std::string::npos);
    CHECK(file(l, ".agents/skills/niveleer-modeling/SKILL.md") != nullptr);
    // Skill only: no settings at all.
    l = prepareClientSession(spec(AiClient::Codex, AiMode::Skill));
    CHECK(l.args.empty());
}

TEST_CASE("opencode session: both settings layouts") {
    auto s = spec(AiClient::OpenCode, AiMode::Both);
    s.opencodeSchema = 2;
    auto l = prepareClientSession(s);
    CHECK(l.program == "opencode");
    REQUIRE(l.args.size() == 1);
    CHECK(l.args[0] == s.workspaceDir);
    CHECK(file(l, "AGENTS.md") != nullptr);
    CHECK(file(l, ".opencode/skills/niveleer-modeling/SKILL.md") != nullptr);
    REQUIRE(file(l, "opencode.json"));
    auto j = json::parse(file(l, "opencode.json")->content);
    CHECK(j["mcp"]["servers"]["niveleer"]["type"] == "local");
    CHECK(j["mcp"]["servers"]["niveleer"]["command"] == json::array({kCli, "mcp"}));
    CHECK(!j["mcp"]["servers"]["niveleer"].contains("enabled"));  // not in the current layout

    s.opencodeSchema = 1;
    l = prepareClientSession(s);
    j = json::parse(file(l, "opencode.json")->content);
    CHECK(j["mcp"]["niveleer"]["command"] == json::array({kCli, "mcp"}));
    CHECK(j["mcp"]["niveleer"]["enabled"] == true);
    CHECK(!j["mcp"].contains("servers"));

    CHECK(opencodeSchemaFor("1.19.4\n") == 2);
    CHECK(opencodeSchemaFor("opencode 2.0.1") == 2);
    CHECK(opencodeSchemaFor("v1.18.9") == 1);
    CHECK(opencodeSchemaFor("0.15.31") == 1);
    CHECK(opencodeSchemaFor("") == 2);
    CHECK(opencodeSchemaFor("unknown") == 2);
}

TEST_CASE("Custom command session keeps its arguments and gets the generic files") {
    auto s = spec(AiClient::Custom, AiMode::Both);
    s.program = "cmd.exe";
    s.customArgs = {"/k", "echo hi"};
    const auto l = prepareClientSession(s);
    CHECK(l.program == "cmd.exe");
    CHECK(l.args == std::vector<std::string>{"/k", "echo hi"});
    CHECK(file(l, "AGENTS.md") != nullptr);
    CHECK(file(l, ".agents/skills/niveleer-modeling/SKILL.md") != nullptr);
    REQUIRE(file(l, "mcp.json"));
    CHECK(json::parse(file(l, "mcp.json")->content)["mcpServers"]["niveleer"]["command"] == kCli);
}

TEST_CASE("Session folders, written files and keys") {
    const std::string root = (std::filesystem::temp_directory_path() /
                              ("niveleer ai sessions " + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
                                 .generic_string();
    const std::string a = sessionFolder(root, "My bracket (v2)", {});
    CHECK(a == root + "/My-bracket-v2-1");
    CHECK(sessionFolder(root, "My bracket (v2)", {a}) == root + "/My-bracket-v2-2");
    CHECK(sessionFolder(root, "", {}) == root + "/design-1");
    CHECK(sessionFolder(root, "\xD0\x9A\xD1\x80\xD1\x8B\xD1\x88\xD0\xBA\xD0\xB0", {}) ==
          root + "/\xD0\x9A\xD1\x80\xD1\x8B\xD1\x88\xD0\xBA\xD0\xB0-1");
    CHECK(!sessionsRoot().empty());

    const auto l = prepareClientSession(spec(AiClient::Claude, AiMode::Both));
    writeClientFiles(a, l.files);
    for (const auto& f : l.files) {
        std::ifstream in(std::filesystem::path(a) / f.path, std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        CHECK(ss.str() == f.content);
    }
    std::filesystem::remove_all(root);

    for (AiClient c : {AiClient::Claude, AiClient::Codex, AiClient::OpenCode, AiClient::Custom})
        CHECK(clientFromKey(clientKey(c)) == c);
    for (AiMode m : {AiMode::Skill, AiMode::Mcp, AiMode::Both}) CHECK(modeFromKey(modeKey(m)) == m);
    CHECK(std::string(clientInstallUrl(AiClient::Claude)).rfind("https://", 0) == 0);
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
