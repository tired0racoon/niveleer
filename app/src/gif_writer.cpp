// SPDX-License-Identifier: MIT
#include "gif_writer.h"

#include <QFile>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>

namespace modeler::app {

namespace {

constexpr int kColors = 255;       // palette entries for pictures
constexpr uint8_t kClear = 255;    // the transparent index
constexpr int kLutBits = 6;        // bits per channel of the colour lookup
constexpr int kKeep = 12;          // a pixel this close to what is shown stays as it is

struct Rgb {
    uint8_t r, g, b;
};

// Median cut over a 5-bit histogram, colours from the true means.
std::vector<Rgb> medianCut(const std::vector<QImage>& frames) {
    struct Bin {
        double n = 0, r = 0, g = 0, b = 0;
    };
    std::vector<Bin> hist(32768);
    for (const QImage& img : frames)
        for (int y = 0; y < img.height(); y += 2) {
            const uchar* row = img.constScanLine(y);
            for (int x = (y / 2) & 1; x < img.width(); x += 2) {
                const uchar* p = row + 3 * x;
                Bin& h = hist[(p[0] >> 3) << 10 | (p[1] >> 3) << 5 | (p[2] >> 3)];
                h.n += 1, h.r += p[0], h.g += p[1], h.b += p[2];
            }
        }
    std::vector<int> used;
    for (int i = 0; i < 32768; ++i)
        if (hist[i].n > 0) used.push_back(i);
    struct Box {
        int from, to;  // range in `used`
        double n;
        int axis, range;
    };
    auto channel = [](int bin, int axis) { return axis == 0 ? bin >> 10 : axis == 1 ? (bin >> 5) & 31 : bin & 31; };
    auto measure = [&](Box& b) {
        int lo[3] = {31, 31, 31}, hi[3] = {0, 0, 0};
        b.n = 0;
        for (int i = b.from; i < b.to; ++i) {
            b.n += hist[used[i]].n;
            for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], channel(used[i], a)), hi[a] = std::max(hi[a], channel(used[i], a));
        }
        b.axis = 0;
        for (int a = 1; a < 3; ++a)
            if (hi[a] - lo[a] > hi[b.axis] - lo[b.axis]) b.axis = a;
        b.range = hi[b.axis] - lo[b.axis];
    };
    std::vector<Box> boxes;
    if (!used.empty()) {
        boxes.push_back({0, int(used.size()), 0, 0, 0});
        measure(boxes.back());
    }
    while (int(boxes.size()) < kColors) {
        int pick = -1;
        double best = 0;
        for (int i = 0; i < int(boxes.size()); ++i) {
            const Box& b = boxes[i];
            if (b.to - b.from < 2 || b.range == 0) continue;
            const double score = b.range * std::sqrt(b.n);
            if (score > best) best = score, pick = i;
        }
        if (pick < 0) break;
        Box b = boxes[pick];
        std::sort(used.begin() + b.from, used.begin() + b.to,
                  [&](int x, int y) { return channel(x, b.axis) < channel(y, b.axis); });
        double half = b.n / 2, run = 0;
        int cut = b.from + 1;
        for (int i = b.from; i < b.to - 1; ++i) {
            run += hist[used[i]].n;
            cut = i + 1;
            if (run >= half) break;
        }
        Box a{b.from, cut, 0, 0, 0}, c{cut, b.to, 0, 0, 0};
        measure(a);
        measure(c);
        boxes[pick] = a;
        boxes.push_back(c);
    }
    std::vector<Rgb> pal;
    for (const Box& b : boxes) {
        double n = 0, r = 0, g = 0, bl = 0;
        for (int i = b.from; i < b.to; ++i) {
            const Bin& h = hist[used[i]];
            n += h.n, r += h.r, g += h.g, bl += h.b;
        }
        if (n > 0) pal.push_back({uint8_t(std::lround(r / n)), uint8_t(std::lround(g / n)), uint8_t(std::lround(bl / n))});
    }
    if (pal.empty()) pal.push_back({0, 0, 0});
    return pal;
}

// Nearest palette entry for every colour at kLutBits per channel.
std::vector<uint8_t> lookup(const std::vector<Rgb>& pal) {
    const int n = 1 << kLutBits, shift = 8 - kLutBits;
    std::vector<uint8_t> lut(std::size_t(n) * n * n);
    for (int r = 0; r < n; ++r)
        for (int g = 0; g < n; ++g)
            for (int b = 0; b < n; ++b) {
                const int cr = (r << shift) + (1 << shift) / 2, cg = (g << shift) + (1 << shift) / 2, cb = (b << shift) + (1 << shift) / 2;
                int best = 0, bestD = 1 << 30;
                for (int i = 0; i < int(pal.size()); ++i) {
                    const int dr = cr - pal[i].r, dg = cg - pal[i].g, db = cb - pal[i].b;
                    const int d = 2 * dr * dr + 4 * dg * dg + db * db;
                    if (d < bestD) bestD = d, best = i;
                }
                lut[(std::size_t(r) * n + g) * n + b] = uint8_t(best);
            }
    return lut;
}

struct Bits {
    std::vector<uint8_t>& out;
    uint32_t acc = 0;
    int n = 0;
    void put(uint32_t code, int bits) {
        acc |= code << n;
        n += bits;
        while (n >= 8) {
            out.push_back(uint8_t(acc & 255));
            acc >>= 8;
            n -= 8;
        }
    }
    void flush() {
        if (n > 0) out.push_back(uint8_t(acc & 255));
        acc = 0, n = 0;
    }
};

// GIF's variable-length LZW with 8-bit pixels.
std::vector<uint8_t> lzw(const std::vector<uint8_t>& px) {
    constexpr int minBits = 8, clear = 256, end = 257;
    std::vector<uint8_t> out;
    Bits bits{out};
    auto tree = std::make_unique<std::array<uint16_t, 256>[]>(4096);
    auto reset = [&] { std::memset(tree.get(), 0, sizeof(std::array<uint16_t, 256>) * 4096); };
    reset();
    int codeBits = minBits + 1, maxCode = end;
    bits.put(clear, codeBits);
    int cur = px.empty() ? 0 : px[0];
    for (std::size_t i = 1; i < px.size(); ++i) {
        const uint8_t next = px[i];
        if (uint16_t c = tree[cur][next]) {
            cur = c;
            continue;
        }
        bits.put(cur, codeBits);
        tree[cur][next] = uint16_t(++maxCode);
        if (maxCode >= (1 << codeBits)) ++codeBits;
        if (maxCode == 4095) {
            bits.put(clear, codeBits);
            reset();
            codeBits = minBits + 1;
            maxCode = end;
        }
        cur = next;
    }
    bits.put(cur, codeBits);
    bits.put(clear, codeBits);
    bits.put(end, minBits + 1);
    bits.flush();
    return out;
}

void put16(QByteArray& b, int v) {
    b.append(char(v & 255));
    b.append(char((v >> 8) & 255));
}

}  // namespace

void GifWriter::begin(const QSize& size, int fps, bool loop) {
    size_ = size;
    delay_ = std::max(2, int(std::lround(100.0 / std::max(1, fps))));
    loop_ = loop;
    frames_.clear();
}

void GifWriter::addFrame(const QImage& frame) {
    if (frame.isNull() || !size_.isValid()) return;
    QImage f = frame.size() == size_ ? frame : frame.scaled(size_, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    frames_.push_back(f.convertToFormat(QImage::Format_RGB888));
}

bool GifWriter::write(const QString& path) {
    if (frames_.empty()) return false;
    const int W = size_.width(), H = size_.height();
    const std::vector<Rgb> pal = medianCut(frames_);
    const std::vector<uint8_t> lut = lookup(pal);
    static const int bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    const double strength = 10;  // in 0..255 steps, about the palette's spacing

    QByteArray b;
    b.append("GIF89a");
    put16(b, W);
    put16(b, H);
    b.append(char(0xF7));  // a global table of 256 entries
    b.append(char(0));
    b.append(char(0));
    for (int i = 0; i < 256; ++i) {
        const Rgb c = i < int(pal.size()) ? pal[i] : Rgb{0, 0, 0};
        b.append(char(c.r));
        b.append(char(c.g));
        b.append(char(c.b));
    }
    if (loop_) {
        b.append("\x21\xFF\x0B", 3);
        b.append("NETSCAPE2.0");
        b.append("\x03\x01\x00\x00\x00", 5);
    }

    std::vector<uint8_t> shown(std::size_t(W) * H, 0), idx(std::size_t(W) * H);
    const int shift = 8 - kLutBits, n = 1 << kLutBits;
    for (std::size_t f = 0; f < frames_.size(); ++f) {
        const QImage& img = frames_[f];
        int x0 = W, y0 = H, x1 = -1, y1 = -1;
        for (int y = 0; y < H; ++y) {
            const uchar* row = img.constScanLine(y);
            for (int x = 0; x < W; ++x) {
                const uchar* p = row + 3 * x;
                const double off = ((bayer[y & 3][x & 3] + 0.5) / 16 - 0.5) * strength;
                auto q = [&](int v) { return std::clamp(int(std::lround(v + off)), 0, 255) >> shift; };
                const uint8_t i = lut[(std::size_t(q(p[0])) * n + q(p[1])) * n + q(p[2])];
                const std::size_t k = std::size_t(y) * W + x;
                uint8_t out = i;
                if (f > 0) {
                    const Rgb s = pal[shown[k]];
                    if (i == shown[k] || (std::abs(s.r - p[0]) <= kKeep && std::abs(s.g - p[1]) <= kKeep && std::abs(s.b - p[2]) <= kKeep))
                        out = kClear;
                }
                idx[k] = out;
                if (out != kClear) {
                    shown[k] = out;
                    x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
                }
            }
        }
        if (x1 < 0) x0 = y0 = x1 = y1 = 0;  // nothing changed: one transparent pixel
        const int w = x1 - x0 + 1, h = y1 - y0 + 1;
        std::vector<uint8_t> sub(std::size_t(w) * h);
        for (int y = 0; y < h; ++y)
            std::memcpy(&sub[std::size_t(y) * w], &idx[std::size_t(y + y0) * W + x0], std::size_t(w));
        // Graphic control: keep the previous frame under this one, index 255 transparent.
        b.append("\x21\xF9\x04", 3);
        b.append(char((1 << 2) | (f > 0 ? 1 : 0)));
        put16(b, delay_);
        b.append(char(kClear));
        b.append(char(0));
        b.append(char(0x2C));
        put16(b, x0);
        put16(b, y0);
        put16(b, w);
        put16(b, h);
        b.append(char(0));
        b.append(char(8));
        const std::vector<uint8_t> data = lzw(sub);
        for (std::size_t i = 0; i < data.size(); i += 255) {
            const int len = int(std::min<std::size_t>(255, data.size() - i));
            b.append(char(len));
            b.append(reinterpret_cast<const char*>(data.data() + i), len);
        }
        b.append(char(0));
    }
    b.append(char(0x3B));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    return file.write(b) == b.size();
}

}  // namespace modeler::app
