// Claude Code in its streaming JSON mode: messages, partial messages and
// control requests (permission questions, stop, model). Written from the
// output of version 2.1; see tests/assist/transcripts.
// SPDX-License-Identifier: MIT
#include "chat_clients.h"

namespace modeler::assist {

namespace {

std::string str(const Json& j, const char* key) {
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

ChatTool toolOf(const std::string& id, const std::string& name, const Json& input) {
    static const std::string prefix = "mcp__niveleer__";
    using K = ChatTool::Kind;
    ChatTool t;
    t.id = id;
    t.name = name;
    if (input.is_object()) t.input = input;
    if (name.rfind(prefix, 0) == 0 && isNiveleerTool(name.substr(prefix.size()))) {
        t.kind = K::Niveleer;
        t.name = name.substr(prefix.size());
    } else if (name == "Bash" || name == "PowerShell") {
        t.kind = K::Command;
        t.target = str(t.input, "command");
    } else if (name == "Read") {
        t.kind = K::Read;
        t.target = str(t.input, "file_path");
    } else if (name == "Write" || name == "Edit" || name == "MultiEdit") {
        t.kind = K::Write;
        t.target = str(t.input, "file_path");
    } else if (name == "Glob" || name == "Grep") {
        t.kind = K::Search;
        t.target = str(t.input, "pattern");
    } else if (name == "WebFetch" || name == "WebSearch") {
        t.kind = K::Web;
        t.target = name == "WebFetch" ? str(t.input, "url") : str(t.input, "query");
    }
    if ((t.kind == K::Read || t.kind == K::Write) && !t.target.empty()) t.paths.push_back(t.target);
    return t;
}

// The text of a tool's answer: a string, or a list of content blocks.
std::string resultText(const Json& content) {
    if (content.is_string()) return content.get<std::string>();
    std::string out;
    if (content.is_array())
        for (const auto& c : content)
            if (c.is_object() && str(c, "type") == "text") out += str(c, "text");
    return out;
}

class ClaudeChat final : public ChatProtocol {
public:
    using ChatProtocol::ChatProtocol;

    void start() override { control("init", {{"subtype", "initialize"}}); }

    void setModel(const std::string& id) override {
        control("model" + std::to_string(++controls_), {{"subtype", "set_model"}, {"model", id.empty() ? "default" : id}});
    }

protected:
    void stop() override {
        if (busy_) control("stop" + std::to_string(++controls_), {{"subtype", "interrupt"}}), stopping_ = true;
    }

    void prompt(const std::string& text, const std::vector<ChatImage>& images) override {
        Json content = Json::array();
        for (const auto& i : images)
            content.push_back({{"type", "image"}, {"source", {{"type", "base64"}, {"media_type", i.mime}, {"data", base64(i.bytes)}}}});
        if (!text.empty()) content.push_back({{"type", "text"}, {"text", text}});
        stopping_ = reported_ = false;
        write({{"type", "user"}, {"message", {{"role", "user"}, {"content", content}}}, {"parent_tool_use_id", nullptr}, {"session_id", session_}});
    }

    void reply(const std::string& id, bool allow) override {
        Json r;
        if (allow) r = {{"behavior", "allow"}, {"updatedInput", inputs_[id]}};
        else r = {{"behavior", "deny"}, {"message", "The user did not allow this."}};
        inputs_.erase(id);
        write({{"type", "control_response"}, {"response", {{"subtype", "success"}, {"request_id", id}, {"response", r}}}});
    }

    void handle(const Json& j) override {
        const std::string type = str(j, "type");
        if (type == "control_response") return controlAnswer(j.at("response"));
        if (type == "control_request") return controlRequest(j);
        if (type == "control_cancel_request") {
            ChatEvent e{ChatEvent::Type::Withdrawn};
            e.id = str(j, "request_id");
            return emitEvent(std::move(e));
        }
        // What a helper of the assistant says is not part of this conversation.
        if (j.contains("parent_tool_use_id") && j["parent_tool_use_id"].is_string()) return;
        if (type == "system" && str(j, "subtype") == "init") {
            if (const std::string id = str(j, "session_id"); !id.empty() && id != session_) {
                session_ = id;
                ChatEvent e{ChatEvent::Type::Ready};
                e.text = id;
                emitEvent(std::move(e));
            }
        } else if (type == "stream_event") {
            stream(j.at("event"));
        } else if (type == "assistant") {
            assistant(j);
        } else if (type == "user") {
            results(j.at("message"));
        } else if (type == "rate_limit_event") {
            const Json& info = j.at("rate_limit_info");
            if (str(info, "status") == "rejected") resetsAt_ = info.value("resetsAt", 0LL);
            else resetsAt_ = 0;
        } else if (type == "result") {
            result(j);
        }
    }

private:
    void control(const std::string& id, Json request) {
        write({{"type", "control_request"}, {"request_id", id}, {"request", std::move(request)}});
    }

    void controlAnswer(const Json& r) {
        if (str(r, "request_id") != "init") return;
        if (str(r, "subtype") == "error") return problem(problemOf(str(r, "error")), str(r, "error"));
        if (const Json& body = r.contains("response") ? r["response"] : r; body.contains("models") && body["models"].is_array()) {
            ChatEvent e{ChatEvent::Type::Models};
            e.text = options_.model.empty() ? "default" : options_.model;
            for (const auto& m : body["models"])
                e.models.push_back({str(m, "value"), str(m, "displayName"), str(m, "description")});
            emitEvent(std::move(e));
        }
        ready(options_.resumeId);
    }

    void controlRequest(const Json& j) {
        const std::string id = str(j, "request_id");
        const Json& r = j.at("request");
        if (str(r, "subtype") != "can_use_tool") {
            write({{"type", "control_response"},
                   {"response", {{"subtype", "error"}, {"request_id", id}, {"error", "Not supported here"}}}});
            return;
        }
        inputs_[id] = r.value("input", Json::object());
        ChatTool t = toolOf(str(r, "tool_use_id"), str(r, "tool_name"), inputs_[id]);
        ask(id, t);
    }

    void stream(const Json& e) {
        const std::string type = str(e, "type");
        if (type == "message_start") {
            message_ = str(e.at("message"), "id");
        } else if (type == "content_block_start") {
            const Json& b = e.at("content_block");
            if (str(b, "type") == "thinking") emitThinking("");
            else if (str(b, "type") == "tool_use") {
                // The input comes later; the line can already say what goes on.
                tool(toolOf(str(b, "id"), str(b, "name"), Json::object()));
            }
        } else if (type == "content_block_delta") {
            const Json& d = e.at("delta");
            if (str(d, "type") == "text_delta") {
                streamed_ = message_;
                emitText(message_ + ":" + std::to_string(e.value("index", 0)), str(d, "text"));
            } else if (str(d, "type") == "thinking_delta") {
                emitThinking(str(d, "thinking"));
            }
        }
    }

    void assistant(const Json& j) {
        const Json& m = j.at("message");
        if (!m.contains("content") || !m["content"].is_array()) return;
        // "Not logged in", "limit reached" and the like come as a message too.
        if (const std::string err = str(j, "error"); !err.empty()) {
            std::string text = resultText(m["content"]);
            return report(err, text.empty() ? err : text);
        }
        int i = 0;
        for (const auto& b : m["content"]) {
            const std::string type = str(b, "type");
            if (type == "tool_use") tool(toolOf(str(b, "id"), str(b, "name"), b.value("input", Json::object())));
            else if (type == "text" && str(m, "id") != streamed_) emitText(str(m, "id") + ":" + std::to_string(i), str(b, "text"));
            ++i;
        }
    }

    void results(const Json& m) {
        if (!m.contains("content") || !m["content"].is_array()) return;
        for (const auto& b : m["content"]) {
            if (str(b, "type") != "tool_result") continue;
            const auto it = tools_.find(str(b, "tool_use_id"));
            if (it == tools_.end()) continue;
            ChatTool t = it->second;
            const bool failed = b.value("is_error", false);
            t.status = failed ? ChatTool::Status::Failed : ChatTool::Status::Done;
            if (failed && b.contains("content")) t.error = resultText(b["content"]);
            tools_.erase(it);
            emitTool(t);
        }
    }

    void result(const Json& j) {
        const bool failed = j.value("is_error", false) || str(j, "subtype").rfind("error", 0) == 0;
        const bool stopped = stopping_ || str(j, "terminal_reason").rfind("aborted", 0) == 0;
        if (failed && !stopped && !reported_) {
            std::string text = str(j, "result");
            if (text.empty() && j.contains("errors") && j["errors"].is_array())
                for (const auto& e : j["errors"])
                    if (e.is_string()) text += (text.empty() ? "" : "\n") + e.get<std::string>();
            report(str(j, "subtype"), text.empty() ? str(j, "subtype") : text);
        }
        stopping_ = false;
        endTurn(stopped ? ChatProblem::Stopped : ChatProblem::None);
    }

    void report(const std::string& code, const std::string& text) {
        reported_ = true;
        ChatProblem p = problemOf(text);
        if (code == "authentication_failed" || code == "oauth_org_not_allowed") p = ChatProblem::NotLoggedIn;
        else if (code == "rate_limit" || code == "billing_error") p = ChatProblem::Limit;
        problem(p, text, p == ChatProblem::Limit ? resetsAt_ : 0);
    }

    void tool(const ChatTool& t) {
        tools_[t.id] = t;
        emitTool(t);
    }
    void emitTool(const ChatTool& t) {
        ChatEvent e{ChatEvent::Type::Tool};
        e.id = t.id;
        e.tool = t;
        emitEvent(std::move(e));
    }
    void emitText(const std::string& id, const std::string& text) {
        ChatEvent e{ChatEvent::Type::Text};
        e.id = id;
        e.text = text;
        emitEvent(std::move(e));
    }
    void emitThinking(const std::string& text) {
        ChatEvent e{ChatEvent::Type::Thinking};
        e.text = text;
        emitEvent(std::move(e));
    }

    std::string session_, message_, streamed_;
    std::map<std::string, Json> inputs_;     // permission id -> the tool's input, sent back unchanged
    std::map<std::string, ChatTool> tools_;  // running
    int controls_ = 0;
    bool stopping_ = false, reported_ = false;
    long long resetsAt_ = 0;
};

}  // namespace

std::unique_ptr<ChatProtocol> makeClaudeChat(ChatOptions o) { return std::make_unique<ClaudeChat>(std::move(o)); }

}  // namespace modeler::assist
