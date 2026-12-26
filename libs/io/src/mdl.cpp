// SPDX-License-Identifier: MIT
#include "modeler/io/mdl.h"

#include <zip.h>

#include <fstream>
#include <memory>
#include <sstream>

namespace modeler::io {

namespace {

constexpr const char* kDocumentEntry = "document.json";
constexpr const char* kManifestEntry = "manifest.json";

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

core::Document parseDocument(const std::string& text, const std::filesystem::path& path) {
    core::Json j = core::Json::parse(text, nullptr, /*allow_exceptions=*/false);
    if (j.is_discarded()) throw IoError(utf8(path) + ": document is not valid JSON");
    try {
        return core::Document::fromJson(j);
    } catch (const std::exception& e) {
        throw IoError(utf8(path) + ": " + e.what());
    }
}

bool isZip(const std::string& bytes) { return bytes.size() >= 4 && bytes.compare(0, 4, "PK\x03\x04") == 0; }

struct ZipSourceDeleter {
    void operator()(zip_source_t* s) const { zip_source_free(s); }
};

}  // namespace

void saveDocument(const core::Document& doc, const std::filesystem::path& path) {
    const std::string docText = doc.toJson().dump(2);
    const std::string manifest = core::Json{{"application", "Niveleer"}, {"formatVersion", core::kDocumentFormatVersion}}.dump(2);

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
            throw IoError("Cannot write " + std::string(name) + " to " + utf8(path));
        }
    };
    addEntry(kManifestEntry, manifest);
    addEntry(kDocumentEntry, docText);
    // Buffers must stay alive until zip_close, which is where data is written.
    if (zip_close(za) < 0) {
        zip_discard(za);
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

    zip_file_t* zf = zip_fopen(za, kDocumentEntry, 0);
    if (!zf) throw IoError(utf8(path) + ": cannot open document.json");
    std::string text(static_cast<std::size_t>(st.size), '\0');
    zip_int64_t n = zip_fread(zf, text.data(), st.size);
    zip_fclose(zf);
    if (n < 0 || static_cast<zip_uint64_t>(n) != st.size) throw IoError(utf8(path) + ": cannot read document.json");
    return parseDocument(text, path);
}

}  // namespace modeler::io
