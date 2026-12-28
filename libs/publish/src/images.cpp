// Image sizes from file headers, without decoding the pictures.
// SPDX-License-Identifier: MIT
#include "modeler/publish/package.h"

#include <fstream>

namespace modeler::publish {

namespace {

unsigned be16(const std::string& b, std::size_t i) {
    return (static_cast<unsigned char>(b[i]) << 8) | static_cast<unsigned char>(b[i + 1]);
}
unsigned long be32(const std::string& b, std::size_t i) {
    return (static_cast<unsigned long>(be16(b, i)) << 16) | be16(b, i + 2);
}
unsigned le16(const std::string& b, std::size_t i) {
    return static_cast<unsigned char>(b[i]) | (static_cast<unsigned char>(b[i + 1]) << 8);
}
unsigned long le24(const std::string& b, std::size_t i) {
    return le16(b, i) | (static_cast<unsigned long>(static_cast<unsigned char>(b[i + 2])) << 16);
}

}  // namespace

const std::vector<std::string>& imageKinds() {
    static const std::vector<std::string> kinds = {"cover", "photo", "view", "orientation", "turntable"};
    return kinds;
}

std::optional<ImageInfo> probeImageBytes(const std::string& b) {
    // PNG: signature, then the IHDR chunk with width and height.
    if (b.size() >= 24 && b.compare(0, 8, "\x89PNG\r\n\x1a\n", 8) == 0 && b.compare(12, 4, "IHDR") == 0)
        return ImageInfo{static_cast<int>(be32(b, 16)), static_cast<int>(be32(b, 20)), "png"};
    // JPEG: walk the segments to the first start-of-frame.
    if (b.size() >= 4 && static_cast<unsigned char>(b[0]) == 0xFF && static_cast<unsigned char>(b[1]) == 0xD8) {
        std::size_t i = 2;
        while (i + 9 < b.size()) {
            if (static_cast<unsigned char>(b[i]) != 0xFF) return std::nullopt;
            const unsigned char marker = static_cast<unsigned char>(b[i + 1]);
            if (marker == 0xFF) {
                ++i;
                continue;
            }
            if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) {
                i += 2;
                continue;
            }
            const unsigned len = be16(b, i + 2);
            const bool sof = marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC;
            if (sof) return ImageInfo{static_cast<int>(be16(b, i + 7)), static_cast<int>(be16(b, i + 5)), "jpeg"};
            if (len < 2) return std::nullopt;
            i += 2 + len;
        }
        return std::nullopt;
    }
    // WebP: RIFF container with a VP8, VP8L or VP8X chunk.
    if (b.size() >= 30 && b.compare(0, 4, "RIFF") == 0 && b.compare(8, 4, "WEBP") == 0) {
        if (b.compare(12, 4, "VP8X") == 0)
            return ImageInfo{static_cast<int>(le24(b, 24) + 1), static_cast<int>(le24(b, 27) + 1), "webp"};
        if (b.compare(12, 4, "VP8L") == 0 && static_cast<unsigned char>(b[20]) == 0x2F) {
            const unsigned long bits = static_cast<unsigned long>(static_cast<unsigned char>(b[21])) |
                                       (static_cast<unsigned long>(static_cast<unsigned char>(b[22])) << 8) |
                                       (static_cast<unsigned long>(static_cast<unsigned char>(b[23])) << 16) |
                                       (static_cast<unsigned long>(static_cast<unsigned char>(b[24])) << 24);
            return ImageInfo{static_cast<int>((bits & 0x3FFF) + 1), static_cast<int>(((bits >> 14) & 0x3FFF) + 1), "webp"};
        }
        if (b.compare(12, 4, "VP8 ") == 0)
            return ImageInfo{static_cast<int>(le16(b, 26) & 0x3FFF), static_cast<int>(le16(b, 28) & 0x3FFF), "webp"};
    }
    return std::nullopt;
}

std::optional<ImageInfo> probeImage(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return std::nullopt;
    // Large EXIF blocks come before the frame header in camera JPEGs.
    std::string head(256 * 1024, '\0');
    f.read(head.data(), static_cast<std::streamsize>(head.size()));
    head.resize(static_cast<std::size_t>(f.gcount()));
    return probeImageBytes(head);
}

}  // namespace modeler::publish
