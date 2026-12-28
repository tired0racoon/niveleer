// SPDX-License-Identifier: MIT
#include "panel_figures.h"

#include "param_diagram_ctx.h"
#include "theme.h"

#include <map>

namespace modeler::app::ui::figures {

namespace {

using diagrams::Ctx;
using diagrams::polar;
using diagrams::rad;
using diagrams::unit;
using theme::Role;

QPainterPath box(double x0, double y0, double x1, double y1, double r = 0) {
    QPainterPath p;
    if (r > 0) p.addRoundedRect(QRectF(QPointF(x0, y0), QPointF(x1, y1)), r, r);
    else p.addRect(QRectF(QPointF(x0, y0), QPointF(x1, y1)));
    return p;
}

QPainterPath disc(QPointF o, double rx, double ry = 0) {
    QPainterPath p;
    p.addEllipse(o, rx, ry > 0 ? ry : rx);
    return p;
}

QPainterPath shape(std::initializer_list<QPointF> points) {
    QPainterPath p;
    p.addPolygon(QPolygonF(QList<QPointF>(points)));
    p.closeSubpath();
    return p;
}

QColor soft(const QColor& c, int alpha = 70) {
    QColor s = c;
    s.setAlpha(alpha);
    return s;
}

// What the value or the choice is about.
void marked(Ctx& c, const QPainterPath& path, double w = 1.2) {
    c.p.setPen(Ctx::pen(c.accent, w));
    c.p.setBrush(soft(c.accent));
    c.p.drawPath(path);
}

void stroke(Ctx& c, const QPainterPath& path, const QColor& colour, double w = 1.2) {
    c.p.setPen(Ctx::pen(colour, w));
    c.p.setBrush(Qt::NoBrush);
    c.p.drawPath(path);
}

void line(Ctx& c, QPointF a, QPointF b, const QColor& colour, double w = 1.2) {
    c.p.setPen(Ctx::pen(colour, w));
    c.p.drawLine(a, b);
}

void arrowLine(Ctx& c, QPointF a, QPointF b, const QColor& colour, double w = 1.6) {
    line(c, a, b, colour, w);
    c.arrow(b, b - a, colour);
}

// ----- The printer -----

// The build volume seen from above at an angle: the bed, the height over it
// and the nozzle, in the proportions of the profile.
void printer(Ctx& c) {
    const bool round = c.num("round", 0) > 0.5;
    double x = c.num("bedX", 220, 1), y = round ? x : c.num("bedY", 220, 1), z = c.num("bedZ", 250, 1);
    const double top = std::max({x, y, z});
    x = std::max(x, top * 0.25), y = std::max(y, top * 0.25), z = std::max(z, top * 0.2);
    auto iso = [](double a, double b, double h) { return QPointF((a - b) * 0.866, -(a + b) * 0.42 - h); };
    // Fitted into the sheet with room for the dimensions.
    const double w = (x + y) * 0.866, h = (x + y) * 0.42 + z, s = std::min(72.0 / w, 50.0 / h);
    const QPointF o(50 - (x - y) * 0.866 * s / 2, 57);
    auto at = [&](double a, double b, double t) { return o + iso(a, b, t) * s; };
    const QPainterPath bed = round ? disc(at(x / 2, y / 2, 0), x * 0.866 * s * 0.707 * 1.0, x * 0.42 * s * 1.0)
                                   : shape({at(0, 0, 0), at(x, 0, 0), at(x, y, 0), at(0, y, 0)});
    c.body(bed);
    // The edges of the volume.
    QPen thin = Ctx::pen(c.faint, 1.0);
    c.p.setPen(thin);
    c.p.setBrush(Qt::NoBrush);
    if (round) {
        const double rx = x * 0.866 * s * 0.707, ry = x * 0.42 * s;
        const QPointF m = at(x / 2, y / 2, 0), u(0, -z * s);
        c.p.drawEllipse(m + u, rx, ry);
        c.p.drawLine(m + QPointF(-rx, 0), m + QPointF(-rx, 0) + u);
        c.p.drawLine(m + QPointF(rx, 0), m + QPointF(rx, 0) + u);
        c.linear("bedX", m - QPointF(rx, 0), m + QPointF(rx, 0), {});
        c.vertical("bedZ", m.x() + rx + 6, m.y() - z * s, m.y(), m.x() + rx, m.x() + rx);
        return;
    }
    const QPointF t0 = at(0, 0, z), t1 = at(x, 0, z), t2 = at(x, y, z), t3 = at(0, y, z);
    c.p.drawPolygon(QPolygonF{t0, t1, t2, t3});
    c.p.drawLine(at(0, 0, 0), t0);
    c.p.drawLine(at(x, 0, 0), t1);
    c.p.drawLine(at(0, y, 0), t3);
    c.linear("bedX", at(0, 0, 0), at(x, 0, 0), QPointF(0.42, 0.866) * 5);
    c.linear("bedY", at(0, 0, 0), at(0, y, 0), QPointF(-0.42, 0.866) * 5);
    c.linear("bedZ", at(x, 0, 0), t1, {6, 0});
}

// A nozzle laying a line on the layer below.
void nozzle(Ctx& c) {
    const double d = std::clamp(c.num("nozzle", 0.4, 0) * 26, 6.0, 26.0) / 2;
    c.body(shape({{34, 2}, {66, 2}, {66, 16}, {50 + d + 4, 36}, {50 - d - 4, 36}, {34, 16}}));
    c.p.setPen(Qt::NoPen);
    c.p.setBrush(theme::color(Role::Base));
    c.p.drawRect(QRectF(QPointF(50 - d, 2), QPointF(50 + d, 36)));
    marked(c, box(50 - d + 0.6, 2, 50 + d - 0.6, 43));
    marked(c, box(10, 43, 50 + d, 50));
    c.body(box(10, 50, 90, 57));
    c.linear("nozzle", {50 - d, 36}, {50 + d, 36}, {});
}

// Layers printed one on another, cut across.
void layers(Ctx& c, const std::string& key, double fallback) {
    const double h = std::clamp(c.num(key, fallback, 0) * 34, 4.0, 15.0);
    double y = 58;
    for (int i = 0; y - h > 5; ++i, y -= h) {
        const bool last = y - 2 * h <= 5;
        if (last) marked(c, box(20, y - h, 72, y, h / 2.2));
        else c.body(box(20, y - h, 72, y, h / 2.2));
        if (last) c.vertical(key, 82, y - h, y, 72, 72);
    }
}

void plates(Ctx& c) {
    for (int i = 2; i >= 0; --i) {
        const QPointF o(38 + i * 11, 40 - i * 11);
        const QPainterPath p = shape({o + QPointF(-28, 4), o + QPointF(0, 16), o + QPointF(28, 4), o + QPointF(0, -8)});
        c.p.setPen(Qt::NoPen);
        c.p.setBrush(theme::color(Role::Base));
        c.p.drawPath(p);
        i == 0 ? c.body(p) : marked(c, p);
    }
    c.label("maxPlates", {84, 54}, QString::fromUtf8("≤ %1").arg(int(c.num("maxPlates", 8))));
}

// ----- Materials -----

void reel(Ctx& c, QPointF o, double r) {
    c.body(disc(o, r));
    marked(c, disc(o, r * 0.78));
    c.body(disc(o, r * 0.36));
}

void density(Ctx& c) {
    // One cubic centimetre, and what it weighs.
    const QPointF o(36, 30);
    const double s = 17;
    c.body(shape({o + QPointF(0, -s * 1.1), o + QPointF(s, -s * 0.55), o, o + QPointF(-s, -s * 0.55)}), true);
    marked(c, shape({o, o + QPointF(s, -s * 0.55), o + QPointF(s, s * 0.6), o + QPointF(0, s * 1.15)}));
    marked(c, shape({o, o + QPointF(-s, -s * 0.55), o + QPointF(-s, s * 0.6), o + QPointF(0, s * 1.15)}));
    c.label("", {36, 57}, QString::fromUtf8("1 cm³"));
    c.label("density", {76, 30}, QString("%1 g").arg(c.num("density", 1.24), 0, 'f', 2));
}

void filament(Ctx& c) {
    c.body(box(8, 24, 66, 44));
    marked(c, disc({66, 34}, 6, 10));
    c.vertical("filament", 84, 24, 44, 66, 66);
}

void cost(Ctx& c) {
    reel(c, {34, 32}, 25);
    marked(c, disc({76, 42}, 13));
    c.p.setPen(Ctx::pen(c.accent, 1.6));
    c.p.drawLine(QPointF(72, 42), QPointF(80, 42));
    c.p.drawLine(QPointF(76, 38), QPointF(76, 46));
    c.label("", {34, 32}, "1 kg");
}

void shrink(Ctx& c, bool vertical) {
    const double d = 9;
    c.p.setPen(QPen(Ctx::pen(c.faint, 1.0)));
    c.dashed({16, 8}, {84, 8});
    c.dashed({84, 8}, {84, 56});
    c.dashed({84, 56}, {16, 56});
    c.dashed({16, 56}, {16, 8});
    if (vertical) {
        c.body(box(16, 8 + d, 84, 56));
        for (double y = 24; y < 56; y += 7) line(c, {16, y}, {84, y}, soft(c.outline, 60), 1.0);
        for (double x : {34.0, 66.0}) arrowLine(c, {x, 6}, {x, 8 + d}, c.accent);
    } else {
        c.body(box(16 + d, 8, 84 - d, 56));
        for (double y = 15; y < 56; y += 7) line(c, {16 + d, y}, {84 - d, y}, soft(c.outline, 60), 1.0);
        arrowLine(c, {12, 32}, {16 + d, 32}, c.accent);
        arrowLine(c, {88, 32}, {84 - d, 32}, c.accent);
    }
}

void gap(Ctx& c) {
    const double g = std::clamp(c.num("clearance", 0.2, 0) * 22, 3.0, 11.0);
    c.body(shape({{10, 18}, {50 - 13 - g, 18}, {50 - 13 - g, 56}, {50 + 13 + g, 56}, {50 + 13 + g, 18}, {90, 18}, {90, 61}, {10, 61}}));
    marked(c, box(50 - 13 - g, 18, 50 - 13, 56));
    marked(c, box(50 + 13, 18, 50 + 13 + g, 56));
    c.body(box(37, 5, 63, 56));
    c.linear("clearance", {50 - 13 - g, 18}, {37, 18}, {0, -7});
}

// ----- Print settings -----

// A part cut open: walls round it, solid layers below and above, infill inside.
void section(Ctx& c) {
    const int walls = int(std::clamp(c.num("walls", 2), 0.0, 6.0)), top = int(std::clamp(c.num("top", 4), 0.0, 6.0)),
              bottom = int(std::clamp(c.num("bottom", 4), 0.0, 6.0));
    const double infill = c.num("infill", 15, 0, 100), t = 4.2;
    const QRectF r(QPointF(12, 5), QPointF(88, 59));
    c.body(box(r.left(), r.top(), r.right(), r.bottom()), true);
    const QRectF in = r.adjusted(walls * t, top * t, -walls * t, -bottom * t);
    // The infill: closer lines for more of it.
    if (infill > 0.5 && in.isValid()) {
        c.p.save();
        c.p.setClipRect(in);
        const double step = std::clamp(90.0 / std::max(infill, 5.0) * 1.6, 2.2, 22.0);
        c.p.setPen(Ctx::pen(c.is("infill") ? c.accent : c.faint, c.is("infill") ? 1.4 : 1.0));
        for (double d = -70; d < 160; d += step) {
            c.p.drawLine(QPointF(d, 0), QPointF(d + 64, 64));
            c.p.drawLine(QPointF(d + 64, 0), QPointF(d, 64));
        }
        c.p.restore();
    }
    auto bar = [&](const std::string& key, const QRectF& b) { c.is(key) ? marked(c, box(b.left(), b.top(), b.right(), b.bottom())) : c.body(box(b.left(), b.top(), b.right(), b.bottom())); };
    const double ix = r.left() + walls * t, jx = r.right() - walls * t;
    for (int i = 0; i < top; ++i) bar("top", {QPointF(ix, r.top() + i * t), QPointF(jx, r.top() + (i + 1) * t)});
    for (int i = 0; i < bottom; ++i) bar("bottom", {QPointF(ix, r.bottom() - (i + 1) * t), QPointF(jx, r.bottom() - i * t)});
    for (int i = 0; i < walls; ++i) {
        bar("walls", {QPointF(r.left() + i * t, r.top()), QPointF(r.left() + (i + 1) * t, r.bottom())});
        bar("walls", {QPointF(r.right() - (i + 1) * t, r.top()), QPointF(r.right() - i * t, r.bottom())});
    }
}

void lineWidth(Ctx& c) {
    c.body(box(8, 46, 92, 58));
    c.body(box(8, 28, 34, 46, 8), true);
    marked(c, box(34, 28, 66, 46, 8));
    c.body(box(66, 28, 92, 46, 8), true);
    c.linear("lineWidth", {34, 32}, {66, 32}, {0, -14});
}

// ----- The print check -----

void overhang(Ctx& c) {
    const double a = c.num("overhang", 45, 5, 85);
    const QPointF o(38, 46);
    const double len = std::min(38.0 / std::cos(rad(a)), 50.0 / std::max(0.05, std::sin(rad(a))));
    const QPointF tip = o + QPointF(std::sin(rad(a)), -std::cos(rad(a))) * len;
    c.body(shape({{16, 58}, {38, 58}, o, tip, {tip.x(), std::max(4.0, tip.y() - 4)}, {16, std::max(4.0, tip.y() - 4)}}));
    line(c, {8, 58}, {92, 58}, c.outline, 2.0);
    c.dashed(o, o + QPointF(0, -40));
    line(c, o, tip, c.accent, 1.8);
    c.angle("overhang", o, 25, 90, -a);
}

void minWall(Ctx& c) {
    const double w = std::clamp(c.num("minWall", 0.8, 0) * 12, 5.0, 26.0);
    c.body(shape({{10, 58}, {10, 48}, {50 - w / 2, 48}, {50 - w / 2, 14}, {50 + w / 2, 14}, {50 + w / 2, 48}, {90, 48}, {90, 58}}));
    c.linear("minWall", {50 - w / 2, 26}, {50 + w / 2, 26}, {});
}

// ----- The view and the mouse -----

void camera(Ctx& c, QPointF o, double s = 1) {
    c.body(box(o.x() - 9 * s, o.y() - 6 * s, o.x() + 4 * s, o.y() + 6 * s, 2));
    c.body(shape({o + QPointF(4, -3) * s, o + QPointF(10, -6) * s, o + QPointF(10, 6) * s, o + QPointF(4, 3) * s}));
}

void fov(Ctx& c) {
    const double a = c.num("fov", 20, 4, 90) / 2;
    const QPointF o(20, 32);
    const double reach = 66, up = std::tan(rad(a)) * reach;
    const double k = std::min(1.0, 29 / up);
    c.p.setPen(Qt::NoPen);
    c.p.setBrush(soft(c.accent, 40));
    c.p.drawPath(shape({o, o + QPointF(reach * k, -up * k), o + QPointF(reach * k, up * k)}));
    camera(c, {14, 32});
    line(c, o, o + QPointF(reach * k, -up * k), c.accent, 1.4);
    line(c, o, o + QPointF(reach * k, up * k), c.accent, 1.4);
    c.angle("fov", o, 34, -a, 2 * a);
    c.body(box(72, 24, 86, 40));
}

void mouse(Ctx& c, QPointF o, double s) {
    c.body(box(o.x() - 11 * s, o.y() - 17 * s, o.x() + 11 * s, o.y() + 17 * s, 10 * s));
    line(c, o + QPointF(-11, -4) * s, o + QPointF(11, -4) * s, c.outline, 1.0);
    marked(c, box(o.x() - 2.5 * s, o.y() - 14 * s, o.x() + 2.5 * s, o.y() - 6 * s, 2.5 * s));
}

void cube(Ctx& c, QPointF o, double s, bool parallel, bool on) {
    // Perspective: the far face is smaller; parallel: as large as the near one.
    const double f = parallel ? 1.0 : 0.55, dx = parallel ? s * 0.75 : s * 0.62, dy = -s * 0.6;
    auto face = [&](QPointF m, double k) {
        return std::array<QPointF, 4>{m + QPointF(-s, -s) * k * 0.5, m + QPointF(s, -s) * k * 0.5, m + QPointF(s, s) * k * 0.5, m + QPointF(-s, s) * k * 0.5};
    };
    const auto a = face(o + QPointF(-dx / 2, -dy / 2), 1), b = face(o + QPointF(dx / 2, dy / 2), f);
    const auto part = [&](const QPainterPath& p, bool lighter) { on && !lighter ? marked(c, p) : c.body(p, lighter); };
    part(shape({a[0], a[1], b[1], b[0]}), true);
    part(shape({a[1], a[2], b[2], b[1]}), true);
    part(shape({a[0], a[1], a[2], a[3]}), false);
}

void zoomSpeed(Ctx& c) {
    mouse(c, {22, 32}, 1.3);
    const double k = std::clamp(c.num("zoomSpeed", 100) / 100, 0.2, 3.0);
    const double s = 9, big = s + 6 + 7 * k;
    c.body(box(66 - s / 1, 32 - s, 66 + s, 32 + s));
    c.p.setBrush(Qt::NoBrush);
    c.dashed({66 - big, 32 - big}, {66 + big, 32 - big}, true);
    c.dashed({66 + big, 32 - big}, {66 + big, 32 + big}, true);
    c.dashed({66 + big, 32 + big}, {66 - big, 32 + big}, true);
    c.dashed({66 - big, 32 + big}, {66 - big, 32 - big}, true);
    arrowLine(c, {66 + s, 32 - s}, {66 + big - 1, 32 - big + 1}, c.accent);
}

void orbitSpeed(Ctx& c) {
    const double a = std::clamp(c.num("orbitSpeed", 100) * 0.9, 25.0, 270.0);
    c.body(disc({50, 34}, 34, 13), true);
    cube(c, {50, 28}, 17, true, false);
    QPainterPath arc;
    for (int i = 0; i <= 30; ++i) {
        const double t = rad(-60 + a * i / 30 - 90);
        const QPointF q(50 + 38 * std::cos(t), 34 - 17 * std::sin(t));
        i == 0 ? arc.moveTo(q) : arc.lineTo(q);
    }
    stroke(c, arc, c.accent, 1.8);
    const QPointF e = arc.currentPosition(), d = arc.pointAtPercent(0.96);
    c.arrow(e, e - d, c.accent);
}

// ----- Pictures of choices -----

void orbit(Ctx& c, bool freely) {
    cube(c, {50, 32}, 20, true, false);
    auto ring = [&](double rx, double ry) {
        QPainterPath arc;
        for (int i = 0; i <= 40; ++i) {
            const double t = rad(150 + 250.0 * i / 40);
            const QPointF q(50 + rx * std::cos(t), 32 - ry * std::sin(t));
            i == 0 ? arc.moveTo(q) : arc.lineTo(q);
        }
        stroke(c, arc, c.accent, 1.8);
        c.arrow(arc.currentPosition(), arc.currentPosition() - arc.pointAtPercent(0.96), c.accent);
    };
    ring(36, 12);
    if (freely) ring(13, 28);
    else line(c, {14, 60}, {86, 60}, c.outline, 2.0);  // the level floor
}

// A window in the colours of the theme it stands for.
void window(Ctx& c, const QRectF& r, bool dark, const QPainterPath& clip = {}) {
    const QColor bg(dark ? "#2b2f36" : "#f3f5f9"), panel(dark ? "#1f2227" : "#ffffff"), ink(dark ? "#c8ced8" : "#4a5260");
    c.p.save();
    if (!clip.isEmpty()) c.p.setClipPath(clip);
    c.p.setPen(Ctx::pen(theme::color(Role::Muted), 1.0));
    c.p.setBrush(bg);
    c.p.drawRoundedRect(r, 3, 3);
    c.p.setPen(Qt::NoPen);
    c.p.setBrush(panel);
    c.p.drawRect(QRectF(r.left() + 4, r.top() + 11, r.width() * 0.26, r.height() - 15));
    c.p.setBrush(ink);
    for (int i = 0; i < 3; ++i) c.p.drawEllipse(QPointF(r.left() + 6 + i * 5, r.top() + 5.5), 1.4, 1.4);
    for (int i = 0; i < 3; ++i) c.p.drawRect(QRectF(r.left() + 7, r.top() + 16 + i * 7, r.width() * 0.17, 2));
    c.p.setBrush(QColor("#1e88e5"));
    c.p.drawRoundedRect(QRectF(r.left() + r.width() * 0.48, r.top() + r.height() * 0.42, r.width() * 0.32, r.height() * 0.32), 2, 2);
    c.p.restore();
}

void themes(Ctx& c, const std::string& mode) {
    const QRectF r(QPointF(16, 5), QPointF(84, 59));
    if (mode != "system") return window(c, r, mode == "dark");
    window(c, r, false);
    window(c, r, true, shape({{84, 0}, {84, 64}, {38, 64}, {62, 0}}));
}

void grid(Ctx& c) {
    c.p.setPen(Ctx::pen(c.accent, 1.0));
    for (int i = -3; i <= 3; ++i) {
        const double k = i * 6.5;
        c.p.drawLine(QPointF(50 + k * 1.1 - 22, 42 + k * 0.42 + 9), QPointF(50 + k * 1.1 + 22, 42 + k * 0.42 - 9));
        c.p.drawLine(QPointF(50 + k * 1.1 - 22, 42 - k * 0.42 - 9), QPointF(50 + k * 1.1 + 22, 42 - k * 0.42 + 9));
    }
    cube(c, {50, 28}, 18, true, false);
}

void wheel(Ctx& c, bool inverted) {
    mouse(c, {24, 34}, 1.3);
    arrowLine(c, {44, 48}, {44, 16}, c.accent);  // rolled forward
    const double s = inverted ? 7 : 15;
    c.body(box(74 - s, 32 - s, 74 + s, 32 + s));
    const double q = inverted ? 15 : 7;
    c.dashed({74 - q, 32 - q}, {74 + q, 32 - q});
    c.dashed({74 + q, 32 - q}, {74 + q, 32 + q});
    c.dashed({74 + q, 32 + q}, {74 - q, 32 + q});
    c.dashed({74 - q, 32 + q}, {74 - q, 32 - q});
}

void zoomTarget(Ctx& c, bool cursor) {
    c.body(box(8, 5, 92, 59, 3), true);
    const QPointF t = cursor ? QPointF(68, 22) : QPointF(50, 32);
    for (double r : {5.0, 11.0}) stroke(c, disc(t, r), c.accent, r < 6 ? 1.6 : 1.0);
    if (!cursor) c.body(box(24, 14, 34, 24));
    const QPointF at(68, 22);
    c.p.setPen(Ctx::pen(c.outline, 1.0));
    c.p.setBrush(theme::color(Role::Base));
    c.p.drawPath(shape({at, at + QPointF(0, 17), at + QPointF(4, 13), at + QPointF(7, 19), at + QPointF(10, 17.5), at + QPointF(7, 12), at + QPointF(12, 11.5)}));
}

void splash(Ctx& c) {
    c.body(box(6, 5, 94, 59, 3), true);
    marked(c, box(24, 14, 76, 50, 3));
    cube(c, {50, 32}, 13, true, false);
}

void bed(Ctx& c, bool round) {
    c.body(round ? disc({50, 32}, 26) : box(20, 8, 80, 56, 3));
    c.p.save();
    c.p.setClipPath(round ? disc({50, 32}, 26) : box(20, 8, 80, 56, 3));
    c.p.setPen(Ctx::pen(c.faint, 1.0));
    for (int i = 1; i < 10; ++i) c.p.drawLine(QPointF(i * 10, 0), QPointF(i * 10, 64)), c.p.drawLine(QPointF(0, i * 10 + 2), QPointF(100, i * 10 + 2));
    c.p.restore();
    stroke(c, round ? disc({50, 32}, 26) : box(20, 8, 80, 56, 3), c.accent, 1.6);
}

void origin(Ctx& c, bool centre) {
    c.body(box(20, 8, 80, 56, 3));
    const QPointF o = centre ? QPointF(50, 32) : QPointF(24, 52);
    arrowLine(c, o, o + QPointF(20, 0), theme::color(Role::Error));
    arrowLine(c, o, o + QPointF(0, -18), theme::color(Role::Success));
    c.p.setPen(Qt::NoPen);
    c.p.setBrush(c.accent);
    c.p.drawEllipse(o, 3, 3);
}

void plateView(Ctx& c, bool all) {
    auto plate = [&](double x, double w, bool on) {
        c.body(box(x, 14, x + w, 50, 2), !on);
        on ? marked(c, box(x + w * 0.2, 24, x + w * 0.55, 42)) : c.body(box(x + w * 0.2, 24, x + w * 0.55, 42));
    };
    if (all) plate(8, 38, true), plate(54, 38, true);
    else plate(28, 44, true);
}

// ----- Licences -----

void person(Ctx& c, QPointF o, double s, bool on) {
    QPainterPath b;
    b.moveTo(o + QPointF(-8, 14) * s);
    b.cubicTo(o + QPointF(-8, 2) * s, o + QPointF(8, 2) * s, o + QPointF(8, 14) * s);
    b.closeSubpath();
    on ? marked(c, b) : c.body(b);
    on ? marked(c, disc(o + QPointF(0, -3) * s, 4.6 * s)) : c.body(disc(o + QPointF(0, -3) * s, 4.6 * s));
}

void share(Ctx& c) {
    person(c, {24, 30}, 1.3, false);
    person(c, {78, 30}, 1.3, true);
    arrowLine(c, {40, 32}, {62, 32}, c.accent);
}

void change(Ctx& c) {
    cube(c, {30, 34}, 22, true, false);
    arrowLine(c, {48, 32}, {60, 32}, c.accent);
    marked(c, box(66, 22, 88, 44, 7));
    c.body(disc({77, 33}, 5));
}

void sell(Ctx& c) {
    cube(c, {30, 34}, 22, true, false);
    marked(c, disc({74, 32}, 16));
    stroke(c, disc({74, 32}, 12), c.accent, 1.0);
    c.p.setPen(Ctx::pen(c.accent, 2.0));
    c.p.drawLine(QPointF(74, 25), QPointF(74, 39));
}

void sameTerms(Ctx& c) {
    const QPainterPath left = box(14, 12, 40, 52, 2), right = box(60, 12, 86, 52, 2);
    c.body(left);
    marked(c, right);
    for (double y : {22.0, 30.0, 38.0}) line(c, {19, y}, {35, y}, c.outline, 1.0), line(c, {65, y}, {81, y}, c.accent, 1.0);
    line(c, {45, 29}, {55, 29}, c.outline, 1.8);
    line(c, {45, 35}, {55, 35}, c.outline, 1.8);
}

void credit(Ctx& c) {
    person(c, {50, 24}, 1.3, true);
    line(c, {28, 52}, {72, 52}, c.accent, 1.6);
    line(c, {36, 58}, {64, 58}, c.faint, 1.2);
}

void usage(Ctx& c, const std::string& kind) {
    if (kind == "modified") return change(c);
    if (kind == "included") {
        c.body(box(12, 30, 88, 56, 2));
        return marked(c, box(38, 12, 62, 30));
    }
    // Only fitted against: it is drawn, but not part of the result.
    c.body(shape({{12, 56}, {12, 24}, {36, 24}, {36, 40}, {64, 40}, {64, 24}, {88, 24}, {88, 56}}));
    c.dashed({37, 12}, {63, 12}, true);
    c.dashed({63, 12}, {63, 39}, true);
    c.dashed({63, 39}, {37, 39}, true);
    c.dashed({37, 39}, {37, 12}, true);
}

void supports(Ctx& c) {
    line(c, {8, 58}, {92, 58}, c.outline, 2.0);
    c.body(shape({{20, 57}, {20, 10}, {84, 10}, {84, 22}, {36, 22}, {36, 57}}));
    for (double x = 46; x < 84; x += 9) line(c, {x, 23}, {x, 57}, c.accent, 1.6);
    line(c, {42, 40}, {82, 40}, c.accent, 1.2);
}

void quality(Ctx& c, int passes) {
    // Fewer grains of noise with more passes.
    c.body(box(10, 5, 90, 59, 3), true);
    marked(c, disc({50, 32}, 19));
    unsigned v = 7;
    auto next = [&] { return (v = v * 1103515245u + 12345u, ((v >> 16) & 1023) / 1023.0); };
    c.p.setPen(Qt::NoPen);
    const int grains = passes < 2 ? 130 : passes == 2 ? 34 : 0;
    for (int i = 0; i < grains; ++i) {
        c.p.setBrush(soft(i % 2 ? c.outline : theme::color(Role::Base), 190));
        const double x = 12 + next() * 75, y = 7 + next() * 49;
        c.p.drawRect(QRectF(x, y, 1.8, 1.8));
    }
}

void turntable(Ctx& c) { orbit(c, false); }

void edges(Ctx& c) {
    const QPointF o(50, 34);
    const double s = 21;
    c.body(shape({o + QPointF(0, -s * 1.15), o + QPointF(s, -s * 0.6), o, o + QPointF(-s, -s * 0.6)}), true);
    c.body(shape({o, o + QPointF(s, -s * 0.6), o + QPointF(s, s * 0.55), o + QPointF(0, s * 1.15)}));
    c.body(shape({o, o + QPointF(-s, -s * 0.6), o + QPointF(-s, s * 0.55), o + QPointF(0, s * 1.15)}));
    for (const auto& [a, b] : {std::pair{QPointF(0, 0), QPointF(s, -s * 0.6)}, {QPointF(0, 0), QPointF(-s, -s * 0.6)}, {QPointF(0, 0), QPointF(0, s * 1.15)}})
        line(c, o + a, o + b, c.accent, 2.2);
}

void floorShadow(Ctx& c) {
    c.p.setPen(Qt::NoPen);
    c.p.setBrush(soft(c.accent, 90));
    c.p.drawPath(shape({{44, 50}, {62, 50}, {92, 57}, {64, 60}}));
    line(c, {6, 52}, {94, 52}, c.faint, 1.0);
    c.body(box(34, 18, 62, 52));
}

void references(Ctx& c) {
    line(c, {6, 56}, {94, 56}, c.outline, 1.6);
    c.body(box(16, 32, 40, 56));
    marked(c, box(52, 26, 72, 56, 3));  // a mug
    stroke(c, disc({76, 40}, 7), c.accent, 1.6);
    marked(c, shape({{86, 56}, {86, 14}, {88.5, 8}, {91, 14}, {91, 56}}));  // a pencil
}

void invert(Ctx& c) {
    c.body(shape({{8, 28}, {8, 18}, {20, 18}, {20, 10}, {32, 10}, {32, 18}, {44, 18}, {44, 28}}));
    marked(c, shape({{56, 28}, {56, 10}, {68, 10}, {68, 18}, {80, 18}, {80, 10}, {92, 10}, {92, 28}}));
    QPainterPath up;
    up.moveTo(26, 38);
    up.cubicTo(34, 58, 66, 58, 73, 40);
    stroke(c, up, c.accent, 1.6);
    c.arrow({74, 37}, {1, -3}, c.accent);
}

// ----- Selecting -----

enum class Pick { Nothing, Face, Edge, Body };
void block(Ctx& c, QPointF o, double s, Pick what) {
    const QPainterPath top = shape({o + QPointF(0, -s * 1.1), o + QPointF(s, -s * 0.55), o, o + QPointF(-s, -s * 0.55)}),
                       right = shape({o, o + QPointF(s, -s * 0.55), o + QPointF(s, s * 0.5), o + QPointF(0, s * 1.05)}),
                       left = shape({o, o + QPointF(-s, -s * 0.55), o + QPointF(-s, s * 0.5), o + QPointF(0, s * 1.05)});
    what == Pick::Body || what == Pick::Face ? marked(c, top) : c.body(top, true);
    for (const auto& side : {right, left}) what == Pick::Body ? marked(c, side) : c.body(side);
    if (what == Pick::Edge) line(c, o, o + QPointF(s, -s * 0.55), c.accent, 3.0);
}

void pointer(Ctx& c, QPointF at) {
    c.p.setPen(Ctx::pen(c.outline, 1.2));
    c.p.setBrush(theme::color(Role::Base));
    c.p.drawPath(shape({at, at + QPointF(0, 19), at + QPointF(4.5, 14.5), at + QPointF(8, 21.5), at + QPointF(11.5, 20), at + QPointF(8, 13.3), at + QPointF(13.5, 13)}));
}

void badge(Ctx& c, QPointF at, const QString& text) { c.label("-", at, text); }

void tip(Ctx& c, const std::string& way) {
    if (way == "box") {
        block(c, {40, 36}, 17, Pick::Body);
        QPen pn = Ctx::pen(c.accent, 1.4);
        pn.setStyle(Qt::DashLine);
        c.p.setPen(pn);
        c.p.setBrush(soft(c.accent, 25));
        c.p.drawRect(QRectF(QPointF(12, 8), QPointF(70, 57)));
        return pointer(c, {70, 40});
    }
    if (way == "add") {
        block(c, {26, 36}, 15, Pick::Body);
        block(c, {64, 36}, 15, Pick::Body);
        pointer(c, {66, 34});
        return badge(c, {88, 26}, "Ctrl");
    }
    block(c, {42, 34}, 22, way == "double" ? Pick::Body : Pick::Face);
    pointer(c, {44, 22});
    if (way == "double") badge(c, {84, 32}, QString::fromUtf8("×2"));
}

void helper(Ctx& c, const std::string& kind) {
    if (kind == "plane") return marked(c, shape({{10, 38}, {44, 14}, {92, 24}, {58, 50}}));
    if (kind == "axis") {
        block(c, {50, 36}, 15, Pick::Nothing);
        QPen pn = Ctx::pen(c.accent, 2.0);
        pn.setStyle(Qt::DashDotLine);
        c.p.setPen(pn);
        return c.p.drawLine(QPointF(50, 2), QPointF(50, 62));
    }
    if (kind == "point") {
        line(c, {30, 32}, {70, 32}, c.faint);
        line(c, {50, 12}, {50, 52}, c.faint);
        return marked(c, disc({50, 32}, 5));
    }
    // A closed shape on a sketch plane.
    c.body(shape({{4, 40}, {40, 10}, {98, 22}, {62, 56}}), true);
    marked(c, shape({{28, 36}, {44, 22}, {72, 28}, {56, 42}}));
}

using Painter = std::function<void(Ctx&)>;

const std::map<std::pair<std::string, std::string>, Painter>& valueTable() {
    static const std::map<std::pair<std::string, std::string>, Painter> t = {
        {{"printer", ""}, printer},
        {{"printer", "bedX"}, printer},
        {{"printer", "bedY"}, printer},
        {{"printer", "bedZ"}, printer},
        {{"printer", "nozzle"}, nozzle},
        {{"printer", "minLayer"}, [](Ctx& c) { layers(c, "minLayer", 0.08); }},
        {{"printer", "maxLayer"}, [](Ctx& c) { layers(c, "maxLayer", 0.3); }},
        {{"printer", "maxPlates"}, plates},
        {{"material", "density"}, density},
        {{"material", "filament"}, filament},
        {{"material", "cost"}, cost},
        {{"material", "shrinkXY"}, [](Ctx& c) { shrink(c, false); }},
        {{"material", "shrinkZ"}, [](Ctx& c) { shrink(c, true); }},
        {{"material", "clearance"}, gap},
        {{"process", ""}, section},
        {{"process", "layer"}, [](Ctx& c) { layers(c, "layer", 0.2); }},
        {{"process", "lineWidth"}, lineWidth},
        {{"process", "walls"}, section},
        {{"process", "top"}, section},
        {{"process", "bottom"}, section},
        {{"process", "infill"}, section},
        {{"check", "nozzle"}, nozzle},
        {{"check", "overhang"}, overhang},
        {{"check", "minWall"}, minWall},
        // Only the kind of a value: a parameter of the design.
        {{"kind", "length"}, [](Ctx& c) { diagrams::paintGenerator(c, diagrams::kGeneral); }},
        {{"kind", "angle"}, [](Ctx& c) { diagrams::paintGenerator(c, diagrams::kGeneral); }},
        {{"kind", "count"}, [](Ctx& c) { diagrams::paintGenerator(c, diagrams::kGeneral); }},
        {{"view", "fov"}, fov},
        {{"view", "zoomSpeed"}, zoomSpeed},
        {{"view", "orbitSpeed"}, orbitSpeed},
    };
    return t;
}

const std::map<std::string, Painter>& pictureTable() {
    static const std::map<std::string, Painter> t = {
        {"perspective", [](Ctx& c) { cube(c, {50, 32}, 30, false, true); }},
        {"parallel", [](Ctx& c) { cube(c, {50, 32}, 30, true, true); }},
        {"turntable", [](Ctx& c) { orbit(c, false); }},
        {"free", [](Ctx& c) { orbit(c, true); }},
        {"theme-system", [](Ctx& c) { themes(c, "system"); }},
        {"theme-light", [](Ctx& c) { themes(c, "light"); }},
        {"theme-dark", [](Ctx& c) { themes(c, "dark"); }},
        {"grid", grid},
        {"wheel-in", [](Ctx& c) { wheel(c, false); }},
        {"wheel-out", [](Ctx& c) { wheel(c, true); }},
        {"zoom-cursor", [](Ctx& c) { zoomTarget(c, true); }},
        {"zoom-centre", [](Ctx& c) { zoomTarget(c, false); }},
        {"splash", splash},
        {"bed-rectangular", [](Ctx& c) { bed(c, false); }},
        {"bed-round", [](Ctx& c) { bed(c, true); }},
        {"origin-corner", [](Ctx& c) { origin(c, false); }},
        {"origin-centre", [](Ctx& c) { origin(c, true); }},
        {"plate-one", [](Ctx& c) { plateView(c, false); }},
        {"plate-all", [](Ctx& c) { plateView(c, true); }},
        {"share", share},
        {"change", change},
        {"sell", sell},
        {"same-terms", sameTerms},
        {"credit", credit},
        {"use-modified", [](Ctx& c) { usage(c, "modified"); }},
        {"use-included", [](Ctx& c) { usage(c, "included"); }},
        {"use-reference", [](Ctx& c) { usage(c, "reference"); }},
        {"supports", supports},
        {"quality-1", [](Ctx& c) { quality(c, 1); }},
        {"quality-2", [](Ctx& c) { quality(c, 2); }},
        {"quality-3", [](Ctx& c) { quality(c, 3); }},
        {"spin", turntable},
        {"mass", [](Ctx& c) {  // a weight
             c.body(shape({{30, 24}, {70, 24}, {80, 58}, {20, 58}}));
             stroke(c, disc({50, 15}, 8), c.accent, 2.2);
             marked(c, shape({{40, 34}, {60, 34}, {64, 50}, {36, 50}}));
         }},
        {"project", [](Ctx& c) {  // designs, each with its earlier versions behind it
             for (const double x : {10.0, 56.0}) {
                 const bool first = x < 20;
                 c.p.setBrush(theme::color(Role::Base));
                 c.p.setPen(QPen(theme::color(Role::Muted), 1));
                 c.p.drawRoundedRect(QRectF(x + 8, 8, 28, 34), 3, 3);
                 c.p.drawRoundedRect(QRectF(x + 4, 13, 28, 34), 3, 3);
                 c.p.setPen(first ? c.accent : QPen(theme::color(Role::Strong), 1.2));
                 c.p.drawRoundedRect(QRectF(x, 18, 28, 38), 3, 3);
                 block(c, {x + 14, 38}, 8, first ? Pick::Body : Pick::Nothing);
             }
         }},
        {"pick-face", [](Ctx& c) { block(c, {50, 32}, 26, Pick::Face); }},
        {"pick-edge", [](Ctx& c) { block(c, {50, 32}, 26, Pick::Edge); }},
        {"pick-plane", [](Ctx& c) { helper(c, "plane"); }},
        {"pick-axis", [](Ctx& c) { helper(c, "axis"); }},
        {"pick-point", [](Ctx& c) { helper(c, "point"); }},
        {"pick-sketch", [](Ctx& c) { helper(c, "sketch"); }},
        {"pick-many", [](Ctx& c) { block(c, {26, 36}, 15, Pick::Body), block(c, {70, 36}, 15, Pick::Edge); }},
        {"tip-click", [](Ctx& c) { tip(c, "click"); }},
        {"tip-double", [](Ctx& c) { tip(c, "double"); }},
        {"tip-add", [](Ctx& c) { tip(c, "add"); }},
        {"tip-box", [](Ctx& c) { tip(c, "box"); }},
        {"edges", edges},
        {"floor", floorShadow},
        {"references", references},
        {"invert", invert},
    };
    return t;
}

}  // namespace

Figure value(const std::string& group, const std::string& key, Read read) {
    const auto it = valueTable().find({group, key});
    if (it == valueTable().end()) return {};
    diagrams::Values values;
    values.number = std::move(read);
    return [paint = it->second, key, values](QPainter& p, const QRectF& r, bool) {
        diagrams::onSheet(p, r, key, values, [&](Ctx& c) {
            paint(c);
            c.flush();
        });
    };
}

Figure picture(const std::string& name) {
    const auto it = pictureTable().find(name);
    if (it == pictureTable().end()) return {};
    return [paint = it->second](QPainter& p, const QRectF& r, bool) {
        static const std::string none = "-";
        diagrams::onSheet(p, r, none, {}, [&](Ctx& c) {
            paint(c);
            c.flush();
        });
    };
}

Figure permission(const std::string& name, bool allowed) {
    return [paint = picture(name), allowed](QPainter& p, const QRectF& r, bool active) {
        p.save();
        if (!allowed) p.setOpacity(0.4);
        paint(p, r, active);
        p.restore();
        // A tick or a cross in the corner.
        const QPointF o(r.right() - 7, r.bottom() - 7);
        p.setPen(Qt::NoPen);
        p.setBrush(theme::color(allowed ? Role::Success : Role::Error));
        p.drawEllipse(o, 7.5, 7.5);
        p.setPen(QPen(theme::color(Role::Base), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        if (allowed) p.drawPolyline(QPolygonF{o + QPointF(-3.5, 0.2), o + QPointF(-1, 2.8), o + QPointF(3.6, -2.6)});
        else p.drawLine(o + QPointF(-2.7, -2.7), o + QPointF(2.7, 2.7)), p.drawLine(o + QPointF(2.7, -2.7), o + QPointF(-2.7, 2.7));
    };
}

// A spool wound with the material, in its colour.
void spool(QPainter& p, const QRectF& r, const QColor& color) {
    const QPointF c = r.center();
    const double k = std::min(r.width() * 0.5, r.height() * 0.5) - 1;
    p.save();
    p.setPen(draw::outline(1.2));
    p.setBrush(theme::color(theme::Role::Thumb));
    p.drawEllipse(c, k, k);
    p.setBrush(color);
    p.drawEllipse(c, k * 0.84, k * 0.84);
    p.setPen(QPen(color.lightness() > 110 ? color.darker(135) : color.lighter(160), 1.0));
    p.setBrush(Qt::NoBrush);
    for (double t : {0.5, 0.61, 0.72}) p.drawEllipse(c, k * t, k * t);
    p.setPen(draw::outline(1.2));
    p.setBrush(theme::color(theme::Role::Thumb));
    p.drawEllipse(c, k * 0.4, k * 0.4);
    p.setBrush(theme::color(theme::Role::Base));
    p.drawEllipse(c, k * 0.18, k * 0.18);
    p.restore();
}

std::vector<std::pair<std::string, std::string>> values() {
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& [k, f] : valueTable()) out.push_back(k);
    return out;
}

std::vector<std::string> pictures() {
    std::vector<std::string> out;
    for (const auto& [k, f] : pictureTable()) out.push_back(k);
    return out;
}

}  // namespace modeler::app::ui::figures
