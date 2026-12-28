// The drawing kit of the command icons. One style for all of them: solid
// shapes with a dark outline, light from the top left, the material in three
// greys and the part that shows what the command does in three blues. Red is
// kept for what is taken away, and nothing else has a colour of its own.
//
// Icons are drawn on a 64 x 64 canvas. Original artwork of this project (MIT).
// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QHash>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QString>

#include <functional>
#include <initializer_list>

namespace modeler::app::icons {

using Draw = std::function<void(QPainter&)>;
using Drawings = QHash<QString, Draw>;

// The colours of the theme in effect; set before each drawing runs.
struct Palette {
    QColor outline;
    QColor top, left, right;           // material: lit, half lit, in shade
    QColor accTop, accLeft, accRight;  // the same three for the accent
    QColor accent;                     // accent lines and arrows
    QColor cut;                        // what is taken away
    QColor hole;                       // inside of a hole or a box
    QColor paper;                      // sheets, screens
};
Palette palette(bool dark);
extern Palette pal;

// An icon drawn when it is shown, in the colours of the theme in effect, so
// it follows a theme switch without being set again.
QIcon drawn(Draw draw);

// ----- Lines -----
constexpr double kLine = 2.5;  // outline of a shape
QPen outline(double w = kLine);
QPen stroke(const QColor& c, double w = 4.5);  // round ends

// ----- Shapes -----
void poly(QPainter& p, std::initializer_list<QPointF> pts, const QColor& fill, const QPen& pen = outline());
void ball(QPainter& p, QPointF c, double r, const QColor& fill);  // a small knob or point
// A thick rod along a path: the solid counterpart of a line.
void tube(QPainter& p, const QPainterPath& path, const QColor& fill, double w = 5);
void tube(QPainter& p, QPointF a, QPointF b, const QColor& fill, double w = 5);
void dashes(QPainter& p, const QPainterPath& path, const QColor& c, double w = 3);
void dashes(QPainter& p, QPointF a, QPointF b, const QColor& c, double w = 3);
// A solid arrow from one point to another; `w` is the width of its shaft.
void arrow(QPainter& p, QPointF from, QPointF to, const QColor& color, double w = 5);
void doubleArrow(QPainter& p, QPointF a, QPointF b, const QColor& color, double w = 4);
// The arrow head alone, its tip at `tip`, pointing along `degrees` (0 = right, 90 = up).
void head(QPainter& p, QPointF tip, double degrees, const QColor& color, double size = 13);

// Three shades of one material.
struct Tone {
    QColor top, left, right;
};
Tone grey();
Tone blue();

// A box seen from the front corner: x runs right and down, y right and up,
// z up. Units are pixels along the screen's x axis.
struct Iso {
    QPointF o;  // where (0, 0, 0) is
    QPointF at(double x, double y, double z = 0) const { return o + QPointF(x + y, (x - y) * 0.5 - z); }
};
void box(QPainter& p, const Iso& iso, double x, double y, double z, double dx, double dy, double dz, const Tone& t);

// The cube most model icons start from; cx, cy: its centre, s: half its width.
struct Cube {
    QPointF top, left, right, centre, bottom, bl, br;
};
Cube cubeAt(double cx, double cy, double s);
Cube bigCube();
void drawCube(QPainter& p, const Cube& c, const Tone& t);
void drawCube(QPainter& p, const Cube& c);

void cylinder(QPainter& p, double cx, double top, double bottom, double rx, double ry, const Tone& t);
void sphere(QPainter& p, QPointF c, double r, const Tone& t);
void page(QPainter& p);
void pointer(QPainter& p, QPointF tip, double size, const QColor& fill);  // a mouse pointer
void spark(QPainter& p, QPointF c, double r, const QColor& fill);         // a four-pointed star

// ----- The drawings, by topic -----
void addModelIcons(Drawings& d);   // icons.cpp: files, solids, surfaces, view, values
void addSketchIcons(Drawings& d);  // icons_sketch.cpp: sketch tools, constraints, options
void addPrintIcons(Drawings& d);   // icons_print.cpp: printing, checks, appearance, publishing, AI

}  // namespace modeler::app::icons
