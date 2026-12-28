// The AI console: what a coding assistant started from the Niveleer window
// gets so that it knows the program from its first message. For one session
// this makes a small workspace folder (instructions, the niveleer-modeling
// skill, MCP settings in the form each client reads) and the command line
// that starts the client there. No Qt: the window and the tests use it alike.
//
// Niveleer never ships the clients and never reads their sign-in data; the
// user installs and signs in to them. The files written here contain no
// secrets: the live endpoint goes to the client through its environment.
// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace modeler::assist {

enum class AiClient { Claude, Codex, OpenCode, Custom };

// What the client learns about Niveleer: the skill (it drives niveleer-cli
// through its shell; fewer tokens), the MCP server (tools it calls directly),
// or both.
enum class AiMode { Skill = 1, Mcp = 2, Both = 3 };

inline bool usesSkill(AiMode m) { return (static_cast<int>(m) & 1) != 0; }
inline bool usesMcp(AiMode m) { return (static_cast<int>(m) & 2) != 0; }

const char* clientKey(AiClient c);          // "claude", "codex", "opencode", "custom"
const char* clientDisplayName(AiClient c);  // "Claude Code", "Codex", "opencode", "Custom command"
const char* clientProgramName(AiClient c);  // executable to look for on PATH ("" for custom)
// Official installation page, opened when the client is not installed.
const char* clientInstallUrl(AiClient c);
AiClient clientFromKey(const std::string& key);  // unknown: Claude
const char* modeKey(AiMode m);                   // "skill", "mcp", "both"
AiMode modeFromKey(const std::string& key);      // unknown: Skill

struct ClientSessionSpec {
    AiClient client = AiClient::Claude;
    AiMode mode = AiMode::Skill;
    std::string program;        // the client's executable as found on PATH (custom: the command's program)
    std::vector<std::string> customArgs;  // custom command: its arguments
    std::string cliPath;        // niveleer-cli, absolute
    std::string workspaceDir;   // the session folder, absolute
    std::string documentName;   // "Bracket" or "Untitled"
    std::string documentPath;   // the open file; empty when not saved yet
    std::string liveEndpoint;   // NIVELEER_LIVE for the session: this window
    // opencode settings layout: 2 = "mcp": {"servers": {...}} (current),
    // 1 = "mcp": {"<name>": {...}} (older releases). See opencodeSchemaFor().
    int opencodeSchema = 2;
};

struct ClientFile {
    std::string path;     // relative to the workspace folder, '/' separators
    std::string content;  // UTF-8
};

struct ClientLaunch {
    std::string program;
    std::vector<std::string> args;
    std::vector<std::pair<std::string, std::string>> env;  // added to the user's environment
    std::vector<ClientFile> files;                           // to write into the workspace first
};

// Files and command line for one session. Pure: writes nothing.
ClientLaunch prepareClientSession(const ClientSessionSpec& spec);

// The instructions file (CLAUDE.md / AGENTS.md): what Niveleer is, that "live"
// is this window, the open design, units, undo, safety rules.
std::string sessionInstructions(const ClientSessionSpec& spec);

// Writes the files under `dir` (creating folders). Throws std::runtime_error.
void writeClientFiles(const std::string& dir, const std::vector<ClientFile>& files);

// Where session folders live: %LOCALAPPDATA%/Niveleer/ai-sessions on Windows,
// $XDG_STATE_HOME/niveleer/ai-sessions (~/.local/state/...) elsewhere.
std::string sessionsRoot();
// "<root>/<stem>-<n>" with the smallest n >= 1 for which `taken(path)` is
// false; the stem is made safe for a folder name ("design" when empty).
std::string sessionFolder(const std::string& root, const std::string& documentStem,
                          const std::vector<std::string>& taken);

// "opencode --version" output -> settings layout (2 for 1.19 and later and
// for output that cannot be read; 1 for older releases).
int opencodeSchemaFor(const std::string& versionOutput);

// Value quoting for the clients' settings formats.
std::string jsonString(const std::string& s);  // "..." with JSON escapes
std::string tomlString(const std::string& s);  // '...' literal, or "..." basic when needed

// One picked item as the user sees it in the window.
struct SelectionItem {
    std::string ref;     // "f3.b1|f3:zmax" or "f3.b1": what @selection and the tools take
    std::string kind;    // "face", "edge", "body", "profile", ...
    std::string detail;  // "plane, +Z, area 1200 mm²"
};
// "Selection: f3.b1|f3:zmax face (plane, +Z, area 1200 mm²); ..." followed by
// a space, ready for the user to finish the question. Empty for no items.
std::string selectionPrompt(const std::vector<SelectionItem>& items, std::size_t maxItems = 12);

}  // namespace modeler::assist
