// Drawings of the generators' fields (fasteners, joints, shapes, mesh tools,
// textures), and the ones every command shares: a position in space, a
// direction, a rotation on a face, a clearance.
// SPDX-License-Identifier: MIT
#include "param_diagram_ctx.h"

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

QPainterPath turned(const QPainterPath& path, QPointF o, double deg) {
    QTransform t;
    t.translate(o.x(), o.y());
    t.rotate(-deg);
    t.translate(-o.x(), -o.y());
    return t.map(path);
}

// The material the field is about, in the accent colour.
void marked(Ctx& c, const QPainterPath& path) {
    QColor f = c.accent;
    f.setAlpha(70);
    c.p.setPen(Ctx::pen(c.accent, 1.2));
    c.p.setBrush(f);
    c.p.drawPath(path);
}

void line(Ctx& c, QPointF a, QPointF b, double w = 1.0) {
    c.p.setPen(Ctx::pen(c.outline, w));
    c.p.drawLine(a, b);
}

// A value the user typed, or the drawing's own when the field is empty.
double shown(const Ctx& c, const std::string& key, double fallback, double scale, double lo, double hi) {
    return std::clamp(std::abs(c.num(key, fallback)) * scale, lo, hi);
}

QString count(int n) { return QString::fromUtf8("×%1").arg(n); }

// ----- Space: a small axis cross seen as the view shows it -----

constexpr double kIso = 0.866;
QPointF iso(double x, double y, double z) { return {(y - x) * kIso, (x + y) * 0.5 - z}; }

QColor axisColour(int i) { return theme::color(i == 0 ? Role::Error : i == 1 ? Role::Success : Role::Info); }

void axisCross(Ctx& c, QPointF o, double len) {
    const QPointF ends[] = {iso(len, 0, 0), iso(0, len, 0), iso(0, 0, len)};
    for (int i = 0; i < 3; ++i) {
        const QColor col = axisColour(i);
        c.p.setPen(Ctx::pen(col, 1.2));
        c.p.drawLine(o, o + ends[i]);
        c.arrow(o + ends[i], ends[i], col);
    }
}

// Where a point is: the way to it along X, then Y, then Z. While one of the
// three fields has the focus, only its part of the way is highlighted.
void paintPoint(Ctx& c, bool block) {
    const QPointF o(38, 26);
    const double x = 18, y = 38, z = 26;
    axisCross(c, o, 12);
    const QPointF a = o + iso(x, 0, 0), b = o + iso(x, y, 0), p = o + iso(x, y, z);
    if (block) {
        // The moved part: where it was, and where it goes.
        const double s = 6;
        QPen pn = Ctx::pen(c.outline, 1.0);
        pn.setStyle(Qt::DashLine);
        c.p.setPen(pn);
        c.p.setBrush(Qt::NoBrush);
        c.p.drawRect(QRectF(o.x() - s, o.y() - s, 2 * s, 2 * s));
        c.body(rect(p.x() - s, p.y() - s, p.x() + s, p.y() + s));
    }
    const QPointF way[] = {o, a, b, p};
    const int axis = c.values.axis ? c.values.axis() : -1;
    for (int i = 0; i < 3; ++i) {
        const bool on = axis < 0 || axis == i;
        QPen pn = Ctx::pen(on ? c.accent : c.faint, on ? 1.6 : 1.0);
        c.p.setPen(pn);
        c.p.drawLine(way[i], way[i + 1]);
        if (on) c.arrow(way[i + 1], way[i + 1] - way[i], c.accent);
    }
    c.p.setPen(Ctx::pen(c.accent, 1.2));
    c.p.setBrush(theme::color(Role::Base));
    c.p.drawEllipse(p, 2.6, 2.6);
}

// A direction in space; `plane` shows the plane it is the normal of, `copies`
// what a pattern does along it.
enum class Along { Nothing, Plane, Copies, Turn };
void paintDirection(Ctx& c, Along what) {
    const std::string& k = c.hi;
    double d[3];
    for (int i = 0; i < 3; ++i) d[i] = c.num(k + "." + std::to_string(i), i == 2 ? 1 : 0, -1e6, 1e6);
    const double l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l < 1e-9) d[0] = d[1] = 0, d[2] = 1;
    else for (double& v : d) v /= l;
    const QPointF o(50, 36);
    // Two directions across it.
    const double h = std::abs(d[2]) < 0.9 ? 0 : 1;
    double u[3] = {d[1] * (1 - h) - 0, h * d[2] - d[0] * (1 - h), -h * d[1]};
    const double ul = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    for (double& v : u) v /= std::max(1e-9, ul);
    const double w[3] = {d[1] * u[2] - d[2] * u[1], d[2] * u[0] - d[0] * u[2], d[0] * u[1] - d[1] * u[0]};
    auto at = [&](double a, double b, double t) {
        return o + iso(u[0] * a + w[0] * b + d[0] * t, u[1] * a + w[1] * b + d[1] * t, u[2] * a + w[2] * b + d[2] * t);
    };
    if (what == Along::Plane) c.body(polygon({at(-20, -20, 0), at(20, -20, 0), at(20, 20, 0), at(-20, 20, 0)}), true);
    axisCross(c, {17, 44}, 13);
    const double len = 28;
    if (what == Along::Copies) {
        for (int i = 0; i < 3; ++i) {
            const QPointF q = at(0, 0, (i - 1) * 19);
            c.body(rect(q.x() - 5, q.y() - 5, q.x() + 5, q.y() + 5), i != 0);
        }
    }
    const QPointF from = what == Along::Copies || what == Along::Turn ? at(0, 0, -len) : o;
    const QPointF tip = at(0, 0, len);
    c.p.setPen(Ctx::pen(c.accent, 2.2));
    c.p.drawLine(from, tip);
    if (std::hypot(tip.x() - from.x(), tip.y() - from.y()) > 6) c.arrow(tip + unit(tip - from) * 2, tip - from, c.accent);
    if (what == Along::Turn) {  // the turn around it
        QPainterPath ring;
        for (int i = 0; i <= 40; ++i) {
            const double t = rad(20 + i * 8.0);
            const QPointF q = at(12 * std::cos(t), 12 * std::sin(t), 0);
            i == 0 ? ring.moveTo(q) : ring.lineTo(q);
        }
        c.p.setPen(Ctx::pen(c.outline, 1.2));
        c.p.setBrush(Qt::NoBrush);
        c.p.drawPath(ring);
        const int n = ring.elementCount();
        const QPointF e(ring.elementAt(n - 1).x, ring.elementAt(n - 1).y), b(ring.elementAt(n - 3).x, ring.elementAt(n - 3).y);
        c.arrow(e, e - b, c.outline);
    }
    if (what != Along::Copies) {
        c.p.setPen(Qt::NoPen);
        c.p.setBrush(c.outline);
        c.p.drawEllipse(o, 1.8, 1.8);
    }
}

// The feature turned on its face, seen from above.
void paintRotation(Ctx& c) {
    double a = c.num("rotation", 0, -360, 360);
    if (std::abs(a) < 12) a = a < 0 ? -30 : 30;
    const QPointF o(46, 36);
    c.body(rect(6, 6, 94, 58, 3), true);
    const QPainterPath part = rect(o.x() - 8, o.y() - 7, o.x() + 26, o.y() + 7, 1.5);
    QPen pn = Ctx::pen(c.faint, 1.0);
    pn.setStyle(Qt::DashLine);
    c.p.setPen(pn);
    c.p.setBrush(Qt::NoBrush);
    c.p.drawPath(part);
    c.body(turned(part, o, a));
    c.p.setPen(Qt::NoPen);
    c.p.setBrush(c.outline);
    c.p.drawEllipse(o, 1.6, 1.6);
    c.angle("rotation", o, 33, 0, a);
}

// Further places on the same face.
void paintPoints(Ctx& c) {
    c.body(rect(6, 6, 94, 58, 3), true);
    c.body(circle({26, 32}, 6));
    for (const QPointF q : {QPointF(50, 20), QPointF(50, 44), QPointF(74, 32)}) {
        marked(c, circle(q, 6));
        c.p.drawLine(q - QPointF(3, 0), q + QPointF(3, 0));
        c.p.drawLine(q - QPointF(0, 3), q + QPointF(0, 3));
    }
}

// A pin in its hole, in section: the gap on both sides, or the overlap of a press fit.
void paintGap(Ctx& c, bool overlap) {
    const double gap = shown(c, overlap ? "interference" : "clearance", overlap ? 0.1 : 0.2, 25, 3.5, 9);
    const double xl = 34, xr = 66;
    c.body(rect(8, 22, 92, 58).subtracted(rect(xl, 21, xr, 52)));
    const double in = overlap ? -gap : gap;
    c.body(rect(xl + in, 6, xr - in, overlap ? 30 : 50, 1), true);
    if (overlap) {
        marked(c, rect(xl - gap, 22, xl, 30));
        marked(c, rect(xr, 22, xr + gap, 30));
        c.linear("interference", {xl - gap, 30}, {xl, 30}, {0, 12});
    } else {
        marked(c, rect(xl, 22, xl + gap, 52));
        marked(c, rect(xr - gap, 22, xr, 52));
        c.linear("clearance", {xl, 22}, {xl + gap, 22}, {0, -8});
    }
}

// ----- Repair -----

void paintTeardrop(Ctx& c) {
    const double a = c.num("angle", 45, 25, 70), r = 12;
    const QPointF o(50, 42), apex(50, 42 - r / std::sin(rad(a)));
    QPainterPath hole = circle(o, r);
    const QPointF tr = polar(o, r, a), tl = polar(o, r, 180 - a);  // where the sides touch the circle
    hole = hole.united(polygon({apex, tr, tl}));
    c.body(rect(8, 4, 92, 60).subtracted(hole));
    c.dashed(apex, o + QPointF(0, r));
    c.angle("angle", apex, 15, 270, a);
}

void paintThickenFaces(Ctx& c) {
    const double d = c.num("distance", 0.5), t = std::clamp(std::abs(d) * 14, 7.0, 22.0);
    const double x = 52, x1 = d < 0 ? x - t : x + t;
    c.body(rect(10, 12, d < 0 ? x1 : x, 58));
    if (d < 0) {
        c.dashed({x, 12}, {x, 58}, true);
        c.dashed({x1, 12}, {x, 12});
        c.dashed({x1, 58}, {x, 58});
    } else {
        marked(c, rect(x, 12, x1, 58));
    }
    c.linear("distance", {std::min(x, x1), 12}, {std::max(x, x1), 12}, {0, -6});
}

void paintBedChamfer(Ctx& c) {
    const double s = shown(c, "size", 0.5, 18, 6, 16), yb = 50;
    const bool tol = c.is("tolerance");
    c.p.setPen(Ctx::pen(c.outline, 2.4));
    c.p.drawLine(QPointF(6, yb + (tol ? 0.0 : 1.5)), QPointF(94, yb + (tol ? 0.0 : 1.5)));  // the bed
    if (tol) {
        // Faces a little above the bed still count as lying on it.
        const double up = shown(c, "tolerance", 0.05, 120, 6, 12);
        c.body(QPolygonF{{18, 12}, {76, 12}, {76, yb - up}, {48, yb - up}, {48, yb - 1}, {18, yb - 1}});
        c.dashed({48, yb - up}, {90, yb - up}, true);
        c.linear("tolerance", {84, yb - up}, {84, yb}, {});
        return;
    }
    c.body(QPolygonF{{22, 12}, {74, 12}, {74, yb - s}, {74 - s, yb}, {22 + s, yb}, {22, yb - s}});
    c.dashed({74, yb - s}, {74, yb});
    c.linear("size", {74, yb - s}, {74, yb}, {8, 0});
    c.linear("size", {74 - s, yb}, {74, yb}, {0, 7});
}

// ----- Fasteners -----

void paintNutTrap(Ctx& c) {
    const bool slot = c.text("style", "pocket") == "slot";
    double d = shown(c, "depth", slot ? 2 : 0, 4, 0, 12);
    if (c.is("depth")) d = std::max(d, 8.0);
    const double h = shown(c, "nutHeight", 2.6, 6, 9, 16), y0 = 8, yf = y0 + d + h;
    const double layer = c.is("sacrificialLayer") ? shown(c, "sacrificialLayer", 0.2, 20, 4, 8) : 0;
    const double hole = c.is("holeDepth") && c.num("holeDepth", 0) > 1e-9 ? 20 : 60 - yf + 2;
    QPainterPath cut = rect(32, slot && d > 0 ? y0 + d : y0 - 1, 68, yf);
    if (slot) cut.addPath(rect(60, y0 + d, 93, yf));
    cut = cut.simplified().united(rect(43, yf - 0.1 + layer, 57, yf + hole));
    if (slot) cut = cut.united(rect(43, y0 - 1, 57, y0 + d + 1));
    c.body(rect(8, y0, 92, 60).subtracted(cut));
    if (!c.is("depth") && !c.is("nutHeight")) c.body(rect(33.5, y0 + d + 1.5, 66.5, yf - 0.5, 1.5), true);  // the nut
    if (layer > 0) marked(c, rect(43, yf, 57, yf + layer));
    c.centreLine({50, 3}, {50, 63});
    if (d > 0) c.linear("depth", {38, y0}, {38, y0 + d}, {});
    c.vertical("nutHeight", 78, y0 + d, yf, 68, 68);
    c.linear("holeDepth", {57, yf}, {57, std::min(60.0, yf + hole)}, {9, 0});
    c.linear("sacrificialLayer", {57, yf}, {57, yf + layer}, {12, 0});
}

void paintToleranceTest(Ctx& c) {
    const double y0 = 12, y1 = 46;
    if (c.is("plateThickness") || c.is("pegHeight")) {  // from the side
        const double t = shown(c, "plateThickness", 4, 3.5, 8, 20), over = 14, yt = 32;
        c.body(rect(8, yt, 92, yt + t));
        for (double x : {24.0, 44.0, 64.0}) c.body(rect(x - 5, yt - over, x + 5, yt + t), true);
        c.vertical("plateThickness", 98, yt, yt + t, 92, 92);
        c.vertical("pegHeight", 80, yt - over, yt + t, 69, 69);
        return;
    }
    const bool slotted = c.is("slotLength") || c.text("style", "pegs") == "slots";
    c.body(rect(4, y0 - 4, 96, y1 + 4, 2), true);
    for (int i = 0; i < 5; ++i) {
        const double x = 14 + 18 * i, r = 4.2, g = 1.0 + i * 0.75;
        const bool on = (c.is("start") && i == 0) || (c.is("stop") && i == 4) || c.is("step");
        const QPointF o(x, (y0 + y1) / 2);
        auto shape = [&](double rr) { return slotted ? rect(x - rr, 16 - (rr - r), x + rr, 42 + (rr - r), 1.5) : circle(o, rr); };
        const QPainterPath ring = shape(r + g).subtracted(shape(r));
        if (on) marked(c, ring);
        else {
            c.p.setPen(Ctx::pen(c.outline, 1.0));
            c.p.setBrush(theme::color(Role::Base));
            c.p.drawPath(ring);
        }
        c.body(shape(r));
        if (i == 2) {
            c.linear("pegDiameter", {x - r, o.y()}, {x + r, o.y()}, {});
            c.linear("slotLength", {x, 16}, {x, 42}, {});
        }
    }
    auto mm = [&](const char* k, double def) { return QString::number(c.num(k, def), 'g', 3); };
    c.label("start", {14, 58}, mm("start", 0.1));
    c.label("stop", {86, 58}, mm("stop", 0.5));
    c.label("step", {50, 58}, "+" + mm("step", 0.05));
}

// ----- Joints -----

void paintSnapWidth(Ctx& c) {
    // From above: the beam on the wall it grows from, the hook at its tip.
    const double w = shown(c, "width", 6, 4, 12, 40);
    c.body(rect(4, 6, 18, 58), true);
    c.body(rect(18, 32 - w / 2, 80, 32 + w / 2));
    c.body(rect(64, 32 - w / 2, 74, 32 + w / 2));
    c.linear("width", {80, 32 - w / 2}, {80, 32 + w / 2}, {9, 0});
}

void paintDovetail(Ctx& c) {
    double a = c.num("angle", 15, 0, 40);
    if (c.is("angle") && a < 8) a = 12;
    if (c.is("offset")) {
        double d = c.num("offset", 0, -1e6, 1e6);
        const double s = d < 0 ? -14 : 14;
        c.body(rect(10, 12, 90, 54));
        c.dashed({44, 4}, {44, 60});
        c.p.setPen(Ctx::pen(c.accent, 2.2));
        c.p.drawLine(QPointF(44 + s, 4), QPointF(44 + s, 60));
        c.linear("offset", {std::min(44.0, 44 + s), 22}, {std::max(44.0, 44 + s), 22}, {});
        return;
    }
    if (c.is("length") || c.is("taper")) {  // from above
        double t = c.num("taper", 0, 0, 12);
        if (c.is("taper") && t < 3) t = 6;
        const double x0 = 14, x1 = 84, h = 12, in = (x1 - x0) * std::tan(rad(t));
        c.body(rect(6, 6, 94, 50, 2), true);
        c.body(QPolygonF{{x0, 28 - h}, {x1, 28 - h + std::min(in, h - 3)}, {x1, 28 + h - std::min(in, h - 3)}, {x0, 28 + h}});
        c.linear("length", {x0, 28 + h}, {x1, 28 + h}, {0, 17});
        if (t > 0) {
            c.dashed({x0, 28 - h}, {x1, 28 - h});
            c.angle("taper", {x0, 28 - h}, 48, 0, -t);
        }
        return;
    }
    const double w = shown(c, "width", 8, 3, 18, 34), h = shown(c, "height", 4, 5, 14, 24), yb = 46, fl = h * std::tan(rad(a));
    c.body(rect(8, yb, 92, 60), true);
    c.body(QPolygonF{{50 - w / 2, yb}, {50 - w / 2 - fl, yb - h}, {50 + w / 2 + fl, yb - h}, {50 + w / 2, yb}});
    c.linear("width", {50 - w / 2, yb}, {50 + w / 2, yb}, {0, 7});
    c.vertical("height", 50 + w / 2 + fl + 9, yb - h, yb, 50 + w / 2 + fl, 50 + w / 2);
    c.dashed({50 - w / 2, yb}, {50 - w / 2, yb - h - 5});
    c.angle("angle", {50 - w / 2, yb}, h + 1, 90, a);
}

void paintPressPin(Ctx& c) {
    const double r = shown(c, "diameter", 4, 2.2, 6, 12), d1 = shown(c, "depth", 6, 3, 12, 22), d2 = shown(c, "depth2", 6, 3, 12, 22);
    const double ch = c.is("chamfer") ? shown(c, "chamfer", 0.5, 6, 3, 5) : 2;
    const double ym = 32, x0 = 12, x1 = 76, cx = 42;
    c.body(rect(x0, 4, x1, ym).subtracted(rect(cx - r - 1.5, ym - d1 - 1, cx + r + 1.5, ym + 1)));
    c.body(rect(x0, ym, x1, 60).subtracted(rect(cx - r - 1.5, ym - 1, cx + r + 1.5, ym + d2 + 1)), true);
    const double t = ym - d1, b = ym + d2;
    c.body(QPolygonF{{cx - r + ch, t}, {cx + r - ch, t}, {cx + r, t + ch}, {cx + r, b - ch}, {cx + r - ch, b}, {cx - r + ch, b},
                     {cx - r, b - ch}, {cx - r, t + ch}});
    c.linear("diameter", {cx - r, ym + 5}, {cx + r, ym + 5}, {});
    c.vertical("depth", 86, t, ym, cx + r, x1);
    c.vertical("depth2", 86, ym, b, x1, cx + r);
    if (c.is("chamfer")) c.leader("chamfer", {cx + r + 16, t - 6}, {cx + r - ch / 2, t + ch / 2});
}

void paintLivingHinge(Ctx& c) {
    if (c.is("thickness")) {  // in section: thick, thin, thick
        const double t = shown(c, "thickness", 0.6, 9, 4, 10), yb = 46;
        c.body(QPolygonF{{8, 22}, {36, 22}, {36, yb - t}, {64, yb - t}, {64, 22}, {92, 22}, {92, yb}, {8, yb}});
        c.linear("thickness", {50, yb - t}, {50, yb}, {});
        return;
    }
    const double x0 = 26, x1 = 70, y0 = 6, y1 = 52;
    const double w = shown(c, "slotWidth", 1, 4, 3, 5), br = shown(c, "bridge", 3, 2, 5, 9), mg = shown(c, "margin", 2, 2.5, 4, 8);
    c.body(rect(4, y0, x0, y1));
    c.body(rect(x1, y0, 92, y1));
    c.body(rect(x0, y0, x1, y1), true);
    const int cols = 4;
    const double pitch = (x1 - x0) / cols, sl = (y1 - y0 - 2 * mg - br) / 2;
    c.p.setBrush(theme::color(Role::Base));
    c.p.setPen(Ctx::pen(c.outline, 1.0));
    auto slot = [&](int i, double a, double b) {
        const double x = x0 + pitch * (i + 0.5);
        c.p.drawPath(rect(x - w / 2, a, x + w / 2, b, w / 2));
    };
    for (int i = 0; i < cols; ++i) {
        if (i % 2 == 0) {
            slot(i, y0 + mg, y0 + mg + sl);
            slot(i, y1 - mg - sl, y1 - mg);
        } else slot(i, y0 + mg + sl / 2, y1 - mg - sl / 2);
    }
    const double xs = x0 + pitch / 2, x3 = x0 + pitch * 2.5;
    c.linear("width", {x0, y1}, {x1, y1}, {0, 7});
    c.linear("length", {92, y0}, {92, y1}, {4, 0});
    c.linear("slotPitch", {xs, y1}, {xs + pitch, y1}, {0, 7});
    c.linear("slotWidth", {x3 - w / 2, y0 + mg + sl / 2}, {x3 + w / 2, y0 + mg + sl / 2}, {});
    c.linear("slotLength", {x3, y0 + mg}, {x3, y0 + mg + sl}, {});
    c.linear("bridge", {xs, y0 + mg + sl}, {xs, y0 + mg + sl + br}, {});
    c.linear("margin", {xs, y0}, {xs, y0 + mg}, {});
}

void paintPrintedHinge(Ctx& c) {
    const double kd = c.num("knuckleDiameter", 6, 0.5), pd = c.num("pinDiameter", 3, 0.1), lt = c.num("leafThickness", 2.5, 0.1);
    if (c.is("leafThickness") || c.is("knuckleDiameter") || c.is("pinDiameter")) {  // from the end
        const QPointF o(50, 32);
        const double r = 19, rp = std::clamp(r * pd / kd, 5.0, 14.0), t = std::clamp(2 * r * lt / kd, 6.0, 24.0);
        c.body(rect(6, o.y() + r - t, 94, o.y() + r).united(circle(o, r)).subtracted(circle(o, rp + 2)));
        c.body(circle(o, rp), true);
        c.linear("leafThickness", {86, o.y() + r - t}, {86, o.y() + r}, {});
        c.linear("knuckleDiameter", {o.x(), o.y() - r}, {o.x(), o.y() + r}, {-26, 0});
        c.linear("pinDiameter", o - QPointF(rp, 0), o + QPointF(rp, 0), {});
        return;
    }
    const int n = std::clamp(static_cast<int>(std::lround(c.num("knuckles", 5, 1, 1000))), 3, 9);
    const double y0 = 6, y1 = 52, lw = 30, cx = 44, kw = 6;
    c.body(rect(cx - lw, y0, cx - kw - 1, y1));
    c.body(rect(cx + kw + 1, y0, cx + lw, y1), true);
    const double s = (y1 - y0) / n;
    for (int i = 0; i < n; ++i) {
        const double a = y0 + i * s + 0.7, b = y0 + (i + 1) * s - 0.7;
        const bool left = i % 2 == 0;
        const QPainterPath k = rect(left ? cx - kw - 2 : cx - kw, a, left ? cx + kw : cx + kw + 2, b, 1);
        if (c.is("knuckles")) marked(c, k);
        else c.body(k, !left);
    }
    c.centreLine({cx, 2}, {cx, 57});
    c.linear("length", {cx + lw, y0}, {cx + lw, y1}, {8, 0});
    c.linear("leafWidth", {cx, y1}, {cx + lw, y1}, {0, 7});
    c.label("knuckles", {90, 29}, count(static_cast<int>(std::lround(c.num("knuckles", 5)))));
}

void paintSplit(Ctx& c) {
    if (c.is("offset")) {
        const double d = c.num("offset", 0, -1e6, 1e6), s = d < 0 ? 12 : -12;
        c.body(rect(24, 6, 76, 58));
        c.dashed({14, 34}, {86, 34});
        c.p.setPen(Ctx::pen(c.accent, 2.2));
        c.p.drawLine(QPointF(14, 34 + s), QPointF(86, 34 + s));
        c.linear("offset", {82, std::min(34.0, 34 + s)}, {82, std::max(34.0, 34 + s)}, {});
        return;
    }
    if (c.is("count")) {  // the cut face from above
        const int n = static_cast<int>(std::lround(c.num("count", 0, 0, 1000))), sh = n == 0 ? 4 : std::clamp(n, 1, 8);
        c.body(rect(8, 10, 72, 54, 3));
        for (int i = 0; i < sh; ++i) {
            const int cols = std::min(4, (sh + 1) / 2 + (sh == 1 ? 1 : 0)), row = i / std::max(1, cols), rows = (sh + cols - 1) / cols;
            const double x = 8 + 64.0 * (i % cols + 0.5) / cols, y = 10 + 44.0 * (row + 0.5) / rows;
            marked(c, circle({x, y}, 5));
        }
        c.label("count", {86, 32}, n == 0 ? QString("A") : count(n));
        return;
    }
    const bool key = c.is("keyWidth") || c.is("keyDepth");
    const double w = key ? shown(c, "keyWidth", 8, 2, 12, 30) : shown(c, "pinDiameter", 5, 2.4, 9, 20);
    const double d = key ? shown(c, "keyDepth", 5, 2.6, 10, 20) : shown(c, "pinDepth", 6, 2.4, 10, 20);
    const double ym = 32, cx = 44, fl = key ? d * 0.45 : 0;
    const QPainterPath pin = key ? polygon({{cx - w / 2 - fl, ym - d}, {cx + w / 2 + fl, ym - d}, {cx + w / 2, ym}, {cx + w / 2 + fl, ym + d},
                                            {cx - w / 2 - fl, ym + d}, {cx - w / 2, ym}})
                                 : rect(cx - w / 2, ym - d, cx + w / 2, ym + d, 2);
    c.body(rect(10, 5, 78, ym - 0.8).subtracted(pin));
    c.body(rect(10, ym + 0.8, 78, 59).subtracted(pin), true);
    c.body(pin);
    c.linear(key ? "keyWidth" : "pinDiameter", {cx - w / 2, ym}, {cx + w / 2, ym}, {});
    c.vertical(key ? "keyDepth" : "pinDepth", 88, ym - d, ym, cx + w / 2 + fl, 78);
}

// ----- Shapes -----

void paintPry(Ctx& c) {
    const double w = shown(c, "pryWidth", 1.5, 6, 6, 14);
    const QPointF o(42, 32);
    c.body(rect(6, 4, 94, 60, 3).subtracted(circle(o, 18).united(rect(o.x(), o.y() - w / 2, 78, o.y() + w / 2))));
    c.linear("pryWidth", {78, o.y() - w / 2}, {78, o.y() + w / 2}, {7, 0});
}

void paintBoxWithLid(Ctx& c) {
    if (c.is("cornerRadius")) {  // from above
        const double r = shown(c, "cornerRadius", 4, 3.5, 6, 22);
        c.body(rect(12, 8, 88, 56, r).subtracted(rect(17, 13, 83, 51, std::max(1.0, r - 5))));
        const QPointF o(88 - r, 8 + r);
        c.leader("cornerRadius", o, polar(o, r, 45));
        return;
    }
    const double w = shown(c, "wall", 2, 2.5, 4, 9), f = shown(c, "floor", 2, 2.5, 4, 9), lt = shown(c, "lidThickness", 2, 2.5, 4, 8);
    const double lip = shown(c, "lipHeight", 4, 1.8, 6, 12), x0 = 22, x1 = 78, y0 = 30, y1 = 60, yl = 8;
    c.body(rect(x0, y0, x1, y1).subtracted(rect(x0 + w, y0 - 1, x1 - w, y1 - f)));
    c.body(rect(x0, yl, x1, yl + lt).united(rect(x0 + w + 1, yl + lt - 0.1, x0 + w + 5, yl + lt + lip)).united(
               rect(x1 - w - 5, yl + lt - 0.1, x1 - w - 1, yl + lt + lip)), true);
    c.linear("wall", {x0, 46}, {x0 + w, 46}, {});
    c.linear("floor", {50, y1 - f}, {50, y1}, {});
    c.linear("lidThickness", {x1, yl}, {x1, yl + lt}, {8, 0});
    c.vertical("lipHeight", 60, yl + lt, yl + lt + lip, 72, x1 - w - 5);
}

void paintGrilleMore(Ctx& c) {
    if (c.is("depth")) {  // in section
        c.body(rect(8, 16, 92, 48), true);
        for (double x : {20.0, 40.0, 60.0}) {
            c.p.setPen(Ctx::pen(c.outline, 1.0));
            c.p.setBrush(theme::color(Role::Base));
            c.p.drawPath(rect(x, 15.5, x + 11, 38));
        }
        c.vertical("depth", 82, 16, 38, 71, 71);
        return;
    }
    QPainterPath face = rect(8, 6, 92, 58), holes;
    const QPointF o(50, 32);
    if (c.is("slotLength")) {
        const double l = shown(c, "slotLength", 14, 2, 12, 34);
        for (int j = 0; j < 4; ++j)
            for (double x = 14 + (j % 2 ? l / 2 + 3 : 0); x + l < 90; x += l + 6) holes.addPath(rect(x, 12 + j * 11, x + l, 18 + j * 11, 3));
        c.body(face.subtracted(holes));
        c.linear("slotLength", {14, 15}, {14 + l, 15}, {});
        return;
    }
    double a = c.num("angle", 0, -180, 180);
    if (std::abs(a) < 8) a = 20;
    for (int i = -5; i <= 5; ++i)
        for (int j = -4; j <= 4; ++j) holes.addPath(rect(50 + i * 13 - 4.5, 32 + j * 13 - 4.5, 50 + i * 13 + 4.5, 32 + j * 13 + 4.5));
    c.body(face.subtracted(turned(holes, o, a).intersected(rect(13, 11, 87, 53))));
    c.dashed({24, 53}, {74, 53});
    c.dashed({24, 53}, polar({24, 53}, 44, a));
    c.angle("angle", {24, 53}, 38, 0, a);
}

void paintKnurlAngle(Ctx& c) {
    const double a = c.num("angle", 30, 5, 70), x0 = 28, x1 = 72, y0 = 5, y1 = 59;
    const QPainterPath body = rect(x0, y0, x1, y1, 2);
    c.body(body);
    c.p.save();
    c.p.setClipPath(body, Qt::IntersectClip);
    c.p.setPen(Ctx::pen(c.outline, 0.9));
    const double t = 70 * std::tan(rad(a)), step = 11 / std::max(0.4, std::cos(rad(a)));
    for (double x = x0 - 90; x < x1 + 90; x += step) {
        c.p.drawLine(QPointF(x, y1), QPointF(x + t, y1 - 70));
        c.p.drawLine(QPointF(x, y1), QPointF(x - t, y1 - 70));
    }
    c.p.restore();
    c.dashed({50, y1}, {50, 2}, true);
    c.p.setPen(Ctx::pen(c.accent, 1.4));
    c.p.drawLine(QPointF(50, y1), polar({50, y1}, 46, 90 - a));
    c.angle("angle", {50, y1}, 38, 90 - a, a);
}

void paintGearDetail(Ctx& c) {
    if (c.is("pressureAngle")) {  // one tooth, large
        const double a = c.num("pressureAngle", 20, 5, 40), h = 34, yb = 54, yt = yb - h, half = 20, in = h * std::tan(rad(a));
        c.body(polygon({{4, 63}, {4, yb}, {50 - half, yb}, {50 - half + std::min(in, half - 4), yt}, {50 + half - std::min(in, half - 4), yt},
                        {50 + half, yb}, {96, yb}, {96, 63}}));
        c.dashed({50 + half, yb}, {50 + half, yt - 8});
        c.angle("pressureAngle", {50 + half, yb}, 32, 90, a);
        return;
    }
    // The shaft hole, large.
    const QPointF o(46, 34);
    const double r = 19;
    QPainterPath bore = circle(o, r);
    if (c.is("flatDepth")) {
        const double d = shown(c, "flatDepth", 0.5, 12, 5, 13);
        bore = bore.subtracted(rect(o.x() - 30, o.y() - r - 1, o.x() + 30, o.y() - r + d));
        c.body(circle(o, 28).subtracted(bore));
        c.dashed({o.x(), o.y() - r}, {82, o.y() - r});
        c.vertical("flatDepth", 82, o.y() - r, o.y() - r + d, o.x() + 6, o.x() + 14);
        return;
    }
    const double w = shown(c, "keyWidth", 2, 5, 8, 18), d = shown(c, "keyDepth", 1, 7, 5, 9);
    bore = bore.united(rect(o.x() - w / 2, o.y() - r - d, o.x() + w / 2, o.y()));
    c.body(circle(o, 30).subtracted(bore));
    c.linear("keyWidth", {o.x() - w / 2, o.y() - r + 4}, {o.x() + w / 2, o.y() - r + 4}, {});
    c.vertical("keyDepth", 84, o.y() - r - d, o.y() - r, o.x() + w / 2, o.x() + 4);
}

void paintText(Ctx& c) {
    if (c.is("depth")) {  // in section
        const bool in = c.text("mode", "emboss") == "engrave";
        const double d = shown(c, "depth", 1, 8, 6, 14), y = 30;
        const QPainterPath marks = in ? rect(24, y - 0.1, 38, y + d).united(rect(50, y - 0.1, 64, y + d))
                                      : rect(24, y - d, 38, y + 0.1).united(rect(50, y - d, 64, y + 0.1));
        const QPainterPath plate = rect(8, y, 84, 56);
        c.body(in ? plate.subtracted(marks) : plate);
        if (!in) c.body(marks, true);
        c.vertical("depth", 76, in ? y : y - d, in ? y + d : y, 64, 64);
        return;
    }
    // Two letters, "AH", of strokes.
    const double h = 38, yb = 52, yt = yb - h;
    const double sw = c.is("weight") ? shown(c, "weight", 0.15, h, 3, 11) : 5.5;
    const double gap = 12 + (c.is("spacing") ? shown(c, "spacing", 1, 4, 5, 12) : 0);
    QPainterPath strokes;
    const double x0 = 18, w = 24, x2 = x0 + w + gap;
    strokes.moveTo(x0, yb), strokes.lineTo(x0 + w / 2, yt), strokes.lineTo(x0 + w, yb);
    strokes.moveTo(x0 + 5, yb - 13), strokes.lineTo(x0 + w - 5, yb - 13);
    strokes.moveTo(x2, yb), strokes.lineTo(x2, yt), strokes.moveTo(x2 + 18, yb), strokes.lineTo(x2 + 18, yt);
    strokes.moveTo(x2, yb - h / 2), strokes.lineTo(x2 + 18, yb - h / 2);
    QPainterPathStroker st;
    st.setWidth(sw);
    st.setJoinStyle(Qt::RoundJoin);
    c.body(st.createStroke(strokes).simplified());
    c.dashed({6, yb + 2.7}, {94, yb + 2.7});
    c.linear("height", {x0 - 2, yt}, {x0 - 2, yb}, {-8, 0});
    c.linear("weight", {x2 + 18 - sw / 2, yt + 9}, {x2 + 18 + sw / 2, yt + 9}, {});
    c.linear("spacing", {x0 + w + 1, yb}, {x2 - 1, yb}, {0, 7});
}

void paintGrid(Ctx& c) {
    if (c.is("heightUnits")) {
        const int n = std::clamp(static_cast<int>(std::lround(c.num("heightUnits", 3, 1, 100))), 1, 8);
        const double y1 = 58, s = std::min(9.0, 50.0 / n);
        c.body(rect(22, y1 - n * s, 66, y1, 1.5));
        for (int i = 1; i < n; ++i) c.dashed({22, y1 - i * s}, {66, y1 - i * s}, true);
        c.linear("heightUnits", {66, y1 - n * s}, {66, y1}, {7, 0});
        c.label("heightUnits", {88, y1 - n * s / 2}, count(static_cast<int>(std::lround(c.num("heightUnits", 3)))));
        return;
    }
    if (c.is("wall")) {
        const double w = shown(c, "wall", 1.2, 4, 4, 9);
        c.body(rect(16, 6, 84, 58, 6).subtracted(rect(16 + w, 6 + w, 84 - w, 58 - w, 3)));
        c.body(rect(50 - w / 2, 6 + w, 50 + w / 2, 58 - w));
        c.linear("wall", {16, 32}, {16 + w, 32}, {});
        return;
    }
    const bool div = c.is("divisionsX") || c.is("divisionsY");
    const char* kx = div ? "divisionsX" : "unitsX";
    const char* ky = div ? "divisionsY" : "unitsY";
    const int nx = static_cast<int>(std::lround(c.num(kx, 1, 1, 1000))), ny = static_cast<int>(std::lround(c.num(ky, 1, 1, 1000)));
    const int sx = std::clamp(nx, 1, 6), sy = std::clamp(ny, 1, 4);
    const double cell = div ? 0 : std::min(60.0 / sx, 40.0 / sy), cw = div ? 56.0 / sx : cell, chh = div ? 40.0 / sy : cell;
    const double x0 = 8, y0 = 6;
    if (div) c.body(rect(x0 - 2, y0 - 2, x0 + sx * cw + 2, y0 + sy * chh + 2, 4));
    for (int i = 0; i < sx; ++i)
        for (int j = 0; j < sy; ++j) c.body(rect(x0 + i * cw + 1, y0 + j * chh + 1, x0 + (i + 1) * cw - 1, y0 + (j + 1) * chh - 1, 2.5), true);
    const double xr = x0 + sx * cw, yb = y0 + sy * chh;
    c.linear(kx, {x0, yb}, {xr, yb}, {0, 6});
    c.linear(ky, {xr, y0}, {xr, yb}, {6, 0});
    c.label(kx, {(x0 + xr) / 2, std::min(yb + 14, 60.0)}, count(nx));
    c.label(ky, {xr + 17, (y0 + yb) / 2}, count(ny));
}

// ----- Meshes and pictures -----

void paintDeflection(Ctx& c) {
    const QPointF o(50, 74);
    const double r = 60;
    QPainterPath arc;
    for (int i = 0; i <= 40; ++i) {
        const QPointF q = polar(o, r, 135 - i * 90.0 / 40);
        i == 0 ? arc.moveTo(q) : arc.lineTo(q);
    }
    QPolygonF chord;
    for (int i = 0; i <= 2; ++i) chord << polar(o, r, 135 - i * 45.0);
    QPolygonF part = chord;
    part << QPointF(92, 60) << QPointF(8, 60);
    c.body(part);
    c.p.setPen(Ctx::pen(c.outline, 1.2));
    c.p.setBrush(Qt::NoBrush);
    c.p.drawPath(arc);
    const double mid = r * std::cos(rad(22.5));
    c.linear("deflection", polar(o, mid, 112.5), polar(o, r, 112.5), {});
}

// A landscape stands for the picture of a lithophane or a relief.
void landscape(Ctx& c, double x0, double y0, double x1, double y1) {
    c.p.save();
    c.p.setClipRect(QRectF(QPointF(x0, y0), QPointF(x1, y1)), Qt::IntersectClip);
    c.p.setPen(Qt::NoPen);
    c.p.setBrush(c.fill);
    const double w = x1 - x0;
    c.p.drawPolygon(QPolygonF{{x0, y1}, {x0 + w * 0.35, y0 + 12}, {x0 + w * 0.7, y1}});
    c.p.drawPolygon(QPolygonF{{x0 + w * 0.4, y1}, {x0 + w * 0.72, y0 + 18}, {x1 + 4, y1}});
    c.p.drawEllipse(QPointF(x1 - 14, y0 + 9), 4.5, 4.5);
    c.p.restore();
}

void paintPicturePlate(Ctx& c, bool relief) {
    if (c.is("arcAngle")) {  // from above
        const double a = c.num("arcAngle", 120, 20, 340), r = 24;
        const QPointF o(50, a > 180 ? 32 : 40);
        QPainterPath band;
        const int n = 40;
        for (int i = 0; i <= n; ++i) {
            const QPointF q = polar(o, r + 3, 90 + a / 2 - a * i / n);
            i == 0 ? band.moveTo(q) : band.lineTo(q);
        }
        for (int i = n; i >= 0; --i) band.lineTo(polar(o, r - 3, 90 + a / 2 - a * i / n));
        band.closeSubpath();
        c.body(band);
        c.dashed(o, polar(o, r - 3, 90 + a / 2));
        c.dashed(o, polar(o, r - 3, 90 - a / 2));
        c.angle("arcAngle", o, 13, 90 - a / 2, a);
        return;
    }
    if (c.is("resolution")) {  // the height samples
        const double s = shown(c, "resolution", 0.5, 20, 7, 15);
        c.body(rect(10, 6, 90, 58), true);
        c.p.setPen(Qt::NoPen);
        c.p.setBrush(c.outline);
        for (double x = 18; x < 88; x += s)
            for (double y = 14; y < 56; y += s) c.p.drawEllipse(QPointF(x, y), 1.3, 1.3);
        const double x = 18 + s * std::floor(35 / s), y = 14 + s * std::floor(20 / s);
        c.linear("resolution", {x, y}, {x + s, y}, {0, -3});
        return;
    }
    if (c.is("minThickness") || c.is("maxThickness") || c.is("baseThickness") || c.is("height")) {  // in section
        const double lo = relief ? shown(c, "baseThickness", 2, 5, 8, 18) : shown(c, "minThickness", 0.8, 10, 7, 14);
        const double hi = lo + (relief ? shown(c, "height", 2, 6, 10, 26) : 20), yb = 58;
        QPainterPath s;
        s.moveTo(8, yb);
        s.lineTo(8, yb - lo);
        s.cubicTo(22, yb - lo, 24, yb - hi, 38, yb - hi);
        s.cubicTo(52, yb - hi, 50, yb - lo, 62, yb - lo);
        s.cubicTo(70, yb - lo, 70, yb - lo - 9, 78, yb - lo - 9);
        s.lineTo(84, yb - lo - 9);
        s.lineTo(84, yb);
        s.closeSubpath();
        c.body(s);
        c.linear(relief ? "baseThickness" : "minThickness", {62, yb - lo}, {62, yb}, {});
        if (relief) {
            c.dashed({8, yb - lo}, {84, yb - lo});
            c.linear("height", {38, yb - hi}, {38, yb - lo}, {});
        } else {
            c.linear("maxThickness", {38, yb - hi}, {38, yb}, {});
        }
        return;
    }
    double b = shown(c, "border", 3, 1.6, 0, 11);
    if (c.is("border")) b = std::max(b, 5.0);
    c.body(rect(12, 4, 88, 50, 1));
    c.p.setPen(Ctx::pen(c.outline, 1.0));
    c.p.setBrush(theme::color(Role::Base));
    c.p.drawRect(QRectF(QPointF(12 + b, 4 + b), QPointF(88 - b, 50 - b)));
    landscape(c, 12 + b, 4 + b, 88 - b, 50 - b);
    c.linear("width", {12, 50}, {88, 50}, {0, 8});
    c.linear("border", {12, 27}, {12 + b, 27}, {});
}

void paintTexture(Ctx& c) {
    if (c.is("depth")) {
        const double d = shown(c, "depth", 0.6, 14, 6, 20);
        QPolygonF s{{8, 58}, {8, 26 + d}};
        for (int i = 0; i < 5; ++i) s << QPointF(16 + i * 15, 26) << QPointF(23.5 + i * 15, 26 + d);
        s << QPointF(84, 58);
        c.body(s);
        c.vertical("depth", 92, 26, 26 + d, 76, 84);
        return;
    }
    const QPointF o(50, 32);
    const QPainterPath face = rect(10, 5, 90, 59, 2);
    if (c.is("seed")) {  // another random arrangement for another number
        c.body(face, true);
        unsigned v = static_cast<unsigned>(std::lround(c.num("seed", 1, 0, 1e6))) * 7919u + 13u;
        auto next = [&] { return (v = v * 1103515245u + 12345u, ((v >> 16) & 1023) / 1023.0); };
        for (int i = 0; i < 5; ++i)
            for (int j = 0; j < 3; ++j) {
                const double x = 20 + i * 15 + (next() - 0.5) * 9, y = 14 + j * 18 + (next() - 0.5) * 9;
                marked(c, circle({x, y}, 2.5 + next() * 4));
            }
        return;
    }
    const double s = c.is("scale") ? shown(c, "scale", 2, 6, 9, 24) : 12;
    double a = c.is("rotation") ? c.num("rotation", 0, -180, 180) : 0;
    if (c.is("rotation") && std::abs(a) < 10) a = 25;
    QPainterPath cells;
    for (int i = -8; i <= 8; ++i)
        for (int j = -7; j <= 7; ++j) cells.addPath(rect(50 + i * s - s * 0.4, 32 + j * s - s * 0.4, 50 + i * s + s * 0.4, 32 + j * s + s * 0.4, s * 0.12));
    c.body(face, true);
    c.body(turned(cells, o, a).intersected(rect(12, 7, 88, 57)));
    c.linear("scale", {50 - s / 2, 32}, {50 + s / 2, 32}, {});
    if (c.is("rotation")) {
        c.dashed({22, 52}, {80, 52}, true);
        c.p.setPen(Ctx::pen(c.accent, 1.2));
        c.p.drawLine(QPointF(22, 52), polar({22, 52}, 50, a));
        c.angle("rotation", {22, 52}, 40, 0, a);
    }
}

// ----- Built-in commands without a drawing of their own size -----

void paintStitch(Ctx& c) {
    c.body(rect(6, 28, 45, 34));
    c.body(rect(55, 28, 94, 34), true);
    c.linear("tolerance", {45, 28}, {55, 28}, {0, -9});
}

void paintSheetHeight(Ctx& c) {
    const double h = shown(c, "distance", 10, 2.2, 12, 34), lean = 0;
    QPainterPath low, high;
    low.moveTo(12, 56);
    low.cubicTo(30, 38, 50, 66, 74, 50);
    high = low.translated(lean, -h);
    QPainterPath sheet = high;
    const QPainterPath back = low.toReversed();
    sheet.lineTo(back.elementAt(0).x, back.elementAt(0).y);
    sheet.cubicTo(back.elementAt(1).x, back.elementAt(1).y, back.elementAt(2).x, back.elementAt(2).y, back.elementAt(3).x, back.elementAt(3).y);
    sheet.closeSubpath();
    c.body(sheet);
    c.p.setPen(Ctx::pen(c.outline, 2.4));
    c.p.setBrush(Qt::NoBrush);
    c.p.drawPath(low);  // the picked curve
    c.linear("distance", {74, 50 - h}, {74, 50}, {10, 0});
}

// A plane across a curve: how far along it.
void paintAlongCurve(Ctx& c) {
    QPainterPath s;
    s.moveTo(8, 48);
    s.cubicTo(34, 6, 56, 62, 92, 20);
    c.p.setPen(Ctx::pen(c.outline, 2.0));
    c.p.setBrush(Qt::NoBrush);
    c.p.drawPath(s);
    double v = c.num("position", 0);
    const double at = std::clamp(v > 1 ? 0.6 : (v <= 0 ? 0.35 : v), 0.08, 0.92);
    QPainterPath way = s;
    QPen pn = Ctx::pen(c.accent, 2.4);
    c.p.setPen(pn);
    QPainterPath part;
    for (int i = 0; i <= 30; ++i) {
        const QPointF q = s.pointAtPercent(at * i / 30);
        i == 0 ? part.moveTo(q) : part.lineTo(q);
    }
    c.p.drawPath(part);
    const QPointF q = s.pointAtPercent(at), t = unit(s.pointAtPercent(at + 0.02) - s.pointAtPercent(at - 0.02)), n(-t.y(), t.x());
    c.arrow(q, t, c.accent);
    marked(c, polygon({q + n * 15 + t * 3, q + n * 15 - t * 3, q - n * 15 - t * 3, q - n * 15 + t * 3}));
}

// Only the kind of the value is known (a plugin's field).
void paintGeneral(Ctx& c) {
    if (c.is("point")) return paintPoint(c, false);
    if (c.is("angle")) {
        c.body(QPolygonF{{18, 54}, {86, 54}, {70, 14}}, true);
        c.angle("angle", {18, 54}, 34, 0, 37);
    } else if (c.is("count")) {
        for (int i = 0; i < 4; ++i) i == 0 ? c.body(rect(12, 24, 26, 38)) : marked(c, rect(12 + i * 20, 24, 26 + i * 20, 38));
    } else {
        c.body(rect(16, 16, 84, 42));
        c.linear("length", {16, 42}, {84, 42}, {0, 10});
    }
}

const std::set<std::string>& sharedKeys() {
    static const std::set<std::string> keys = {"position", "corner", "center",     "origin",    "pivot",   "neutral",
                                               "translate", "axis",  "direction", "direction2", "normal",  "pull",
                                               "rotation",  "points", "clearance", "interference"};
    return keys;
}

}  // namespace

const std::map<std::string, std::set<std::string>>& generatorTable() {
    static const std::map<std::string, std::set<std::string>> t = {
        {"teardrop_hole", {"angle"}},
        {"thicken_faces", {"distance"}},
        {"bed_chamfer", {"size", "tolerance"}},
        {"nut_trap", {"depth", "nutHeight", "holeDepth", "sacrificialLayer"}},
        {"tolerance_test", {"start", "stop", "step", "pegDiameter", "slotLength", "plateThickness", "pegHeight"}},
        {"snap_fit", {"width"}},
        {"dovetail", {"offset", "length", "width", "height", "angle", "taper"}},
        {"press_pin", {"diameter", "depth", "depth2", "chamfer"}},
        {"living_hinge", {"thickness", "width", "length", "slotWidth", "slotLength", "bridge", "slotPitch", "margin"}},
        {"print_in_place_hinge", {"length", "leafWidth", "leafThickness", "knuckleDiameter", "knuckles", "pinDiameter"}},
        {"magnet_pocket", {"pryWidth"}},
        {"box_with_lid", {"wall", "floor", "cornerRadius", "lidThickness", "lipHeight"}},
        {"vent_grille", {"angle", "slotLength", "depth"}},
        {"knurl", {"angle"}},
        {"gear", {"pressureAngle", "flatDepth", "keyWidth", "keyDepth"}},
        {"text", {"height", "depth", "weight", "spacing"}},
        {"gridfinity_bin", {"unitsX", "unitsY", "heightUnits", "divisionsX", "divisionsY", "wall"}},
        {"gridfinity_baseplate", {"unitsX", "unitsY"}},
        {"mesh_boolean", {"deflection"}},
        {"lithophane", {"width", "arcAngle", "minThickness", "maxThickness", "border", "resolution"}},
        {"relief", {"width", "baseThickness", "height", "border", "resolution"}},
        {"split_connectors", {"offset", "count", "pinDiameter", "pinDepth", "keyWidth", "keyDepth"}},
        {"texture", {"scale", "depth", "rotation", "seed"}},
        {"stitch", {"tolerance"}},
        {"surface_extrude", {"distance"}},
        {"construction_plane", {"position"}},
    };
    return t;
}

bool isShared(const std::string& key) { return sharedKeys().count(key) != 0; }

bool paintGenerator(Ctx& c, const std::string& type) {
    if (type == kGeneral) {
        paintGeneral(c);
        return true;
    }
    const auto& t = generatorTable();
    const auto it = t.find(type);
    const std::string& k = c.hi;
    if (it == t.end() || !it->second.count(k)) {
        if (!isShared(k)) return false;
        if (k == "rotation") paintRotation(c);
        else if (k == "points") paintPoints(c);
        else if (k == "clearance" || k == "interference") paintGap(c, k == "interference");
        else if (k == "normal" || k == "pull") paintDirection(c, Along::Plane);
        else if (k == "direction" || k == "direction2") paintDirection(c, type.rfind("pattern", 0) == 0 ? Along::Copies : Along::Nothing);
        else if (k == "axis") paintDirection(c, Along::Turn);
        else paintPoint(c, k == "translate");
        return true;
    }
    if (type == "teardrop_hole") paintTeardrop(c);
    else if (type == "thicken_faces") paintThickenFaces(c);
    else if (type == "bed_chamfer") paintBedChamfer(c);
    else if (type == "nut_trap") paintNutTrap(c);
    else if (type == "tolerance_test") paintToleranceTest(c);
    else if (type == "snap_fit") paintSnapWidth(c);
    else if (type == "dovetail") paintDovetail(c);
    else if (type == "press_pin") paintPressPin(c);
    else if (type == "living_hinge") paintLivingHinge(c);
    else if (type == "print_in_place_hinge") paintPrintedHinge(c);
    else if (type == "magnet_pocket") paintPry(c);
    else if (type == "box_with_lid") paintBoxWithLid(c);
    else if (type == "vent_grille") paintGrilleMore(c);
    else if (type == "knurl") paintKnurlAngle(c);
    else if (type == "gear") paintGearDetail(c);
    else if (type == "text") paintText(c);
    else if (type.rfind("gridfinity", 0) == 0) paintGrid(c);
    else if (type == "mesh_boolean") paintDeflection(c);
    else if (type == "lithophane" || type == "relief") paintPicturePlate(c, type == "relief");
    else if (type == "split_connectors") paintSplit(c);
    else if (type == "texture") paintTexture(c);
    else if (type == "stitch") paintStitch(c);
    else if (type == "surface_extrude") paintSheetHeight(c);
    else if (type == "construction_plane") paintAlongCurve(c);
    else return false;
    return true;
}

}  // namespace modeler::app::diagrams
