// UNTESTED AGAINST THE REAL PROGRAM. Codex through "codex app-server"
// (JSON-RPC over stdio, one message per line, without the "jsonrpc" field).
// Codex was not installed where this was written: the messages follow the
// protocol as its developers describe it, and the test plays a transcript
// made by hand. Kept apart from the other clients so that a fix touches only
// this file.
// SPDX-License-Identifier: MIT
#include "chat_clients.h"

namespace modeler::assist {

namespace {

std::string str(const Json& j, const char* key) {
    if (!j.is_object()) return {};
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

class CodexChat final : public ChatProtocol {
public:
    using ChatProtocol::ChatProtocol;

    void start() override {
        request("initialize", {{"clientInfo", {{"name", "niveleer"}, {"title", "Niveleer"}, {"version", "1"}}}});
    }

    void setModel(const std::string& id) override { options_.model = id; }  // goes with the next turn

protected:
    void stop() override {
        if (!busy_ || turn_.empty()) return;
        stopping_ = true;
        request("turn/interrupt", {{"threadId", thread_}, {"turnId", turn_}});
    }

    void prompt(const std::string& text, const std::vector<ChatImage>& images) override {
        Json input = Json::array();
        for (const auto& i : images) input.push_back({{"type", "image"}, {"url", "data:" + i.mime + ";base64," + base64(i.bytes)}});
        if (!text.empty()) input.push_back({{"type", "text"}, {"text", text}});
        Json params = {{"threadId", thread_}, {"input", input}};
        if (!options_.model.empty()) params["model"] = options_.model;
        stopping_ = false;
        request("turn/start", std::move(params));
    }

    void reply(const std::string& id, bool allow) override {
        const auto it = questions_.find(id);
        if (it == questions_.end()) return;
        const auto& [requestId, elicitation] = it->second;
        if (elicitation) write({{"id", requestId}, {"result", {{"action", allow ? "accept" : "decline"}, {"content", Json::object()}}}});
        else write({{"id", requestId}, {"result", {{"decision", allow ? "accept" : "decline"}}}});
        questions_.erase(it);
    }

    void handle(const Json& j) override {
        const std::string method = str(j, "method");
        if (!method.empty() && j.contains("id")) return question(method, j);
        if (!method.empty()) return notice(method, j.value("params", Json::object()));
        if (!j.contains("id") || !j["id"].is_number_integer()) return;
        const auto it = pending_.find(j["id"].get<int>());
        if (it == pending_.end()) return;
        const std::string what = it->second;
        pending_.erase(it);
        if (j.contains("error")) failed(what, str(j["error"], "message"));
        else done(what, j.value("result", Json::object()));
    }

private:
    void request(const std::string& method, Json params) {
        pending_[++lastId_] = method;
        write({{"id", lastId_}, {"method", method}, {"params", std::move(params)}});
    }

    void newThread() { openThread("thread/start"); }
    void openThread(const std::string& method) {
        // "untrusted": every command is a question, except the read-only ones
        // that Codex itself knows to be harmless.
        Json p = {{"cwd", options_.sessionDir}, {"approvalPolicy", "untrusted"}, {"sandbox", "workspace-write"}};
        if (!options_.model.empty()) p["model"] = options_.model;
        if (method == "thread/resume") p["threadId"] = options_.resumeId;
        request(method, std::move(p));
    }

    void done(const std::string& what, const Json& r) {
        if (what == "initialize") {
            write({{"method", "initialized"}});
            request("model/list", Json::object());
            openThread(options_.resumeId.empty() ? "thread/start" : "thread/resume");
        } else if (what == "thread/start" || what == "thread/resume") {
            thread_ = str(r.value("thread", Json::object()), "id");
            ready(thread_);
        } else if (what == "model/list") {
            ChatEvent e{ChatEvent::Type::Models};
            for (const auto& m : r.value("data", Json::array())) {
                e.models.push_back({str(m, "model").empty() ? str(m, "id") : str(m, "model"), str(m, "displayName"), str(m, "description")});
                if (m.value("isDefault", false)) e.text = e.models.back().id;
            }
            if (!options_.model.empty()) e.text = options_.model;
            if (!e.models.empty()) emitEvent(std::move(e));
        } else if (what == "turn/start") {
            turn_ = str(r.value("turn", Json::object()), "id");
        }
    }

    void failed(const std::string& what, const std::string& message) {
        if (what == "thread/resume") return newThread();
        if (what == "model/list" || what == "turn/interrupt") return;
        problem(problemOf(message), message);
        endTurn();
    }

    static ChatTool toolOf(const Json& item) {
        using K = ChatTool::Kind;
        ChatTool t;
        t.id = str(item, "id");
        t.name = str(item, "type");
        if (t.name == "mcpToolCall") {
            t.name = str(item, "tool");
            if (item.contains("arguments") && item["arguments"].is_object()) t.input = item["arguments"];
            if (str(item, "server") == "niveleer" && isNiveleerTool(t.name)) t.kind = K::Niveleer;
        } else if (t.name == "commandExecution") {
            t.kind = K::Command;
            t.target = str(item, "command");
        } else if (t.name == "fileChange") {
            t.kind = K::Write;
            for (const auto& c : item.value("changes", Json::array()))
                if (const std::string p = str(c, "path"); !p.empty()) t.paths.push_back(p);
            if (!t.paths.empty()) t.target = t.paths.front();
        } else if (t.name == "webSearch") {
            t.kind = K::Web;
            t.target = str(item, "query");
        }
        return t;
    }

    void notice(const std::string& method, const Json& p) {
        if (method == "turn/started") {
            turn_ = str(p.value("turn", Json::object()), "id");
        } else if (method == "item/agentMessage/delta") {
            ChatEvent e{ChatEvent::Type::Text};
            e.id = str(p, "itemId");
            e.text = str(p, "delta");
            streamed_ = e.id;
            emitEvent(std::move(e));
        } else if (method == "item/reasoning/summaryTextDelta") {
            ChatEvent e{ChatEvent::Type::Thinking};
            e.text = str(p, "delta");
            emitEvent(std::move(e));
        } else if (method == "item/started" || method == "item/completed") {
            const Json item = p.value("item", Json::object());
            const std::string type = str(item, "type");
            const bool completed = method == "item/completed";
            if (type == "agentMessage") {
                if (!completed || str(item, "id") == streamed_) return;
                ChatEvent e{ChatEvent::Type::Text};
                e.id = str(item, "id");
                e.text = str(item, "text");
                return emitEvent(std::move(e));
            }
            if (type == "reasoning") return emitEvent(ChatEvent{ChatEvent::Type::Thinking});
            if (type != "mcpToolCall" && type != "commandExecution" && type != "fileChange" && type != "webSearch") return;
            ChatEvent e{ChatEvent::Type::Tool};
            e.tool = toolOf(item);
            e.id = e.tool.id;
            if (completed) {
                const std::string status = str(item, "status");
                e.tool.status = status == "failed" || status == "declined" ? ChatTool::Status::Failed : ChatTool::Status::Done;
                if (item.contains("error")) e.tool.error = str(item["error"], "message");
                items_.erase(e.id);
            } else {
                items_[e.id] = e.tool;
            }
            emitEvent(std::move(e));
        } else if (method == "turn/completed") {
            const Json turn = p.value("turn", Json::object());
            const std::string status = str(turn, "status");
            if (status == "failed" && !stopping_) {
                const Json err = turn.value("error", Json::object());
                std::string text = str(err, "message");
                const std::string info = err.contains("codexErrorInfo") ? err["codexErrorInfo"].dump() : std::string();
                problem(problemOf(text + " " + info), text);
            }
            endTurn(stopping_ || status == "interrupted" ? ChatProblem::Stopped : ChatProblem::None);
            stopping_ = false;
            turn_.clear();
        }
    }

    void question(const std::string& method, const Json& j) {
        const std::string id = "q" + j["id"].dump();
        const Json p = j.value("params", Json::object());
        ChatTool t;
        bool elicitation = false;
        if (method == "item/commandExecution/requestApproval") {
            t.kind = ChatTool::Kind::Command;
            t.name = "commandExecution";
            t.target = str(p, "command");
        } else if (method == "item/fileChange/requestApproval") {
            // The request names only the item; its files came with item/started.
            if (const auto it = items_.find(str(p, "itemId")); it != items_.end()) t = it->second;
            t.kind = ChatTool::Kind::Write;
            if (const std::string root = str(p, "grantRoot"); !root.empty()) t.paths = {root}, t.target = root;
        } else if (method == "mcpServer/elicitation/request") {
            // How Codex asks before an MCP tool. Its form is the least certain
            // part, so it always goes to the user.
            elicitation = true;
            t.name = str(p, "serverName");
            t.target = str(p, "message");
        } else {
            write({{"id", j["id"]}, {"error", {{"code", -32601}, {"message", "Not supported here"}}}});
            return;
        }
        t.id = str(p, "itemId");
        questions_[id] = {j["id"], elicitation};
        ask(id, t);
    }

    std::string thread_, turn_, streamed_;
    std::map<int, std::string> pending_;
    std::map<std::string, std::pair<Json, bool>> questions_;
    std::map<std::string, ChatTool> items_;
    int lastId_ = 0;
    bool stopping_ = false;
};

}  // namespace

std::unique_ptr<ChatProtocol> makeCodexChat(ChatOptions o) { return std::make_unique<CodexChat>(std::move(o)); }

}  // namespace modeler::assist
