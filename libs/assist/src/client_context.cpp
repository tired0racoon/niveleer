// Session folders and command lines for coding assistants started from the
// Niveleer window (the AI console). See client_context.h.
// SPDX-License-Identifier: MIT
#include "modeler/assist/client_context.h"

#include "modeler/assist/assist.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace modeler::assist {

namespace fs = std::filesystem;
using OJson = nlohmann::ordered_json;

namespace {

fs::path u8(const std::string& s) {
#if defined(__cpp_char8_t)
    return fs::path(std::u8string(s.begin(), s.end()));
#else
    return fs::u8path(s);
#endif
}

std::string utf8(const fs::path& p) {
    const auto s = p.generic_u8string();
    return std::string(s.begin(), s.end());
}

std::string envUtf8(const char* name) {
#if defined(_WIN32)
    std::wstring wname(name, name + std::strlen(name));
    wchar_t* v = nullptr;
    std::size_t len = 0;
    if (_wdupenv_s(&v, &len, wname.c_str()) != 0 || !v) return {};
    const std::wstring value(v);
    std::free(v);
    return value.empty() ? std::string() : utf8(fs::path(value));
#else
    const char* v = std::getenv(name);
    return v ? v : "";
#endif
}

const char* kServer = "niveleer";
const char* kSkillDir = "skills/niveleer-modeling/SKILL.md";

}  // namespace

const char* clientKey(AiClient c) {
    switch (c) {
        case AiClient::Claude: return "claude";
        case AiClient::Codex: return "codex";
        case AiClient::OpenCode: return "opencode";
        case AiClient::Custom: return "custom";
    }
    return "claude";
}

const char* clientDisplayName(AiClient c) {
    switch (c) {
        case AiClient::Claude: return "Claude Code";
        case AiClient::Codex: return "Codex";
        case AiClient::OpenCode: return "opencode";
        case AiClient::Custom: return "Custom command";
    }
    return "";
}

const char* clientProgramName(AiClient c) {
    switch (c) {
        case AiClient::Claude: return "claude";
        case AiClient::Codex: return "codex";
        case AiClient::OpenCode: return "opencode";
        case AiClient::Custom: return "";
    }
    return "";
}

const char* clientInstallUrl(AiClient c) {
    switch (c) {
        case AiClient::Claude: return "https://docs.anthropic.com/en/docs/claude-code/setup";
        case AiClient::Codex: return "https://developers.openai.com/codex/cli";
        case AiClient::OpenCode: return "https://opencode.ai/docs/";
        case AiClient::Custom: return "";
    }
    return "";
}

AiClient clientFromKey(const std::string& key) {
    for (AiClient c : {AiClient::Claude, AiClient::Codex, AiClient::OpenCode, AiClient::Custom})
        if (key == clientKey(c)) return c;
    return AiClient::Claude;
}

const char* modeKey(AiMode m) {
    switch (m) {
        case AiMode::Skill: return "skill";
        case AiMode::Mcp: return "mcp";
        case AiMode::Both: return "both";
    }
    return "skill";
}

AiMode modeFromKey(const std::string& key) {
    if (key == "mcp") return AiMode::Mcp;
    if (key == "both") return AiMode::Both;
    return AiMode::Skill;
}

// ----- Quoting -----

std::string jsonString(const std::string& s) {
    std::string out = "\"";
    for (unsigned char ch : s) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (ch < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", ch);
                    out += buf;
                } else {
                    out += static_cast<char>(ch);
                }
        }
    }
    return out + "\"";
}

std::string tomlString(const std::string& s) {
    // A literal string keeps Windows paths readable and has no double quotes,
    // which a .cmd wrapper on Windows could mangle. It cannot hold ' or
    // control characters; then a basic string with escapes.
    const bool literal = std::none_of(s.begin(), s.end(), [](unsigned char ch) { return ch == '\'' || ch < 0x20 || ch == 0x7f; });
    if (literal) return "'" + s + "'";
    std::string out = "\"";
    for (unsigned char ch : s) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (ch < 0x20 || ch == 0x7f) {
                    char buf[12];
                    std::snprintf(buf, sizeof buf, "\\u%04X", ch);
                    out += buf;
                } else {
                    out += static_cast<char>(ch);
                }
        }
    }
    return out + "\"";
}

// ----- Instructions -----

std::string sessionInstructions(const ClientSessionSpec& spec) {
    const std::string doc = spec.documentName.empty() ? std::string("Untitled") : spec.documentName;
    std::string s;
    s += "# Niveleer session\n\n";
    s += "You run in the AI console of Niveleer, an open-source parametric CAD program for 3D printing. "
         "The user sees this terminal next to the 3D view of their design and watches your changes there.\n\n";
    s += "## The open design\n\n";
    s += "- Name: " + doc + "\n";
    s += "- File: " + (spec.documentPath.empty() ? std::string("not saved yet") : spec.documentPath) + "\n";
    s += "- \"live\" (in niveleer-cli commands) and the niveleer MCP tools work on the design open in THIS Niveleer "
         "window: the environment variable NIVELEER_LIVE points at it. Do not edit the .mdl file on disk while it is "
         "open; work live.\n";
    s += "- Units: millimetres and degrees. Write units in values (\"12 mm\", \"30 deg\").\n";
    s += "- Every apply becomes one undo step named \"AI: <what changed>\" in the window; the user undoes it with "
         "Ctrl+Z. Make one logical change per apply so that undo stays meaningful.\n";
    s += "- \"@selection\" is what the user has picked in the view. A line such as \"Selection: f3.b1|f3:zmax face "
         "(plane, +Z, ...)\" pasted by the window lists those references; use them as they are.\n\n";
    s += "## How to work\n\n";
    if (usesSkill(spec.mode)) {
        s += "- Use the niveleer-modeling skill: it runs niveleer-cli (" + spec.cliPath +
             ") from the shell. Start with `inspect live`.\n";
    }
    if (usesMcp(spec.mode)) {
        s += "- The MCP server \"niveleer\" offers the same tools (guide, types, inspect, apply, render, select, "
             "screenshot, export) on the open window. Call guide once before the first edit.\n";
    }
    s += "- After an edit, look at a picture of the model (render or screenshot) before saying it is right.\n";
    s += "- Use selectors (@face, @edges, @profiles, @selection) instead of guessing face names.\n\n";
    s += "## Safety\n\n";
    s += "- Never delete, move or overwrite the user's files. Save or export only when asked, to a new name unless "
         "the user says otherwise.\n";
    s += "- Ask before big changes: removing features, rebuilding the timeline, changing many bodies at once.\n";
    s += "- If the user is in the middle of a command or a sketch, edits are refused: ask them to finish it.\n";
    s += "- This folder is a scratch workspace made by Niveleer for this session; it may be rewritten when the "
         "session restarts. Keep temporary files (ops.json, pictures) here.\n";
    return s;
}

// ----- Launch -----

ClientLaunch prepareClientSession(const ClientSessionSpec& spec) {
    ClientLaunch L;
    L.env.emplace_back("NIVELEER_LIVE", spec.liveEndpoint);
    L.env.emplace_back("NIVELEER_CLI", spec.cliPath);
    const std::string instructions = sessionInstructions(spec);
    const std::string skill = skillMarkdown(spec.cliPath);
    const bool wantSkill = usesSkill(spec.mode), wantMcp = usesMcp(spec.mode);
    const std::string docDir =
        spec.documentPath.empty() ? std::string() : utf8(u8(spec.documentPath).parent_path());
    auto mcpServers = [&] {
        OJson j;
        j["mcpServers"][kServer] = {{"command", spec.cliPath}, {"args", {"mcp"}}};
        return j.dump(2) + "\n";
    };
    L.program = spec.program.empty() ? clientProgramName(spec.client) : spec.program;

    switch (spec.client) {
        case AiClient::Claude: {
            L.files.push_back({"CLAUDE.md", instructions});
            if (wantSkill) L.files.push_back({std::string(".claude/") + kSkillDir, skill});
            OJson settings = OJson::object();
            if (wantMcp) {
                // .mcp.json is found in the start folder; the local settings
                // approve that one server so no question is asked about it.
                L.files.push_back({".mcp.json", mcpServers()});
                settings["enabledMcpjsonServers"] = {kServer};
                settings["permissions"]["allow"] = {"mcp__niveleer__guide",  "mcp__niveleer__types",
                                                    "mcp__niveleer__inspect", "mcp__niveleer__render",
                                                    "mcp__niveleer__select", "mcp__niveleer__screenshot",
                                                    "mcp__niveleer__apply"};
            }
            if (!settings.empty()) L.files.push_back({".claude/settings.local.json", settings.dump(2) + "\n"});
            if (!docDir.empty()) {
                L.args.push_back("--add-dir");
                L.args.push_back(docDir);
            }
            break;
        }
        case AiClient::Codex: {
            L.files.push_back({"AGENTS.md", instructions});
            if (wantSkill) L.files.push_back({std::string(".agents/") + kSkillDir, skill});
            if (wantMcp) {
                // Settings for this run only (-c key=TOML value); the user's
                // ~/.codex/config.toml is not touched. Codex gives MCP servers a
                // short list of variables, so NIVELEER_LIVE is passed explicitly.
                L.args.insert(L.args.end(),
                              {"-c", "mcp_servers.niveleer.command=" + tomlString(spec.cliPath), "-c",
                               "mcp_servers.niveleer.args=[" + tomlString("mcp") + "]", "-c",
                               "mcp_servers.niveleer.env={NIVELEER_LIVE=" + tomlString(spec.liveEndpoint) + "}"});
            }
            break;
        }
        case AiClient::OpenCode: {
            L.files.push_back({"AGENTS.md", instructions});
            if (wantSkill) L.files.push_back({std::string(".opencode/") + kSkillDir, skill});
            if (wantMcp) {
                OJson j;
                j["$schema"] = "https://opencode.ai/config.json";
                const OJson server = {{"type", "local"}, {"command", {spec.cliPath, "mcp"}}};
                if (spec.opencodeSchema >= 2) {
                    j["mcp"]["servers"][kServer] = server;
                } else {
                    OJson old = server;
                    old["enabled"] = true;
                    j["mcp"][kServer] = old;
                }
                L.files.push_back({"opencode.json", j.dump(2) + "\n"});
            }
            L.args.push_back(spec.workspaceDir);
            break;
        }
        case AiClient::Custom: {
            L.files.push_back({"AGENTS.md", instructions});
            if (wantSkill) L.files.push_back({std::string(".agents/") + kSkillDir, skill});
            if (wantMcp) L.files.push_back({"mcp.json", mcpServers()});
            L.args = spec.customArgs;
            break;
        }
    }
    return L;
}

void writeClientFiles(const std::string& dir, const std::vector<ClientFile>& files) {
    const fs::path root = u8(dir);
    std::error_code ec;
    fs::create_directories(root, ec);
    if (ec) throw std::runtime_error("Cannot make the folder " + dir + ": " + ec.message());
    for (const auto& f : files) {
        const fs::path p = root / u8(f.path);
        fs::create_directories(p.parent_path(), ec);
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        if (!out || !out.write(f.content.data(), static_cast<std::streamsize>(f.content.size())))
            throw std::runtime_error("Cannot write " + utf8(p));
    }
}

std::string sessionsRoot() {
#if defined(_WIN32)
    std::string base = envUtf8("LOCALAPPDATA");
    if (base.empty()) base = utf8(fs::temp_directory_path());
    return utf8(u8(base) / "Niveleer" / "ai-sessions");
#else
    std::string base = envUtf8("XDG_STATE_HOME");
    if (base.empty()) {
        const std::string home = envUtf8("HOME");
        base = home.empty() ? utf8(fs::temp_directory_path()) : home + "/.local/state";
    }
    return utf8(u8(base) / "niveleer" / "ai-sessions");
#endif
}

std::string sessionFolder(const std::string& root, const std::string& documentStem,
                          const std::vector<std::string>& taken) {
    std::string stem;
    for (unsigned char ch : documentStem) {
        if (std::isalnum(ch) || ch == '-' || ch == '_' || ch >= 0x80) stem += static_cast<char>(ch);
        else if (!stem.empty() && stem.back() != '-') stem += '-';
    }
    while (!stem.empty() && stem.back() == '-') stem.pop_back();
    if (stem.size() > 40) {
        // Cut before the character that would be split.
        std::size_t cut = 40;
        while (cut > 0 && (static_cast<unsigned char>(stem[cut]) & 0xC0) == 0x80) --cut;
        stem.resize(cut);
    }
    if (stem.empty()) stem = "design";
    for (int n = 1;; ++n) {
        const std::string p = utf8(u8(root) / u8(stem + "-" + std::to_string(n)));
        if (std::find(taken.begin(), taken.end(), p) == taken.end()) return p;
    }
}

int opencodeSchemaFor(const std::string& versionOutput) {
    // "1.19.4", "opencode 1.19.4", "v0.15.2": the first number pair decides.
    for (std::size_t i = 0; i < versionOutput.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(versionOutput[i]))) continue;
        int major = 0, minor = 0;
        std::istringstream in(versionOutput.substr(i));
        char dot = 0;
        if ((in >> major >> dot >> minor) && dot == '.')
            return (major > 1 || (major == 1 && minor >= 19)) ? 2 : 1;
        break;
    }
    return 2;
}

std::string selectionPrompt(const std::vector<SelectionItem>& items, std::size_t maxItems) {
    if (items.empty()) return {};
    std::string s = "Selection: ";
    const std::size_t n = std::min(items.size(), std::max<std::size_t>(maxItems, 1));
    for (std::size_t i = 0; i < n; ++i) {
        const auto& it = items[i];
        if (i) s += "; ";
        s += it.ref;
        if (!it.kind.empty()) s += " " + it.kind;
        if (!it.detail.empty()) s += " (" + it.detail + ")";
    }
    if (items.size() > n) s += "; and " + std::to_string(items.size() - n) + " more (@selection has all)";
    return s + ". ";
}

}  // namespace modeler::assist
