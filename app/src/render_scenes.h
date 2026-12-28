// Demo scenes for the render mode: a garage workbench, an office desk, a
// kitchen table, a living-room wall and a garage wall, built in millimetres
// from shapes made in code, so a part is shown at its true size. Size
// references (pencil, mug, ruler, screwdriver, wall switch, socket) can be
// switched on to show how big the part is. Scene objects are display only:
// they never enter the document and are never picked.
// SPDX-License-Identifier: MIT
#pragma once

#include "viewport.h"

#include <Bnd_Box.hxx>
#include <TopoDS_Shape.hxx>

#include <QPixmap>
#include <QString>

#include <vector>

namespace modeler::app::scenes {

// How a scene holds the model.
struct Info {
    QString id;           // "desk", "workbench", "kitchen", "living-wall", "garage-wall"
    const char* label;    // English, translated in the "RenderScenes" context
    bool wall = false;    // false: the model stands on a table top
    double surfaceZ = 0;  // table scenes: height of the table top above the floor (mm)
    double mountZ = 0;    // wall scenes: height of the model's centre above the floor (mm)
    // Where the model may stand: the table top (x0..x1, y0..y1), or the
    // free stretch of the wall (x0..x1, z from y0 to y1).
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    QString environment;  // light preset that suits the scene
    double exposure = 0;  // stops added to the user's brightness
    double sun = 20;      // strength of the sun light through the window
};

// Every scene, in the order the panel shows them.
const std::vector<Info>& all();
// The scene with this id, or nullptr ("" and "none" are the plain studio).
const Info* find(const QString& id);
QString label(const Info& info);  // translated

struct Part {
    TopoDS_Shape shape;  // world coordinates (mm): floor z = 0, wall face y = 0, camera on the -y side
    Viewport::SurfaceLook look;
    bool reference = false;  // a size reference (toggled by the panel)
};

// The scene's objects around a model whose placed bounding box is `model`.
// References are laid out beside the model so they stay in the picture.
// `partLuminance` (linear, 0..1) lets a wall that is as light as the part turn a darker paint.
std::vector<Part> build(const Info& info, const Bnd_Box& model, bool references, float partLuminance = 0.5f);

// A small picture of the scene for the panel's picker, drawn in code.
QPixmap thumbnail(const QString& id, const QSize& size);

}  // namespace modeler::app::scenes
