// What the chat protocols share: the queue, the permission policy, errors in
// plain terms and the cutting of messages. See chat.h.
// SPDX-License-Identifier: MIT
#include "chat_clients.h"

#include <algorithm>
#include <sstream>
#include <cctype>
#include <filesystem>
#include <utility>

namespace modeler::assist {

namespace fs = std::filesystem;

namespace {

fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Every string under a key that names a file, however deep.
void collectPaths(const Json& j, std::vector<std::string>& out) {
    if (j.is_array()) {
        for (const auto& x : j) collectPaths(x, out);
    } else if (j.is_object()) {
        static const std::set<std::string> keys{"document", "path",   "paths", "file",   "files", "filename",
                                                "folder",   "output", "out",   "target_file", "png",   "source"};
        for (const auto& [k, v] : j.items()) {
            if (keys.count(lower(k)) && v.is_string()) out.push_back(v.get<std::string>());
            else if (keys.count(lower(k)) && v.is_array()) {
                for (const auto& x : v)
                    if (x.is_string()) out.push_back(x.get<std::string>());
                    else collectPaths(x, out);
            } else collectPaths(v, out);
        }
    }
}

}  // namespace

// ----- The base class -----

void ChatProtocol::write(const Json& message) {
    // Text from outside may hold broken UTF-8; the client must still get valid JSON.
    out_.push_back(message.dump(-1, ' ', false, Json::error_handler_t::replace));
}

std::vector<std::string> ChatProtocol::takeOutput() { return std::exchange(out_, {}); }

std::vector<ChatEvent> ChatProtocol::feed(const std::string& line) {
    const Json j = Json::parse(line, nullptr, false);
    if (j.is_object()) {
        try {
            handle(j);
        } catch (const Json::exception&) {
            // A message of an unexpected shape: a newer client. The rest still works.
        }
    }
    return std::exchange(events_, {});
}

void ChatProtocol::send(const std::string& text, const std::vector<ChatImage>& images) {
    busy_ = true;
    if (ready_) prompt(text, images);
    else waiting_.push_back({text, images});
}

std::vector<ChatEvent> ChatProtocol::interrupt() {
    if (ready_) {
        if (busy_) stop();
    } else {  // nothing was sent yet
        waiting_.clear();
        endTurn(ChatProblem::Stopped);
    }
    return std::exchange(events_, {});
}

void ChatProtocol::ready(const std::string& sessionId) {
    ready_ = true;
    ChatEvent e{ChatEvent::Type::Ready};
    e.text = sessionId;
    emitEvent(std::move(e));
    for (const auto& p : std::exchange(waiting_, {})) prompt(p.text, p.images);
}

void ChatProtocol::ask(const std::string& id, const ChatTool& tool) {
    const std::string key = permissionKey(tool);
    if (allowedAtOnce(tool, options_.sessionDir) || allowed_.count(key)) {
        reply(id, true);
        return;
    }
    asked_.emplace_back(id, key);
    ChatEvent e{ChatEvent::Type::Permission};
    e.id = id;
    e.tool = tool;
    emitEvent(std::move(e));
}

void ChatProtocol::answer(const std::string& id, bool allow, bool forChat) {
    const auto it = std::find_if(asked_.begin(), asked_.end(), [&](const auto& a) { return a.first == id; });
    if (it == asked_.end()) return;
    if (allow && forChat) allowed_.insert(it->second);
    asked_.erase(it);
    reply(id, allow);
}

void ChatProtocol::endTurn(ChatProblem problem) {
    for (const auto& [id, key] : std::exchange(asked_, {})) {
        ChatEvent e{ChatEvent::Type::Withdrawn};
        e.id = id;
        emitEvent(std::move(e));
    }
    if (!busy_) return;
    busy_ = false;
    ChatEvent e{ChatEvent::Type::TurnEnd};
    e.problem = problem;
    emitEvent(std::move(e));
}

void ChatProtocol::problem(ChatProblem kind, const std::string& text, long long resetsAt) {
    ChatEvent e{ChatEvent::Type::Error};
    e.problem = kind;
    e.text = text;
    e.resetsAt = resetsAt;
    emitEvent(std::move(e));
}

// ----- Permissions -----

bool isNiveleerTool(const std::string& name) {
    static const std::set<std::string> names = [] {
        std::set<std::string> out;
        for (const auto& t : toolSchemas()) out.insert(t.at("name").get<std::string>());
        return out;
    }();
    return names.count(name) > 0;
}

std::string resolvePath(const std::string& path, const std::string& dir) {
    std::error_code ec;
    const fs::path p = u8(path);
    const auto s = fs::weakly_canonical(p.is_absolute() ? p : u8(dir) / p, ec).generic_u8string();
    return ec ? std::string() : std::string(s.begin(), s.end());
}

bool insideFolder(const std::string& path, const std::string& dir) {
    if (path.empty() || dir.empty()) return false;
    std::error_code ec;
    const fs::path root = fs::weakly_canonical(u8(dir), ec);
    if (ec) return false;
    const fs::path p = u8(path);
    const fs::path full = fs::weakly_canonical(p.is_absolute() ? p : root / p, ec);
    if (ec) return false;
    auto r = root.begin();
    auto f = full.begin();
    for (; r != root.end(); ++r, ++f) {
        if (r->empty()) break;  // a slash at the end
        if (f == full.end()) return false;
#if defined(_WIN32)
        const auto a = lower(r->string()), b = lower(f->string());
        if (a != b) return false;
#else
        if (*r != *f) return false;
#endif
    }
    return true;
}

namespace {

// The files that tell the client what it may do; the assistant asks before
// it changes those, also inside the session folder.
bool guarded(const std::string& path, const std::string& dir) {
    static const std::set<std::string> names{"claude.md", "claude.local.md", "agents.md", "agents.override.md",
                                             "opencode.json", "opencode.jsonc", "mcp.json", "chat.json"};
    std::error_code ec;
    const fs::path root = fs::weakly_canonical(u8(dir), ec);
    const fs::path p = u8(path);
    const fs::path rel = fs::weakly_canonical(p.is_absolute() ? p : root / p, ec).lexically_relative(root);
    for (const auto& part : rel) {
        const auto s8 = part.u8string();
        // A name with ':' would reach a file through another stream of it.
        const std::string s = lower(std::string(s8.begin(), s8.end()));
        if (s.empty() || s[0] == '.' || names.count(s) || s.find(':') != std::string::npos) return true;
    }
    return false;
}

}  // namespace

bool allowedAtOnce(const ChatTool& tool, const std::string& dir) {
    switch (tool.kind) {
        case ChatTool::Kind::Niveleer: {
            std::vector<std::string> paths;
            collectPaths(tool.input, paths);
            return std::all_of(paths.begin(), paths.end(), [&](const std::string& p) {
                return p.empty() || p == "live" || (insideFolder(p, dir) && !guarded(p, dir));
            });
        }
        case ChatTool::Kind::Read:
            return !tool.paths.empty() &&
                   std::all_of(tool.paths.begin(), tool.paths.end(), [&](const std::string& p) { return insideFolder(p, dir); });
        case ChatTool::Kind::Write:
            return !tool.paths.empty() && std::all_of(tool.paths.begin(), tool.paths.end(), [&](const std::string& p) {
                return insideFolder(p, dir) && !guarded(p, dir);
            });
        default: return false;
    }
}

std::string permissionKey(const ChatTool& tool) {
    std::string key = std::to_string(static_cast<int>(tool.kind)) + "\n" + tool.name + "\n";
    switch (tool.kind) {
        // The text of a write changes each time; the file is what the user agreed to.
        case ChatTool::Kind::Write:
        case ChatTool::Kind::Read:
            if (!tool.paths.empty()) {
                for (const auto& p : tool.paths) key += p + "\n";
                return key;
            }
            break;
        case ChatTool::Kind::Command: return "command\n" + tool.target;
        case ChatTool::Kind::Niveleer: {
            std::vector<std::string> paths;
            collectPaths(tool.input, paths);
            for (const auto& p : paths) key += p + "\n";
            return key;
        }
        default: break;
    }
    return key + tool.target + "\n" + tool.input.dump(-1, ' ', false, Json::error_handler_t::replace);
}

// ----- Errors -----

ChatProblem problemOf(const std::string& message) {
    const std::string s = lower(message);
    auto has = [&](std::initializer_list<const char*> words) {
        return std::any_of(words.begin(), words.end(), [&](const char* w) { return s.find(w) != std::string::npos; });
    };
    if (has({"usage limit", "rate limit", "rate_limit", "limit reached", "hit your limit", "quota", "too many requests",
             "status 429", "error 429", "insufficient balance", "insufficient_quota", "credit balance", "billing", "usagelimitexceeded"}))
        return ChatProblem::Limit;
    if (has({"not logged in", "/login", "auth login", "login required", "log in again", "sign in again", "unauthorized",
             "authentication", "auth_required", "invalid api key", "api key", "api_key", "status 401", "error 401",
             "token has expired", "oauth"}))
        return ChatProblem::NotLoggedIn;
    if (has({"enotfound", "econnrefused", "econnreset", "etimedout", "eai_again", "getaddrinfo", "fetch failed", "unable to connect",
             "connection error", "network error", "network is unreachable", "offline", "no internet", "connection refused",
             "timed out", "httpconnectionfailed"}))
        return ChatProblem::Offline;
    return ChatProblem::Other;
}

// ----- Text -----

std::vector<MarkdownPart> splitMarkdown(const std::string& text) {
    std::vector<MarkdownPart> parts;
    MarkdownPart cur;
    char fence = 0;
    std::size_t fenceLen = 0, fenceIndent = 0;
    auto flush = [&] {
        // Blank lines around a part are only the space between them.
        if (!cur.code) {
            while (!cur.text.empty() && (cur.text.back() == '\n' || cur.text.back() == ' ')) cur.text.pop_back();
            const auto a = cur.text.find_first_not_of('\n');
            cur.text = a == std::string::npos ? std::string() : cur.text.substr(a);
        } else if (!cur.text.empty() && cur.text.back() == '\n') {
            cur.text.pop_back();
        }
        if (cur.code || !cur.text.empty()) parts.push_back(cur);
        cur = {};
    };
    std::size_t i = 0;
    while (i < text.size()) {
        std::size_t e = text.find('\n', i);
        const bool last = e == std::string::npos;
        if (last) e = text.size();
        std::string line = text.substr(i, e - i);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        i = last ? text.size() : e + 1;
        const std::size_t indent = line.find_first_not_of(' ');
        std::size_t n = 0;
        const char c = indent == std::string::npos ? 0 : line[indent];
        if (c == '`' || c == '~')
            while (indent + n < line.size() && line[indent + n] == c) ++n;
        const std::string rest = n >= 3 ? line.substr(indent + n) : std::string();
        if (!cur.code && n >= 3 && !(c == '`' && rest.find('`') != std::string::npos)) {
            flush();
            cur.code = true;
            fence = c;
            fenceLen = n;
            fenceIndent = indent;
            const auto a = rest.find_first_not_of(' ');
            if (a != std::string::npos) cur.language = rest.substr(a, rest.find(' ', a) - a);
        } else if (cur.code && c == fence && n >= fenceLen && rest.find_first_not_of(' ') == std::string::npos) {
            flush();
        } else {
            // A block inside a list is indented as a whole.
            if (cur.code) line.erase(0, std::min(fenceIndent, indent == std::string::npos ? line.size() : indent));
            cur.text += line;
            if (!last) cur.text += '\n';
        }
    }
    flush();
    return parts;
}

bool isModelReference(const std::string& s) {
    // f<number>[.<part>]*[|<name>]
    std::size_t i = 0;
    auto digits = [&] {
        const std::size_t a = i;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
        return i > a;
    };
    if (s.size() < 2 || s[i++] != 'f' || !digits()) return false;
    while (i < s.size() && s[i] == '.') {
        const std::size_t a = ++i;
        while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_')) ++i;
        if (i == a) return false;
    }
    if (i == s.size()) return true;
    return s[i] == '|' && i + 1 < s.size() && s.find_first_of(" \t\n", i) == std::string::npos;
}

std::set<std::string> modelsWithoutPictures(const std::string& text) {
    // "<provider>/<model>" on a line of its own, then its JSON up to a "}" line.
    std::set<std::string> out;
    std::istringstream in(text);
    std::string line, id, json;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (json.empty() && line != "{") {
            id = line;
            continue;
        }
        json += line + '\n';
        if (line != "}") continue;
        const Json j = Json::parse(json, nullptr, false);
        json.clear();
        const Json::json_pointer image("/capabilities/input/image");
        if (j.is_object() && j.contains(image) && j[image].is_boolean() && !j[image].get<bool>()) out.insert(id);
    }
    return out;
}

}  // namespace modeler::assist
