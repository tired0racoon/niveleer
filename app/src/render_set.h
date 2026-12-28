// Publication pictures in one go: a cover in the demo scene, studio views
// (iso, front, top, back), a turntable (MP4 and GIF, or PNG frames where no
// MP4 encoder is available) and a print-orientation picture with the overhangs marked.
// Used by `niveleer --render-set` and by a publication panel.
// SPDX-License-Identifier: MIT
#pragma once

#include <QSize>
#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

namespace modeler::app {

class RenderPanel;

struct RenderSetRequest {
    QString scene;                // a scene id (render_scenes.h), "studio" for none; empty: the design's own setting
    QSize size{1920, 1440};       // stills; see renderSetSizes()
    int frames = 512;             // path-tracing passes per still
    bool cover = true;            // the picture in the scene
    bool studioViews = true;      // iso, front, top, back on the studio floor
    bool turntable = true;        // one turn around the model
    QSize turntableSize{960, 720};
    int turntableFrames = 72;     // pictures in one turn
    int turntableSamples = 48;    // passes per turntable picture
    int turntableFps = 24;
    bool keepTurntableFrames = false;  // PNG frames besides the MP4 (always written when the MP4 fails)
    bool turntableGif = true;     // an animated GIF of the turn as well (catalogues that take no video)
    int gifWidth = 800;           // the GIF's width; its height follows the turntable's shape
    bool orientation = true;      // print orientation with the overhangs in red
    double overhangAngle = 45;    // degrees from vertical
    bool edgeLines = false;       // thin dark outlines and sharp edges on the studio views
    bool label = true;            // a small "3D render" mark in the corner (catalogues ask for it)
    QString labelText = QStringLiteral("3D render");
    QString outDir;
    QString baseName = QStringLiteral("model");
};

struct RenderSetFile {
    // cover, view-iso, view-front, view-top, view-back, turntable-video,
    // turntable-gif, turntable-frame, orientation
    QString kind;
    QString path;
};

struct RenderSetResult {
    bool ok = false;  // every requested picture was made
    std::vector<RenderSetFile> files;
    QStringList warnings;
};

// Common picture sizes for catalogues.
struct RenderSetSize {
    const char* id;     // "4:3", "1:1", "16:9"
    QSize size;
};
const std::vector<RenderSetSize>& renderSetSizes();

// done/total count pictures; return false to stop.
using RenderSetProgress = std::function<bool(int done, int total, const QString& what)>;

// Renders the set with the panel's view (entering render mode if needed) and
// restores the view afterwards. The design's render settings are not changed.
RenderSetResult renderSet(RenderPanel& panel, const RenderSetRequest& request, const RenderSetProgress& progress = {});

}  // namespace modeler::app
