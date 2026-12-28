// The live link between niveleer-cli and the open window: a named pipe on
// Windows, a Unix domain socket elsewhere; only the current user can open it.
// SPDX-License-Identifier: MIT
#include "modeler/assist/live.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

#if defined(_WIN32)
#  include <windows.h>
#  include <sddl.h>
#else
#  include <cerrno>
#  include <poll.h>
#  include <sys/socket.h>
#  include <sys/stat.h>
#  include <sys/un.h>
#  include <unistd.h>
#  if defined(MSG_NOSIGNAL)
#    define MSG_NOSIGNAL_PORTABLE MSG_NOSIGNAL
#  else
#    define MSG_NOSIGNAL_PORTABLE 0
#  endif
#endif

namespace modeler::assist {

std::string liveEndpoint() {
    if (const char* e = std::getenv("NIVELEER_LIVE"); e && *e) return e;
    return userLiveEndpoint();
}

std::string windowLiveEndpoint() {
#if defined(_WIN32)
    return userLiveEndpoint() + "-" + std::to_string(GetCurrentProcessId());
#else
    std::string base = userLiveEndpoint();
    base.resize(base.size() - 5);  // ".sock"
    return base + "-" + std::to_string(::getpid()) + ".sock";
#endif
}

std::string userLiveEndpoint() {
#if defined(_WIN32)
    char user[256] = {};
    DWORD n = sizeof user;
    if (!GetUserNameA(user, &n)) std::snprintf(user, sizeof user, "user");
    std::string safe;
    for (const char* p = user; *p; ++p) safe += (std::isalnum(static_cast<unsigned char>(*p)) ? *p : '_');
    return "\\\\.\\pipe\\niveleer-live-" + safe;
#else
    std::string dir = "/tmp";
    if (const char* r = std::getenv("XDG_RUNTIME_DIR"); r && *r) dir = r;
    return dir + "/niveleer-live-" + std::to_string(::getuid()) + ".sock";
#endif
}

// ----- Client -----

namespace {

#if defined(_WIN32)

struct Conn {
    HANDLE h = INVALID_HANDLE_VALUE;
    ~Conn() {
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
};

bool openClient(const std::string& endpoint, Conn& c, int waitMs) {
    for (;;) {
        c.h = CreateFileA(endpoint.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (c.h != INVALID_HANDLE_VALUE) return true;
        if (GetLastError() != ERROR_PIPE_BUSY || waitMs <= 0) return false;
        if (!WaitNamedPipeA(endpoint.c_str(), static_cast<DWORD>(waitMs))) return false;
        waitMs = 0;
    }
}
bool writeAll(Conn& c, const std::string& s) {
    std::size_t done = 0;
    while (done < s.size()) {
        DWORD n = 0;
        if (!WriteFile(c.h, s.data() + done, static_cast<DWORD>(std::min<std::size_t>(s.size() - done, 1 << 20)), &n, nullptr))
            return false;
        done += n;
    }
    return true;
}
bool readLine(Conn& c, std::string& line) {
    char buf[65536];
    for (;;) {
        DWORD n = 0;
        if (!ReadFile(c.h, buf, sizeof buf, &n, nullptr) || n == 0) return false;
        line.append(buf, n);
        if (auto nl = line.find('\n'); nl != std::string::npos) {
            line.resize(nl);
            return true;
        }
    }
}

#else

struct Conn {
    int fd = -1;
    ~Conn() {
        if (fd >= 0) ::close(fd);
    }
};

bool openClient(const std::string& endpoint, Conn& c, int) {
    c.fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (c.fd < 0) return false;
#  if defined(SO_NOSIGPIPE)
    const int one = 1;
    ::setsockopt(c.fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#  endif
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (endpoint.size() >= sizeof addr.sun_path) return false;
    std::snprintf(addr.sun_path, sizeof addr.sun_path, "%s", endpoint.c_str());
    return ::connect(c.fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0;
}
bool writeAll(Conn& c, const std::string& s) {
    std::size_t done = 0;
    while (done < s.size()) {
        const ssize_t n = ::send(c.fd, s.data() + done, s.size() - done, MSG_NOSIGNAL_PORTABLE);
        if (n <= 0) return false;
        done += static_cast<std::size_t>(n);
    }
    return true;
}
bool readLine(Conn& c, std::string& line, int timeoutMs) {
    char buf[65536];
    for (;;) {
        pollfd p{c.fd, POLLIN, 0};
        if (::poll(&p, 1, timeoutMs) <= 0) return false;
        const ssize_t n = ::recv(c.fd, buf, sizeof buf, 0);
        if (n <= 0) return false;
        line.append(buf, static_cast<std::size_t>(n));
        if (auto nl = line.find('\n'); nl != std::string::npos) {
            line.resize(nl);
            return true;
        }
    }
}

#endif

}  // namespace

ToolResult callLive(const std::string& tool, const Json& args, int timeoutMs) {
    const std::string endpoint = liveEndpoint();
    Conn c;
    if (!openClient(endpoint, c, 2000))
        throw std::runtime_error("Niveleer is not open (or AI assistants are switched off in it): nothing listens at " + endpoint);
    if (!writeAll(c, Json{{"tool", tool}, {"args", args}}.dump() + "\n")) throw std::runtime_error("The live link broke while sending");
    std::string line;
#if defined(_WIN32)
    (void)timeoutMs;
    const bool got = readLine(c, line);
#else
    const bool got = readLine(c, line, timeoutMs);
#endif
    if (!got) throw std::runtime_error("Niveleer did not answer");
    return ToolResult::fromJson(Json::parse(line));
}

bool liveAvailable() {
    Conn c;
    if (!openClient(liveEndpoint(), c, 0)) return false;
    // Say goodbye properly: an empty request line is ignored by the server.
    writeAll(c, "\n");
    return true;
}

// ----- Server -----

#if defined(_WIN32)

struct LiveServer::Native {
    PSECURITY_DESCRIPTOR sd = nullptr;
    HANDLE pipe = INVALID_HANDLE_VALUE;
    HANDLE thread = nullptr;
    ~Native() {
        if (sd) LocalFree(sd);
    }
};

namespace {

// Only the current user (and the system) may open the pipe.
PSECURITY_DESCRIPTOR userOnlyDescriptor() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return nullptr;
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::string buf(size, '\0');
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (GetTokenInformation(token, TokenUser, buf.data(), size, &size)) {
        LPSTR sid = nullptr;
        if (ConvertSidToStringSidA(reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid, &sid)) {
            const std::string sddl = std::string("D:P(A;;GA;;;SY)(A;;GA;;;") + sid + ")";
            ConvertStringSecurityDescriptorToSecurityDescriptorA(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr);
            LocalFree(sid);
        }
    }
    CloseHandle(token);
    return sd;
}

}  // namespace

LiveServer::LiveServer(Handler handler, std::string endpoint)
    : handler_(std::move(handler)), endpoint_(std::move(endpoint)), native_(std::make_unique<Native>()) {}

LiveServer::~LiveServer() { stop(); }

bool LiveServer::start(std::string& error) {
    if (running_) return true;
    native_->sd = userOnlyDescriptor();
    if (!native_->sd) {
        error = "Cannot make the access rules of the live link";
        return false;
    }
    // Claim the name now, so a second window learns at once that it is taken.
    SECURITY_ATTRIBUTES sa{sizeof sa, native_->sd, FALSE};
    native_->pipe = CreateNamedPipeA(endpoint_.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                     PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                     1 << 16, 1 << 16, 0, &sa);
    if (native_->pipe == INVALID_HANDLE_VALUE) {
        const DWORD why = GetLastError();
        error = why == ERROR_ACCESS_DENIED || why == ERROR_PIPE_BUSY ? "Another Niveleer window already serves AI assistants"
                                                      : "Cannot open the live link (error " + std::to_string(why) + ")";
        return false;
    }
    stopping_ = false;
    running_ = true;
    thread_ = std::thread([this] { loop(); });
    return true;
}

void LiveServer::loop() {
    while (!stopping_) {
        if (native_->pipe == INVALID_HANDLE_VALUE) {
            SECURITY_ATTRIBUTES sa{sizeof sa, native_->sd, FALSE};
            native_->pipe = CreateNamedPipeA(endpoint_.c_str(), PIPE_ACCESS_DUPLEX,
                                             PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                             1 << 16, 1 << 16, 0, &sa);
            if (native_->pipe == INVALID_HANDLE_VALUE) break;
        }
        const BOOL connected = ConnectNamedPipe(native_->pipe, nullptr) ? TRUE : (GetLastError() == ERROR_PIPE_CONNECTED);
        if (connected && !stopping_) {
            Conn c;
            c.h = native_->pipe;
            std::string pending;
            char buf[65536];
            for (;;) {
                DWORD n = 0;
                if (!ReadFile(c.h, buf, sizeof buf, &n, nullptr) || n == 0) break;
                pending.append(buf, n);
                bool broken = false;
                for (auto nl = pending.find('\n'); nl != std::string::npos; nl = pending.find('\n')) {
                    std::string line = pending.substr(0, nl);
                    pending.erase(0, nl + 1);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    if (line.empty()) continue;
                    if (stopping_ || !writeAll(c, handler_(line) + "\n")) {
                        broken = true;
                        break;
                    }
                }
                if (broken || stopping_) break;
            }
            FlushFileBuffers(c.h);
            DisconnectNamedPipe(c.h);
            c.h = INVALID_HANDLE_VALUE;  // keep the pipe instance for the next client
        } else {
            DisconnectNamedPipe(native_->pipe);
        }
    }
    if (native_->pipe != INVALID_HANDLE_VALUE) {
        CloseHandle(native_->pipe);
        native_->pipe = INVALID_HANDLE_VALUE;
    }
}

void LiveServer::stop() {
    if (!running_) return;
    stopping_ = true;
    // Wake the thread: a client that connects and leaves unblocks ConnectNamedPipe;
    // CancelSynchronousIo unblocks a read.
    if (thread_.joinable()) {
        CancelSynchronousIo(thread_.native_handle());
        HANDLE h = CreateFileA(endpoint_.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        thread_.join();
    }
    running_ = false;
}

#else

struct LiveServer::Native {
    int fd = -1;
};

LiveServer::LiveServer(Handler handler, std::string endpoint)
    : handler_(std::move(handler)), endpoint_(std::move(endpoint)), native_(std::make_unique<Native>()) {}

LiveServer::~LiveServer() { stop(); }

bool LiveServer::start(std::string& error) {
    if (running_) return true;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (endpoint_.size() >= sizeof addr.sun_path) {
        error = "The live link path is too long: " + endpoint_;
        return false;
    }
    std::snprintf(addr.sun_path, sizeof addr.sun_path, "%s", endpoint_.c_str());
    // A socket file left by a window that crashed: remove it when nobody answers.
    {
        Conn probe;
        if (openClient(endpoint_, probe, 0)) {
            error = ? "Another Niveleer window already serves AI assistants";
            return false;
        }
        ::unlink(endpoint_.c_str());
    }
    native_->fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (native_->fd < 0) {
        error = "Cannot open the live link";
        return false;
    }
    const mode_t old = ::umask(0077);  // the socket file: this user only
    const int bound = ::bind(native_->fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr);
    ::umask(old);
    if (bound != 0 || ::listen(native_->fd, 4) != 0) {
        error = "Cannot open the live link at " + endpoint_;
        ::close(native_->fd);
        native_->fd = -1;
        return false;
    }
    ::chmod(endpoint_.c_str(), 0600);
    stopping_ = false;
    running_ = true;
    thread_ = std::thread([this] { loop(); });
    return true;
}

void LiveServer::loop() {
    while (!stopping_) {
        pollfd p{native_->fd, POLLIN, 0};
        if (::poll(&p, 1, 200) <= 0) continue;
        Conn c;
        c.fd = ::accept(native_->fd, nullptr, nullptr);
        if (c.fd < 0) continue;
#  if defined(SO_NOSIGPIPE)
        const int one = 1;
        ::setsockopt(c.fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#  endif
        std::string pending;
        char buf[65536];
        while (!stopping_) {
            pollfd q{c.fd, POLLIN, 0};
            const int ready = ::poll(&q, 1, 200);
            if (ready == 0) continue;
            if (ready < 0) break;
            const ssize_t n = ::recv(c.fd, buf, sizeof buf, 0);
            if (n <= 0) break;
            pending.append(buf, static_cast<std::size_t>(n));
            bool broken = false;
            for (auto nl = pending.find('\n'); nl != std::string::npos; nl = pending.find('\n')) {
                std::string line = pending.substr(0, nl);
                pending.erase(0, nl + 1);
                if (line.empty()) continue;
                if (stopping_ || !writeAll(c, handler_(line) + "\n")) {
                    broken = true;
                    break;
                }
            }
            if (broken) break;
        }
    }
}

void LiveServer::stop() {
    if (!running_) return;
    stopping_ = true;
    if (thread_.joinable()) thread_.join();
    if (native_->fd >= 0) ::close(native_->fd);
    native_->fd = -1;
    ::unlink(endpoint_.c_str());
    running_ = false;
}

#endif

}  // namespace modeler::assist
