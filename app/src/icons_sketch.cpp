// Icons of the sketch: curves are drawn as thick rods, so that they weigh as
// much as the solids of the other tabs; points are balls. The accent is what
// the tool adds or what the constraint enforces.
// SPDX-License-Identifier: MIT
#include "icon_kit.h"

namespace modeler::app::icons {

namespace {

constexpr double kRod = 6;

QPainterPath arcPath(const QRectF& r, double from, double span) {
    QPainterPath a;
    a.arcMoveTo(r, from);
    a.arcTo(r, from, span);
    return a;
}

void node(QPainter& p, QPointF c) { ball(p, c, 7, pal.accLeft); }

}  // namespace

void addSketchIcons(Drawings& d) {
    // ----- Drawing -----
    d["select-tool"] = [](QPainter& p) { pointer(p, {15, 5}, 52, pal.accLeft); };
    d["line"] = [](QPainter& p) {
        tube(p, QPointF(12, 52), QPointF(52, 12), pal.left, kRod);
        node(p, {12, 52});
        node(p, {52, 12});
    };
    d["rectangle"] = [](QPainter& p) {
        poly(p, {{10, 15}, {54, 15}, {54, 49}, {10, 49}}, pal.top);
        node(p, {10, 49});
        node(p, {54, 15});
    };
    d["circle"] = [](QPainter& p) {
        p.setPen(outline());
        p.setBrush(pal.paper);
        p.drawEllipse(QPointF(32, 32), 26, 26);
        p.setPen(stroke(pal.accent, 4.5));
        p.drawLine(QPointF(32, 32), QPointF(55, 32));
        node(p, {32, 32});
    };
    d["arc"] = [](QPainter& p) {
        tube(p, arcPath(QRectF(9, 15, 46, 62), 0, 180), pal.left, kRod);
        node(p, {9, 47});
        node(p, {55, 47});
        node(p, {32, 15});
    };
    d["spline"] = [](QPainter& p) {
        QPainterPath path;
        path.moveTo(9, 50);
        path.cubicTo(18, -8, 42, 74, 55, 13);
        tube(p, path, pal.left, kRod);
        node(p, {9, 50});
        node(p, {31, 32});
        node(p, {55, 13});
    };
    d["point"] = [](QPainter& p) {
        tube(p, QPointF(32, 7), QPointF(32, 57), pal.left, 3.5);
        tube(p, QPointF(7, 32), QPointF(57, 32), pal.left, 3.5);
        ball(p, {32, 32}, 11, pal.accLeft);
    };
    d["dimension"] = [](QPainter& p) {
        poly(p, {{8, 36}, {56, 36}, {56, 58}, {8, 58}}, pal.left);
        p.setPen(outline());
        p.drawLine(QPointF(8, 8), QPointF(8, 36));
        p.drawLine(QPointF(56, 8), QPointF(56, 36));
        doubleArrow(p, {10, 19}, {54, 19}, pal.accent, 5.5);
    };

    // ----- Changing -----
    d["trim"] = [](QPainter& p) {
        dashes(p, {36, 32}, {58, 32}, pal.cut, 6);
        tube(p, QPointF(7, 32), QPointF(24, 32), pal.left, kRod);
        tube(p, QPointF(30, 8), QPointF(30, 56), pal.top, kRod);
    };
    d["extend"] = [](QPainter& p) {
        tube(p, QPointF(54, 8), QPointF(54, 56), pal.top, kRod);
        tube(p, QPointF(7, 32), QPointF(24, 32), pal.left, kRod);
        arrow(p, {27, 32}, {49, 32}, pal.accent, 7);
    };
    d["offset"] = [](QPainter& p) {
        QPainterPath outer;
        outer.addRoundedRect(QRectF(7, 7, 50, 50), 13, 13);
        tube(p, outer, pal.accLeft, 5);
        p.setPen(outline());
        p.setBrush(pal.left);
        p.drawRoundedRect(QRectF(20, 20, 24, 24), 4, 4);
    };
    d["sketch-fillet"] = [](QPainter& p) {
        tube(p, QPointF(12, 38), QPointF(12, 56), pal.left, kRod);
        tube(p, QPointF(38, 12), QPointF(56, 12), pal.left, kRod);
        dashes(p, {12, 28}, {12, 12}, pal.outline, 2.5);
        dashes(p, {12, 12}, {28, 12}, pal.outline, 2.5);
        tube(p, arcPath(QRectF(12, 12, 52, 52), 180, -90), pal.accLeft, kRod);
    };
    d["project"] = [](QPainter& p) {
        poly(p, {{3, 46}, {32, 30}, {61, 46}, {32, 62}}, pal.top);
        poly(p, {{17, 46}, {32, 38}, {47, 46}, {32, 54}}, pal.accLeft);
        dashes(p, {17, 20}, {17, 44}, pal.accent, 2.5);
        dashes(p, {47, 20}, {47, 44}, pal.accent, 2.5);
        box(p, {{17, 20}}, 0, 0, 0, 15, 15, 10, grey());
    };
    d["construction"] = [](QPainter& p) {
        p.setPen(outline());
        p.setBrush(pal.top);
        p.drawEllipse(QPointF(32, 32), 17, 17);
        QPen pen(pal.accent, 6, Qt::CustomDashLine, Qt::FlatCap);
        pen.setDashPattern({2.1, 1.1});
        p.setPen(pen);
        p.drawLine(QPointF(5, 59), QPointF(59, 5));
    };
    d["finish-sketch"] = [](QPainter& p) {
        poly(p, {{3, 43}, {32, 27}, {61, 43}, {32, 59}}, pal.top);
        QPainterPath tick;
        tick.moveTo(15, 27);
        tick.lineTo(28, 40);
        tick.lineTo(50, 9);
        tube(p, tick, pal.accLeft, 7);
    };

    // ----- Constraints -----
    d["c-coincident"] = [](QPainter& p) {
        tube(p, QPointF(9, 54), QPointF(32, 30), pal.left, kRod);
        tube(p, QPointF(32, 30), QPointF(55, 48), pal.left, kRod);
        ball(p, {32, 30}, 11, pal.accLeft);
    };
    // The slanted line becomes level or upright.
    d["c-horizontal"] = [](QPainter& p) {
        dashes(p, {9, 46}, {53, 15}, pal.outline, 3);
        tube(p, QPointF(9, 46), QPointF(55, 46), pal.accLeft, kRod);
    };
    d["c-vertical"] = [](QPainter& p) {
        dashes(p, {18, 55}, {49, 11}, pal.outline, 3);
        tube(p, QPointF(18, 55), QPointF(18, 9), pal.accLeft, kRod);
    };
    d["c-parallel"] = [](QPainter& p) {
        tube(p, QPointF(9, 50), QPointF(33, 10), pal.left, kRod);
        tube(p, QPointF(31, 54), QPointF(55, 14), pal.accLeft, kRod);
    };
    d["c-perpendicular"] = [](QPainter& p) {
        poly(p, {{31, 34}, {47, 34}, {47, 52}, {31, 52}}, pal.top);
        tube(p, QPointF(8, 53), QPointF(56, 53), pal.left, kRod);
        tube(p, QPointF(31, 53), QPointF(31, 9), pal.accLeft, kRod);
    };
    d["c-tangent"] = [](QPainter& p) {
        ball(p, {32, 41}, 18, pal.left);
        tube(p, QPointF(7, 17), QPointF(57, 17), pal.accLeft, kRod);
    };
    d["c-equal"] = [](QPainter& p) {
        tube(p, QPointF(10, 21), QPointF(54, 21), pal.left, 8);
        tube(p, QPointF(10, 43), QPointF(54, 43), pal.accLeft, 8);
    };
    d["c-concentric"] = [](QPainter& p) {
        ball(p, {32, 32}, 27, pal.top);
        ball(p, {32, 32}, 17, pal.left);
        ball(p, {32, 32}, 8, pal.accLeft);
    };
    d["c-midpoint"] = [](QPainter& p) {
        tube(p, QPointF(7, 32), QPointF(57, 32), pal.left, kRod);
        poly(p, {{32, 17}, {47, 32}, {32, 47}, {17, 32}}, pal.accLeft);
    };
    d["c-symmetric"] = [](QPainter& p) {
        dashes(p, {32, 5}, {32, 59}, pal.outline, 3);
        ball(p, {13, 32}, 10, pal.left);
        ball(p, {51, 32}, 10, pal.accLeft);
    };
    d["c-fix"] = [](QPainter& p) {
        QPainterPath shackle;
        shackle.moveTo(20, 34);
        shackle.lineTo(20, 21);
        shackle.arcTo(QRectF(20, 9, 24, 24), 180, -180);
        shackle.lineTo(44, 34);
        tube(p, shackle, pal.left, 5);
        p.setPen(outline());
        p.setBrush(pal.accLeft);
        p.drawRoundedRect(QRectF(11, 30, 42, 29), 4, 4);
        ball(p, {32, 44}, 4, pal.paper);
    };
    d["c-pointOnCurve"] = [](QPainter& p) {
        tube(p, arcPath(QRectF(8, 16, 48, 64), 0, 180), pal.left, kRod);
        ball(p, {17, 25}, 10, pal.accLeft);
    };

    // ----- Options -----
    d["show-constraints"] = [](QPainter& p) {
        poly(p, {{6, 8}, {58, 8}, {58, 44}, {30, 44}, {19, 58}, {19, 44}, {6, 44}}, pal.paper);
        p.setPen(stroke(pal.accent, 6));
        p.drawLine(QPointF(20, 18), QPointF(20, 34));
        p.drawLine(QPointF(44, 18), QPointF(44, 34));
        p.drawLine(QPointF(20, 26), QPointF(44, 26));
    };
    d["show-dimensions"] = [](QPainter& p) {
        poly(p, {{4, 16}, {60, 16}, {60, 48}, {4, 48}}, pal.paper);
        p.setPen(outline());
        for (int i = 1; i < 7; ++i) p.drawLine(QPointF(4 + i * 8, 48), QPointF(4 + i * 8, i % 2 ? 41 : 36));
        doubleArrow(p, {8, 26}, {56, 26}, pal.accent, 4.5);
    };
    d["show-points"] = [](QPainter& p) {
        QPainterPath path;
        path.moveTo(11, 51);
        path.lineTo(28, 15);
        path.lineTo(53, 41);
        tube(p, path, pal.left, 3.5);
        for (const QPointF c : {QPointF(11, 51), QPointF(28, 15), QPointF(53, 41)}) ball(p, c, 8.5, pal.accLeft);
    };
    d["snap"] = [](QPainter& p) {
        // A magnet over a point.
        QPainterPath m;
        m.moveTo(9, 36);
        m.lineTo(9, 26);
        m.arcTo(QRectF(9, 4, 46, 46), 180, -180);
        m.lineTo(55, 36);
        m.lineTo(41, 36);
        m.lineTo(41, 26);
        m.arcTo(QRectF(23, 18, 18, 18), 0, 180);
        m.lineTo(23, 36);
        m.closeSubpath();
        p.setPen(outline());
        p.setBrush(pal.accLeft);
        p.drawPath(m);
        poly(p, {{9, 31}, {23, 31}, {23, 41}, {9, 41}}, pal.top);
        poly(p, {{41, 31}, {55, 31}, {55, 41}, {41, 41}}, pal.top);
        ball(p, {32, 53}, 7, pal.left);
    };
    d["look-at"] = [](QPainter& p) {
        poly(p, {{34, 5}, {60, 5}, {60, 59}, {34, 59}}, pal.top);
        p.setPen(outline());
        p.setBrush(pal.left);
        p.drawEllipse(QPointF(47, 32), 7, 12);
        arrow(p, {3, 32}, {40, 32}, pal.accent, 8);
    };
    d["section-plane"] = [](QPainter& p) {
        const Iso iso{{8, 48}};
        box(p, iso, 0, 0, 0, 24, 24, 10, grey());
        poly(p, {iso.at(-3, -3, 10), iso.at(27, -3, 10), iso.at(27, 27, 10), iso.at(-3, 27, 10)}, pal.accLeft);
        QPainterPath ghost;
        ghost.addPolygon(QPolygonF({iso.at(0, 0, 13), iso.at(0, 0, 30), iso.at(0, 24, 30), iso.at(24, 24, 30), iso.at(24, 24, 13)}));
        ghost.moveTo(iso.at(0, 0, 30));
        ghost.lineTo(iso.at(24, 0, 30));
        ghost.lineTo(iso.at(24, 24, 30));
        dashes(p, ghost, pal.outline, 2);
    };
}

}  // namespace modeler::app::icons
