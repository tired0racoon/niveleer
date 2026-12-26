// Height maps: PGM and BMP readers, sampling, base64.
// SPDX-License-Identifier: MIT
#include "modeler/mesh/heightmap.h"

#include "modeler/mesh/trimesh.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <iterator>
#include <limits>

namespace modeler::mesh {

// ----- Sampling -----

namespace {

double bilinear(const HeightMap& m, double x, double y, bool wrap) {
    auto idx = [&](long long i, int n) -> int {
        if (wrap) {
            long long r = i % n;
            if (r < 0) r += n;
            return static_cast<int>(r);
        }
        return static_cast<int>(std::clamp<long long>(i, 0, n - 1));
    };
    const double fx = std::floor(x), fy = std::floor(y);
    const double tx = x - fx, ty = y - fy;
    const auto ix = static_cast<long long>(fx), iy = static_cast<long long>(fy);
    const int x0 = idx(ix, m.width), x1 = idx(ix + 1, m.width);
    const int y0 = idx(iy, m.height), y1 = idx(iy + 1, m.height);
    const double a = m.at(x0, y0) * (1 - tx) + m.at(x1, y0) * tx;
    const double b = m.at(x0, y1) * (1 - tx) + m.at(x1, y1) * tx;
    return a * (1 - ty) + b * ty;
}

}  // namespace

double HeightMap::sample(double u, double v) const {
    if (empty()) return 0;
    // Pixel centres sit at (i + 0.5) / width.
    return bilinear(*this, u * width - 0.5, v * height - 0.5, false);
}

double HeightMap::sampleWrapped(double u, double v) const {
    if (empty()) return 0;
    return bilinear(*this, u * width - 0.5, v * height - 0.5, true);
}

HeightMap heightMapFromGray8(int width, int height, const std::vector<std::uint8_t>& pixels) {
    if (width <= 0 || height <= 0) throw MeshError("The image size must be positive");
    if (pixels.size() < static_cast<std::size_t>(width) * static_cast<std::size_t>(height))
        throw MeshError("The image data is shorter than width x height");
    HeightMap m;
    m.width = width;
    m.height = height;
    m.values.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    for (std::size_t i = 0; i < m.values.size(); ++i) m.values[i] = static_cast<float>(pixels[i]) / 255.0f;
    return m;
}

std::vector<std::uint8_t> toGray8(const HeightMap& map) {
    std::vector<std::uint8_t> out(map.values.size());
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<std::uint8_t>(std::lround(std::clamp(map.values[i], 0.0f, 1.0f) * 255.0f));
    return out;
}

// ----- PGM -----

namespace {

class Tokens {
public:
    explicit Tokens(const std::vector<std::uint8_t>& b) : b_(b) {}
    // Next whitespace-separated header token, skipping "#" comments.
    long long number() {
        skip();
        if (pos_ >= b_.size() || !std::isdigit(b_[pos_])) throw MeshError("Not a readable PGM file");
        long long v = 0;
        while (pos_ < b_.size() && std::isdigit(b_[pos_])) {
            v = v * 10 + (b_[pos_++] - '0');
            if (v > (1LL << 31)) throw MeshError("Not a readable PGM file");
        }
        return v;
    }
    std::size_t pos() const { return pos_; }
    void advance() { ++pos_; }

private:
    void skip() {
        while (pos_ < b_.size()) {
            if (b_[pos_] == '#') {
                while (pos_ < b_.size() && b_[pos_] != '\n') ++pos_;
            } else if (std::isspace(b_[pos_])) {
                ++pos_;
            } else {
                break;
            }
        }
    }
    const std::vector<std::uint8_t>& b_;
    std::size_t pos_ = 2;
};

constexpr long long kMaxPixels = 64LL * 1024 * 1024;

}  // namespace

HeightMap readPgm(const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() < 3 || bytes[0] != 'P' || (bytes[1] != '5' && bytes[1] != '2')) throw MeshError("Not a PGM file");
    const bool binary = bytes[1] == '5';
    Tokens tok(bytes);
    const long long w = tok.number(), h = tok.number(), maxval = tok.number();
    if (w <= 0 || h <= 0 || w * h > kMaxPixels || maxval <= 0 || maxval > 65535) throw MeshError("Not a readable PGM file");
    HeightMap m;
    m.width = static_cast<int>(w);
    m.height = static_cast<int>(h);
    const auto n = static_cast<std::size_t>(w * h);
    m.values.resize(n);
    if (binary) {
        tok.advance();  // the single whitespace after maxval
        const std::size_t bpp = maxval > 255 ? 2 : 1;
        const std::size_t start = tok.pos();
        if (bytes.size() < start + n * bpp) throw MeshError("The PGM file is truncated");
        for (std::size_t i = 0; i < n; ++i) {
            const unsigned v = bpp == 1 ? bytes[start + i]
                                        : (static_cast<unsigned>(bytes[start + 2 * i]) << 8u) | bytes[start + 2 * i + 1];
            m.values[i] = static_cast<float>(std::min<double>(v, static_cast<double>(maxval)) / static_cast<double>(maxval));
        }
    } else {
        for (std::size_t i = 0; i < n; ++i)
            m.values[i] = static_cast<float>(std::min<double>(static_cast<double>(tok.number()), static_cast<double>(maxval)) /
                                             static_cast<double>(maxval));
    }
    return m;
}

// ----- BMP -----

namespace {

std::uint32_t u32(const std::vector<std::uint8_t>& b, std::size_t at) {
    if (at + 4 > b.size()) throw MeshError("The BMP file is truncated");
    return static_cast<std::uint32_t>(b[at]) | (static_cast<std::uint32_t>(b[at + 1]) << 8u) |
           (static_cast<std::uint32_t>(b[at + 2]) << 16u) | (static_cast<std::uint32_t>(b[at + 3]) << 24u);
}
std::uint16_t u16(const std::vector<std::uint8_t>& b, std::size_t at) {
    if (at + 2 > b.size()) throw MeshError("The BMP file is truncated");
    return static_cast<std::uint16_t>(b[at] | (b[at + 1] << 8u));
}

float luminance(double r, double g, double b) {
    return static_cast<float>((0.299 * r + 0.587 * g + 0.114 * b) / 255.0);
}

// Value of a channel under a bit mask, scaled to 0..255.
double channel(std::uint32_t pixel, std::uint32_t mask) {
    if (!mask) return 0;
    int shift = 0;
    while (!((mask >> shift) & 1u)) ++shift;
    const std::uint32_t maxv = mask >> shift;
    return 255.0 * static_cast<double>((pixel & mask) >> shift) / static_cast<double>(maxv);
}

}  // namespace

HeightMap readBmp(const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() < 54 || bytes[0] != 'B' || bytes[1] != 'M') throw MeshError("Not a BMP file");
    const std::uint32_t dataOffset = u32(bytes, 10);
    const std::uint32_t headerSize = u32(bytes, 14);
    if (headerSize < 40) throw MeshError("Unsupported BMP header (OS/2 bitmaps are not supported)");
    const auto w = static_cast<std::int32_t>(u32(bytes, 18));
    const auto hRaw = static_cast<std::int32_t>(u32(bytes, 22));
    const std::uint16_t bpp = u16(bytes, 28);
    const std::uint32_t compression = u32(bytes, 30);
    if (w <= 0 || hRaw == 0 || hRaw == std::numeric_limits<std::int32_t>::min()) throw MeshError("Not a readable BMP file");
    const bool topDown = hRaw < 0;
    const std::int32_t h = topDown ? -hRaw : hRaw;
    if (static_cast<long long>(w) * h > kMaxPixels) throw MeshError("The BMP image is too large");
    if (bpp != 8 && bpp != 24 && bpp != 32) throw MeshError("Only 8, 24 and 32 bit BMP files are supported");
    std::uint32_t rMask = 0x00ff0000u, gMask = 0x0000ff00u, bMask = 0x000000ffu;
    if (compression == 3 && bpp == 32) {  // BI_BITFIELDS
        if (headerSize >= 52) {
            rMask = u32(bytes, 54);
            gMask = u32(bytes, 58);
            bMask = u32(bytes, 62);
        } else {
            rMask = u32(bytes, 14 + headerSize);
            gMask = u32(bytes, 18 + headerSize);
            bMask = u32(bytes, 22 + headerSize);
        }
    } else if (compression != 0) {
        throw MeshError("Compressed BMP files are not supported");
    }
    std::vector<float> palette;
    if (bpp == 8) {
        std::uint32_t colors = u32(bytes, 46);
        if (colors == 0 || colors > 256) colors = 256;
        const std::size_t at = 14 + headerSize;
        for (std::uint32_t i = 0; i < colors; ++i) {
            if (at + 4 * i + 3 > bytes.size()) break;
            palette.push_back(luminance(bytes[at + 4 * i + 2], bytes[at + 4 * i + 1], bytes[at + 4 * i]));
        }
        palette.resize(256, 0.0f);
    }
    const std::size_t rowBytes = ((static_cast<std::size_t>(w) * bpp + 31) / 32) * 4;
    if (bytes.size() < dataOffset + rowBytes * static_cast<std::size_t>(h)) throw MeshError("The BMP file is truncated");
    HeightMap m;
    m.width = w;
    m.height = h;
    m.values.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
    for (std::int32_t y = 0; y < h; ++y) {
        const std::size_t srcRow = topDown ? static_cast<std::size_t>(y) : static_cast<std::size_t>(h - 1 - y);
        const std::uint8_t* row = bytes.data() + dataOffset + srcRow * rowBytes;
        for (std::int32_t x = 0; x < w; ++x) {
            float v;
            if (bpp == 8) {
                v = palette[row[x]];
            } else if (bpp == 24) {
                const std::uint8_t* p = row + 3 * x;
                v = luminance(p[2], p[1], p[0]);
            } else {
                const std::uint8_t* p = row + 4 * x;
                const std::uint32_t px = static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8u) |
                                         (static_cast<std::uint32_t>(p[2]) << 16u) | (static_cast<std::uint32_t>(p[3]) << 24u);
                v = luminance(channel(px, rMask), channel(px, gMask), channel(px, bMask));
            }
            m.values[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)] = v;
        }
    }
    return m;
}

HeightMap readHeightMap(const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() >= 2 && bytes[0] == 'P' && (bytes[1] == '5' || bytes[1] == '2')) return readPgm(bytes);
    if (bytes.size() >= 2 && bytes[0] == 'B' && bytes[1] == 'M') return readBmp(bytes);
    throw MeshError("Unsupported image format: use PGM or BMP here (the application reads PNG and JPEG)");
}

HeightMap readHeightMapFile(const std::string& path) {
    std::ifstream in(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
    if (!in) throw MeshError("Cannot read the image '" + path + "'");
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return readHeightMap(bytes);
}

// ----- Base64 -----

namespace {
constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
}

std::string encodeBase64(const std::vector<std::uint8_t>& data) {
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < data.size(); i += 3) {
        std::uint32_t v = static_cast<std::uint32_t>(data[i]) << 16u;
        if (i + 1 < data.size()) v |= static_cast<std::uint32_t>(data[i + 1]) << 8u;
        if (i + 2 < data.size()) v |= data[i + 2];
        out += kAlphabet[(v >> 18u) & 63u];
        out += kAlphabet[(v >> 12u) & 63u];
        out += i + 1 < data.size() ? kAlphabet[(v >> 6u) & 63u] : '=';
        out += i + 2 < data.size() ? kAlphabet[v & 63u] : '=';
    }
    return out;
}

std::vector<std::uint8_t> decodeBase64(const std::string& text) {
    auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+' || c == '-') return 62;
        if (c == '/' || c == '_') return 63;
        return -1;
    };
    std::vector<std::uint8_t> out;
    out.reserve(text.size() * 3 / 4);
    std::uint32_t acc = 0;
    int bits = 0;
    for (char c : text) {
        if (c == '=' ) break;
        if (std::isspace(static_cast<unsigned char>(c))) continue;
        const int v = value(c);
        if (v < 0) throw MeshError("The embedded image is not valid base64");
        acc = (acc << 6u) | static_cast<std::uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<std::uint8_t>((acc >> static_cast<unsigned>(bits)) & 0xffu));
        }
    }
    return out;
}

}  // namespace modeler::mesh
