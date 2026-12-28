// The live link: niveleer-cli (and through it an AI assistant) talks to the
// window that is open on this computer, so the assistant sees what the user
// picked and its edits land in the window as undoable steps.
//
// Transport: a named pipe (Windows) or a Unix domain socket (Linux, macOS)
// that only the current user can open; no network port. One JSON request per
// line, one JSON response per line:
//   {"tool": "inspect", "args": {...}}  ->  ToolResult::toJson()
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/assist/assist.h"

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>

namespace modeler::assist {

// Where the open window listens: \\.\pipe\niveleer-live-<user> or
// <runtime dir>/niveleer-live-<uid>.sock. NIVELEER_LIVE overrides it (tests).
std::string liveEndpoint();
// The per-user endpoint above without the NIVELEER_LIVE override.
std::string userLiveEndpoint();
// An endpoint for one window only (<per-user endpoint>-<process id>): the AI
// console of a window that does not own the per-user endpoint (another window
// does) serves its own sessions there. Same access rules: this user only.
std::string windowLiveEndpoint();

// Sends one request to the open window and waits for the answer. Throws
// std::runtime_error when no window listens or the link breaks.
ToolResult callLive(const std::string& tool, const Json& args, int timeoutMs = 120000);
// True when a window listens.
bool liveAvailable();

// The window's side. `handler` gets each request line and returns the answer
// line; it runs on the server's thread (the application moves the work to its
// own thread). One client at a time.
class LiveServer {
public:
    using Handler = std::function<std::string(const std::string& request)>;
    explicit LiveServer(Handler handler, std::string endpoint = liveEndpoint());
    ~LiveServer();  // stops

    // False and `error` when the endpoint is taken (another window) or cannot be made.
    bool start(std::string& error);
    void stop();
    bool running() const { return running_; }
    const std::string& endpoint() const { return endpoint_; }

private:
    void loop();
    Handler handler_;
    std::string endpoint_;
    std::atomic<bool> running_{false}, stopping_{false};
    std::thread thread_;
    struct Native;
    std::unique_ptr<Native> native_;
};

}  // namespace modeler::assist
