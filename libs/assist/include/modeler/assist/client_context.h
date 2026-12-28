// What a coding assistant started from the Niveleer window gets so that it
// knows the program from its first message. For one chat this makes a small
// workspace folder (instructions with the modelling guide, settings that ask
// before anything risky) and the command line that starts the client there
// with Niveleer's tools for THIS window. No Qt: the window and the tests use
// it alike. The conversation itself is in chat.h.
//
// Niveleer never ships the clients and never reads their sign-in data; the
// user installs and signs in to them. The files written here hold no secrets.
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace modeler::assist {

enum class AiClient { Claude, OpenCode, Codex };

const char* clientKey(AiClient c);          // "claude", "opencode", "codex"
const char* clientDisplayName(AiClient c);  // "Claude Code", "opencode", "Codex"
const char* clientProgramName(AiClient c);  // executable to look for on PATH
// Official installation page, opened when the client is not installed.
const char* clientInstallUrl(AiClient c);
// Arguments that sign in to the client, run in a terminal of the system.
std::vector<std::string> clientLoginArgs(AiClient c);
AiClient clientFromKey(const std::string& key);  // unknown: Claude

struct ClientSessionSpec {
    AiClient client = AiClient::Claude;
    std::string program;        // the client's executable as found on PATH
    std::string cliPath;        // niveleer-cli, absolute
    std::string workspaceDir;   // the session folder, absolute
    std::string documentName;   // "Bracket" or "Untitled"
    std::string documentPath;   // the open file; empty when not saved yet
    std::string liveEndpoint;   // NIVELEER_LIVE for the session: this window
    std::string model;          // empty: the client's own choice
    std::string resumeId;       // an earlier session of the same folder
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

// Files and command line for one chat. Pure: writes nothing. No argument ever
// switches the client's questions off.
ClientLaunch prepareClientSession(const ClientSessionSpec& spec);

// The instructions file (CLAUDE.md / AGENTS.md): what Niveleer is, that the
// tools work on this window, the open design, units, undo, safety rules and
// the modelling guide.
std::string sessionInstructions(const ClientSessionSpec& spec);

// Writes the files under `dir` (creating folders). Throws std::runtime_error.
void writeClientFiles(const std::string& dir, const std::vector<ClientFile>& files);

// Where session folders live: %LOCALAPPDATA%/Niveleer/ai-sessions on Windows,
// $XDG_STATE_HOME/niveleer/ai-sessions (~/.local/state/...) elsewhere.
std::string sessionsRoot();
// Makes the folder "<root>/<stem>-<n>" with the smallest n that is free; the
// stem is made safe for a folder name ("design" when empty). Throws.
std::string makeSessionFolder(const std::string& root, const std::string& documentStem);

// The file with the messages of a chat, in its session folder.
constexpr const char* kChatFile = "chat.json";
// Removes session folders that were never used for a day or not used for
// kKeepSessionDays. Only folders that Niveleer made (its instructions file is
// there) and that hold nothing but Niveleer's own files: a folder with a file
// from the assistant or the user always stays. Returns how many went.
constexpr int kKeepSessionDays = 60;
int cleanSessions(const std::string& root, std::int64_t nowUnixSeconds);

// A TOML string: '...' literal, or "..." basic when needed.
std::string tomlString(const std::string& s);

// One picked item as the user sees it in the window.
struct SelectionItem {
    std::string ref;     // "f3.b1|f3:zmax" or "f3.b1": what @selection and the tools take
    std::string kind;    // "face", "edge", "body", "profile", ...
    std::string detail;  // "plane, +Z, area 1200 mm²"
};
// "Selection: f3.b1|f3:zmax face (plane, +Z, area 1200 mm²); ... ": the line
// that goes to the assistant before the user's own words. Empty for no items.
std::string selectionPrompt(const std::vector<SelectionItem>& items, std::size_t maxItems = 12);

}  // namespace modeler::assist
