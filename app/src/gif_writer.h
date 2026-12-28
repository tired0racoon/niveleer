// An animated GIF writer for turntables: one palette for the whole animation
// (median cut over all frames), ordered dithering that stays put from frame to
// frame, and only the changed part of each frame stored (the rest transparent).
// SPDX-License-Identifier: MIT
#pragma once

#include <QImage>
#include <QSize>
#include <QString>

#include <vector>

namespace modeler::app {

class GifWriter {
public:
    // Frames are scaled to `size`; fps sets the frame delay (GIF counts in 1/100 s).
    void begin(const QSize& size, int fps, bool loop = true);
    void addFrame(const QImage& frame);
    // Encodes and writes the file; false when nothing could be written.
    bool write(const QString& path);
    int frameCount() const { return int(frames_.size()); }

private:
    QSize size_;
    int delay_ = 4;
    bool loop_ = true;
    std::vector<QImage> frames_;  // RGB888, kept until write()
};

}  // namespace modeler::app
