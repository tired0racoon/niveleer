// SPDX-License-Identifier: MIT
#include "modeler/io/project.h"

#include "modeler/io/mdl.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace modeler::io {

namespace {

constexpr const char* kProjectFile = "project.json";
constexpr const char* kDesignFile = "design.json";
constexpr const char* kFormat = "niveleer-project";
constexpr int kFormatVersion = 1;

std::string utf8(const fs::path& p) {
    auto s = p.u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}

fs::path fromUtf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::int64_t now() { return static_cast<std::int64_t>(std::time(nullptr)); }

core::Json readJson(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw IoError("Cannot open " + utf8(path));
    std::ostringstream ss;
    ss << f.rdbuf();
    core::Json j = core::Json::parse(ss.str(), nullptr, false);
    if (j.is_discarded()) throw IoError(utf8(path) + " is not valid JSON");
    return j;
}

// Writes next to the target and renames, so a crash never leaves half a file.
void writeFile(const fs::path& path, const std::string& bytes) {
    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) throw IoError("Cannot write " + utf8(path));
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!f) throw IoError("Cannot write " + utf8(path));
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(tmp, ec);
        throw IoError("Cannot replace " + utf8(path));
    }
}

std::string versionStem(int n) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "v%04d", n);
    return buf;
}

// "v0012.mdl" -> 12, anything else -> 0.
int versionOfFile(const fs::path& p) {
    if (p.extension() != ".mdl") return 0;
    const std::string stem = utf8(p.stem());
    if (stem.size() < 2 || stem[0] != 'v') return 0;
    int n = 0;
    for (std::size_t i = 1; i < stem.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(stem[i]))) return 0;
        n = n * 10 + (stem[i] - '0');
        if (n > 1000000) return 0;
    }
    return n;
}

// ASCII only, whatever the C locale: on macOS a UTF-8 locale classifies the
// bytes of multibyte characters as letters, and tolower would change them.
bool asciiAlnum(unsigned char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
char asciiLower(unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c); }

std::string lower(std::string s) {
    for (char& c : s) c = asciiLower(static_cast<unsigned char>(c));
    return s;
}

std::string trimmed(const std::string& s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}

}  // namespace

const VersionInfo* DesignInfo::version(int number) const {
    if (versions.empty()) return nullptr;
    if (number == 0) return &versions.back();
    for (const auto& v : versions)
        if (v.number == number) return &v;
    return nullptr;
}

bool Project::isProject(const fs::path& dir) {
    std::error_code ec;
    if (!fs::is_regular_file(dir / kProjectFile, ec)) return false;
    try {
        return readJson(dir / kProjectFile).value("format", std::string()) == kFormat;
    } catch (...) {
        return false;
    }
}

Project Project::create(const fs::path& dir, const std::string& name) {
    if (isProject(dir)) throw IoError(utf8(dir) + " already holds a project");
    std::error_code ec;
    fs::create_directories(dir / "designs", ec);
    if (ec) throw IoError("Cannot create " + utf8(dir) + ": " + ec.message());
    Project p(dir);
    p.name_ = trimmed(name).empty() ? utf8(dir.filename()) : trimmed(name);
    p.createdAt_ = now();
    p.writeManifest();
    return p;
}

Project Project::open(const fs::path& dir) {
    const core::Json j = readJson(dir / kProjectFile);
    if (j.value("format", std::string()) != kFormat) throw IoError(utf8(dir) + " is not a Niveleer project");
    if (j.value("version", 1) > kFormatVersion)
        throw IoError(utf8(dir) + " was made by a newer version of Niveleer");
    Project p(dir);
    p.name_ = j.value("name", utf8(dir.filename()));
    p.createdAt_ = j.value("created", std::int64_t{0});
    std::error_code ec;
    fs::create_directories(dir / "designs", ec);
    return p;
}

void Project::writeManifest() const {
    const core::Json j{{"format", kFormat}, {"version", kFormatVersion}, {"name", name_}, {"created", createdAt_}};
    writeFile(dir_ / kProjectFile, j.dump(2));
}

void Project::rename(const std::string& name) {
    if (trimmed(name).empty()) return;
    name_ = trimmed(name);
    writeManifest();
}

fs::path Project::designDir(const std::string& id) const {
    if (id.empty() || id.find_first_of("/\\:") != std::string::npos || id == "." || id == "..")
        throw IoError("Bad design id '" + id + "'");
    return dir_ / "designs" / fromUtf8(id);
}

DesignInfo Project::readDesign(const fs::path& dir) const {
    DesignInfo d;
    d.dir = dir;
    d.id = utf8(dir.filename());
    d.name = d.id;
    std::map<int, VersionInfo> versions;
    std::error_code ec;
    if (fs::is_regular_file(dir / kDesignFile, ec)) {
        try {
            const core::Json j = readJson(dir / kDesignFile);
            d.name = j.value("name", d.id);
            d.createdAt = j.value("created", std::int64_t{0});
            for (const auto& jv : j.value("versions", core::Json::array())) {
                VersionInfo v;
                v.number = jv.value("number", 0);
                v.savedAt = jv.value("saved", std::int64_t{0});
                v.comment = jv.value("comment", std::string());
                v.features = jv.value("features", 0);
                if (v.number > 0) versions[v.number] = v;
            }
        } catch (const IoError&) {
            // A damaged design.json: fall back to the version files below.
        }
    }
    // Only versions whose file is there count; files missing from design.json are added.
    std::map<int, VersionInfo> present;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        const int n = versionOfFile(e.path());
        if (n <= 0) continue;
        VersionInfo v = versions.count(n) ? versions[n] : VersionInfo{};
        v.number = n;
        v.file = e.path();
        if (v.savedAt == 0) {
            const auto t = fs::last_write_time(e.path(), ec);
            if (!ec)
                v.savedAt = std::chrono::duration_cast<std::chrono::seconds>(
                                (std::chrono::system_clock::now() +
                                 std::chrono::duration_cast<std::chrono::system_clock::duration>(
                                     t - fs::file_time_type::clock::now()))
                                    .time_since_epoch())
                                .count();
        }
        fs::path thumb = e.path();
        thumb.replace_extension(".png");
        if (fs::is_regular_file(thumb, ec)) v.thumbnail = thumb;
        present[n] = v;
    }
    for (auto& [n, v] : present) d.versions.push_back(v);
    if (d.createdAt == 0) d.createdAt = d.versions.empty() ? 0 : d.versions.front().savedAt;
    return d;
}

void Project::writeDesign(const DesignInfo& d) const {
    core::Json versions = core::Json::array();
    for (const auto& v : d.versions)
        versions.push_back({{"number", v.number}, {"saved", v.savedAt}, {"comment", v.comment}, {"features", v.features}});
    const core::Json j{{"name", d.name}, {"created", d.createdAt}, {"versions", versions}};
    writeFile(d.dir / kDesignFile, j.dump(2));
}

std::vector<DesignInfo> Project::designs() const {
    std::vector<DesignInfo> out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir_ / "designs", ec))
        if (e.is_directory(ec) && utf8(e.path().filename())[0] != '.') out.push_back(readDesign(e.path()));
    std::stable_sort(out.begin(), out.end(), [](const DesignInfo& a, const DesignInfo& b) {
        if (a.changedAt() != b.changedAt()) return a.changedAt() > b.changedAt();
        return lower(a.name) < lower(b.name);
    });
    return out;
}

std::optional<DesignInfo> Project::design(const std::string& id) const {
    const fs::path dir = designDir(id);
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return std::nullopt;
    return readDesign(dir);
}

std::string Project::uniqueName(const std::string& name, const std::string& exceptId) const {
    const std::string base = trimmed(name).empty() ? std::string("Design") : trimmed(name);
    std::set<std::string> used;
    for (const auto& d : designs())
        if (d.id != exceptId) used.insert(lower(d.name));
    if (!used.count(lower(base))) return base;
    for (int i = 2;; ++i) {
        const std::string candidate = base + " " + std::to_string(i);
        if (!used.count(lower(candidate))) return candidate;
    }
}

std::string Project::addDesign(const std::string& name) {
    // Folder names stay ASCII so the project copies cleanly between systems.
    std::string slug;
    for (unsigned char c : trimmed(name)) {
        if (asciiAlnum(c)) slug += asciiLower(c);
        else if (!slug.empty() && slug.back() != '-') slug += '-';
        if (slug.size() >= 32) break;
    }
    while (!slug.empty() && slug.back() == '-') slug.pop_back();
    if (slug.empty()) slug = "design";
    std::string id = slug;
    std::error_code ec;
    for (int i = 2; fs::exists(dir_ / "designs" / id, ec) || fs::exists(dir_ / ".trash" / id, ec); ++i)
        id = slug + "-" + std::to_string(i);
    DesignInfo d;
    d.id = id;
    d.dir = designDir(id);
    d.name = uniqueName(name);
    d.createdAt = now();
    fs::create_directories(d.dir, ec);
    if (ec) throw IoError("Cannot create " + utf8(d.dir) + ": " + ec.message());
    writeDesign(d);
    return id;
}

int Project::saveVersion(const std::string& id, const core::Document& doc, const std::string& thumbnailPng,
                         const std::string& comment) {
    auto d = design(id);
    if (!d) throw IoError("No design '" + id + "' in the project");
    VersionInfo v;
    v.number = d->latest() + 1;
    v.savedAt = now();
    v.comment = trimmed(comment);
    v.features = static_cast<int>(doc.features().size());
    v.file = d->dir / (versionStem(v.number) + ".mdl");
    saveDocument(doc, v.file);
    if (!thumbnailPng.empty()) {
        v.thumbnail = d->dir / (versionStem(v.number) + ".png");
        try {
            writeFile(v.thumbnail, thumbnailPng);
        } catch (const IoError&) {
            v.thumbnail.clear();  // a missing picture is not worth failing the save
        }
    }
    d->versions.push_back(v);
    writeDesign(*d);
    return v.number;
}

core::Document Project::load(const std::string& id, int version) const {
    auto d = design(id);
    if (!d) throw IoError("No design '" + id + "' in the project");
    const VersionInfo* v = d->version(version);
    if (!v) throw IoError(d->versions.empty() ? "'" + d->name + "' has no saved version yet"
                                              : "'" + d->name + "' has no version " + std::to_string(version));
    return loadDocument(v->file);
}

void Project::renameDesign(const std::string& id, const std::string& name) {
    auto d = design(id);
    if (!d) throw IoError("No design '" + id + "' in the project");
    if (trimmed(name).empty()) return;
    d->name = uniqueName(name, id);
    writeDesign(*d);
}

void Project::setComment(const std::string& id, int version, const std::string& comment) {
    auto d = design(id);
    if (!d) throw IoError("No design '" + id + "' in the project");
    for (auto& v : d->versions)
        if (v.number == version) v.comment = trimmed(comment);
    writeDesign(*d);
}

std::string Project::duplicateDesign(const std::string& id, int version, const std::string& name) {
    auto d = design(id);
    if (!d) throw IoError("No design '" + id + "' in the project");
    const VersionInfo* v = d->version(version);
    if (!v) throw IoError("'" + d->name + "' has nothing saved to copy");
    const core::Document doc = loadDocument(v->file);
    std::string thumb;
    if (!v->thumbnail.empty()) {
        std::ifstream f(v->thumbnail, std::ios::binary);
        std::ostringstream ss;
        ss << f.rdbuf();
        thumb = ss.str();
    }
    const std::string copy = addDesign(name);
    saveVersion(copy, doc, thumb, "Copy of " + d->name + " v" + std::to_string(v->number));
    return copy;
}

std::string Project::importDesign(const fs::path& file, const std::string& name) {
    const core::Document doc = loadDocument(file);
    const std::string id = addDesign(name.empty() ? utf8(file.stem()) : name);
    saveVersion(id, doc, {}, "Imported from " + utf8(file.filename()));
    return id;
}

void Project::removeDesign(const std::string& id) {
    const fs::path dir = designDir(id);
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;
    fs::create_directories(dir_ / ".trash", ec);
    fs::path target = dir_ / ".trash" / fromUtf8(id);
    for (int i = 2; fs::exists(target, ec); ++i) target = dir_ / ".trash" / fromUtf8(id + "-" + std::to_string(i));
    fs::rename(dir, target, ec);
    if (ec) throw IoError("Cannot remove " + utf8(dir) + ": " + ec.message());
}

}  // namespace modeler::io
