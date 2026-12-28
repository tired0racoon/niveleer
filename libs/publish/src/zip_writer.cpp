// SPDX-License-Identifier: MIT
#include "zip_writer.h"

#include "util.h"

#include <zip.h>

#include <deque>
#include <system_error>

namespace modeler::publish::detail {

namespace fs = std::filesystem;

std::string writeZip(const fs::path& path, const std::vector<std::pair<std::string, fs::path>>& entries) {
    fs::path tmp = path;
    tmp += ".part";
    int err = 0;
    zip_t* za = zip_open(util::pathString(tmp).c_str(), ZIP_CREATE | ZIP_TRUNCATE, &err);
    if (!za) return "Cannot create " + util::pathString(path);
    std::deque<std::string> buffers;  // libzip reads them on zip_close
    for (const auto& [name, file] : entries) {
        try {
            buffers.push_back(util::readFile(file));
        } catch (const std::exception& e) {
            zip_discard(za);
            return e.what();
        }
        const auto& data = buffers.back();
        zip_source_t* src = zip_source_buffer(za, data.data(), data.size(), 0);
        if (!src || zip_file_add(za, name.c_str(), src, ZIP_FL_OVERWRITE | ZIP_FL_ENC_UTF_8) < 0) {
            if (src) zip_source_free(src);
            zip_discard(za);
            return "Cannot add " + name + " to " + util::pathString(path);
        }
    }
    if (zip_close(za) < 0) {
        zip_discard(za);
        return "Cannot write " + util::pathString(path);
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(path, ec);
        fs::rename(tmp, path, ec);
        if (ec) return "Cannot write " + util::pathString(path) + ": " + ec.message();
    }
    return {};
}

}  // namespace modeler::publish::detail
