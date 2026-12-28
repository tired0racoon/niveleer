// "niveleer-cli fake-chat": plays the part of Claude Code for the window's
// self-test, so that the chat panel is tested without an account or a
// network. It speaks the same messages (see libs/assist/src/chat_claude.cpp)
// and answers by a script that depends on a word of the question:
//
//   box         builds a box in the open window through the live link
//   hole        edits it again; a second change card
//   command     asks to run a command and says what the user decided
//   export      asks to export outside the session folder
//   slow        writes until it is stopped
//   login, limit, offline    fail the way the real client does
//   anything else   an answer that shows every kind of formatting; counts the pictures
//
// Not listed in the help.
// SPDX-License-Identifier: MIT
#include "cli_command.h"

#include "modeler/assist/live.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <thread>

using namespace modeler;
using Json = core::Json;

namespace {

class Fake {
public:
    int run() {
        std::thread reader([this] {
            for (std::string line; std::getline(std::cin, line);) {
                std::lock_guard lock(m_);
                in_.push_back(Json::parse(line, nullptr, false));
                if (in_.back().is_object() && in_.back().value("type", "") == "control_request" &&
                    in_.back()["request"].value("subtype", "") == "interrupt")
                    stop_ = true;
                cv_.notify_all();
            }
            std::lock_guard lock(m_);
            closed_ = true;
            cv_.notify_all();
        });
        for (Json j; next(j);) {
            const std::string type = j.is_object() ? j.value("type", "") : std::string();
            if (type == "control_request") control(j);
            else if (type == "user") turn(j["message"]);
        }
        reader.join();
        return 0;
    }

private:
    bool next(Json& j) {
        std::unique_lock lock(m_);
        cv_.wait(lock, [&] { return closed_ || !in_.empty(); });
        if (in_.empty()) return false;
        j = std::move(in_.front());
        in_.pop_front();
        return true;
    }
    static void put(const Json& j) { std::cout << j.dump() << "\n" << std::flush; }
    static void nap(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

    void control(const Json& j) {
        Json response = Json::object();
        if (j["request"].value("subtype", "") == "initialize")
            response["models"] = Json::array({{{"value", "default"}, {"displayName", "Default"}, {"description", "For everyday tasks"}},
                                              {{"value", "small"}, {"displayName", "Small"}, {"description", "Fast answers"}}});
        put({{"type", "control_response"},
             {"response", {{"subtype", "success"}, {"request_id", j["request_id"]}, {"response", response}}}});
    }

    void event(const Json& e) { put({{"type", "stream_event"}, {"event", e}, {"parent_tool_use_id", nullptr}}); }

    void begin() {
        message_ = "msg_" + std::to_string(++messages_);
        event({{"type", "message_start"}, {"message", {{"id", message_}}}});
    }
    void think() {
        event({{"type", "content_block_start"}, {"index", 0}, {"content_block", {{"type", "thinking"}}}});
        event({{"type", "content_block_delta"}, {"index", 0}, {"delta", {{"type", "thinking_delta"}, {"thinking", "Looking at the design first."}}}});
        nap(60);
    }
    void say(const std::string& text) {
        // In pieces that may cut a character in two only between bytes of ASCII.
        for (std::size_t i = 0; i < text.size() && !stop_;) {
            std::size_t n = std::min<std::size_t>(17, text.size() - i);
            while (i + n < text.size() && (static_cast<unsigned char>(text[i + n]) & 0xC0) == 0x80) ++n;
            event({{"type", "content_block_delta"}, {"index", 1}, {"delta", {{"type", "text_delta"}, {"text", text.substr(i, n)}}}});
            i += n;
            nap(4);
        }
    }
    void end(bool aborted = false) {
        put({{"type", "result"}, {"subtype", aborted ? "error_during_execution" : "success"}, {"is_error", aborted},
             {"terminal_reason", aborted ? "aborted_streaming" : "completed"}});
    }
    void fail(const std::string& code, const std::string& text) {
        put({{"type", "assistant"},
             {"message", {{"id", "synthetic"}, {"content", Json::array({{{"type", "text"}, {"text", text}}})}}},
             {"parent_tool_use_id", nullptr}, {"error", code}});
        put({{"type", "result"}, {"subtype", "success"}, {"is_error", true}, {"result", text}});
    }

    // Announces a tool and asks for permission as the real client does.
    std::string use(const std::string& name, const Json& input) {
        const std::string id = "toolu_" + std::to_string(++tools_);
        put({{"type", "assistant"},
             {"message", {{"id", message_}, {"content", Json::array({{{"type", "tool_use"}, {"id", id}, {"name", name}, {"input", input}}})}}},
             {"parent_tool_use_id", nullptr}});
        return id;
    }
    bool allowed(const std::string& tool, const std::string& name, const Json& input) {
        const std::string id = "ask_" + tool;
        put({{"type", "control_request"}, {"request_id", id},
             {"request", {{"subtype", "can_use_tool"}, {"tool_name", name}, {"input", input}, {"tool_use_id", tool}}}});
        for (Json j; next(j);) {
            if (j.value("type", "") == "control_response" && j["response"].value("request_id", "") == id)
                return j["response"]["response"].value("behavior", "") == "allow";
            if (j.value("type", "") == "control_request") {
                control(j);
                if (stop_) return false;
            }
        }
        return false;
    }
    void result(const std::string& tool, bool ok, const std::string& text) {
        put({{"type", "user"},
             {"message", {{"content", Json::array({{{"type", "tool_result"}, {"tool_use_id", tool}, {"is_error", !ok}, {"content", text}}})}}},
             {"parent_tool_use_id", nullptr}});
    }
    // A Niveleer tool on the open window, through the same link as the real thing.
    assist::ToolResult niveleer(const std::string& tool, const Json& args) {
        const std::string name = "mcp__niveleer__" + tool;
        const std::string id = use(name, args);
        assist::ToolResult r = allowed(id, name, args) ? assist::callLive(tool, args)
                                                        : assist::ToolResult::failure("The user did not allow this.");
        result(id, r.ok, r.ok ? r.data.dump() : r.error);
        return r;
    }

    void turn(const Json& message) {
        stop_ = false;
        std::string text;
        int images = 0;
        for (const auto& b : message["content"]) {
            if (b.value("type", "") == "text") text += b.value("text", "");
            if (b.value("type", "") == "image") ++images;
        }
        put({{"type", "system"}, {"subtype", "init"}, {"session_id", "11111111-2222-3333-4444-555555555555"}, {"model", "fake"}});
        auto has = [&](const char* w) { return text.find(w) != std::string::npos; };
        if (has("login")) return fail("authentication_failed", "Not logged in \xC2\xB7 Please run /login");
        if (has("limit")) {
            const auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            put({{"type", "rate_limit_event"}, {"rate_limit_info", {{"status", "rejected"}, {"resetsAt", now + 7200}}}});
            return fail("rate_limit", "You've hit your limit");
        }
        if (has("offline")) return fail("unknown", "API Error: Unable to connect to API (ENOTFOUND)");
        begin();
        think();
        try {
            if (has("box")) {
                niveleer("inspect", Json::object());
                const auto r = niveleer("apply", Json::parse(R"J({"ops": [
                    {"op": "add", "type": "box", "as": "b", "params": {"width": "60 mm", "depth": "40 mm", "height": "12 mm"}},
                    {"op": "add", "type": "fillet", "params": {"edges": "@edges(${b}, z)", "radius": "6 mm"}}]})J"));
                begin();
                const std::string id = r.ok ? r.data["added"].value("b", "f1") : "f1";
                say(r.ok ? "Done: a **60 \xC3\x97 40 \xC3\x97 12 mm** plate with corners rounded by 6 mm. Its top is `" + id + "|" + id + ":zmax`."
                         : "It did not work: " + r.error);
            } else if (has("hole")) {
                const auto r = niveleer("apply", Json::parse(R"J({"ops": [{"op": "add", "type": "hole",
                    "params": {"center": ["15 mm", "20 mm", "12 mm"], "diameter": "8 mm", "depth": "13 mm"}}]})J"));
                begin();
                say(r.ok ? "Added an 8 mm hole." : "It did not work: " + r.error);
            } else if (has("command")) {
                const Json input = {{"command", "echo hello > ..\\note.txt"}, {"description", "Write a note"}};
                const std::string id = use("Bash", input);
                const bool yes = allowed(id, "Bash", input);
                result(id, yes, yes ? "" : "The user did not allow this.");
                if (!stop_) begin(), say(yes ? "The command was allowed." : "The command was denied.");
            } else if (has("export")) {
                const Json input = {{"path", "C:/elsewhere/part.stl"}};
                const std::string id = use("mcp__niveleer__export", input);
                const bool yes = allowed(id, "mcp__niveleer__export", input);
                result(id, yes, yes ? "" : "The user did not allow this.");
                if (!stop_) begin(), say(yes ? "The export was allowed." : "The export was denied.");
            } else if (has("slow")) {
                for (int i = 1; i < 4000 && !stop_; ++i) say("Line " + std::to_string(i) + " of a long answer. ");
            } else {
                say((images ? "I see " + std::to_string(images) + (images == 1 ? " picture.\n\n" : " pictures.\n\n") : std::string()) +
                    "## How to print it\n\nLay the part **flat side down**, so it needs no supports:\n\n"
                    "1. Rotate it by 90\xC2\xB0.\n2. Use *three* walls.\n   - 0.2 mm layers are enough\n3. Check the bridge over the slot.\n\n"
                    "| Material | Walls | Infill |\n|---|---:|---:|\n| PLA | 3 | 15 % |\n| PETG | 4 | 25 % |\n\n"
                    "> A brim helps when the first layer is small.\n\n"
                    "The width follows a parameter:\n\n```python\nwidth = 2 * wall + 24  # mm\nprint(f\"{width} mm\")\n```\n\n"
                    "More in the [guide](https://example.com/print).");
            }
        } catch (const std::exception& e) {
            say(std::string("Error: ") + e.what());
        }
        end(stop_);
    }

    std::mutex m_;
    std::condition_variable cv_;
    std::deque<Json> in_;
    bool closed_ = false;
    std::atomic<bool> stop_{false};
    std::string message_;
    int messages_ = 0, tools_ = 0;
};

int runFakeChat(cli::CliContext& c) {
    // A file "lost-session" in the chat's folder: the earlier conversation is gone.
    if (std::filesystem::exists("lost-session") && std::find(c.args.begin(), c.args.end(), "--resume") != c.args.end()) {
        std::cout << R"({"type":"result","subtype":"error_during_execution","is_error":true,"errors":["No conversation found with session ID: 1"]})"
                  << std::endl;
        std::filesystem::remove("lost-session");  // seen; the self-test checks that
        return 1;
    }
    return Fake().run();
}

const cli::CliRegistrar reg{{"fake-chat", "", &runFakeChat, false}};

}  // namespace
