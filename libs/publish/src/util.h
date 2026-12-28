// Small helpers of the publish library.
// SPDX-License-Identifier: MIT
#pragma once

#include <nlohmann/json.hpp>

#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace modeler::publish::util {

std::string lower(std::string s);
std::string trim(const std::string& s);
std::string str(const nlohmann::json& j, const char* key, const std::string& def = {});
double num(const nlohmann::json& j, const char* key, double def);
int integer(const nlohmann::json& j, const char* key, int def);
bool flag(const nlohmann::json& j, const char* key, bool def);
std::vector<std::string> strings(const nlohmann::json& j, const char* key);

std::string pathString(const std::filesystem::path& p);
std::filesystem::path pathFromUtf8(const std::string& s);
// Throws std::runtime_error when the file cannot be read or written.
std::string readFile(const std::filesystem::path& p);
void writeFile(const std::filesystem::path& p, const std::string& data);

// A file name made from free text: letters, digits, '-', '_' and '.', lower case.
std::string fileSlug(const std::string& text, const std::string& fallback = "model");
std::string join(const std::vector<std::string>& parts, const std::string& sep);
std::string formatNumber(double v, int decimals = 1);
// Number of Unicode code points in UTF-8 text (catalogue limits count characters).
std::size_t utf8Length(const std::string& s);

}  // namespace modeler::publish::util
