// Internal helpers of the print library (not installed).
// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace modeler::print::util {

// UTF-8 text of a path, on every platform.
std::string pathString(const std::filesystem::path& p);
std::filesystem::path pathFromUtf8(const std::string& s);
std::string lowerAscii(std::string s);
// Short decimal text: no trailing zeros, at most 6 significant decimals.
std::string formatNumber(double v);
// "Body 10" after "Body 9": digit runs compare by value.
bool naturalLess(const std::string& a, const std::string& b);

// "#RRGGBB" or "#RRGGBBAA" (case-insensitive) -> RGBA bytes.
std::optional<std::array<std::uint8_t, 4>> parseColor(const std::string& s);
std::string formatColor(const std::array<std::uint8_t, 4>& rgba, bool withAlpha = false);

std::string xmlEscape(const std::string& s);
std::string xmlUnescape(const std::string& s);
// A file name made of safe characters (letters, digits, - _ . and space are
// kept, others become '_'), never empty, never a reserved Windows name.
std::string sanitizeFileName(const std::string& s);

// Writes a ZIP archive (entries in the given order) through a temporary file,
// so a failure never leaves a half-written archive. Returns an error text, or
// an empty string on success.
std::string writeZip(const std::filesystem::path& path, const std::vector<std::pair<std::string, std::string>>& entries);
// Reads every entry of a ZIP archive; throws std::runtime_error.
std::vector<std::pair<std::string, std::string>> readZip(const std::filesystem::path& path);

}  // namespace modeler::print::util
