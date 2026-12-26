// SPDX-License-Identifier: MIT
#include "util.h"

#include <zip.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <stdexcept>

namespace modeler::print::util {

namespace fs = std::filesystem;

std::string pathString(const fs::path& p) {
    const auto s = p.u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}

fs::path pathFromUtf8(const std::string& s) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

std::string lowerAscii(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

std::string formatNumber(double v) {
    if (std::abs(v) < 5e-7) v = 0;
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6f", v);
    std::string s = buf;
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}

bool naturalLess(const std::string& a, const std::string& b) {
    std::size_t i = 0, j = 0;
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    while (i < a.size() && j < b.size()) {
        if (digit(a[i]) && digit(b[j])) {
            std::size_t i2 = i, j2 = j;
            while (i2 < a.size() && a[i2] == '0') ++i2;
            while (j2 < b.size() && b[j2] == '0') ++j2;
            std::size_t ie = i2, je = j2;
            while (ie < a.size() && digit(a[ie])) ++ie;
            while (je < b.size() && digit(b[je])) ++je;
            if (ie - i2 != je - j2) return ie - i2 < je - j2;
            const int c = a.compare(i2, ie - i2, b, j2, je - j2);
            if (c != 0) return c < 0;
            i = ie;
            j = je;
            continue;
        }
        if (a[i] != b[j]) return static_cast<unsigned char>(a[i]) < static_cast<unsigned char>(b[j]);
        ++i;
        ++j;
    }
    return a.size() - i < b.size() - j;
}

std::optional<std::array<std::uint8_t, 4>> parseColor(const std::string& s) {
    if (s.size() != 7 && s.size() != 9) return std::nullopt;
    if (s[0] != '#') return std::nullopt;
    auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    std::array<std::uint8_t, 4> out{0, 0, 0, 255};
    for (std::size_t k = 0; k * 2 + 1 < s.size(); ++k) {
        const int hi = hex(s[1 + k * 2]), lo = hex(s[2 + k * 2]);
        if (hi < 0 || lo < 0) return std::nullopt;
        out[k] = static_cast<std::uint8_t>(hi * 16 + lo);
    }
    return out;
}

std::string formatColor(const std::array<std::uint8_t, 4>& c, bool withAlpha) {
    char buf[16];
    if (withAlpha) std::snprintf(buf, sizeof buf, "#%02X%02X%02X%02X", c[0], c[1], c[2], c[3]);
    else std::snprintf(buf, sizeof buf, "#%02X%02X%02X", c[0], c[1], c[2]);
    return buf;
}

std::string xmlEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            default:
                // Control characters are not allowed in XML 1.0.
                if (static_cast<unsigned char>(c) < 0x20 && c != '\t' && c != '\n' && c != '\r') out += ' ';
                else out += c;
        }
    }
    return out;
}

std::string xmlUnescape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') {
            out += s[i];
            continue;
        }
        const std::size_t semi = s.find(';', i);
        if (semi == std::string::npos) {
            out += s[i];
            continue;
        }
        const std::string ent = s.substr(i + 1, semi - i - 1);
        unsigned long code = 0;
        bool numeric = false;
        if (ent == "amp") out += '&';
        else if (ent == "lt") out += '<';
        else if (ent == "gt") out += '>';
        else if (ent == "quot") out += '"';
        else if (ent == "apos") out += '\'';
        else if (ent.size() > 1 && ent[0] == '#') {
            numeric = true;
            code = ent[1] == 'x' || ent[1] == 'X' ? std::strtoul(ent.c_str() + 2, nullptr, 16)
                                                  : std::strtoul(ent.c_str() + 1, nullptr, 10);
        } else {
            out += s.substr(i, semi - i + 1);
        }
        if (numeric) {
            // Encode the code point as UTF-8.
            if (code < 0x80) out += static_cast<char>(code);
            else if (code < 0x800) {
                out += static_cast<char>(0xC0 | (code >> 6));
                out += static_cast<char>(0x80 | (code & 0x3F));
            } else if (code < 0x10000) {
                out += static_cast<char>(0xE0 | (code >> 12));
                out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (code & 0x3F));
            } else {
                out += static_cast<char>(0xF0 | (code >> 18));
                out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
                out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (code & 0x3F));
            }
        }
        i = semi;
    }
    return out;
}

std::string sanitizeFileName(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == ' ' || c >= 0x80) out += static_cast<char>(c);
        else out += '_';
    }
    // No leading/trailing dots or spaces (Windows drops them).
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    std::size_t start = 0;
    while (start < out.size() && (out[start] == '.' || out[start] == ' ')) ++start;
    out = out.substr(start);
    if (out.empty()) out = "part";
    if (out.size() > 100) out.resize(100);
    static const char* reserved[] = {"con", "prn", "aux", "nul", "com1", "com2", "com3", "com4", "com5", "com6",
                                     "com7", "com8", "com9", "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6",
                                     "lpt7", "lpt8", "lpt9"};
    const std::string l = lowerAscii(out);
    for (const char* r : reserved)
        if (l == r) out += "_";
    return out;
}

std::string writeZip(const fs::path& path, const std::vector<std::pair<std::string, std::string>>& entries) {
    fs::path tmp = path;
    tmp += ".tmp";
    std::error_code ec;
    fs::remove(tmp, ec);
    int err = 0;
    // libzip takes UTF-8 narrow paths on Windows too.
    zip_t* za = zip_open(pathString(tmp).c_str(), ZIP_CREATE | ZIP_TRUNCATE, &err);
    if (!za) return "Cannot create " + pathString(path);
    for (const auto& [name, data] : entries) {
        zip_source_t* src = zip_source_buffer(za, data.data(), data.size(), 0);
        if (!src || zip_file_add(za, name.c_str(), src, ZIP_FL_OVERWRITE | ZIP_FL_ENC_UTF_8) < 0) {
            if (src) zip_source_free(src);
            zip_discard(za);
            fs::remove(tmp, ec);
            return "Cannot add " + name + " to " + pathString(path);
        }
    }
    if (zip_close(za) < 0) {
        zip_discard(za);
        fs::remove(tmp, ec);
        return "Cannot write " + pathString(path);
    }
    fs::rename(tmp, path, ec);
    if (ec) {
        // rename() does not replace an existing file on every platform.
        fs::remove(path, ec);
        ec.clear();
        fs::rename(tmp, path, ec);
        if (ec) {
            fs::remove(tmp, ec);
            return "Cannot replace " + pathString(path);
        }
    }
    return {};
}

std::vector<std::pair<std::string, std::string>> readZip(const fs::path& path) {
    int err = 0;
    zip_t* za = zip_open(pathString(path).c_str(), ZIP_RDONLY, &err);
    if (!za) throw std::runtime_error("Cannot open " + pathString(path) + " as a ZIP archive");
    std::unique_ptr<zip_t, int (*)(zip_t*)> guard(za, zip_close);
    std::vector<std::pair<std::string, std::string>> out;
    const zip_int64_t n = zip_get_num_entries(za, 0);
    for (zip_int64_t i = 0; i < n; ++i) {
        zip_stat_t st;
        zip_stat_init(&st);
        if (zip_stat_index(za, static_cast<zip_uint64_t>(i), 0, &st) < 0) continue;
        std::string data;
        if (st.valid & ZIP_STAT_SIZE) data.resize(static_cast<std::size_t>(st.size));
        zip_file_t* zf = zip_fopen_index(za, static_cast<zip_uint64_t>(i), 0);
        if (!zf) throw std::runtime_error(std::string("Cannot read ") + st.name);
        const zip_int64_t got = data.empty() ? 0 : zip_fread(zf, data.data(), data.size());
        zip_fclose(zf);
        if (got < 0 || static_cast<std::size_t>(got) != data.size())
            throw std::runtime_error(std::string("Cannot read ") + st.name);
        out.emplace_back(st.name, std::move(data));
    }
    return out;
}

}  // namespace modeler::print::util
