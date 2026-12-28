// SPDX-License-Identifier: MIT
#include "render_set.h"

#include "render_panel.h"
#include "render_scenes.h"
#include "gif_writer.h"
#include "video_writer.h"
#include "viewport.h"

#include <QCoreApplication>
#include <QDir>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace modeler::app {

namespace {

// A small mark in the bottom-right corner, so the picture is not taken for a
// photo of a print.
void drawLabel(QImage& img, const QString& text) {
    if (text.isEmpty()) return;
    QPainter g(&img);
    g.setRenderHint(QPainter::Antialiasing);
    g.setRenderHint(QPainter::TextAntialiasing);
    QFont f = g.font();
    f.setPixelSize(std::max(11, img.height() / 48));
    f.setBold(true);
    g.setFont(f);
    const QFontMetrics fm(f);
    const int pad = f.pixelSize() / 2, margin = f.pixelSize();
    const QRect t = fm.boundingRect(text);
    const QRectF box(img.width() - margin - t.width() - 2 * pad, img.height() - margin - fm.height() - pad,
                     t.width() + 2 * pad, fm.height() + pad);
    QPainterPath p;
    p.addRoundedRect(box, pad * 0.8, pad * 0.8);
    g.fillPath(p, QColor(20, 20, 22, 150));
    g.setPen(QColor(255, 255, 255, 230));
    g.drawText(box, Qt::AlignCenter, text);
}

// The legend of the print-orientation picture, top left.
void drawLegend(QImage& img, const QString& title, const QString& line) {
    QPainter g(&img);
    g.setRenderHint(QPainter::Antialiasing);
    QFont f = g.font();
    f.setPixelSize(std::max(12, img.height() / 40));
    g.setFont(f);
    const QFontMetrics fm(f);
    const int pad = f.pixelSize() / 2, m = f.pixelSize();
    const int sw = fm.height();
    const int w = std::max(fm.horizontalAdvance(title), sw + pad + fm.horizontalAdvance(line)) + 2 * pad;
    const QRectF box(m, m, w, 2 * fm.height() + 3 * pad);
    QPainterPath p;
    p.addRoundedRect(box, pad, pad);
    g.fillPath(p, QColor(255, 255, 255, 210));
    g.setPen(QColor(30, 30, 32));
    QFont b = f;
    b.setBold(true);
    g.setFont(b);
    g.drawText(QPointF(box.left() + pad, box.top() + pad + fm.ascent()), title);
    g.setFont(f);
    const QRectF swatch(box.left() + pad, box.top() + 2 * pad + fm.height(), sw, sw);
    g.fillRect(swatch, QColor(214, 26, 20));
    g.drawText(QPointF(swatch.right() + pad, swatch.top() + fm.ascent()), line);
}

}  // namespace

const std::vector<RenderSetSize>& renderSetSizes() {
    static const std::vector<RenderSetSize> v = {
        {"4:3", QSize(1920, 1440)},
        {"1:1", QSize(1600, 1600)},
        {"16:9", QSize(1920, 1080)},
    };
    return v;
}

RenderSetResult renderSet(RenderPanel& panel, const RenderSetRequest& rq, const RenderSetProgress& progress) {
    RenderSetResult result;
    Viewport* view = panel.viewport();
    if (!view || rq.outDir.isEmpty() || !rq.size.isValid()) {
        result.warnings << QStringLiteral("Nothing to render: no view, folder or size.");
        return result;
    }
    if (!QDir().mkpath(rq.outDir)) {
        result.warnings << QStringLiteral("The folder %1 could not be made.").arg(QDir::toNativeSeparators(rq.outDir));
        return result;
    }
    const bool wasOn = view->renderMode();
    const occ::handle<Graphic3d_Camera> modelling = view->cameraCopy();  // the user's orbit outside the render mode
    if (!wasOn) {
        view->setRenderMode(true);
        panel.activate();
    }
    const Viewport::RenderLook original = view->renderLook();
    const occ::handle<Graphic3d_Camera> camera = view->cameraCopy();
    const occ::handle<Graphic3d_Camera> aimed = view->aimedCamera();

    const bool edgeLines = rq.edgeLines || original.edges;
    Viewport::RenderLook scene = original;
    if (rq.scene == QLatin1String("studio") || rq.scene == QLatin1String("none")) scene.scene.clear();
    else if (!rq.scene.isEmpty()) scene.scene = rq.scene;
    const scenes::Info* info = scenes::find(scene.scene);
    if (!rq.scene.isEmpty() && !info && !scene.scene.isEmpty())
        result.warnings << QStringLiteral("Unknown scene \"%1\": the studio is used.").arg(rq.scene);
    if (info && rq.scene != original.scene) scene.environment = info->environment;
    scene.placed = false;
    scene.overhangs = false;

    // Studio pictures: the model stands on the side chosen for the table; a
    // wall scene's side is its back, so there the model stays as designed.
    Viewport::RenderLook studio = scene;
    const bool tableSide = info && !info->wall;
    studio.scene.clear();
    studio.placed = tableSide && scene.placement.hasSide;
    studio.floor = true;
    studio.environment = QStringLiteral("product");  // key, fill and rim light on a seamless sweep
    studio.lightTurn = 0;
    studio.exposure = 0;

    const int total = (rq.cover ? 1 : 0) + (rq.studioViews ? 4 : 0) + (rq.turntable ? rq.turntableFrames : 0) + (rq.orientation ? 1 : 0);
    int done = 0;
    bool stopped = false;
    auto tick = [&](const QString& what) {
        ++done;
        if (progress && !progress(done, total, what)) stopped = true;
        QCoreApplication::processEvents();
    };
    const QString base = QDir(rq.outDir).filePath(rq.baseName);
    const double aspect = double(rq.size.width()) / rq.size.height();
    auto still = [&](const QString& kind, const QString& suffix, const std::function<void(QImage&)>& decorate = {}) {
        if (stopped) return;
        QImage img = view->renderImage(rq.size.width(), rq.size.height(), std::max(1, rq.frames));
        if (img.isNull()) {
            result.warnings << QStringLiteral("The %1 picture could not be rendered.").arg(kind);
        } else {
            if (decorate) decorate(img);
            if (rq.label) drawLabel(img, rq.labelText);
            const QString path = base + suffix + ".png";
            if (img.save(path)) result.files.push_back({kind, path});
            else result.warnings << QStringLiteral("Could not write %1.").arg(QDir::toNativeSeparators(path));
        }
        tick(kind);
    };

    if (rq.cover) {
        view->setRenderLook(scene);
        view->aimRenderCamera(Viewport::RenderShot::Scene, aspect);
        still("cover", "-cover");
    }
    if (rq.studioViews && !stopped) {
        view->setRenderLook(studio);
        const std::pair<Viewport::RenderShot, const char*> shots[] = {{Viewport::RenderShot::Iso, "iso"},
                                                                      {Viewport::RenderShot::Front, "front"},
                                                                      {Viewport::RenderShot::Top, "top"},
                                                                      {Viewport::RenderShot::Back, "back"}};
        for (const auto& [shot, name] : shots) {
            view->aimRenderCamera(shot, aspect);
            std::function<void(QImage&)> edges;
            if (edgeLines)
                edges = [&](QImage& img) {
                    // Engineering look: thin dark outlines and sharp edges over the picture.
                    QPainter g(&img);
                    g.setRenderHint(QPainter::Antialiasing);
                    g.setPen(QPen(QColor(24, 24, 28, 210), std::max(1.0, img.height() / 720.0), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                    for (const QPolygonF& l : view->renderEdgeLines(img.size())) g.drawPolyline(l);
                };
            still(QStringLiteral("view-%1").arg(name), QStringLiteral("-%1").arg(name), edges);
        }
    }
    if (rq.turntable && rq.turntableFrames > 0 && !stopped) {
        view->setRenderLook(studio);
        const QSize ts = rq.turntableSize.isValid() ? rq.turntableSize : rq.size;
        const double ta = double(ts.width()) / ts.height();
        VideoWriter video;
        const QString videoPath = base + "-turntable.mp4";
        const bool mp4 = video.open(videoPath, ts.width(), ts.height(), std::max(1, rq.turntableFps));
        if (!mp4) result.warnings << QStringLiteral("No MP4 encoder here: the turntable is written as PNG frames.");
        const QString frameDir = base + "-turntable";
        if (!mp4 || rq.keepTurntableFrames) QDir().mkpath(frameDir);
        GifWriter gif;
        if (rq.turntableGif) {
            const int gw = std::min(std::max(64, rq.gifWidth), ts.width());
            gif.begin(QSize(gw, std::max(16, int(std::lround(gw / ta)))), std::max(1, rq.turntableFps));
        }
        int written = 0;
        for (int i = 0; i < rq.turntableFrames && !stopped; ++i) {
            view->aimRenderCamera(Viewport::RenderShot::Scene, ta, 360.0 * i / rq.turntableFrames);
            QImage img = view->renderImage(ts.width(), ts.height(), std::max(1, rq.turntableSamples));
            if (!img.isNull()) {
                if (rq.label) drawLabel(img, rq.labelText);
                if (mp4) video.addFrame(img);
                if (rq.turntableGif) gif.addFrame(img);
                if (!mp4 || rq.keepTurntableFrames) {
                    const QString path = QDir(frameDir).filePath(QStringLiteral("frame-%1.png").arg(i, 3, 10, QLatin1Char('0')));
                    if (img.save(path)) result.files.push_back({"turntable-frame", path});
                }
                ++written;
            }
            tick(QStringLiteral("turntable"));
        }
        if (mp4) {
            video.close();
            if (written > 0) result.files.push_back({"turntable-video", videoPath});
        }
        if (rq.turntableGif && written > 0) {
            const QString gifPath = base + "-turntable.gif";
            if (gif.write(gifPath)) result.files.push_back({"turntable-gif", gifPath});
            else result.warnings << QStringLiteral("Could not write %1.").arg(QDir::toNativeSeparators(gifPath));
        }
        if (written < rq.turntableFrames) result.warnings << QStringLiteral("The turntable is incomplete.");
    }
    if (rq.orientation && !stopped) {
        Viewport::RenderLook print = studio;
        print.placed = true;
        if (!tableSide) print.placement = Viewport::ScenePlacement{};  // the model's own flat bottom
        print.placement.shiftX = print.placement.shiftY = 0;
        print.overhangs = true;
        print.overhangAngle = rq.overhangAngle;
        view->setRenderLook(print);
        view->aimRenderCamera(Viewport::RenderShot::Low, aspect);
        const QString title = QCoreApplication::translate("RenderSet", "Print orientation");
        const QString line = QCoreApplication::translate("RenderSet", "Overhangs steeper than %1° from vertical").arg(rq.overhangAngle);
        still("orientation", "-orientation", [&](QImage& img) { drawLegend(img, title, line); });
    }

    view->setRenderLook(original);
    view->restoreCamera(camera, aimed.IsNull() ? camera : aimed);
    if (!wasOn) {
        view->setRenderMode(false);
        view->restoreCamera(modelling);
    }
    view->update();
    result.ok = !stopped && done == total && result.files.size() >= std::size_t(total > 0 ? 1 : 0) &&
                std::none_of(result.warnings.begin(), result.warnings.end(),
                             [](const QString& w) { return w.startsWith("The ") || w.startsWith("Could"); });
    return result;
}

}  // namespace modeler::app
