// Session folders and command lines for coding assistants started from the
// Niveleer window. See client_context.h.
// SPDX-License-Identifier: MIT
#include "modeler/assist/client_context.h"

#include "modeler/assist/assist.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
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

}  // namespace

const char* clientKey(AiClient c) {
    switch (c) {
        case AiClient::Claude: return "claude";
        case AiClient::OpenCode: return "opencode";
        case AiClient::Codex: return "codex";
    }
    return "claude";
}

const char* clientDisplayName(AiClient c) {
    switch (c) {
        case AiClient::Claude: return "Claude Code";
        case AiClient::OpenCode: return "opencode";
        case AiClient::Codex: return "Codex";
    }
    return "";
}

const char* clientProgramName(AiClient c) { return clientKey(c); }

const char* clientInstallUrl(AiClient c) {
    switch (c) {
        case AiClient::Claude: return "https://docs.anthropic.com/en/docs/claude-code/setup";
        case AiClient::OpenCode: return "https://opencode.ai/docs/";
        case AiClient::Codex: return "https://developers.openai.com/codex/cli";
    }
    return "";
}

std::vector<std::string> clientLoginArgs(AiClient c) {
    if (c == AiClient::Codex) return {"login"};
    return {"auth", "login"};
}

AiClient clientFromKey(const std::string& key) {
    for (AiClient c : {AiClient::Claude, AiClient::OpenCode, AiClient::Codex})
        if (key == clientKey(c)) return c;
    return AiClient::Claude;
}

// ----- Quoting -----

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
    s += "You are the assistant in the chat panel of Niveleer, an open-source parametric CAD program for 3D printing. "
         "The user sees your messages beside the 3D view of their design and watches your changes there.\n\n";
    s += "## The open design\n\n";
    s += "- Name: " + doc + "\n";
    s += "- File: " + (spec.documentPath.empty() ? std::string("not saved yet") : spec.documentPath) + "\n";
    s += "- The niveleer tools (MCP server \"niveleer\") work on the design open in THIS window when you give no "
         "\"document\". Do not edit the .mdl file on disk while it is open.\n";
    s += "- Every apply becomes one undo step named \"AI: <what changed>\". The user sees it as a card with a picture "
         "and an Undo button, so make one logical change per apply.\n";
    s += "- A message may start with a line such as \"Selection: f3.b1|f3:zmax face (plane, +Z, ...)\": what the user "
         "has picked in the view. \"@selection\" in an edit means the same.\n\n";
    s += "## How to work\n\n";
    s += "- The modelling guide is below; the guide tool returns the same text, so there is no need to call it.\n";
    // opencode and Codex also load the servers from the user's own settings.
    s += "- Model only with the niveleer tools, from the first step. Tools, skills and guides of other CAD programs "
         "that may be connected here do not reach this window: do not use them, even to look something up.\n";
    s += "- After an edit, look at a picture of the model (render or screenshot) before saying it is right.\n";
    s += "- Use selectors (@face, @edges, @profiles, @selection) instead of guessing face names.\n\n";
    s += "## How to answer\n\n";
    s += "- In the user's language, short, for a person who designs things and may not know programming. The panel is "
         "narrow: short paragraphs and lists, few tables. Do not show JSON or tool names unless asked.\n";
    s += "- Call things by their names in the design. To point at something, add its reference in backticks "
         "(for example `f3.b1|f3:zmax`): the user clicks it and it is selected in the view.\n\n";
    s += "## Safety\n\n";
    s += "- Never delete, move or overwrite the user's files. Save or export only when asked, to a new name unless "
         "the user says otherwise.\n";
    s += "- Ask before big changes: removing features, rebuilding the timeline, changing many bodies at once.\n";
    s += "- If the user is in the middle of a command or a sketch, edits are refused: ask them to finish it.\n";
    s += "- Commands on the computer and files outside this folder need the user's permission each time; the niveleer "
         "tools are nearly always enough. Keep temporary files in this folder.\n\n";
    s += guide();
    return s;
}

// ----- Launch -----

ClientLaunch prepareClientSession(const ClientSessionSpec& spec) {
    ClientLaunch L;
    L.env.emplace_back("NIVELEER_LIVE", spec.liveEndpoint);
    const std::string instructions = sessionInstructions(spec);
    L.program = spec.program.empty() ? clientProgramName(spec.client) : spec.program;

    switch (spec.client) {
        case AiClient::Claude: {
            L.files.push_back({"CLAUDE.md", instructions});
            OJson mcp;
            mcp["mcpServers"][kServer] = {
                {"command", spec.cliPath}, {"args", {"mcp"}}, {"env", {{"NIVELEER_LIVE", spec.liveEndpoint}}}};
            L.files.push_back({"mcp.json", mcp.dump(2) + "\n"});
            // Only this folder's settings and only our server: the user's own
            // hooks, servers and "always allow" rules do not apply here.
            // Questions come to the window as control messages ("stdio").
            L.args = {"-p", "--input-format", "stream-json", "--output-format", "stream-json", "--include-partial-messages",
                      "--verbose", "--permission-prompt-tool", "stdio", "--setting-sources", "project",
                      "--strict-mcp-config", "--mcp-config", utf8(u8(spec.workspaceDir) / "mcp.json"),
                      "--tools", "Read,Write,Edit,Glob,Grep,Bash,PowerShell,WebFetch,WebSearch"};
            if (!spec.model.empty() && spec.model != "default") L.args.insert(L.args.end(), {"--model", spec.model});
            if (!spec.resumeId.empty()) L.args.insert(L.args.end(), {"--resume", spec.resumeId});
            break;
        }
        case AiClient::OpenCode: {
            L.files.push_back({"AGENTS.md", instructions});
            // Niveleer's server is given when the session starts (chat_acp.cpp).
            // The questions reach the window, which answers those about
            // Niveleer's own tools at once.
            OJson j;
            j["$schema"] = "https://opencode.ai/config.json";
            j["permission"]["*"] = "ask";
            for (const char* t : {"bash", "edit", "webfetch", "websearch", "external_directory", "task", "niveleer_*"})
                j["permission"][t] = "ask";
            for (const char* t : {"read", "glob", "grep", "list", "todowrite", "todoread", "skill"}) j["permission"][t] = "allow";
            L.files.push_back({"opencode.json", j.dump(2) + "\n"});
            L.args = {"acp"};
            break;
        }
        case AiClient::Codex: {
            // Untested with the real program (see chat_codex.cpp).
            L.files.push_back({"AGENTS.md", instructions});
            // Settings for this run only (-c key=TOML value); the user's
            // ~/.codex/config.toml is not touched. Codex gives MCP servers a
            // short list of variables, so NIVELEER_LIVE is passed explicitly.
            L.args = {"-c", "mcp_servers.niveleer.command=" + tomlString(spec.cliPath), "-c",
                      "mcp_servers.niveleer.args=[" + tomlString("mcp") + "]", "-c",
                      "mcp_servers.niveleer.env={NIVELEER_LIVE=" + tomlString(spec.liveEndpoint) + "}", "app-server"};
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

std::string makeSessionFolder(const std::string& root, const std::string& documentStem) {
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
    std::error_code ec;
    fs::create_directories(u8(root), ec);
    for (int n = 1; n < 100000; ++n) {
        const fs::path p = u8(root) / u8(stem + "-" + std::to_string(n));
        // Another window may take the same number at this moment: whoever makes the folder has it.
        if (fs::create_directory(p, ec)) return utf8(p);
        if (ec) break;
    }
    throw std::runtime_error("Cannot make a folder in " + root + (ec ? ": " + ec.message() : std::string()));
}

namespace {

// Everything Niveleer itself writes into a session folder, now and in earlier versions.
bool ownFile(const std::string& rel) {
    static const std::vector<std::string> names{
        "CLAUDE.md", "AGENTS.md", "mcp.json", ".mcp.json", "opencode.json", kChatFile, ".claude/settings.local.json",
        ".claude/skills/niveleer-modeling/SKILL.md", ".agents/skills/niveleer-modeling/SKILL.md",
        ".opencode/skills/niveleer-modeling/SKILL.md"};
    return std::find(names.begin(), names.end(), rel) != names.end() || rel.rfind("chat-images/", 0) == 0;
}

bool madeByNiveleer(const fs::path& dir) {
    for (const char* name : {"CLAUDE.md", "AGENTS.md"}) {
        std::ifstream in(dir / name, std::ios::binary);
        std::string line;
        if (in && std::getline(in, line) && line.rfind("# Niveleer session", 0) == 0) return true;
    }
    return false;
}

}  // namespace

int cleanSessions(const std::string& root, std::int64_t now) {
    std::error_code ec;
    int removed = 0;
    std::vector<fs::path> dirs;
    for (fs::directory_iterator it(u8(root), ec), end; !ec && it != end; it.increment(ec))
        if (it->is_directory(ec) && !it->is_symlink(ec)) dirs.push_back(it->path());
    for (const fs::path& dir : dirs) {
        if (!madeByNiveleer(dir)) continue;
        bool foreign = false, used = false;
        std::int64_t newest = 0;
        std::error_code walk;
        for (fs::recursive_directory_iterator it(dir, walk), end; !walk && it != end; it.increment(walk)) {
            std::error_code e;
            if (it->is_symlink(e)) foreign = true;
            else if (it->is_regular_file(e)) {
                const std::string rel = utf8(it->path().lexically_relative(dir));
                if (!ownFile(rel)) foreign = true;
                if (rel == kChatFile) used = true;
                const auto age = fs::file_time_type::clock::now() - it->last_write_time(e);
                const auto written = std::chrono::system_clock::now() -
                                     std::chrono::duration_cast<std::chrono::system_clock::duration>(age);
                newest = std::max<std::int64_t>(
                    newest, std::chrono::duration_cast<std::chrono::seconds>(written.time_since_epoch()).count());
            }
            if (e) foreign = true;
            if (foreign) break;
        }
        if (walk || foreign) continue;
        const std::int64_t day = 24 * 3600;
        if (now - newest < (used ? kKeepSessionDays * day : day)) continue;
        fs::remove_all(dir, ec);
        if (!ec) ++removed;
    }
    return removed;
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
