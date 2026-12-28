// Pictures of the options of a choice: what a cut does next to a join, a
// round pocket next to a square one. The accent colour shows what the option
// makes; the grey part is the material it works on.
// SPDX-License-Identifier: MIT
#include "param_diagram_ctx.h"

#include <array>

namespace modeler::app::diagrams {

namespace {

using theme::Role;

QPainterPath rect(double x0, double y0, double x1, double y1, double r = 0) {
    QPainterPath p;
    if (r > 0) p.addRoundedRect(QRectF(QPointF(x0, y0), QPointF(x1, y1)), r, r);
    else p.addRect(QRectF(QPointF(x0, y0), QPointF(x1, y1)));
    return p;
}

QPainterPath circle(QPointF o, double r) {
    QPainterPath p;
    p.addEllipse(o, r, r);
    return p;
}

QPainterPath polygon(const QPolygonF& poly) {
    QPainterPath p;
    p.addPolygon(poly);
    p.closeSubpath();
    return p;
}

QPainterPath hexagon(QPointF o, double r, double turn = 0) {
    QPolygonF h;
    for (int i = 0; i < 6; ++i) h << polar(o, r, turn + 60 * i);
    return polygon(h);
}

// What the option makes.
void mark(Ctx& c, const QPainterPath& path, bool solid = true) {
    QColor f = c.accent;
    f.setAlpha(solid ? 105 : 40);
    c.p.setPen(Ctx::pen(c.accent, 1.3));
    c.p.setBrush(f);
    c.p.drawPath(path);
}

void ghost(Ctx& c, const QPainterPath& path, bool accent = false) {
    QPen pn = Ctx::pen(accent ? c.accent : c.faint, 1.1);
    pn.setStyle(Qt::DashLine);
    c.p.setPen(pn);
    c.p.setBrush(Qt::NoBrush);
    c.p.drawPath(path);
}

void stroke(Ctx& c, const QPainterPath& path, double w, bool accent = true) {
    c.p.setPen(Ctx::pen(accent ? c.accent : c.outline, w));
    c.p.setBrush(Qt::NoBrush);
    c.p.drawPath(path);
}

void line(Ctx& c, QPointF a, QPointF b, double w = 1.2, bool accent = false) {
    c.p.setPen(Ctx::pen(accent ? c.accent : c.outline, w));
    c.p.drawLine(a, b);
}

void push(Ctx& c, QPointF a, QPointF b) {
    line(c, a, b, 1.8, true);
    c.arrow(b, b - a, c.accent);
}

// A threaded rod lying between x0 and x1.
QPainterPath threaded(double x0, double x1, double cy, double ro, double ri, double pitch) {
    QPolygonF top, bottom;
    bool out = false;
    for (double x = x0; x <= x1 + 0.01; x += pitch / 2, out = !out) {
        top << QPointF(x, cy - (out ? ro : ri));
        bottom.prepend(QPointF(x, cy + (out ? ro : ri)));
    }
    return polygon(top + bottom);
}

// ----- Every solid command -----

void operation(Ctx& c, const std::string& v) {
    const QPainterPath base = rect(12, 24, 58, 58), tool = rect(40, 8, 84, 42);
    if (v == "join") {
        c.body(base.united(tool));
        mark(c, tool.subtracted(base));
    } else if (v == "cut") {
        c.body(base.subtracted(tool));
        ghost(c, tool, true);
    } else if (v == "intersect") {
        ghost(c, base);
        ghost(c, tool);
        mark(c, base.intersected(tool));
    } else {  // a body of its own
        c.body(rect(8, 26, 46, 58));
        mark(c, rect(54, 8, 92, 42));
    }
}

void extent(Ctx& c, const std::string& v) {
    const double x0 = 26, x1 = 62;
    auto profile = [&](double y) { line(c, {x0 - 8, y}, {x1 + 8, y}, 2.4); };
    if (v == "symmetric") {
        c.body(rect(x0, 10, x1, 54));
        profile(32);
        push(c, {78, 32}, {78, 11});
        push(c, {78, 32}, {78, 53});
    } else if (v == "two") {
        c.body(rect(x0, 8, x1, 56));
        profile(40);
        push(c, {78, 40}, {78, 9});
        push(c, {78, 40}, {78, 55});
    } else if (v == "to") {
        c.body(polygon({{x0, 54}, {x1, 54}, {x1, 24}, {x0, 14}}));
        profile(54);
        line(c, {x0 - 14, 10.1}, {x1 + 22, 29.4}, 2.4, true);  // the face it stops at
        push(c, {44, 50}, {44, 22});
    } else {
        c.body(rect(x0, 16, x1, 54));
        profile(54);
        push(c, {78, 54}, {78, 17});
    }
}

void trim(Ctx& c, const std::string& v) {
    const QPainterPath tool = circle({50, 32}, 17), sheet = rect(8, 24, 92, 40);
    const bool in = v == "inside";
    ghost(c, in ? sheet.subtracted(tool) : sheet.intersected(tool));
    mark(c, in ? sheet.intersected(tool) : sheet.subtracted(tool));
    ghost(c, tool);
}

void hinge(Ctx& c, const std::string& v) {
    // The plane as the view shows it, turned about one of its axes.
    const QPointF o(50, 40), x(-22, 12.7), y(22, 12.7), up(0, -22);
    const bool ax = v == "x";
    c.body(polygon({o - x - y, o + x - y, o + x + y, o - x + y}), true);
    const QPointF along = ax ? x : y, across = ax ? y : x;
    mark(c, polygon({o - along, o + along, o + along + across * 0.75 + up, o - along + across * 0.75 + up}), false);
    line(c, o - along * 1.35, o + along * 1.35, 2.2, true);
}

// ----- Fasteners -----

void threadMode(Ctx& c, const std::string& v) {
    if (v == "internal" || v == "tapped") {
        const bool tapped = v == "tapped";
        QPolygonF hole;
        const double cx = 50, ro = 15, ri = 11, y0 = 10, y1 = tapped ? 46 : 61;
        QPolygonF l, r;
        bool out = true;
        for (double y = y0 - 1; y <= y1; y += 3.5, out = !out) {
            l << QPointF(cx - (out ? ro : ri), y);
            r.prepend(QPointF(cx + (out ? ro : ri), y));
        }
        if (tapped) l << QPointF(cx, y1 + 6);  // the drill's point
        const QPainterPath cut = polygon(l + r);
        c.body(rect(10, y0, 90, 60).subtracted(cut));
        QPainterPath a, b;
        a.addPolygon(l);
        b.addPolygon(r);
        c.p.save();
        c.p.setClipRect(QRectF(0, y0, 100, 50.5), Qt::IntersectClip);
        stroke(c, a, 1.8);
        stroke(c, b, 1.8);
        c.p.restore();
        if (tapped) push(c, {50, 2}, {50, 26});
        return;
    }
    const double cy = 32;
    if (v == "rod") mark(c, threaded(10, 90, cy, 13, 9, 7));
    else if (v == "bolt") {
        c.body(rect(10, cy - 20, 28, cy + 20, 2));
        mark(c, threaded(28, 90, cy, 12, 8.5, 7));
    } else {
        c.body(rect(8, cy - 18, 42, cy + 18));
        mark(c, threaded(42, 92, cy, 14, 10, 7));
    }
}

void threadSeries(Ctx& c, const std::string& v) {
    const double p = v == "fine" ? 7 : 16, d = v == "fine" ? 6 : 13;
    QPolygonF s{{6, 58}}, top;
    bool out = false;
    for (double x = 6; x <= 94.01; x += p / 2, out = !out) top << QPointF(x, out ? 34 - d : 34);
    s << top << QPointF(94, 58);
    c.body(polygon(s));
    QPainterPath t;
    t.addPolygon(top);
    stroke(c, t, 1.8);
}

void boltHead(Ctx& c, const std::string& v) {
    const double cy = 32;
    const QPainterPath head = v == "hex" ? rect(12, cy - 22, 30, cy + 22) : rect(8, cy - 18, 34, cy + 18, 2);
    c.body(threaded(v == "hex" ? 30 : 34, 90, cy, 10, 7.5, 6));
    mark(c, head);
    if (v == "hex") {
        line(c, {12, cy - 11}, {30, cy - 11}, 1.2, true);
        line(c, {12, cy + 11}, {30, cy + 11}, 1.2, true);
    } else {
        c.p.setBrush(theme::color(Role::Base));
        c.p.setPen(Ctx::pen(c.accent, 1.2));
        c.p.drawPath(rect(8, cy - 7, 22, cy + 7));
    }
}

void threadHand(Ctx& c, const std::string& v) {
    const QPainterPath rod = rect(12, 14, 88, 50, 2);
    c.body(rod);
    c.p.save();
    c.p.setClipPath(rod, Qt::IntersectClip);
    const double s = v == "left" ? 12 : -12;
    for (double x = 0; x < 110; x += 13) line(c, {x - s / 2, 14}, {x + s / 2, 50}, 2.4, true);
    c.p.restore();
}

void nutStyle(Ctx& c, const std::string& v) {
    const QPointF o(46, 32);
    const QPainterPath nut = hexagon(o, 15, 30);
    QPainterPath cut = nut;
    if (v == "slot") cut = cut.united(rect(o.x(), o.y() - 13, 95, o.y() + 13));
    c.body(rect(6, 6, 94, 58, 2).subtracted(cut));
    c.body(nut.subtracted(circle(o, 7)), true);
    if (v == "slot") push(c, {92, 32}, {66, 32});
    else stroke(c, nut, 1.8);
}

void layerSide(Ctx& c, const std::string& v) {
    const bool far = v == "far";
    // The face is at the top; the thin layer closes the hole at the far or the near end of the nut.
    c.body(rect(8, 10, 92, 58).subtracted(rect(43, 9, 57, 59)).subtracted(rect(30, 24, 70, 42)));
    mark(c, far ? rect(43, 42, 57, 46) : rect(43, 20, 57, 24));
}

void fitGap(Ctx& c, double gap, bool dial) {
    c.body(rect(8, 8, 92, 56).subtracted(circle({50, 32}, 14 + gap)));
    mark(c, circle({50, 32}, 14 + gap).subtracted(circle({50, 32}, 14)));
    c.body(circle({50, 32}, 14));
    if (dial) {  // measured on the user's own printer
        QPainterPath tick;
        tick.moveTo(43, 32), tick.lineTo(48, 37), tick.lineTo(58, 26);
        stroke(c, tick, 2.4);
    }
}

void pressSlip(Ctx& c, const std::string& v) {
    const bool press = v == "press";
    const double g = press ? -3.5 : 4.5;
    c.body(rect(8, 24, 92, 60).subtracted(rect(34, 23, 66, 54)));
    c.body(rect(34 + g, 6, 66 - g, press ? 32 : 53, 1), true);
    if (press) {
        mark(c, rect(30.5, 24, 34, 32));
        mark(c, rect(66, 24, 69.5, 32));
    } else {
        mark(c, rect(34, 24, 34 + g, 54), false);
        mark(c, rect(66 - g, 24, 66, 54), false);
    }
}

void testLayout(Ctx& c, const std::string& v, bool style) {
    const bool slotted = style && v == "slots", apart = !style && v == "separate";
    c.body(rect(6, 8, 94, apart ? 34 : 56, 2), true);
    for (int i = 0; i < 4; ++i) {
        const double x = 18 + i * 21.5, y = apart ? 21 : 32;
        auto shape = [&](double r, double yy) { return slotted ? rect(x - r, yy - 15 - r, x + r, yy + 15 + r, 1.5) : circle({x, yy}, r); };
        c.p.setPen(Ctx::pen(c.outline, 1.0));
        c.p.setBrush(theme::color(Role::Base));
        c.p.drawPath(shape(slotted ? 6.5 : 8, y));
        mark(c, shape(slotted ? 4 : 5.5, apart ? 49 : y));
    }
}

// ----- Joints -----

QPolygonF tail(double cx, double y, double w, double h, double flare) {
    return {{cx - w / 2, y}, {cx - w / 2 - flare, y - h}, {cx + w / 2 + flare, y - h}, {cx + w / 2, y}};
}

void dovetailMode(Ctx& c, const std::string& v) {
    if (v == "split") {
        const QPainterPath t = polygon(tail(50, 34, 20, 13, 5));
        c.body(rect(16, 6, 84, 34).subtracted(t));
        c.body(rect(16, 34, 84, 58).united(t), true);
        QPainterPath cut;
        cut.moveTo(12, 34), cut.lineTo(40, 34), cut.lineTo(35, 21), cut.lineTo(65, 21), cut.lineTo(60, 34), cut.lineTo(88, 34);
        stroke(c, cut, 2.0);
        return;
    }
    c.body(rect(16, 4, 84, 27).subtracted(polygon(tail(50, 27, 20, 13, 5))));
    c.body(rect(16, 50, 84, 60), true);
    mark(c, polygon(tail(50, 50, 18, 12, 4.5)));
}

void hingeMode(Ctx& c, const std::string& v) {
    const double yb = 44, yt = 24;
    if (v == "join") {
        c.body(rect(6, yt, 38, yb));
        c.body(rect(62, yt, 94, yb));
        mark(c, rect(30, yb, 70, yb + 5));
        return;
    }
    c.body(rect(6, yt, 38, yb));
    c.body(rect(62, yt, 94, yb));
    mark(c, rect(38, yb - 5, 62, yb));
    ghost(c, rect(38, yt, 62, yb - 5));
}

void hingeStyle(Ctx& c, const std::string& v) {
    const double x0 = 30, x1 = 70, y0 = 6, y1 = 58;
    c.body(rect(4, y0, x0, y1));
    c.body(rect(x1, y0, 96, y1));
    const bool thin = v != "slots", slotted = v != "thin";
    if (thin) mark(c, rect(x0, y0, x1, y1), false);
    else c.body(rect(x0, y0, x1, y1));
    if (!slotted) return;
    for (int i = 0; i < 4; ++i) {
        const double x = x0 + 5 + i * 10;
        for (const auto& [a, b] : i % 2 ? std::vector<std::pair<double, double>>{{18, 46}} : std::vector<std::pair<double, double>>{{10, 29}, {35, 54}}) {
            c.p.setBrush(theme::color(Role::Base));
            c.p.setPen(Ctx::pen(c.accent, 1.2));
            c.p.drawPath(rect(x - 2, a, x + 2, b, 2));
        }
    }
}

void connector(Ctx& c, const std::string& v) {
    QPainterPath joint;
    if (v == "pins") joint.addPath(rect(26, 20, 36, 44, 2)), joint.addPath(rect(64, 20, 74, 44, 2));
    else if (v == "dovetail") joint = polygon({{36, 18}, {64, 18}, {57, 32}, {64, 46}, {36, 46}, {43, 32}});
    c.body(rect(10, 5, 90, 30.5).subtracted(joint));
    c.body(rect(10, 33.5, 90, 59).subtracted(joint), true);
    if (!joint.isEmpty()) mark(c, joint);
    else line(c, {4, 32}, {96, 32}, 1.8, true);
}

// ----- Shapes -----

void magnetShape(Ctx& c, const std::string& v) {
    c.body(rect(8, 6, 92, 58, 3), true);
    mark(c, v == "square" ? rect(33, 15, 67, 49) : circle({50, 32}, 18));
}

void lidType(Ctx& c, const std::string& v) {
    const double y = 26;
    const QPainterPath box = rect(18, y, 82, 60).subtracted(rect(24, y - 1, 76, 54));
    if (v == "slide") {
        c.body(box.subtracted(rect(20, y + 3, 90, y + 9)));
        mark(c, rect(34, y + 3.5, 96, y + 8.5));
        push(c, {90, 14}, {62, 14});
        return;
    }
    c.body(box);
    QPainterPath lid = rect(18, 6, 82, 12).united(rect(25, 11.9, 30, 21)).united(rect(70, 11.9, 75, 21));
    if (v == "snap") lid = lid.united(circle({25, 18}, 2.6)).united(circle({75, 18}, 2.6));
    mark(c, lid);
}

void lidPlacement(Ctx& c, const std::string& v) {
    if (v == "assembled") {
        c.body(rect(24, 22, 76, 56));
        mark(c, rect(21, 13, 79, 22, 1));
        return;
    }
    line(c, {4, 56}, {96, 56}, 2.0);
    c.body(rect(8, 22, 46, 55));
    mark(c, rect(54, 47, 93, 55, 1));
}

void grille(Ctx& c, const std::string& v) {
    const QPainterPath face = rect(6, 6, 94, 58, 2);
    QPainterPath holes;
    if (v == "slots") {
        for (int j = 0; j < 4; ++j) holes.addPath(rect(14, 12 + j * 11.5, 86, 18 + j * 11.5, 3));
    } else {
        const double s = 15;
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 5; ++i) {
                const QPointF o(20 + i * s + (j % 2 ? s / 2 : 0), 18 + j * 14);
                if (o.x() > 88) continue;
                holes.addPath(v == "hex" ? hexagon(o, 7.4, 30) : circle(o, 5.8));
            }
    }
    c.body(face.subtracted(holes));
    stroke(c, holes, 1.3);
}

void knurlPattern(Ctx& c, const std::string& v) {
    const QPainterPath rod = rect(10, 12, 90, 52, 2);
    c.body(rod);
    c.p.save();
    c.p.setClipPath(rod, Qt::IntersectClip);
    if (v == "straight") for (double y = 17; y < 52; y += 5) line(c, {10, y}, {90, y}, 1.4, true);
    else
        for (double x = -40; x < 130; x += 10) {
            line(c, {x, 12}, {x + 40, 52}, 1.3, true);
            line(c, {x + 40, 12}, {x, 52}, 1.3, true);
        }
    c.p.restore();
}

void gearStyle(Ctx& c, const std::string& v) {
    const QPainterPath g = rect(26, 5, 74, 59, 1);
    c.body(g);
    c.p.save();
    c.p.setClipPath(g, Qt::IntersectClip);
    const double s = v == "spur" ? 0 : 14;
    for (double y = -8; y < 80; y += 8) {
        if (v == "herringbone") {
            line(c, {26, y}, {50, y - s}, 1.8, true);
            line(c, {50, y - s}, {74, y}, 1.8, true);
        } else line(c, {26, y}, {74, y - s}, 1.8, true);
    }
    c.p.restore();
}

void boreType(Ctx& c, const std::string& v) {
    const QPointF o(50, 32);
    QPainterPath bore = circle(o, 14);
    if (v == "dflat") bore = bore.subtracted(rect(20, 10, 80, 24));
    if (v == "key") bore = bore.united(rect(45, 12, 55, 32));
    c.body(circle(o, 27).subtracted(bore));
    stroke(c, bore, 1.9);
}

void textMode(Ctx& c, const std::string& v) {
    const double y = 34;
    const QPainterPath plate = rect(8, y, 92, 58);
    if (v == "engrave") {
        const QPainterPath cut = rect(24, y - 0.2, 42, y + 11).united(rect(58, y - 0.2, 76, y + 11));
        c.body(plate.subtracted(cut));
        mark(c, cut, false);
        return;
    }
    const double lift = v == "body" ? 9 : 0;
    c.body(plate);
    mark(c, rect(24, y - 13 - lift, 42, y - lift));
    mark(c, rect(58, y - 13 - lift, 76, y - lift));
}

void textAlign(Ctx& c, const std::string& v, bool vertical) {
    // The position is the cross; the lettering lies to one side of it.
    const QPointF o(50, 32);
    const double w = 38, h = 14;
    double x0 = o.x() - w / 2, y0 = o.y() - h / 2;
    if (!vertical) x0 = v == "left" ? o.x() : v == "right" ? o.x() - w : x0;
    else y0 = v == "bottom" ? o.y() - h : v == "top" ? o.y() : y0;
    for (int i = 0; i < 4; ++i) c.body(rect(x0 + i * 10, y0, x0 + i * 10 + 7.5, y0 + h, 1));
    line(c, {o.x(), 6}, {o.x(), 58}, vertical ? 0.8 : 1.8, true);
    line(c, {8, o.y()}, {92, o.y()}, vertical ? 1.8 : 0.8, true);
}

void lithophaneShape(Ctx& c, const std::string& v) {
    if (v == "flat") {
        mark(c, polygon({{18, 18}, {82, 8}, {82, 46}, {18, 56}}));
        return;
    }
    QPainterPath s;
    s.moveTo(16, 14);
    s.quadTo(50, 32, 84, 14);
    s.lineTo(84, 44);
    s.quadTo(50, 62, 16, 44);
    s.closeSubpath();
    mark(c, s);
}

// ----- Purchased parts -----

void screwHead(Ctx& c, const std::string& v) {
    const double cy = 32, r = 7.5, x = 40;
    c.body(threaded(x, 92, cy, r, r - 2, 5));
    QPainterPath h;
    if (v == "countersunk") h = polygon({{x - 14, cy - 21}, {x, cy - r}, {x, cy + r}, {x - 14, cy + 21}});
    else if (v == "button") {
        h.moveTo(x, cy - 18);
        h.cubicTo(x - 20, cy - 17, x - 20, cy + 17, x, cy + 18);
        h.closeSubpath();
    } else if (v == "hex") h = rect(x - 14, cy - 20, x, cy + 20);
    else h = rect(x - 22, cy - 15, x, cy + 15, 2);
    mark(c, h);
    if (v == "hex") {
        line(c, {x - 14, cy - 10}, {x, cy - 10}, 1.2, true);
        line(c, {x - 14, cy + 10}, {x, cy + 10}, 1.2, true);
    }
}

void nutKind(Ctx& c, const std::string& v) {
    const double h = v == "thin" ? 14 : 28, y1 = 50, y0 = y1 - h;
    c.body(rect(20, y0, 80, y1, 2));
    line(c, {36, y0}, {36, y1}, 1.0);
    line(c, {64, y0}, {64, y1}, 1.0);
    if (v == "nyloc") mark(c, rect(30, y0 - 10, 70, y0, 5));  // the nylon ring
    else stroke(c, rect(20, y0, 80, y1, 2), 1.8);
}

void tslot(Ctx& c, const std::string& v) {
    const bool tall = v == "20x40";
    const double s = v == "30x30" ? 40 : v == "40x40" ? 52 : 26, h = tall ? 52 : s, o = s * 0.24, d = s * 0.2;
    const double x0 = 50 - s / 2, y0 = 32 - h / 2;
    QPainterPath cut;
    const int n = tall ? 2 : 1;
    for (int i = 0; i < n; ++i) {
        const double cy = y0 + s * (i + 0.5);
        cut.addPath(rect(x0 - 1, cy - o / 2, x0 + d, cy + o / 2));
        cut.addPath(rect(x0 + s - d, cy - o / 2, x0 + s + 1, cy + o / 2));
        cut.addPath(circle({50, cy}, s * 0.09));
    }
    cut.addPath(rect(50 - o / 2, y0 - 1, 50 + o / 2, y0 + d));
    cut.addPath(rect(50 - o / 2, y0 + h - d, 50 + o / 2, y0 + h + 1));
    mark(c, rect(x0, y0, x0 + s, y0 + h, 2).subtracted(cut));
}

void lying(Ctx& c, const std::string& v) {
    line(c, {6, 56}, {94, 56}, 2.2);
    mark(c, v == "up" ? rect(42, 8, 58, 55) : rect(14, 39, 86, 55));
}

void squareFront(Ctx& c, double s, double shaft) {
    const QPointF o(50, 32);
    mark(c, rect(50 - s / 2, 32 - s / 2, 50 + s / 2, 32 + s / 2, s * 0.12), false);
    for (const QPointF q : {QPointF(-1, -1), QPointF(1, -1), QPointF(1, 1), QPointF(-1, 1)}) c.body(circle(o + q * s * 0.37, 1.8));
    c.body(circle(o, s * 0.26), true);
    c.body(circle(o, shaft));
}

void railSize(Ctx& c, double w) {
    const double cx = 50, yb = 56;
    c.body(rect(cx - w * 1.6, yb - w * 1.9, cx + w * 1.6, yb - w * 0.6, 2).subtracted(rect(cx - w / 2 - 1, yb - w * 1.2, cx + w / 2 + 1, yb)));
    mark(c, rect(cx - w / 2, yb - w * 1.1, cx + w / 2, yb));
}

void pulley(Ctx& c, int teeth, double bore) {
    const QPointF o(50, 32);
    QPainterPath g = circle(o, teeth ? teeth * 1.3 : 26);
    const int n = teeth ? teeth : 20;
    QPainterPath cut;
    for (int i = 0; i < n; ++i) cut.addPath(circle(polar(o, teeth ? teeth * 1.3 : 26, 360.0 * i / n), 1.9));
    g = g.subtracted(cut).subtracted(circle(o, bore));
    if (teeth) mark(c, g);
    else {
        c.body(g);
        stroke(c, circle(o, bore), 2.0);
    }
}

void bracket(Ctx& c, double s) {
    const double x = 50 - s / 2 - 3, y = 32 + s / 2 + 3, t = 5;
    mark(c, polygon({{x, y - s}, {x + t, y - s}, {x + t, y - t * 2.4}, {x + t * 2.4, y - t}, {x + s, y - t}, {x + s, y}, {x, y}}));
}

using Paint = std::function<void(Ctx&, const std::string&)>;
struct Options {
    std::vector<std::string> values;
    Paint paint;
};

void hole(Ctx& c, const std::string& type, const std::string& key, const std::string& v) {
    Values values;
    values.text = [&](const std::string& k) { return k == key ? v : std::string(); };
    // The command's own section drawing, without its dimensions.
    Ctx h{c.p, c.hi, values, {}, c.fill, c.fill2, c.outline, c.faint, c.accent};
    paintBuiltin(h, type);
}

// (feature type, key) to its options; "" as the type: any command.
const std::map<std::pair<std::string, std::string>, Options>& table() {
    using V = const std::string&;
    static const std::map<std::pair<std::string, std::string>, Options> t = {
        {{"", "operation"}, {{"new", "join", "cut", "intersect"}, operation}},
        {{"extrude", "extent"}, {{"one", "symmetric", "two", "to"}, extent}},
        {{"hole", "holeType"}, {{"simple", "counterbore", "countersink"}, [](Ctx& c, V v) { hole(c, "hole", "holeType", v); }}},
        {{"bolt_hole", "head"}, {{"none", "counterbore", "countersink"}, [](Ctx& c, V v) { hole(c, "bolt_hole", "head", v); }}},
        {{"bolt_hole", "fit"},
         {{"fit", "fine", "normal", "coarse"},
          [](Ctx& c, V v) { fitGap(c, v == "fine" ? 2 : v == "normal" ? 4.5 : v == "coarse" ? 8 : 3, v == "fit"); }}},
        {{"trim_surface", "keep"}, {{"outside", "inside"}, trim}},
        {{"construction_plane", "hinge"}, {{"x", "y"}, hinge}},
        {{"thread", "mode"}, {{"external", "internal", "tapped", "rod", "bolt"}, threadMode}},
        {{"thread", "series"}, {{"coarse", "fine"}, threadSeries}},
        {{"thread", "head"}, {{"hex", "socket"}, boltHead}},
        {{"thread", "hand"}, {{"right", "left"}, threadHand}},
        {{"nut_trap", "style"}, {{"pocket", "slot"}, nutStyle}},
        {{"nut_trap", "layerSide"}, {{"far", "near"}, layerSide}},
        {{"tolerance_test", "style"}, {{"pegs", "slots"}, [](Ctx& c, V v) { testLayout(c, v, true); }}},
        {{"tolerance_test", "layout"}, {{"in_place", "separate"}, [](Ctx& c, V v) { testLayout(c, v, false); }}},
        {{"dovetail", "mode"}, {{"pair", "split"}, dovetailMode}},
        {{"press_pin", "fit"}, {{"press", "slip"}, pressSlip}},
        {{"magnet_pocket", "fit"}, {{"press", "slip"}, pressSlip}},
        {{"bearing_pocket", "fit"}, {{"press", "slip"}, pressSlip}},
        {{"living_hinge", "mode"}, {{"cut", "join"}, hingeMode}},
        {{"living_hinge", "style"}, {{"thin", "slots", "thin_slots"}, hingeStyle}},
        {{"magnet_pocket", "shape"}, {{"round", "square"}, magnetShape}},
        {{"box_with_lid", "lidType"}, {{"lip", "snap", "slide"}, lidType}},
        {{"box_with_lid", "lidPlacement"}, {{"beside", "assembled"}, lidPlacement}},
        {{"vent_grille", "pattern"}, {{"hex", "slots", "round"}, grille}},
        {{"knurl", "pattern"}, {{"diamond", "straight"}, knurlPattern}},
        {{"gear", "style"}, {{"spur", "helical", "herringbone"}, gearStyle}},
        {{"gear", "boreType"}, {{"round", "dflat", "key"}, boreType}},
        {{"text", "mode"}, {{"emboss", "engrave", "body"}, textMode}},
        {{"text", "align"}, {{"left", "center", "right"}, [](Ctx& c, V v) { textAlign(c, v, false); }}},
        {{"text", "valign"}, {{"bottom", "middle", "top"}, [](Ctx& c, V v) { textAlign(c, v, true); }}},
        {{"lithophane", "shape"}, {{"flat", "curved"}, lithophaneShape}},
        {{"split_connectors", "connector"}, {{"pins", "dovetail", "none"}, connector}},
        {{"part_screw", "head"}, {{"socket", "button", "countersunk", "hex"}, screwHead}},
        {{"part_nut", "style"}, {{"hex", "thin", "nyloc"}, nutKind}},
        {{"part_profile", "size"}, {{"20x20", "20x40", "30x30", "40x40"}, tslot}},
        {{"part_profile", "orientation"}, {{"along", "up"}, lying}},
        {{"part_stepper", "frame"}, {{"42", "56"}, [](Ctx& c, V v) { squareFront(c, v == "56" ? 54 : 40, v == "56" ? 4.5 : 3); }}},
        {{"part_rail", "size"}, {{"9", "12", "15"}, [](Ctx& c, V v) { railSize(c, v == "9" ? 14 : v == "12" ? 19 : 25); }}},
        {{"part_pulley", "teeth"}, {{"20", "16"}, [](Ctx& c, V v) { pulley(c, v == "16" ? 16 : 20, 6); }}},
        {{"part_pulley", "bore"}, {{"5", "8"}, [](Ctx& c, V v) { pulley(c, 0, v == "8" ? 13 : 8); }}},
        {{"part_corner_bracket", "size"}, {{"20", "30", "40"}, [](Ctx& c, V v) { bracket(c, v == "20" ? 26 : v == "30" ? 38 : 50); }}},
    };
    return t;
}

const Options* find(const std::string& type, const std::string& key) {
    auto it = table().find({type, key});
    if (it == table().end()) it = table().find({"", key});
    return it == table().end() ? nullptr : &it->second;
}

}  // namespace

bool hasChoice(const std::string& type, const std::string& key, const std::string& value) {
    const Options* o = find(type, key);
    return o && std::find(o->values.begin(), o->values.end(), value) != o->values.end();
}

std::vector<std::array<std::string, 3>> allChoices() {
    std::vector<std::array<std::string, 3>> out;
    for (const auto& [id, o] : table())
        for (const auto& v : o.values) out.push_back({id.first, id.second, v});
    return out;
}

void paintChoice(QPainter& p, const QRectF& r, const std::string& type, const std::string& key, const std::string& value) {
    const Options* o = find(type, key);
    if (!o) return;
    static const std::string none;
    onSheet(p, r, none, {}, [&](Ctx& c) { o->paint(c, value); });
}

}  // namespace modeler::app::diagrams
