// The Agent Client Protocol (JSON-RPC 2.0, one message per line), as
// "opencode acp" speaks it. Checked with opencode 1.19; see
// tests/assist/transcripts.
// SPDX-License-Identifier: MIT
#include "chat_clients.h"

namespace modeler::assist {

namespace {

std::string str(const Json& j, const char* key) {
    if (!j.is_object()) return {};
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

std::string first(const Json& j, std::initializer_list<const char*> keys) {
    for (const char* k : keys)
        if (std::string v = str(j, k); !v.empty()) return v;
    return {};
}

class AcpChat final : public ChatProtocol {
public:
    using ChatProtocol::ChatProtocol;

    void start() override {
        request("initialize", {{"protocolVersion", 1},
                               {"clientCapabilities", {{"fs", {{"readTextFile", false}, {"writeTextFile", false}}}, {"terminal", false}}},
                               {"clientInfo", {{"name", "niveleer"}, {"title", "Niveleer"}, {"version", "1"}}}});
    }

    void setModel(const std::string& id) override {
        options_.model = id;
        if (session_.empty() || id.empty()) return;
        if (modelOption_.empty()) request("session/set_model", {{"sessionId", session_}, {"modelId", id}});
        else request("session/set_config_option", {{"sessionId", session_}, {"configId", modelOption_}, {"value", id}});
    }

protected:
    void stop() override {
        if (!busy_ || session_.empty()) return;
        stopping_ = true;
        write({{"jsonrpc", "2.0"}, {"method", "session/cancel"}, {"params", {{"sessionId", session_}}}});
        // The protocol wants every open question answered as cancelled.
        for (const auto& [key, q] : questions_)
            write({{"jsonrpc", "2.0"}, {"id", q.id}, {"result", {{"outcome", {{"outcome", "cancelled"}}}}}});
        questions_.clear();
    }

    void prompt(const std::string& text, const std::vector<ChatImage>& images) override {
        Json content = Json::array();
        for (const auto& i : images) content.push_back({{"type", "image"}, {"mimeType", i.mime}, {"data", base64(i.bytes)}});
        if (!text.empty()) content.push_back({{"type", "text"}, {"text", text}});
        stopping_ = false;
        request("session/prompt", {{"sessionId", session_}, {"prompt", content}});
    }

    void reply(const std::string& id, bool allow) override {
        const auto it = questions_.find(id);
        if (it == questions_.end()) return;
        // Always "once": what holds for the whole chat is remembered here, so
        // nothing is written into the user's own settings.
        const std::string want = allow ? "allow_once" : "reject_once", other = allow ? "allow_always" : "reject_always";
        std::string option;
        for (const auto& o : it->second.options)
            if (str(o, "kind") == want) option = str(o, "optionId");
        if (allow && !it->second.consent.empty()) agreed_.insert(it->second.consent);
        if (option.empty() && !allow)
            for (const auto& o : it->second.options)
                if (str(o, "kind") == other) option = str(o, "optionId");
        Json outcome = {{"outcome", "cancelled"}};
        if (!option.empty()) outcome = {{"outcome", "selected"}, {"optionId", option}};
        write({{"jsonrpc", "2.0"}, {"id", it->second.id}, {"result", {{"outcome", outcome}}}});
        questions_.erase(it);
    }

    void handle(const Json& j) override {
        const std::string method = str(j, "method");
        if (method == "session/update") return update(j.at("params").at("update"));
        if (method == "session/request_permission") return permission(j);
        if (!method.empty()) {
            if (j.contains("id"))
                write({{"jsonrpc", "2.0"}, {"id", j["id"]}, {"error", {{"code", -32601}, {"message", "Not supported here"}}}});
            return;
        }
        if (!j.contains("id") || !j["id"].is_number_integer()) return;
        const auto it = pending_.find(j["id"].get<int>());
        if (it == pending_.end()) return;
        const std::string what = it->second;
        pending_.erase(it);
        if (j.contains("error")) failed(what, j["error"]);
        else done(what, j.value("result", Json::object()));
    }

private:
    struct Question {
        Json id;
        Json options;
        std::string consent;  // what the user agrees to, for the same call's next question
    };

    void request(const std::string& method, Json params) {
        pending_[++lastId_] = method;
        write({{"jsonrpc", "2.0"}, {"id", lastId_}, {"method", method}, {"params", std::move(params)}});
    }

    Json servers() const {
        Json env = Json::array();
        env.push_back({{"name", "NIVELEER_LIVE"}, {"value", options_.liveEndpoint}});
        Json server = {{"name", "niveleer"}, {"command", options_.cliPath}, {"args", Json::array({"mcp"})}, {"env", env}};
        return Json::array({server});
    }

    void newSession() { request("session/new", {{"cwd", options_.sessionDir}, {"mcpServers", servers()}}); }

    void done(const std::string& what, const Json& r) {
        if (what == "initialize") {
            const Json caps = r.value("agentCapabilities", Json::object());
            const Json sessions = caps.value("sessionCapabilities", Json::object());
            const Json params = {{"sessionId", options_.resumeId}, {"cwd", options_.sessionDir}, {"mcpServers", servers()}};
            if (options_.resumeId.empty()) newSession();
            else if (sessions.is_object() && sessions.contains("resume")) request("session/resume", params);
            else if (caps.value("loadSession", false)) replaying_ = true, request("session/load", params);
            else newSession();
        } else if (what == "session/new" || what == "session/resume" || what == "session/load") {
            replaying_ = false;
            session_ = what == "session/new" ? str(r, "sessionId") : options_.resumeId;
            const std::string wanted = options_.model;
            const std::string current = models(r);
            if (!wanted.empty() && wanted != current) setModel(wanted);
            ready(session_);
        } else if (what == "session/prompt") {
            endTurn(stopping_ || str(r, "stopReason") == "cancelled" ? ChatProblem::Stopped : ChatProblem::None);
            stopping_ = false;
        } else if (what == "session/set_config_option") {
            models(r);
        }
    }

    void failed(const std::string& what, const Json& error) {
        if (what == "session/resume" || what == "session/load") {  // the old session is gone: go on in a new one
            replaying_ = false;
            return newSession();
        }
        std::string text = str(error, "message");
        if (error.contains("data")) {
            const Json& d = error["data"];
            const std::string more = d.is_string() ? d.get<std::string>() : first(d, {"message", "details", "error"});
            if (!more.empty()) text += (text.empty() ? "" : ": ") + more;
        }
        ChatProblem p = problemOf(text);
        if (error.value("code", 0) == -32000) p = ChatProblem::NotLoggedIn;
        if (!(what == "session/prompt" && stopping_)) problem(p, text);
        if (what == "session/prompt" || what == "initialize" || what == "session/new")
            endTurn(stopping_ ? ChatProblem::Stopped : ChatProblem::None);
        stopping_ = false;
    }

    // The models of a session answer, in either of the protocol's two forms.
    std::string models(const Json& r) {
        ChatEvent e{ChatEvent::Type::Models};
        if (r.contains("configOptions") && r["configOptions"].is_array()) {
            for (const auto& o : r["configOptions"]) {
                if (str(o, "category") != "model" && str(o, "id") != "model") continue;
                modelOption_ = str(o, "id");
                e.text = str(o, "currentValue");
                for (const auto& m : o.value("options", Json::array())) {
                    // Options may come in groups.
                    const Json list = m.contains("options") ? m["options"] : Json::array({m});
                    for (const auto& x : list) e.models.push_back({str(x, "value"), str(x, "name"), str(x, "description")});
                }
                break;
            }
        } else if (r.contains("models") && r["models"].is_object()) {
            e.text = str(r["models"], "currentModelId");
            for (const auto& m : r["models"].value("availableModels", Json::array()))
                e.models.push_back({str(m, "modelId"), str(m, "name"), str(m, "description")});
        }
        const std::string current = e.text;
        if (!e.models.empty()) emitEvent(std::move(e));
        return current;
    }

    static ChatTool toolOf(const Json& u) {
        using K = ChatTool::Kind;
        static const std::string prefix = "niveleer_";
        ChatTool t;
        t.id = str(u, "toolCallId");
        t.name = str(u, "title");
        if (u.contains("rawInput") && u["rawInput"].is_object()) t.input = u["rawInput"];
        const std::string kind = str(u, "kind");
        // The kind counts too: a command line can look like a tool's name.
        if ((kind.empty() || kind == "other") && t.name.rfind(prefix, 0) == 0 && isNiveleerTool(t.name.substr(prefix.size()))) {
            t.kind = K::Niveleer;
            t.name = t.name.substr(prefix.size());
            return t;
        }
        if (kind == "execute") {
            t.kind = K::Command;
            t.target = str(t.input, "command");
            if (t.target.empty() && t.name != "bash") t.target = t.name;
            t.name = "command";
            return t;
        }
        if (kind == "read") t.kind = K::Read;
        else if (kind == "edit" || kind == "delete" || kind == "move") t.kind = K::Write;
        else if (kind == "search") t.kind = K::Search;
        else if (kind == "fetch") t.kind = K::Web;
        if (t.kind == K::Read || t.kind == K::Write) {
            if (u.contains("locations") && u["locations"].is_array())
                for (const auto& l : u["locations"])
                    if (const std::string p = str(l, "path"); !p.empty()) t.paths.push_back(p);
            if (const std::string p = first(t.input, {"filePath", "file_path", "filepath", "path"}); !p.empty()) t.paths.push_back(p);
            if (!t.paths.empty()) t.target = t.paths.front();
            // A patch may touch files that are not listed: always a question.
            if (t.input.contains("patchText") || t.input.contains("patch")) t.paths.clear();
        } else {
            t.target = first(t.input, {"url", "query", "pattern", "path", "filepath"});
        }
        return t;
    }

    void update(const Json& u) {
        if (replaying_) return;  // the window has its own record of the chat
        const std::string type = str(u, "sessionUpdate");
        if (type == "agent_message_chunk" || type == "agent_thought_chunk") {
            const bool text = type == "agent_message_chunk";
            ChatEvent e{text ? ChatEvent::Type::Text : ChatEvent::Type::Thinking};
            if (u.contains("content") && str(u["content"], "type") == "text") e.text = str(u["content"], "text");
            const std::string id = str(u, "messageId");
            e.id = id.empty() ? "block" + std::to_string(block_) : id;
            if (!text || !e.text.empty()) emitEvent(std::move(e));
        } else if (type == "tool_call" || type == "tool_call_update") {
            if (type == "tool_call") ++block_;  // text after it is a new paragraph
            const std::string id = str(u, "toolCallId");
            // An update holds only what changed.
            Json& known = calls_[id];
            if (!known.is_object()) known = Json::object();
            for (const auto& [k, v] : u.items())
                if (!v.is_null() && k != "content" && k != "rawOutput") known[k] = v;
            ChatEvent e{ChatEvent::Type::Tool};
            e.id = id;
            e.tool = toolOf(known);
            const std::string status = str(u, "status");
            if (status == "completed") e.tool.status = ChatTool::Status::Done;
            if (status == "failed") {
                e.tool.status = ChatTool::Status::Failed;
                if (u.contains("rawOutput")) e.tool.error = str(u["rawOutput"], "error");
                if (e.tool.error.empty() && u.contains("content") && u["content"].is_array())
                    for (const auto& c : u["content"])
                        if (c.contains("content")) e.tool.error += str(c["content"], "text");
            }
            if (e.tool.status != ChatTool::Status::Running) calls_.erase(id);
            emitEvent(std::move(e));
        } else if (type == "config_option_update") {
            models(u);
        }
    }

    void permission(const Json& j) {
        const Json& p = j.at("params");
        const Json& call = p.at("toolCall");
        const std::string id = "q" + j.at("id").dump();
        // Judged by the request alone, not by what an earlier update said.
        ChatTool t = toolOf(call);
        const std::string callId = str(call, "toolCallId");
        // Before a file outside the folder is written there are two questions:
        // for the folder (it names the file) and for the edit. The user sees one.
        const auto known = calls_.find(callId);
        if (const std::string file = str(t.input, "filepath"); t.kind == ChatTool::Kind::Other && t.input.contains("parentDir") && !file.empty()) {
            t.name = "outside";
            t.target = file;
            t.paths = {file};
            if (known != calls_.end() && str(known->second, "kind") == "edit") t.kind = ChatTool::Kind::Write, t.name = "write";
        }
        Question& q = questions_[id] = {j["id"], p.value("options", Json::array()), {}};
        if (t.kind == ChatTool::Kind::Write && t.paths.size() >= 1) {
            std::set<std::string> files;
            for (const auto& f : t.paths) files.insert(resolvePath(f, options_.sessionDir));
            q.consent = callId;
            for (const auto& f : files) q.consent += "\n" + f;
            if (agreed_.count(q.consent)) return reply(id, true);
        }
        ask(id, t);
    }

    std::string session_, modelOption_;
    std::map<int, std::string> pending_;  // our requests -> method
    std::map<std::string, Question> questions_;
    std::map<std::string, Json> calls_;
    std::set<std::string> agreed_;
    int lastId_ = 0, block_ = 0;
    bool replaying_ = false, stopping_ = false;
};

}  // namespace

std::unique_ptr<ChatProtocol> makeAcpChat(ChatOptions o) { return std::make_unique<AcpChat>(std::move(o)); }

std::unique_ptr<ChatProtocol> makeChatProtocol(AiClient client, ChatOptions o) {
    switch (client) {
        case AiClient::Claude: return makeClaudeChat(std::move(o));
        case AiClient::OpenCode: return makeAcpChat(std::move(o));
        case AiClient::Codex: return makeCodexChat(std::move(o));
    }
    return makeClaudeChat(std::move(o));
}

}  // namespace modeler::assist
