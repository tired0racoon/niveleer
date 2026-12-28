// Icons of printing, checks, appearance, publishing and the assistant.
// SPDX-License-Identifier: MIT
#include "icon_kit.h"

#include <cmath>

namespace modeler::app::icons {

namespace {

// A print bed: a thin plate with a grid.
const Iso kBed{{3, 45}};
constexpr double kBedSize = 29;
void bed(QPainter& p, const Iso& iso = kBed, double n = kBedSize) {
    box(p, iso, 0, 0, 0, n, n, 4, grey());
    p.setPen(QPen(pal.right, 1.6));
    for (int i = 1; i < 4; ++i) {
        p.drawLine(iso.at(n * i / 4, 1, 4), iso.at(n * i / 4, n - 1, 4));
        p.drawLine(iso.at(1, n * i / 4, 4), iso.at(n - 1, n * i / 4, 4));
    }
}

void turnArrow(QPainter& p, bool left) {
    p.save();
    if (!left) {
        p.translate(64, 0);
        p.scale(-1, 1);
    }
    QPainterPath a;
    a.arcMoveTo(QRectF(6, 5, 52, 26), -20);
    a.arcTo(QRectF(6, 5, 52, 26), -20, 185);
    p.setPen(QPen(pal.accent, 6.5, Qt::SolidLine, Qt::FlatCap));
    p.setBrush(Qt::NoBrush);
    p.drawPath(a);
    head(p, {8, 31}, 262, pal.accent, 17);
    p.restore();
}

// Layers of a print, the uppermost in the accent.
void layers(QPainter& p, const Iso& iso, double n, double h, int count, int accentFrom) {
    for (int i = 0; i < count; ++i) box(p, iso, 0, 0, i * (h + 2.5), n, n, h, i >= accentFrom ? blue() : grey());
}

}  // namespace

void addPrintIcons(Drawings& d) {
    // ----- Printer and material -----
    d["print:printer"] = [](QPainter& p) {
        // A frame, a nozzle and the part being printed.
        p.setPen(outline());
        p.setBrush(pal.left);
        QPainterPath frame;
        frame.setFillRule(Qt::OddEvenFill);
        frame.addRoundedRect(QRectF(5, 5, 54, 54), 4, 4);
        frame.addRect(QRectF(14, 14, 36, 34));
        p.drawPath(frame);
        p.setBrush(pal.paper);
        p.drawRect(QRectF(14, 14, 36, 34));
        poly(p, {{26, 9}, {38, 9}, {38, 21}, {32, 27}, {26, 21}}, pal.top);
        poly(p, {{22, 32}, {42, 32}, {42, 48}, {22, 48}}, pal.accLeft);
    };
    d["print:material"] = [](QPainter& p) {
        // A spool of filament.
        p.setPen(outline());
        p.setBrush(pal.right);
        p.drawEllipse(QRectF(24, 7, 34, 50));
        p.setBrush(pal.accLeft);
        QPainterPath wound;
        wound.moveTo(22, 12);
        wound.lineTo(41, 12);
        wound.arcTo(QRectF(28, 12, 26, 40), 90, -180);
        wound.lineTo(22, 52);
        wound.closeSubpath();
        p.drawPath(wound);
        p.setBrush(pal.top);
        p.drawEllipse(QRectF(5, 7, 34, 50));
        p.setBrush(pal.hole);
        p.drawEllipse(QRectF(16, 23, 12, 18));
    };
    d["print:process"] = [](QPainter& p) { layers(p, {{5, 48}}, 27, 6, 4, 3); };
    d["print:profiles"] = [](QPainter& p) {
        // A printer sheet with sliders.
        page(p);
        for (int i = 0; i < 3; ++i) {
            const double y = 27 + i * 11;
            p.setPen(stroke(pal.outline, 3));
            p.drawLine(QPointF(19, y), QPointF(45, y));
            ball(p, {i == 1 ? 38.0 : 27.0, y}, 4.5, pal.accLeft);
        }
    };

    // ----- Plates and placement -----
    d["print:view"] = [](QPainter& p) {
        bed(p);
        box(p, kBed, 7, 7, 4, 15, 15, 17, blue());
    };
    d["print:arrange"] = [](QPainter& p) {
        bed(p);
        box(p, kBed, 3, 17, 4, 9, 9, 15, blue());
        box(p, kBed, 17, 17, 4, 9, 9, 9, grey());
        box(p, kBed, 3, 3, 4, 9, 9, 7, grey());
        box(p, kBed, 17, 3, 4, 9, 9, 13, blue());
    };
    d["print:plates"] = [](QPainter& p) {
        box(p, {{3, 50}}, 0, 0, 0, 29, 29, 4, grey());
        box(p, {{3, 36}}, 0, 0, 0, 29, 29, 4, grey());
        box(p, {{3, 22}}, 0, 0, 0, 29, 29, 4, blue());
    };
    d["print:lay-flat"] = [](QPainter& p) {
        // A tilted block, the face that goes down in the accent.
        box(p, {{3, 47}}, 0, 0, 0, 29, 29, 4, grey());
        poly(p, {{15, 24}, {31, 6}, {50, 16}, {34, 34}}, pal.top);
        poly(p, {{15, 24}, {34, 34}, {32, 46}, {13, 36}}, pal.accLeft);
        poly(p, {{34, 34}, {50, 16}, {48, 28}, {32, 46}}, pal.right);
    };
    d["print:auto-orient"] = [](QPainter& p) {
        box(p, {{3, 48}}, 0, 0, 0, 29, 29, 4, grey());
        poly(p, {{21, 41}, {32, 47}, {32, 22}}, pal.left);
        poly(p, {{32, 47}, {43, 41}, {32, 22}}, pal.right);
        QPainterPath a;
        a.arcMoveTo(QRectF(9, 5, 46, 40), 15);
        a.arcTo(QRectF(9, 5, 46, 40), 15, 145);
        p.setPen(QPen(pal.accent, 6, Qt::SolidLine, Qt::FlatCap));
        p.setBrush(Qt::NoBrush);
        p.drawPath(a);
        head(p, {8, 28}, 258, pal.accent, 16);
    };
    d["print:rotate-left"] = [](QPainter& p) {
        box(p, {{12, 46}}, 0, 0, 0, 20, 20, 14, grey());
        turnArrow(p, true);
    };
    d["print:rotate-right"] = [](QPainter& p) {
        box(p, {{12, 46}}, 0, 0, 0, 20, 20, 14, grey());
        turnArrow(p, false);
    };
    d["print:exclude"] = [](QPainter& p) {
        bed(p);
        QPainterPath ghost;
        const Cube c = cubeAt(32, 27, 15);
        ghost.addPolygon(QPolygonF({c.top, c.right, c.br, c.bottom, c.bl, c.left, c.top}));
        p.setPen(Qt::NoPen);
        p.setBrush(pal.top);
        p.drawPath(ghost);
        dashes(p, ghost, pal.outline, 2.5);
        p.setPen(stroke(pal.cut, 6));
        p.drawLine(QPointF(14, 45), QPointF(50, 9));
    };
    d["print:pin"] = [](QPainter& p) {
        box(p, {{3, 48}}, 0, 0, 0, 29, 29, 4, grey());
        tube(p, QPointF(32, 30), QPointF(32, 45), pal.top, 2);
        cylinder(p, 32, 27, 30, 15, 6, blue());
        cylinder(p, 32, 9, 24, 9, 4, blue());
    };

    // ----- Fit -----
    d["print:calibrate"] = [](QPainter& p) {
        // A caliper closing on a peg.
        poly(p, {{3, 7}, {61, 7}, {61, 19}, {3, 19}}, pal.top);
        p.setPen(outline(2));
        for (int i = 0; i < 6; ++i) p.drawLine(QPointF(24 + i * 6, 7), QPointF(24 + i * 6, i % 2 ? 11 : 14));
        poly(p, {{3, 7}, {16, 7}, {16, 48}, {10, 58}, {3, 58}}, pal.left);
        poly(p, {{42, 19}, {58, 19}, {58, 58}, {48, 58}, {42, 48}}, pal.left);
        ball(p, {29, 40}, 13, pal.accLeft);
    };

    // ----- Export -----
    d["print:export-3mf"] = [](QPainter& p) {
        const Iso iso{{2, 47}};
        box(p, iso, 0, 0, 0, 25, 25, 4, grey());
        box(p, iso, 5, 5, 4, 15, 15, 15, grey());
        arrow(p, {40, 28}, {61, 5}, pal.accent, 7);
    };
    d["print:export-zip"] = [](QPainter& p) {
        // A closed parcel with an accent band.
        const Iso iso{{2, 43}};
        box(p, iso, 0, 0, 0, 25, 25, 20, grey());
        poly(p, {iso.at(9, 0, 20), iso.at(16, 0, 20), iso.at(16, 25, 20), iso.at(9, 25, 20)}, pal.accTop);
        poly(p, {iso.at(9, 0, 20), iso.at(16, 0, 20), iso.at(16, 0, 9), iso.at(9, 0, 9)}, pal.accLeft);
        arrow(p, {46, 25}, {61, 5}, pal.accent, 7);
    };
    d["print:open-slicer"] = [](QPainter& p) {
        // A part cut into layers, and the nozzle that lays the last one.
        const Iso iso{{8, 53}};
        layers(p, iso, 24, 5, 3, 2);
        poly(p, {{23, 2}, {41, 2}, {41, 14}, {32, 25}, {23, 14}}, pal.left);
    };

    // ----- Check -----
    d["analysis:check"] = [](QPainter& p) {
        drawCube(p, cubeAt(23, 25, 20));
        tube(p, QPointF(49, 49), QPointF(57, 57), pal.left, 6);
        ball(p, {39, 39}, 15, pal.paper);
        p.setPen(stroke(pal.accent, 5.5));
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(QPolygonF({QPointF(32, 39), QPointF(37, 45), QPointF(46, 33)}));
    };
    d["analysis:heatmap"] = [](QPainter& p) {
        // The colours of the map itself: the one icon that needs them.
        const Cube c = bigCube();
        drawCube(p, c);
        QPainterPath face;
        face.addPolygon(QPolygonF({c.centre, c.right, c.br, c.bottom}));
        face.closeSubpath();
        QRadialGradient g((c.centre + c.br) / 2, 24);
        g.setColorAt(0, QColor(0xe0, 0x45, 0x3a));
        g.setColorAt(0.4, QColor(0xf2, 0xa9, 0x00));
        g.setColorAt(0.75, pal.accTop);
        g.setColorAt(1, pal.accLeft);
        p.setPen(outline());
        p.setBrush(g);
        p.drawPath(face);
    };

    // ----- Appearance -----
    d["texture:color"] = [](QPainter& p) {
        // A paint roller on a face.
        poly(p, {{5, 36}, {47, 36}, {47, 59}, {5, 59}}, pal.top);
        poly(p, {{5, 36}, {34, 36}, {34, 59}, {5, 59}}, pal.accLeft);
        QPainterPath handle;
        handle.moveTo(44, 16);
        handle.lineTo(57, 16);
        handle.lineTo(57, 32);
        handle.lineTo(40, 32);
        p.setPen(outline());
        QPen o(pal.outline, 3.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(o);
        p.setBrush(Qt::NoBrush);
        p.drawPath(handle);
        p.setPen(outline());
        p.setBrush(pal.accRight);
        p.drawRoundedRect(QRectF(6, 7, 40, 18), 5, 5);
    };
    d["texture:panel"] = [](QPainter& p) {
        // A block with a knurled face.
        const Iso iso{{8, 44}};
        box(p, iso, 0, 0, 0, 24, 24, 24, grey());
        for (int i = 0; i < 3; ++i)
            for (int j = 2; j >= 0; --j) {
                const double x = 1 + i * 7.6, y = 1 + j * 7.6;
                poly(p, {iso.at(x, y, 24), iso.at(x + 6.6, y, 24), iso.at(x + 6.6, y + 6.6, 24), iso.at(x, y + 6.6, 24)},
                     pal.accLeft, outline(1.5));
            }
    };

    // ----- Pictures and publishing -----
    d["render"] = [](QPainter& p) {
        // A glossy ball on the floor and a light.
        poly(p, {{3, 49}, {32, 35}, {61, 49}, {32, 63}}, pal.top);
        p.setPen(Qt::NoPen);
        p.setBrush(pal.right);
        p.drawEllipse(QRectF(18, 47, 36, 11));
        sphere(p, {28, 34}, 20, grey());
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 220));
        p.drawEllipse(QRectF(17, 20, 11, 8));
        spark(p, {50, 13}, 13, pal.accLeft);
    };
    d["analysis:customize"] = [](QPainter& p) {
        // A part and the slider that changes it.
        drawCube(p, cubeAt(32, 21, 17));
        p.setPen(outline());
        p.setBrush(pal.left);
        p.drawRoundedRect(QRectF(4, 49, 56, 7), 3.5, 3.5);
        ball(p, {41, 52.5}, 8.5, pal.accLeft);
    };
    d["publish"] = [](QPainter& p) {
        // An open parcel with an arrow out of it.
        const Iso iso{{8, 48}};
        const double n = 24, h = 14;
        poly(p, {iso.at(0, 0, h), iso.at(n, 0, h), iso.at(n, n, h), iso.at(0, n, h)}, pal.hole);
        arrow(p, {32, 36}, {32, 1}, pal.accent, 8);
        poly(p, {iso.at(0, 0, h), iso.at(n, 0, h), iso.at(n, 0, 0), iso.at(0, 0, 0)}, pal.left);
        poly(p, {iso.at(n, 0, h), iso.at(n, n, h), iso.at(n, n, 0), iso.at(n, 0, 0)}, pal.right);
        poly(p, {iso.at(0, 0, h), iso.at(n, 0, h), iso.at(n + 1, -8, h - 2), iso.at(1, -8, h - 2)}, pal.top);
        poly(p, {iso.at(n, 0, h), iso.at(n, n, h), iso.at(n + 8, n - 1, h - 2), iso.at(n + 8, -1, h - 2)}, pal.top);
    };

    // ----- Assistant -----
    d["ai"] = [](QPainter& p) {
        QPainterPath bubble;
        bubble.addRoundedRect(QRectF(4, 8, 56, 40), 9, 9);
        QPainterPath tail;
        tail.addPolygon(QPolygonF({QPointF(14, 44), QPointF(14, 61), QPointF(31, 46)}));
        tail.closeSubpath();
        p.setPen(outline());
        p.setBrush(pal.top);
        p.drawPath(bubble.united(tail));
        spark(p, {32, 28}, 17, pal.accLeft);
    };
    d["ai_console"] = d["ai"];
    d["ai_settings"] = d["ai"];
    d["ai_ask"] = [](QPainter& p) {
        drawCube(p, cubeAt(25, 38, 20));
        spark(p, {47, 17}, 16, pal.accLeft);
    };
}

}  // namespace modeler::app::icons
