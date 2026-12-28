// SPDX-License-Identifier: MIT
#include "icons.h"

#include "descriptor_ui.h"
#include "icon_kit.h"

#include <QImage>
#include <QPixmap>

#include <cmath>
#include <string>

namespace modeler::app::icons {

namespace {

// Axis colours, as the arrows in the view have them (value icons only).
const QColor kDimX{0xd3, 0x2f, 0x2f};
const QColor kDimY{0x2e, 0x8b, 0x3e};
const QColor kDimZ{0x1e, 0x6f, 0xd8};

// A bent arrow: undo to the left, redo to the right.
void bentArrow(QPainter& p, bool left) {
    p.save();
    if (!left) {
        p.translate(64, 0);
        p.scale(-1, 1);
    }
    QPainterPath a;
    a.moveTo(4, 25);
    a.lineTo(24, 6);
    a.lineTo(24, 17);
    a.cubicTo(48, 15, 60, 30, 56, 56);
    a.cubicTo(50, 40, 40, 33, 24, 34);
    a.lineTo(24, 45);
    a.closeSubpath();
    p.setPen(outline(3));
    p.setBrush(pal.left);
    p.drawPath(a);
    p.restore();
}

// The two shapes of the boolean commands: a block and a round tool.
QPainterPath blockShape() {
    QPainterPath a;
    a.addRoundedRect(QRectF(5, 7, 36, 36), 3, 3);
    return a;
}
QPainterPath toolShape() {
    QPainterPath b;
    b.addEllipse(QPointF(40, 40), 18, 18);
    return b;
}

// A curved sheet without thickness: its left edge starts at (x, y), w wide.
QPainterPath sheetPath(double x, double y, double w, double d = 9) {
    QPainterPath s;
    s.moveTo(x, y + d);
    s.cubicTo(x + w * 0.3, y - 1, x + w * 0.6, y + d + 8, x + w, y + d - 3);
    s.lineTo(x + w + d, y - d);
    s.cubicTo(x + w * 0.6 + d, y + 3, x + w * 0.3 + d, y - d - 9, x + d, y - d + 3);
    s.closeSubpath();
    return s;
}
void sheet(QPainter& p, double x, double y, double w, const Tone& t, double d = 9) {
    QLinearGradient g(x, 0, x + w, 0);
    g.setColorAt(0, t.top);
    g.setColorAt(1, t.left);
    p.setPen(outline());
    p.setBrush(g);
    p.drawPath(sheetPath(x, y, w, d));
}

// Sliders: a grey rail with an accent knob.
void slider(QPainter& p, double y, double knob, double from = 6, double to = 58) {
    p.setPen(outline());
    p.setBrush(pal.left);
    p.drawRoundedRect(QRectF(from, y - 3, to - from, 6), 3, 3);
    ball(p, {knob, y}, 7, pal.accLeft);
}

void folder(QPainter& p, const QColor& front) {
    poly(p, {{5, 12}, {24, 12}, {30, 19}, {54, 19}, {54, 53}, {5, 53}}, pal.right);
    poly(p, {{5, 53}, {13, 28}, {61, 28}, {54, 53}}, front);
}

void plus(QPainter& p, QPointF c) {
    p.setPen(outline());
    p.setBrush(pal.accLeft);
    QPainterPath a, b;
    a.addRoundedRect(QRectF(c.x() - 12, c.y() - 4.5, 24, 9), 1.5, 1.5);
    b.addRoundedRect(QRectF(c.x() - 4.5, c.y() - 12, 9, 24), 1.5, 1.5);
    p.drawPath(a.united(b));
}

void disk(QPainter& p) {
    poly(p, {{7, 7}, {47, 7}, {57, 17}, {57, 57}, {7, 57}}, pal.left);
    poly(p, {{18, 7}, {43, 7}, {43, 24}, {18, 24}}, pal.accLeft);
    poly(p, {{15, 35}, {49, 35}, {49, 57}, {15, 57}}, pal.paper);
}

// A cube with one plane through it in the accent: axis 0 = X, 1 = Y, 2 = Z.
void cutCube(QPainter& p, int axis) {
    const Iso iso{{8, 42}};
    const double n = 24;
    Tone plane = blue();
    if (axis == 0) {
        box(p, iso, 0, 0, 0, n / 2, n, n, grey());
        poly(p, {iso.at(n / 2, 0, n), iso.at(n / 2, n, n), iso.at(n / 2, n, 0), iso.at(n / 2, 0, 0)}, plane.left);
    } else if (axis == 1) {
        box(p, iso, 0, n / 2, 0, n, n / 2, n, grey());
        poly(p, {iso.at(0, n / 2, n), iso.at(n, n / 2, n), iso.at(n, n / 2, 0), iso.at(0, n / 2, 0)}, plane.left);
    } else {
        box(p, iso, 0, 0, 0, n, n, n / 2, grey());
        poly(p, {iso.at(0, 0, n / 2), iso.at(n, 0, n / 2), iso.at(n, n, n / 2), iso.at(0, n, n / 2)}, plane.top);
    }
    // Where the removed half was.
    QPainterPath ghost;
    if (axis == 0) {
        ghost.moveTo(iso.at(n / 2, n, n));
        ghost.lineTo(iso.at(n, n, n));
        ghost.lineTo(iso.at(n, n, 0));
        ghost.lineTo(iso.at(n, 0, 0));
        ghost.lineTo(iso.at(n / 2, 0, 0));
    } else if (axis == 1) {
        ghost.moveTo(iso.at(0, n / 2, n));
        ghost.lineTo(iso.at(0, 0, n));
        ghost.lineTo(iso.at(0, 0, 0));
        ghost.lineTo(iso.at(n, 0, 0));
        ghost.lineTo(iso.at(n, n / 2, 0));
    } else {
        ghost.moveTo(iso.at(0, 0, n / 2));
        ghost.lineTo(iso.at(0, 0, n));
        ghost.lineTo(iso.at(0, n, n));
        ghost.lineTo(iso.at(n, n, n));
        ghost.lineTo(iso.at(n, n, n / 2));
    }
    dashes(p, ghost, pal.outline, 2);
}

void eye(QPainter& p, const QColor& white, const QColor& iris) {
    QPainterPath e;
    e.moveTo(4, 32);
    e.quadTo(32, 4, 60, 32);
    e.quadTo(32, 60, 4, 32);
    p.setPen(outline());
    p.setBrush(white);
    p.drawPath(e);
    ball(p, {32, 32}, 10, iris);
}

void strike(QPainter& p) {
    p.setPen(stroke(pal.cut, 6));
    p.drawLine(QPointF(11, 53), QPointF(53, 11));
}

// Dimension icons for the command panel: a box with the measured extent as a
// double arrow in the colour of its axis.
void dimBox(QPainter& p, const Cube& c) { drawCube(p, c, {pal.top, pal.left.lighter(110), pal.right.lighter(120)}); }

}  // namespace

void addModelIcons(Drawings& d) {
    // ----- Files and editing -----
    d["new"] = [](QPainter& p) {
        page(p);
        plus(p, {32, 39});
    };
    d["open"] = [](QPainter& p) { folder(p, pal.accLeft); };
    d["folder"] = [](QPainter& p) { folder(p, pal.left); };
    d["new_project"] = [](QPainter& p) {
        folder(p, pal.left);
        plus(p, {37, 40});
    };
    d["open_project"] = [](QPainter& p) {
        folder(p, pal.left);
        arrow(p, {36, 50}, {36, 4}, pal.accent, 6);
    };
    d["save"] = [](QPainter& p) { disk(p); };
    d["saveas"] = [](QPainter& p) {
        disk(p);
        // A pencil over the corner: under another name.
        poly(p, {{30, 60}, {33, 49}, {54, 28}, {62, 36}, {41, 57}}, pal.accTop);
        poly(p, {{30, 60}, {33, 49}, {41, 57}}, pal.paper);
    };
    d["import"] = [](QPainter& p) {
        const Iso iso{{8, 44}};
        box(p, iso, 0, 0, 0, 24, 24, 10, grey());
        poly(p, {iso.at(4, 4, 10), iso.at(20, 4, 10), iso.at(20, 20, 10), iso.at(4, 20, 10)}, pal.hole);
        arrow(p, {32, 2}, {32, 37}, pal.accent, 8);
    };
    d["export"] = [](QPainter& p) {
        drawCube(p, cubeAt(24, 40, 19));
        arrow(p, {33, 31}, {60, 4}, pal.accent, 7);
    };
    d["quit"] = [](QPainter& p) {
        poly(p, {{8, 6}, {38, 6}, {38, 58}, {8, 58}}, pal.hole);
        poly(p, {{8, 6}, {28, 13}, {28, 62}, {8, 58}}, pal.left);
        arrow(p, {32, 32}, {61, 32}, pal.accent, 7);
    };
    d["undo"] = [](QPainter& p) { bentArrow(p, true); };
    d["redo"] = [](QPainter& p) { bentArrow(p, false); };
    d["edit"] = [](QPainter& p) {
        poly(p, {{8, 56}, {12, 40}, {42, 10}, {54, 22}, {24, 52}}, pal.accTop);
        poly(p, {{8, 56}, {12, 40}, {24, 52}}, pal.paper);
        poly(p, {{36, 16}, {42, 10}, {54, 22}, {48, 28}}, pal.left);
    };
    d["rename"] = [](QPainter& p) {
        poly(p, {{5, 32}, {19, 14}, {59, 14}, {59, 50}, {19, 50}}, pal.left);
        ball(p, {19, 32}, 4, pal.paper);
        p.setPen(stroke(pal.accent, 5));
        p.drawLine(QPointF(41, 20), QPointF(41, 44));
        p.drawLine(QPointF(35, 19), QPointF(47, 19));
        p.drawLine(QPointF(35, 45), QPointF(47, 45));
    };
    d["delete"] = [](QPainter& p) {
        poly(p, {{13, 19}, {51, 19}, {47, 59}, {17, 59}}, pal.left);
        p.setPen(outline());
        for (double x : {25.0, 32.0, 39.0}) p.drawLine(QPointF(x, 27), QPointF(32 + (x - 32) * 0.85, 51));
        p.setBrush(pal.cut);
        p.drawRoundedRect(QRectF(24, 5, 16, 8), 3, 3);
        p.drawRoundedRect(QRectF(8, 11, 48, 8), 3, 3);
    };
    d["remove"] = [](QPainter& p) {
        drawCube(p, bigCube());
        p.setPen(stroke(pal.outline, 11));
        p.drawLine(QPointF(38, 38), QPointF(57, 57));
        p.drawLine(QPointF(57, 38), QPointF(38, 57));
        p.setPen(stroke(pal.cut, 6.5));
        p.drawLine(QPointF(38, 38), QPointF(57, 57));
        p.drawLine(QPointF(57, 38), QPointF(38, 57));
    };
    d["show"] = [](QPainter& p) { eye(p, pal.top, pal.accLeft); };
    d["hide"] = [](QPainter& p) {
        eye(p, pal.top, pal.right);
        strike(p);
    };
    d["hide-selected"] = [](QPainter& p) {
        QPainterPath ghost;
        const Cube c = bigCube();
        ghost.addPolygon(QPolygonF({c.top, c.right, c.br, c.bottom, c.bl, c.left, c.top}));
        p.setPen(Qt::NoPen);
        p.setBrush(pal.top);
        p.drawPath(ghost);
        dashes(p, ghost, pal.outline, 2.5);
        p.save();
        p.translate(13, 14);
        p.scale(0.6, 0.6);
        eye(p, pal.paper, pal.accLeft);
        p.restore();
    };
    d["suppress"] = [](QPainter& p) {
        p.setPen(stroke(pal.outline, 11));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(32, 32), 22, 22);
        p.drawLine(QPointF(17, 47), QPointF(47, 17));
        p.setPen(stroke(pal.left, 6));
        p.drawEllipse(QPointF(32, 32), 22, 22);
        p.drawLine(QPointF(17, 47), QPointF(47, 17));
    };
    d["marker"] = [](QPainter& p) {
        p.setPen(Qt::NoPen);
        p.setBrush(pal.accLeft);
        p.drawRoundedRect(QRectF(27, 6, 10, 56), 4, 4);
        poly(p, {{13, 5}, {51, 5}, {32, 25}}, pal.accLeft);
    };
    d["parameters"] = [](QPainter& p) {
        slider(p, 13, 21);
        slider(p, 32, 44);
        slider(p, 51, 29);
    };
    d["preferences"] = [](QPainter& p) {
        QPainterPath gear;
        for (int i = 0; i < 32; ++i) {
            const double a = (i - 0.5) * M_PI / 16, r = i % 4 < 2 ? 28 : 21;
            const QPointF q(32 + r * std::cos(a), 32 + r * std::sin(a));
            if (i) gear.lineTo(q);
            else gear.moveTo(q);
        }
        gear.closeSubpath();
        p.setPen(outline());
        p.setBrush(pal.left);
        p.drawPath(gear);
        ball(p, {32, 32}, 10, pal.accLeft);
    };
    d["plugins"] = [](QPainter& p) {
        // A puzzle piece, its knob in the accent.
        p.setPen(outline());
        p.setBrush(pal.accLeft);
        p.drawEllipse(QRectF(18, 3, 18, 20));
        p.drawEllipse(QRectF(41, 28, 20, 18));
        QPainterPath piece, bite;
        piece.addRoundedRect(QRectF(6, 17, 42, 42), 4, 4);
        bite.addEllipse(QRectF(-2, 29, 18, 18));
        p.setBrush(pal.left);
        p.drawPath(piece.subtracted(bite));
    };

    // ----- Solids -----
    d["box"] = [](QPainter& p) { drawCube(p, bigCube()); };
    d["body"] = d["box"];
    d["cylinder"] = [](QPainter& p) { cylinder(p, 32, 15, 50, 21, 9, grey()); };
    d["sphere"] = [](QPainter& p) { sphere(p, {32, 32}, 25, grey()); };
    d["cone"] = [](QPainter& p) {
        QPainterPath side;
        side.moveTo(32, 5);
        side.lineTo(10, 50);
        side.arcTo(QRectF(10, 41, 44, 18), 180, 180);
        side.closeSubpath();
        QLinearGradient g(10, 0, 54, 0);
        g.setColorAt(0, pal.top);
        g.setColorAt(1, pal.right);
        p.setPen(outline());
        p.setBrush(g);
        p.drawPath(side);
    };
    d["torus"] = [](QPainter& p) {
        QPainterPath ring;
        ring.setFillRule(Qt::OddEvenFill);
        ring.addEllipse(QRectF(4, 14, 56, 37));
        ring.addEllipse(QRectF(21, 26, 22, 11));
        QLinearGradient g(QPointF(14, 14), QPointF(48, 52));
        g.setColorAt(0, pal.top);
        g.setColorAt(1, pal.right);
        p.setPen(outline());
        p.setBrush(g);
        p.drawPath(ring);
    };
    d["sketch"] = [](QPainter& p) {
        // A drawing on a plane and the pencil that made it.
        poly(p, {{3, 43}, {32, 27}, {61, 43}, {32, 59}}, pal.top);
        p.setPen(stroke(pal.accent, 4));
        p.setBrush(Qt::NoBrush);
        p.drawPolygon(QPolygonF({QPointF(17, 43), QPointF(32, 35), QPointF(47, 43), QPointF(32, 51)}));
        poly(p, {{27, 38}, {28, 27}, {46, 4}, {56, 11}, {37, 34}}, pal.left);
        poly(p, {{27, 38}, {28, 27}, {37, 34}}, pal.accTop);
    };
    d["extrude"] = [](QPainter& p) {
        const Iso iso{{8, 47}};
        box(p, iso, 0, 0, 0, 24, 24, 17, {pal.accTop, pal.left, pal.right});
        arrow(p, {32, 31}, {32, 2}, pal.accent, 7);
    };
    d["revolve"] = [](QPainter& p) {
        cylinder(p, 32, 27, 50, 23, 9, grey());
        dashes(p, {32, 26}, {32, 62}, pal.outline, 2);
        QPainterPath turn;
        turn.arcMoveTo(QRectF(10, 4, 44, 17), 60);
        turn.arcTo(QRectF(10, 4, 44, 17), 60, 285);
        p.setPen(QPen(pal.accent, 5.5, Qt::SolidLine, Qt::FlatCap));
        p.setBrush(Qt::NoBrush);
        p.drawPath(turn);
        head(p, {43, 1}, 160, pal.accent, 14);
    };
    d["sweep"] = [](QPainter& p) {
        QPainterPath path;
        path.moveTo(15, 48);
        path.cubicTo(15, 14, 40, 42, 52, 12);
        QPen o(pal.outline, 21, Qt::SolidLine, Qt::FlatCap), f(pal.left, 16, Qt::SolidLine, Qt::FlatCap);
        p.setBrush(Qt::NoBrush);
        p.setPen(o);
        p.drawPath(path);
        p.setPen(f);
        p.drawPath(path);
        p.setPen(QPen(pal.top, 5, Qt::SolidLine, Qt::FlatCap));
        p.save();
        p.translate(-3, -1.5);
        p.drawPath(path);
        p.restore();
        p.setPen(outline());
        p.setBrush(pal.accLeft);
        p.drawEllipse(QPointF(15, 49), 10.5, 6);
        p.save();
        p.translate(52, 11);
        p.rotate(22);
        p.setBrush(pal.top);
        p.drawEllipse(QPointF(0, 0), 10, 5);
        p.restore();
    };
    d["loft"] = [](QPainter& p) {
        QPainterPath side;
        side.moveTo(5, 49);
        side.cubicTo(15, 38, 20, 28, 20, 13);
        side.lineTo(44, 13);
        side.cubicTo(44, 28, 49, 38, 59, 49);
        side.arcTo(QRectF(5, 40, 54, 18), 0, -180);
        QLinearGradient g(5, 0, 59, 0);
        g.setColorAt(0, pal.top);
        g.setColorAt(1, pal.right);
        p.setPen(Qt::NoPen);
        p.setBrush(g);
        p.drawPath(side);
        p.setPen(outline());
        p.setBrush(Qt::NoBrush);
        p.drawPath(side);
        p.setPen(stroke(pal.accent, 5));
        p.drawArc(QRectF(5, 40, 54, 18), 180 * 16, 180 * 16);
        p.setPen(outline());
        p.setBrush(pal.accTop);
        p.drawEllipse(QRectF(20, 7, 24, 12));
    };
    d["fillet"] = [](QPainter& p) {
        // A block whose front edge is rounded.
        const Iso iso{{8, 44}};
        box(p, iso, 0, 0, 0, 24, 24, 24, grey());
        QPainterPath band;
        band.moveTo(iso.at(14, 0, 24));
        band.lineTo(iso.at(14, 24, 24));
        band.quadTo(iso.at(24, 24, 24), iso.at(24, 24, 14));
        band.lineTo(iso.at(24, 0, 14));
        band.quadTo(iso.at(24, 0, 24), iso.at(14, 0, 24));
        // What the rounding takes off the corner.
        p.save();
        p.setCompositionMode(QPainter::CompositionMode_Clear);
        p.setPen(QPen(Qt::black, kLine + 1));
        p.setBrush(Qt::black);
        for (double y : {0.0, 24.0}) {
            QPainterPath corner(iso.at(14, y, 24));
            corner.lineTo(iso.at(24, y, 24));
            corner.lineTo(iso.at(24, y, 14));
            corner.quadTo(iso.at(24, y, 24), iso.at(14, y, 24));
            p.drawPath(corner);
        }
        p.restore();
        QLinearGradient g(iso.at(14, 12, 24), iso.at(24, 12, 14));
        g.setColorAt(0, pal.accTop);
        g.setColorAt(1, pal.accRight);
        p.setPen(outline());
        p.setBrush(g);
        p.drawPath(band);
    };
    d["chamfer"] = [](QPainter& p) {
        const Iso iso{{8, 44}};
        const double n = 24, c = 11;
        poly(p, {iso.at(0, 0, n), iso.at(n - c, 0, n), iso.at(n - c, n, n), iso.at(0, n, n)}, pal.top);
        poly(p, {iso.at(0, 0, n), iso.at(n - c, 0, n), iso.at(n, 0, n - c), iso.at(n, 0, 0), iso.at(0, 0, 0)}, pal.left);
        poly(p, {iso.at(n, 0, n - c), iso.at(n, n, n - c), iso.at(n, n, 0), iso.at(n, 0, 0)}, pal.right);
        poly(p, {iso.at(n - c, 0, n), iso.at(n - c, n, n), iso.at(n, n, n - c), iso.at(n, 0, n - c)}, pal.accLeft);
    };
    d["shell"] = [](QPainter& p) {
        const Iso iso{{8, 44}};
        box(p, iso, 0, 0, 0, 24, 24, 24, {pal.accLeft, pal.left, pal.right});
        poly(p, {iso.at(5, 5, 24), iso.at(19, 5, 24), iso.at(19, 19, 24), iso.at(5, 19, 24)}, pal.hole);
    };
    d["draft"] = [](QPainter& p) {
        poly(p, {{19, 14}, {37, 14}, {48, 52}, {8, 52}}, pal.left);
        poly(p, {{19, 14}, {28, 7}, {46, 7}, {37, 14}}, pal.top);
        poly(p, {{37, 14}, {46, 7}, {58, 44}, {48, 52}}, pal.accLeft);
        dashes(p, {58, 6}, {58, 34}, pal.accent, 3);
    };
    d["hole"] = [](QPainter& p) {
        const Iso iso{{8, 44}};
        box(p, iso, 0, 0, 0, 24, 24, 24, grey());
        p.setPen(outline());
        p.setBrush(pal.hole);
        p.drawEllipse(QPointF(32, 20), 11, 5.5);
        p.setPen(stroke(pal.accent, 4));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(32, 20), 11, 5.5);
    };

    // ----- Combining and arranging -----
    d["join"] = [](QPainter& p) {
        const QPainterPath whole = blockShape().united(toolShape());
        QLinearGradient g(QPointF(12, 12), QPointF(52, 52));
        g.setColorAt(0, pal.accTop);
        g.setColorAt(1, pal.accLeft);
        p.setPen(outline());
        p.setBrush(g);
        p.drawPath(whole);
    };
    d["combine"] = d["join"];
    d["cut"] = [](QPainter& p) {
        p.setPen(outline());
        p.setBrush(pal.left);
        p.drawPath(blockShape().subtracted(toolShape()));
        QPainterPath rim = toolShape();
        dashes(p, rim, pal.cut, 3.5);
    };
    d["intersect"] = [](QPainter& p) {
        p.setPen(outline());
        p.setBrush(pal.top);
        p.drawPath(blockShape());
        p.drawPath(toolShape());
        p.setBrush(pal.accLeft);
        p.drawPath(blockShape().intersected(toolShape()));
    };
    d["split"] = [](QPainter& p) {
        const Iso lo{{8, 49}};
        box(p, lo, 0, 0, 0, 24, 24, 10, {pal.accLeft, pal.left, pal.right});
        const Iso hi{{8, 28}};
        box(p, hi, 0, 0, 0, 24, 24, 10, grey());
    };
    d["split_face"] = [](QPainter& p) {
        const Iso iso{{8, 44}};
        box(p, iso, 0, 0, 0, 24, 24, 24, grey());
        poly(p, {iso.at(24, 0, 24), iso.at(24, 12, 24), iso.at(24, 12, 0), iso.at(24, 0, 0)}, pal.accLeft);
        dashes(p, iso.at(24, 12, 32), iso.at(24, 12, -8), pal.accent, 3);
    };
    d["move"] = [](QPainter& p) {
        const Iso iso{{16, 32}};
        for (auto [dx, dy] : {std::pair{0.0, -30.0}, {0.0, 30.0}, {30.0, 0.0}, {-30.0, 0.0}})
            arrow(p, {32, 32}, {32 + dx, 32 + dy}, pal.accent, 6);
        box(p, {{21, 37}}, 0, 0, 0, 11, 11, 11, grey());
    };
    d["mirror"] = [](QPainter& p) {
        poly(p, {{4, 53}, {26, 53}, {26, 13}}, pal.left);
        poly(p, {{60, 53}, {38, 53}, {38, 13}}, pal.accLeft);
        dashes(p, {32, 4}, {32, 60}, pal.outline, 2.5);
    };
    d["pattern_rect"] = [](QPainter& p) {
        const Iso iso{{4, 38}};
        for (int y = 1; y >= 0; --y)
            for (int x = 0; x < 2; ++x) box(p, iso, x * 17, y * 17, 0, 11, 11, 11, x == 0 && y == 0 ? grey() : blue());
    };
    d["pattern_circ"] = [](QPainter& p) {
        for (int i = 0; i < 6; ++i) {
            const double a = M_PI / 2 + i * M_PI / 3;
            ball(p, {32 + 22 * std::cos(a), 32 - 22 * std::sin(a)}, 8, i == 0 ? pal.left : pal.accLeft);
        }
        ball(p, {32, 32}, 3.5, pal.top);
    };

    // ----- Construction helpers: the accent is the helper -----
    d["construction_plane"] = [](QPainter& p) {
        poly(p, {{3, 38}, {32, 22}, {61, 38}, {32, 54}}, pal.accTop);
        arrow(p, {32, 38}, {32, 5}, pal.outline, 4.5);
    };
    d["construction_axis"] = [](QPainter& p) {
        cylinder(p, 32, 21, 46, 18, 7, grey());
        p.setPen(stroke(pal.accent, 5));
        p.drawLine(QPointF(32, 3), QPointF(32, 20));
        p.drawLine(QPointF(32, 56), QPointF(32, 61));
    };
    d["construction_point"] = [](QPainter& p) {
        const Cube c = cubeAt(29, 36, 21);
        drawCube(p, c);
        ball(p, c.right, 9, pal.accLeft);
    };

    // ----- Surfaces: a thin curved sheet, no volume -----
    d["surface_extrude"] = [](QPainter& p) {
        // A curve pulled up into a wall.
        QPainterPath wall;
        wall.moveTo(6, 27);
        wall.cubicTo(20, 9, 36, 39, 58, 21);
        wall.lineTo(58, 47);
        wall.cubicTo(36, 65, 20, 35, 6, 53);
        wall.closeSubpath();
        QLinearGradient g(6, 0, 58, 0);
        g.setColorAt(0, pal.top);
        g.setColorAt(1, pal.right);
        p.setPen(outline());
        p.setBrush(g);
        p.drawPath(wall);
        QPainterPath foot;
        foot.moveTo(6, 53);
        foot.cubicTo(20, 35, 36, 65, 58, 47);
        p.setPen(stroke(pal.accent, 5));
        p.setBrush(Qt::NoBrush);
        p.drawPath(foot);
        arrow(p, {32, 38}, {32, 3}, pal.accent, 6);
    };
    d["surface_revolve"] = [](QPainter& p) {
        QPainterPath s;
        s.moveTo(9, 13);
        s.cubicTo(25, 24, 25, 40, 11, 51);
        s.arcTo(QRectF(11, 43, 42, 16), 180, 180);
        s.cubicTo(39, 40, 39, 24, 55, 13);
        s.closeSubpath();
        QLinearGradient g(9, 0, 55, 0);
        g.setColorAt(0, pal.top);
        g.setColorAt(1, pal.right);
        p.setPen(outline());
        p.setBrush(g);
        p.drawPath(s);
        p.setBrush(pal.hole);
        p.drawEllipse(QRectF(9, 5, 46, 16));
        QPainterPath edge;
        edge.moveTo(9, 13);
        edge.cubicTo(25, 24, 25, 40, 11, 51);
        p.setPen(stroke(pal.accent, 5));
        p.setBrush(Qt::NoBrush);
        p.drawPath(edge);
    };
    d["surface_loft"] = [](QPainter& p) {
        QPainterPath s;
        s.moveTo(4, 53);
        s.cubicTo(14, 40, 22, 26, 18, 10);
        s.cubicTo(28, 4, 38, 16, 48, 10);
        s.cubicTo(46, 26, 52, 40, 60, 53);
        s.cubicTo(42, 60, 24, 44, 4, 53);
        QLinearGradient g(4, 0, 60, 0);
        g.setColorAt(0, pal.top);
        g.setColorAt(1, pal.left);
        p.setPen(outline());
        p.setBrush(g);
        p.drawPath(s);
        p.setPen(stroke(pal.accent, 5));
        p.setBrush(Qt::NoBrush);
        QPainterPath a, b;
        a.moveTo(18, 10);
        a.cubicTo(28, 4, 38, 16, 48, 10);
        b.moveTo(60, 53);
        b.cubicTo(42, 60, 24, 44, 4, 53);
        p.drawPath(a);
        p.drawPath(b);
    };
    d["patch"] = [](QPainter& p) {
        // A block with an open top, closed by a sheet.
        const Iso iso{{8, 44}};
        box(p, iso, 0, 0, 0, 24, 24, 20, {pal.hole, pal.left, pal.right});
        QPainterPath lid;
        lid.moveTo(iso.at(0, 0, 20));
        lid.quadTo(iso.at(12, 0, 30), iso.at(24, 0, 20));
        lid.quadTo(iso.at(24, 12, 30), iso.at(24, 24, 20));
        lid.quadTo(iso.at(12, 24, 32), iso.at(0, 24, 20));
        lid.quadTo(iso.at(0, 12, 32), iso.at(0, 0, 20));
        p.setPen(outline());
        p.setBrush(pal.accTop);
        p.drawPath(lid);
    };
    d["stitch"] = [](QPainter& p) {
        poly(p, {{4, 19}, {32, 9}, {32, 47}, {4, 57}}, pal.top);
        poly(p, {{32, 9}, {60, 19}, {60, 57}, {32, 47}}, pal.right);
        p.setPen(stroke(pal.accent, 5));
        for (double y : {18.0, 28.0, 38.0}) p.drawLine(QPointF(24, y + 1), QPointF(40, y + 1));
    };
    d["thicken"] = [](QPainter& p) {
        const Iso iso{{4, 44}};
        box(p, iso, 0, 0, 0, 28, 28, 11, {pal.top, pal.accLeft, pal.accRight});
        arrow(p, {32, 26}, {32, 3}, pal.accent, 6);
    };
    d["offset_surface"] = [](QPainter& p) {
        sheet(p, 5, 48, 44, grey());
        sheet(p, 5, 18, 44, blue());
        arrow(p, {31, 49}, {31, 29}, pal.outline, 4);
    };
    d["extend_surface"] = [](QPainter& p) {
        sheet(p, 30, 33, 23, blue(), 13);
        sheet(p, 3, 33, 26, grey(), 13);
        arrow(p, {40, 8}, {61, 8}, pal.accent, 5);
    };
    d["trim_surface"] = [](QPainter& p) {
        p.save();
        p.setClipRect(QRectF(0, 0, 35, 64));
        sheet(p, 3, 35, 47, grey(), 13);
        p.restore();
        p.save();
        p.setClipRect(QRectF(35, 0, 30, 64));
        dashes(p, sheetPath(3, 35, 47, 13), pal.cut, 3);
        p.restore();
        poly(p, {{30, 12}, {40, 4}, {40, 54}, {30, 62}}, pal.accLeft);
    };
    d["mesh_to_brep"] = [](QPainter& p) {
        // Triangles on the left, a smooth face on the right.
        const Cube c = bigCube();
        poly(p, {c.top, c.right, c.centre, c.left}, pal.accTop);
        poly(p, {c.centre, c.right, c.br, c.bottom}, pal.accLeft);
        poly(p, {c.left, c.centre, c.bottom, c.bl}, pal.left);
        p.setPen(outline(2));
        const QPointF m = (c.left + c.bottom) / 2;
        p.drawLine(c.left, c.bottom);
        p.drawLine(c.bl, c.centre);
        p.drawLine((c.left + c.bl) / 2, m);
        p.drawLine((c.centre + c.bottom) / 2, m);
        p.drawLine((c.left + c.centre) / 2, m);
        p.drawLine((c.bl + c.bottom) / 2, m);
    };

    // ----- View -----
    d["fit"] = [](QPainter& p) {
        drawCube(p, cubeAt(32, 32, 15));
        p.setPen(QPen(pal.accent, 6, Qt::SolidLine, Qt::RoundCap, Qt::MiterJoin));
        p.setBrush(Qt::NoBrush);
        for (auto [x, y, dx, dy] : {std::tuple{6, 6, 1, 1}, {58, 6, -1, 1}, {6, 58, 1, -1}, {58, 58, -1, -1}})
            p.drawPolyline(QPolygonF({QPointF(x + dx * 13, y), QPointF(x, y), QPointF(x, y + dy * 13)}));
    };
    d["home"] = [](QPainter& p) {
        poly(p, {{12, 30}, {52, 30}, {52, 58}, {12, 58}}, pal.left);
        poly(p, {{32, 5}, {61, 32}, {3, 32}}, pal.top);
        poly(p, {{25, 58}, {25, 40}, {39, 40}, {39, 58}}, pal.accLeft);
    };
    d["view-top"] = [](QPainter& p) { drawCube(p, bigCube(), {pal.accLeft, pal.left, pal.right}); };
    d["view-front"] = [](QPainter& p) { drawCube(p, bigCube(), {pal.top, pal.accLeft, pal.right}); };
    d["view-right"] = [](QPainter& p) { drawCube(p, bigCube(), {pal.top, pal.left, pal.accLeft}); };
    d["wireframe"] = [](QPainter& p) {
        const Cube c = bigCube();
        const QPointF back(32, 32);
        dashes(p, c.top, back + QPointF(0, -1), pal.right, 2.5);
        p.setPen(stroke(pal.accent, 5));
        p.setBrush(Qt::NoBrush);
        p.drawPolygon(QPolygonF({c.top, c.right, c.br, c.bottom, c.bl, c.left}));
        p.drawPolyline(QPolygonF({c.left, c.centre, c.right}));
        p.drawLine(c.centre, c.bottom);
    };
    d["grid"] = [](QPainter& p) {
        poly(p, {{2, 40}, {32, 23}, {62, 40}, {32, 57}}, pal.top);
        p.setPen(QPen(pal.outline, 1.6));
        for (int i = 1; i < 4; ++i) {
            const double t = i / 4.0;
            p.drawLine(QPointF(2 + 30 * t, 40 - 17 * t), QPointF(32 + 30 * t, 57 - 17 * t));
            p.drawLine(QPointF(2 + 30 * t, 40 + 17 * t), QPointF(32 + 30 * t, 23 + 17 * t));
        }
        arrow(p, {32, 40}, {32, 5}, pal.accent, 6);
        ball(p, {32, 40}, 5, pal.accLeft);
    };
    d["perspective"] = [](QPainter& p) {
        // A long block whose edges run together in the distance.
        poly(p, {{6, 30}, {34, 30}, {57, 12}, {46, 12}}, pal.top);
        poly(p, {{34, 30}, {57, 12}, {57, 23}, {34, 58}}, pal.right);
        poly(p, {{6, 30}, {34, 30}, {34, 58}, {6, 58}}, pal.accLeft);
    };
    d["free-orbit"] = [](QPainter& p) {
        drawCube(p, cubeAt(32, 33, 14));
        QPainterPath ring;
        ring.arcMoveTo(QRectF(5, 5, 54, 54), 65);
        ring.arcTo(QRectF(5, 5, 54, 54), 65, 145);
        ring.arcMoveTo(QRectF(5, 5, 54, 54), 245);
        ring.arcTo(QRectF(5, 5, 54, 54), 245, 145);
        p.setPen(QPen(pal.accent, 5.5, Qt::SolidLine, Qt::FlatCap));
        p.setBrush(Qt::NoBrush);
        p.drawPath(ring);
        head(p, {12, 56}, 300, pal.accent, 15);
        head(p, {52, 8}, 120, pal.accent, 15);
    };
    // Section: what is cut away and the cut face.
    d["section"] = [](QPainter& p) { cutCube(p, 0); };
    d["section0"] = d["section"];
    d["section1"] = [](QPainter& p) { cutCube(p, 1); };
    d["section2"] = [](QPainter& p) { cutCube(p, 2); };
    d["section-1"] = [](QPainter& p) {
        drawCube(p, cubeAt(32, 32, 19));
        QPainterPath plane;
        plane.addPolygon(QPolygonF({QPointF(4, 20), QPointF(60, 20)}));
        strike(p);
    };
    d["section-flip"] = [](QPainter& p) {
        const Iso iso{{3, 44}};
        box(p, iso, 0, 0, 0, 9, 22, 22, {pal.top, pal.left, pal.accLeft});
        const Iso other{{30, 45}};
        QPainterPath ghost;
        ghost.addPolygon(QPolygonF({other.at(0, 0, 22), other.at(0, 22, 22), other.at(9, 22, 22), other.at(9, 22, 0),
                                    other.at(9, 0, 0), other.at(0, 0, 0), other.at(0, 0, 22)}));
        dashes(p, ghost, pal.outline, 2);
        doubleArrow(p, {17, 7}, {51, 7}, pal.accent, 5);
    };
    d["panels"] = [](QPainter& p) {
        poly(p, {{4, 9}, {60, 9}, {60, 55}, {4, 55}}, pal.top);
        poly(p, {{4, 9}, {60, 9}, {60, 18}, {4, 18}}, pal.right);
        poly(p, {{41, 18}, {60, 18}, {60, 55}, {41, 55}}, pal.accLeft);
        poly(p, {{4, 43}, {41, 43}, {41, 55}, {4, 55}}, pal.left);
    };
    // What a click selects: always with the pointer.
    d["select-auto"] = [](QPainter& p) {
        const Cube c = cubeAt(27, 27, 22);
        drawCube(p, c);
        pointer(p, {30, 26}, 36, pal.accLeft);
    };
    d["select-body"] = [](QPainter& p) {
        drawCube(p, cubeAt(27, 27, 22), blue());
        pointer(p, {36, 32}, 30, pal.paper);
    };
    d["select-face"] = [](QPainter& p) {
        drawCube(p, cubeAt(27, 27, 22), {pal.accLeft, pal.left, pal.right});
        pointer(p, {36, 32}, 30, pal.paper);
    };
    d["select-edge"] = [](QPainter& p) {
        const Cube c = cubeAt(27, 27, 22);
        drawCube(p, c);
        p.setPen(stroke(pal.accent, 6.5));
        p.drawLine(c.centre, c.bottom);
        pointer(p, {38, 32}, 30, pal.paper);
    };

    // ----- Values: what a field measures -----
    d["dim-width"] = [](QPainter& p) {
        const Cube c = cubeAt(30, 30, 18);
        dimBox(p, c);
        const QPointF off(5, 9);
        doubleArrow(p, c.bottom + off, c.br + off, kDimX);
    };
    d["dim-depth"] = [](QPainter& p) {
        const Cube c = cubeAt(34, 30, 18);
        dimBox(p, c);
        const QPointF off(-5, 9);
        doubleArrow(p, c.bl + off, c.bottom + off, kDimY);
    };
    d["dim-height"] = [](QPainter& p) {
        const Cube c = cubeAt(28, 34, 18);
        dimBox(p, c);
        doubleArrow(p, {56, c.right.y()}, {56, c.br.y()}, kDimZ);
    };
    d["dim-radius"] = [](QPainter& p) {
        ball(p, {30, 34}, 24, pal.top);
        arrow(p, {30, 34}, {30 + 24 * 0.72, 34 - 24 * 0.69}, pal.accent, 5);
        ball(p, {30, 34}, 4, pal.outline);
    };
    d["dim-distance"] = [](QPainter& p) {
        poly(p, {{3, 8}, {13, 8}, {13, 56}, {3, 56}}, pal.left);
        poly(p, {{51, 8}, {61, 8}, {61, 56}, {51, 56}}, pal.left);
        doubleArrow(p, {17, 32}, {47, 32}, pal.accent, 5);
    };
    d["dim-position"] = [](QPainter& p) {
        const QPointF o(20, 44);
        arrow(p, o, {60, 44}, kDimX, 4.5);
        arrow(p, o, {20, 4}, kDimZ, 4.5);
        arrow(p, o, {42, 22}, kDimY, 4.5);
        ball(p, o, 7, pal.accLeft);
    };
    d["dim-axis"] = [](QPainter& p) {
        dashes(p, {6, 58}, {58, 6}, pal.outline, 2.5);
        arrow(p, {18, 46}, {54, 10}, pal.accent, 6);
        ball(p, {18, 46}, 7, pal.top);
    };
    d["dim-normal"] = [](QPainter& p) {
        poly(p, {{4, 46}, {34, 60}, {60, 44}, {30, 30}}, pal.top);
        arrow(p, {32, 45}, {32, 4}, pal.accent, 6);
    };
    d["dim-angle"] = [](QPainter& p) {
        QPainterPath arc;
        arc.moveTo(9, 53);
        arc.arcTo(QRectF(-22, 22, 62, 62), 0, 48);
        arc.closeSubpath();
        p.setPen(Qt::NoPen);
        p.setBrush(pal.accLeft);
        p.drawPath(arc);
        tube(p, QPointF(9, 53), QPointF(56, 53), pal.left);
        tube(p, QPointF(9, 53), QPointF(45, 13), pal.left);
    };
    d["dim-count"] = [](QPainter& p) {
        for (int i = 0; i < 3; ++i) ball(p, {12.0 + i * 20, 32}, 8.5, i ? pal.accLeft : pal.left);
    };
    d["dim-thickness"] = [](QPainter& p) {
        poly(p, {{22, 5}, {42, 5}, {42, 59}, {22, 59}}, pal.left);
        arrow(p, {3, 32}, {20, 32}, pal.accent, 5);
        arrow(p, {61, 32}, {44, 32}, pal.accent, 5);
    };
}

namespace {

const Drawings& drawings() {
    static const Drawings map = [] {
        Drawings d;
        addModelIcons(d);
        addSketchIcons(d);
        addPrintIcons(d);
        return d;
    }();
    return map;
}

}  // namespace

bool has(const QString& name) { return drawings().contains(name); }

QIcon icon(const QString& name) {
    static QHash<QString, QIcon> cache;
    if (auto it = cache.find(name); it != cache.end()) return *it;
    QIcon ic = drawn(drawings().value(name, [](QPainter& p) {
        p.setPen(outline());
        p.setBrush(pal.top);
        p.drawRoundedRect(QRectF(10, 10, 44, 44), 8, 8);
    }));
    cache.insert(name, ic);
    return ic;
}

QIcon featureIcon(const std::string& type) {
    if (QIcon g = descriptors::typeIcon(type); !g.isNull()) return g;  // commands built from descriptors
    if (type == "combine") return icon("join");
    if (type == "split_body") return icon("split");
    return icon(QString::fromStdString(type));
}

namespace {
QIcon transform(const std::function<void(QPainter&, int)>& fn) {
    QIcon out;
    for (int size : {16, 24, 32, 48}) {
        QPixmap res(size, size);
        res.fill(Qt::transparent);
        QPainter p(&res);
        p.setRenderHint(QPainter::Antialiasing);
        fn(p, size);
        p.end();
        out.addPixmap(res);
    }
    return out;
}
}  // namespace

QIcon faded(const QIcon& base) {
    return transform([&](QPainter& p, int size) {
        QImage img = base.pixmap(size, size).toImage().convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < img.height(); ++y) {
            auto* line = reinterpret_cast<QRgb*>(img.scanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                const int g = qGray(line[x]);
                line[x] = qRgba(g, g, g, qAlpha(line[x]) * 2 / 5);
            }
        }
        p.drawImage(QRect(0, 0, size, size), img);
    });
}

QIcon badged(const QIcon& base, const QColor& color) {
    return transform([&](QPainter& p, int size) {
        p.drawPixmap(QRect(0, 0, size, size), base.pixmap(size, size));
        const double r = size * 0.2;
        p.setPen(QPen(Qt::white, size / 16.0));
        p.setBrush(color);
        p.drawEllipse(QPointF(size - r - 1, size - r - 1), r, r);
    });
}

}  // namespace modeler::app::icons
