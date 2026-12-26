// Helpers shared by the print tests.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/kernel/kernel.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

namespace print_test {

// A temporary folder removed when the object goes away.
class TempDir {
public:
    explicit TempDir(const std::string& tag) {
        static std::atomic<int> counter{0};
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() /
                ("niveleer-print-" + tag + "-" + std::to_string(stamp) + "-" + std::to_string(counter++));
        std::filesystem::create_directories(path_);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    const std::filesystem::path& path() const { return path_; }
    std::filesystem::path operator/(const std::string& s) const { return path_ / s; }

private:
    std::filesystem::path path_;
};

inline void touch(const std::filesystem::path& p, const std::string& content = "x") {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << content;
}

inline void writeText(const std::filesystem::path& p, const std::string& content) { touch(p, content); }

// An L-shaped bracket standing up: a column (10 x 10 x 40) with an arm
// (40 x 10 x 10) sticking out at the top. As designed, the arm overhangs.
inline modeler::kernel::Body overhangingBracket(const std::string& id = "f1") {
    using namespace modeler::kernel;
    Body column = makeBox(id, {0, 0, 0}, 10, 10, 40);
    Body arm = makeBox(id + "a", {10, 0, 30}, 30, 10, 10);
    Body b = boolean(BooleanOp::Join, column, {arm}, id);
    b.name = "Bracket";
    return b;
}

// A mushroom: a narrow stem with a wide cap on top (the cap's underside overhangs).
inline modeler::kernel::Body mushroom(const std::string& id = "f1") {
    using namespace modeler::kernel;
    Body stem = makeCylinder(id, {0, 0, 0}, {0, 0, 1}, 4, 20);
    Body cap = makeCylinder(id + "c", {0, 0, 20}, {0, 0, 1}, 15, 5);
    Body b = boolean(BooleanOp::Join, stem, {cap}, id);
    b.name = "Mushroom";
    return b;
}

}  // namespace print_test
