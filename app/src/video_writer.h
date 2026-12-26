// MP4 (H.264) recording of the application window, used for demos. Uses the
// Media Foundation encoder that ships with Windows; elsewhere open() fails.
// SPDX-License-Identifier: MIT
#pragma once

#include <QImage>
#include <QString>

#include <memory>

namespace modeler::app {

class VideoWriter {
public:
    VideoWriter();
    ~VideoWriter();

    // Frames are scaled to width x height (rounded down to even numbers).
    bool open(const QString& path, int width, int height, int fps);
    void addFrame(const QImage& image);
    void repeatLastFrame(int count);
    void close();
    bool isOpen() const;
    int frameCount() const;
    int fps() const;

    // Decodes frame `index` of a video file (for checking a recording).
    static QImage readFrame(const QString& path, int index);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

}  // namespace modeler::app
