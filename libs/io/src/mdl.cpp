// SPDX-License-Identifier: MIT
#include "modeler/io/mdl.h"

#include <zip.h>

#include <cctype>
#include <fstream>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <vector>

namespace modeler::io {

namespace {

constexpr const char* kDocumentEntry = "document.json";
constexpr const char* kManifestEntry = "manifest.json";
constexpr const char* kCacheDir = "cache/";

std::string utf8(const std::filesystem::path& p) {
    auto s = p.u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}

std::string readFile(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw IoError("Cannot open " + utf8(path));
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// Render settings used to keep a colour of their own beside the material. The
// model's colours are the only ones now: such a colour becomes the body's when
// it has none, and metals go by their own colour.
void moveRenderColors(core::Json& document) {
    if (!document.is_object() || !document.contains("extras") || !document["extras"].is_object()) return;
    core::Json& extras = document["extras"];
    if (!extras.contains("render") || !extras["render"].is_object()) return;
    core::Json& render = extras["render"];
    if (!render.contains("materials") || !render["materials"].is_object()) return;
    static const std::set<std::string> metals{"steel", "aluminium", "chrome", "brass", "copper", "gold"};
    for (auto& [body, material] : render["materials"].items()) {
        if (!material.is_object() || !material.contains("color")) continue;
        const core::Json color = material["color"];
        material.erase("color");
        const core::Json preset = material.value("preset", core::Json("plastic"));
        if (!color.is_string() || (preset.is_string() && metals.count(preset.get<std::string>()))) continue;
        core::Json& colors = extras["colors"];
        if (!colors.is_object()) colors = core::Json::object();
        if (!colors.contains(body)) colors[body] = color;
    }
}

core::Document parseDocument(const std::string& text, const std::filesystem::path& path) {
    core::Json j = core::Json::parse(text, nullptr, /*allow_exceptions=*/false);
    if (j.is_discarded()) throw IoError(utf8(path) + ": document is not valid JSON");
    try {
        moveRenderColors(j);
        return core::Document::fromJson(j);
    } catch (const std::exception& e) {
        throw IoError(utf8(path) + ": " + e.what());
    }
}

bool isZip(const std::string& bytes) { return bytes.size() >= 4 && bytes.compare(0, 4, "PK\x03\x04") == 0; }

// Feature ids are short ASCII names ("f12"); anything else is not written as a
// file name.
bool safeId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (unsigned char c : id)
        if (!(std::isalnum(c) || c == '_' || c == '-')) return false;
    return true;
}

// Reads an archive entry; nullopt when it is missing or larger than `limit`.
std::optional<std::string> readEntry(zip_t* za, const char* name, zip_uint64_t limit) {
    zip_stat_t st;
    zip_stat_init(&st);
    if (zip_stat(za, name, 0, &st) < 0 || !(st.valid & ZIP_STAT_SIZE) || st.size > limit) return std::nullopt;
    zip_file_t* zf = zip_fopen(za, name, 0);
    if (!zf) return std::nullopt;
    std::string text(static_cast<std::size_t>(st.size), '\0');
    const zip_int64_t n = st.size ? zip_fread(zf, text.data(), st.size) : 0;
    zip_fclose(zf);
    if (n < 0 || static_cast<zip_uint64_t>(n) != st.size) return std::nullopt;
    return text;
}

// The geometry cache entries of features that are still in the document.
// Returns {name, data} pairs to write.
std::vector<std::pair<std::string, std::string>> cacheEntries(const core::Document& doc) {
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& id : doc.cachedGeometryIds()) {
        const core::FeatureRecord* rec = doc.feature(id);
        if (!rec || !safeId(id)) continue;
        const core::FeatureGeometry* g = doc.cachedGeometry(id);
        if (!g) continue;  // could not be produced: the file simply has no cache for it
        core::Json bodies = core::Json::array();
        for (std::size_t i = 0; i < g->bodies.size(); ++i) {
            const auto& b = g->bodies[i];
            const std::string file = kCacheDir + id + "." + std::to_string(i) + ".brep";
            bodies.push_back({{"id", b.id},
                              {"name", b.name},
                              {"visible", b.visible},
                              {"faceNames", b.faceNames},
                              {"brep", file}});
            out.emplace_back(file, b.brep);
        }
        const core::Json meta = {{"feature", id},          {"type", rec->type},
                                 {"plugin", rec->plugin},  {"key", g->key},
                                 {"bodyIds", g->bodyIds},  {"nextBodyNumber", g->nextBodyNumber},
                                 {"bodies", std::move(bodies)}};
        out.emplace_back(kCacheDir + id + ".json", meta.dump(1));
    }
    return out;
}

// Reads cache/<id>.json entries; a damaged entry is skipped (the feature then
// needs its plugin, as if nothing was cached).
void readCache(zip_t* za, core::Document& doc) {
    const zip_int64_t count = zip_get_num_entries(za, 0);
    for (zip_int64_t i = 0; i < count; ++i) {
        const char* raw = zip_get_name(za, static_cast<zip_uint64_t>(i), 0);
        if (!raw) continue;
        const std::string name = raw;
        const std::string prefix = kCacheDir;
        if (name.size() <= prefix.size() + 5 || name.compare(0, prefix.size(), prefix) != 0 ||
            name.compare(name.size() - 5, 5, ".json") != 0)
            continue;
        const std::string id = name.substr(prefix.size(), name.size() - prefix.size() - 5);
        if (!safeId(id) || !doc.feature(id)) continue;
        const auto text = readEntry(za, name.c_str(), 16u << 20);
        if (!text) continue;
        const core::Json meta = core::Json::parse(*text, nullptr, false);
        if (meta.is_discarded() || !meta.is_object()) continue;
        try {
            core::FeatureGeometry g;
            g.key = meta.value("key", std::uint64_t{0});
            g.bodyIds = meta.value("bodyIds", std::vector<std::string>{});
            g.nextBodyNumber = meta.value("nextBodyNumber", 1);
            bool ok = true;
            for (const auto& jb : meta.value("bodies", core::Json::array())) {
                core::CachedBody b;
                b.id = jb.at("id").get<std::string>();
                b.name = jb.value("name", std::string());
                b.visible = jb.value("visible", true);
                b.faceNames = jb.value("faceNames", std::vector<std::string>{});
                const std::string file = jb.at("brep").get<std::string>();
                if (file.compare(0, prefix.size(), prefix) != 0) {
                    ok = false;
                    break;
                }
                auto brep = readEntry(za, file.c_str(), zip_uint64_t{1} << 31);
                if (!brep) {
                    ok = false;
                    break;
                }
                b.brep = std::move(*brep);
                g.bodies.push_back(std::move(b));
            }
            if (ok) doc.setCachedGeometry(id, std::move(g));
        } catch (const core::Json::exception&) {
            // skipped, see above
        }
    }
}

}  // namespace

void saveDocument(const core::Document& doc, const std::filesystem::path& path) {
    const std::string docText = doc.toJson().dump(2);
    const std::string manifest = core::Json{{"application", "Niveleer"}, {"formatVersion", core::kDocumentFormatVersion}}.dump(2);
    // Buffers must stay alive until zip_close, which is where data is written.
    const std::vector<std::pair<std::string, std::string>> cache = cacheEntries(doc);

    // Write to a temporary file first so a failed save never destroys the old file.
    std::filesystem::path tmp = path;
    tmp += ".tmp";
    std::filesystem::remove(tmp);

    int err = 0;
    zip_t* za = zip_open(utf8(tmp).c_str(), ZIP_CREATE | ZIP_TRUNCATE, &err);
    if (!za) throw IoError("Cannot create " + utf8(path));

    auto addEntry = [&](const char* name, const std::string& data) {
        zip_source_t* src = zip_source_buffer(za, data.data(), data.size(), 0);
        if (!src || zip_file_add(za, name, src, ZIP_FL_OVERWRITE | ZIP_FL_ENC_UTF_8) < 0) {
            if (src) zip_source_free(src);
            zip_discard(za);
            std::filesystem::remove(tmp);
            throw IoError("Cannot write " + std::string(name) + " to " + utf8(path));
        }
    };
    addEntry(kManifestEntry, manifest);
    addEntry(kDocumentEntry, docText);
    for (const auto& [name, data] : cache) addEntry(name.c_str(), data);
    if (zip_close(za) < 0) {
        zip_discard(za);
        std::filesystem::remove(tmp);
        throw IoError("Cannot finish writing " + utf8(path));
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(tmp);
        throw IoError("Cannot replace " + utf8(path) + ": " + ec.message());
    }
}

core::Document loadDocument(const std::filesystem::path& path) {
    const std::string bytes = readFile(path);
    if (!isZip(bytes)) return parseDocument(bytes, path);

    zip_error_t zerr;
    zip_error_init(&zerr);
    zip_source_t* src = zip_source_buffer_create(bytes.data(), bytes.size(), 0, &zerr);
    if (!src) throw IoError(utf8(path) + ": cannot read archive");
    zip_t* za = zip_open_from_source(src, ZIP_RDONLY, &zerr);
    if (!za) {
        zip_source_free(src);
        throw IoError(utf8(path) + ": not a valid .mdl archive");
    }
    std::unique_ptr<zip_t, int (*)(zip_t*)> guard(za, zip_close);

    zip_stat_t st;
    zip_stat_init(&st);
    if (zip_stat(za, kDocumentEntry, 0, &st) < 0 || !(st.valid & ZIP_STAT_SIZE))
        throw IoError(utf8(path) + ": archive has no document.json");
    if (st.size > (64u << 20)) throw IoError(utf8(path) + ": document.json is unreasonably large");
    const auto text = readEntry(za, kDocumentEntry, 64u << 20);
    if (!text) throw IoError(utf8(path) + ": cannot read document.json");
    core::Document doc = parseDocument(*text, path);
    readCache(za, doc);
    return doc;
}

}  // namespace modeler::io
