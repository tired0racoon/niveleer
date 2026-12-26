// Helpers shared by the exchange formats plugin.
// SPDX-License-Identifier: MIT
#pragma once

#include <modeler/sdk/plugin.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace formats {

using namespace modeler::sdk;

inline std::filesystem::path pathOf(const char* utf8) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(utf8)));
}

inline std::string stemOf(const char* utf8) {
    const auto s = pathOf(utf8).stem().u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}

inline std::string lowerExtension(const char* utf8) {
    std::string e = pathOf(utf8).extension().string();
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

inline bool readFile(const char* path, std::string& out) {
    std::ifstream in(pathOf(path), std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

// Minimal lookup of a scalar value in a flat JSON object. Good enough for the
// handful of options the exporters accept; malformed input falls back to defaults.
inline std::string_view findJsonValue(std::string_view json, std::string_view key) {
    std::string quoted = "\"" + std::string(key) + "\"";
    std::size_t pos = json.find(quoted);
    if (pos == std::string_view::npos) return {};
    pos = json.find(':', pos + quoted.size());
    if (pos == std::string_view::npos) return {};
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\n' || json[pos] == '\r')) ++pos;
    std::size_t end = pos;
    while (end < json.size() && json[end] != ',' && json[end] != '}' && json[end] != ' ' && json[end] != '\n') ++end;
    return json.substr(pos, end - pos);
}

inline bool jsonBool(std::string_view json, std::string_view key, bool fallback) {
    auto v = findJsonValue(json, key);
    if (v == "true") return true;
    if (v == "false") return false;
    return fallback;
}

inline double jsonNumber(std::string_view json, std::string_view key, double fallback) {
    auto v = findJsonValue(json, key);
    if (v.empty()) return fallback;
    std::string s(v);
    char* end = nullptr;
    double d = std::strtod(s.c_str(), &end);
    return (end != s.c_str() && std::isfinite(d) && d > 0) ? d : fallback;
}

inline void report(IReporter& rep, LogLevel level, const std::string& text) { rep.report(level, text.c_str()); }

// One body as an indexed triangle mesh (millimetres).
struct BodyMesh {
    std::string name;
    std::vector<float> positions, normals;  // xyz per vertex; normals may be empty
    std::vector<std::uint32_t> indices;     // 3 per triangle
};

// The visible bodies (or all with "visibleOnly": false), tessellated with the
// "deflection" and "angle" options.
std::vector<BodyMesh> collectMeshes(IExportContext& ctx, const char* optionsJson, IReporter& rep);
// Merges vertices at the same position, so that neighbouring faces share
// them (closed meshes for 3D printing formats). Drops the normals.
void weld(BodyMesh& m);

// Registration lists, one per source file.
std::vector<IExporter*> meshExporters();
std::vector<IExporter*> cadExporters();
std::vector<IImporter*> cadImporters();
std::vector<IImporter*> meshImporters();

}  // namespace formats
