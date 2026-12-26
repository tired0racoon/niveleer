// SPDX-License-Identifier: MIT
#pragma once

#include <chrono>
#include <filesystem>
#include <set>
#include <string>
#include <system_error>

namespace modeler::tests {

// A per-process folder name suffix, so parallel test runs never share a temp folder.
inline const std::string& runTag() {
    static const std::string tag =
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    return tag;
}

// Removes every path handed out by uniqueTemp() when the test program exits.
struct TempCleanup {
    std::set<std::filesystem::path> paths;
    ~TempCleanup() {
        for (const auto& p : paths) {
            std::error_code ec;
            std::filesystem::remove_all(p, ec);
        }
    }
};

inline TempCleanup& tempCleanup() {
    static TempCleanup cleanup;
    return cleanup;
}

// <temp>/<name>-<run tag>; removed at exit.
inline std::filesystem::path uniqueTemp(const std::string& name) {
    auto p = std::filesystem::temp_directory_path() / (name + "-" + runTag());
    tempCleanup().paths.insert(p);
    return p;
}

}  // namespace modeler::tests
