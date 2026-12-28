// SPDX-License-Identifier: MIT
#include "param_diagram.h"
#include "theme.h"

#include <QApplication>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <vector>

namespace modeler::app {

namespace diagrams {

namespace {

constexpr double kW = 100.0, kH = 64.0;  // the drawing's own units, fitted into the widget
constexpr double kPi = 3.14159265358979323846;

double rad(double deg) { return deg * kPi / 180.0; }
// A point at `deg` (counter-clockwise from the right, as on paper) and distance r from c.
QPointF polar(QPointF c, double r, double deg) { return {c.x() + r * std::cos(rad(deg)), c.y() - r * std::sin(rad(deg))}; }
QPointF unit(QPointF v) {
    const double l = std::hypot(v.x(), v.y());
    return l > 1e-9 ? v / l : QPointF(1, 0);
}

// A dimension of the drawing; the one of the field is drawn last, in the accent colour.
struct Dim {
    enum class Kind { Linear, Leader, Angle, Label } kind;
    std::string key;
    QPointF a, b;           // Linear: measured points; Leader: from, to (arrow at `to`)
    QPointF offset;         // Linear: where the dimension line runs, from a and b
    double r = 0, from = 0, span = 0;  // Angle: around a
    QString text;           // Label: at a
    bool ext = false;       // Linear: extension lines from ea and eb instead of from the offset
    QPointF ea, eb;
};

struct Ctx {
    QPainter& p;
    const std::string& hi;  // the field's key
    const Values& values;
    std::vector<Dim> dims;
    QColor fill, fill2, outline, faint, accent;

    double num(const std::string& key, double fallback, double lo = -1e12, double hiv = 1e12) const {
        std::optional<double> v = values.number ? values.number(key) : std::nullopt;
        return std::clamp(v && std::isfinite(*v) ? *v : fallback, lo, hiv);
    }
    std::string text(const std::string& key, const std::string& fallback = {}) const {
        std::string t = values.text ? values.text(key) : std::string();
        return t.empty() ? fallback : t;
    }
    bool is(const std::string& key) const { return hi == key; }

    void body(const QPainterPath& path, bool lighter = false) {
        p.setPen(pen(outline, 1.0));
        p.setBrush(lighter ? fill2 : fill);
        p.drawPath(path);
    }
    void body(const QPolygonF& poly, bool lighter = false) {
        QPainterPath path;
        path.addPolygon(poly);
        path.closeSubpath();
        body(path, lighter);
    }
    void centreLine(QPointF a, QPointF b) {
        QPen pn = pen(faint, 1.0);
        pn.setStyle(Qt::DashDotLine);
        p.setPen(pn);
        p.drawLine(a, b);
    }
    void dashed(QPointF a, QPointF b, bool accentColour = false) {
        QPen pn = pen(accentColour ? accent : faint, 1.0);
        pn.setStyle(Qt::DashLine);
        p.setPen(pn);
        p.drawLine(a, b);
    }
    static QPen pen(const QColor& c, double w) {
        QPen pn(c, w);
        pn.setCosmetic(true);
        pn.setCapStyle(Qt::RoundCap);
        pn.setJoinStyle(Qt::RoundJoin);
        return pn;
    }

    void linear(const std::string& key, QPointF a, QPointF b, QPointF offset) {
        dims.push_back({Dim::Kind::Linear, key, a, b, offset});
    }
    // A vertical dimension at x from ya to yb, with extension lines from the measured edges.
    void vertical(const std::string& key, double x, double ya, double yb, double fromXa, double fromXb) {
        Dim d{Dim::Kind::Linear, key, {x, ya}, {x, yb}, {}};
        d.ext = true;
        d.ea = {fromXa, ya};
        d.eb = {fromXb, yb};
        dims.push_back(d);
    }
    void leader(const std::string& key, QPointF from, QPointF to) { dims.push_back({Dim::Kind::Leader, key, from, to, {}}); }
    void angle(const std::string& key, QPointF c, double r, double from, double span) {
        Dim d{Dim::Kind::Angle, key, c, {}, {}};
        d.r = r;
        d.from = from;
        d.span = span;
        dims.push_back(d);
    }
    void label(const std::string& key, QPointF at, const QString& t) {
        Dim d{Dim::Kind::Label, key, at, {}, {}};
        d.text = t;
        dims.push_back(d);
    }

    void arrow(QPointF tip, QPointF dir, const QColor& c) {
        const QPointF d = unit(dir), n(-d.y(), d.x());
        const double len = 4.2, half = 1.7;
        QPolygonF head{tip, tip - d * len + n * half, tip - d * len - n * half};
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawPolygon(head);
    }

    void drawDim(const Dim& d, bool highlighted) {
        const QColor c = highlighted ? accent : faint;
        const double w = highlighted ? 1.6 : 1.0;
        p.setBrush(Qt::NoBrush);
        switch (d.kind) {
            case Dim::Kind::Linear: {
                const QPointF a = d.a + d.offset, b = d.b + d.offset;
                if (std::hypot(d.offset.x(), d.offset.y()) > 0.5) {  // extension lines
                    const QPointF over = unit(d.offset) * 1.5;
                    QPen ext = pen(c, 1.0);
                    p.setPen(ext);
                    p.drawLine(d.a, a + over);
                    p.drawLine(d.b, b + over);
                }
                if (d.ext) {
                    p.setPen(pen(c, 1.0));
                    p.drawLine(d.ea, a + QPointF(a.x() > d.ea.x() ? 1.5 : -1.5, 0));
                    p.drawLine(d.eb, b + QPointF(b.x() > d.eb.x() ? 1.5 : -1.5, 0));
                }
                p.setPen(pen(c, w));
                const QPointF dir = unit(b - a);
                if (std::hypot(b.x() - a.x(), b.y() - a.y()) < 11.0) {  // too short: arrows from outside
                    p.drawLine(a - dir * 6.5, b + dir * 6.5);
                    arrow(a, dir, c);
                    arrow(b, -dir, c);
                } else {
                    p.drawLine(a, b);
                    arrow(a, -dir, c);
                    arrow(b, dir, c);
                }
                break;
            }
            case Dim::Kind::Leader:
                p.setPen(pen(c, w));
                p.drawLine(d.a, d.b);
                arrow(d.b, d.b - d.a, c);
                p.setBrush(c);
                p.setPen(Qt::NoPen);
                p.drawEllipse(d.a, 1.1, 1.1);
                break;
            case Dim::Kind::Angle: {
                if (std::abs(d.span) < 0.5) break;
                QPainterPath arc;
                const int steps = std::max(6, static_cast<int>(std::abs(d.span) / 6));
                for (int i = 0; i <= steps; ++i) {
                    const QPointF q = polar(d.a, d.r, d.from + d.span * i / steps);
                    if (i == 0) arc.moveTo(q);
                    else arc.lineTo(q);
                }
                p.setPen(pen(c, w));
                p.drawPath(arc);
                if (std::abs(d.span) < 359.0) {
                    const double s = d.span > 0 ? 1.0 : -1.0;
                    // Tangents at both ends, pointing out of the arc.
                    const double a0 = rad(d.from), a1 = rad(d.from + d.span);
                    arrow(polar(d.a, d.r, d.from), QPointF(std::sin(a0), std::cos(a0)) * s, c);
                    arrow(polar(d.a, d.r, d.from + d.span), QPointF(-std::sin(a1), -std::cos(a1)) * s, c);
                }
                break;
            }
            case Dim::Kind::Label: {
                QFont f = QApplication::font();
                f.setPixelSize(10);
                f.setBold(highlighted);
                // The font is in widget pixels: draw without the drawing's scale.
                const QPointF at = p.transform().map(d.a);
                p.save();
                p.resetTransform();
                p.setFont(f);
                p.setPen(c);
                p.drawText(QRectF(at.x() - 30, at.y() - 7, 60, 14), Qt::AlignCenter, d.text);
                p.restore();
                break;
            }
        }
    }

    void flush() {
        for (const Dim& d : dims)
            if (d.key != hi) drawDim(d, false);
        for (const Dim& d : dims)
            if (d.key == hi) drawDim(d, true);
    }
};

// ----- Holes and pockets: a section through the part -----

struct DrillKeys {
    std::string dia, depth, cbDia, cbDepth, csDia, csAngle, chamfer;
    enum class Head { None, Counterbore, Countersink } head = Head::None;
    double diaDefault = 5, depthDefault = 10, cbDiaDefault = 9, cbDepthDefault = 3, csDiaDefault = 10, csAngleDefault = 90;
    bool throughWhenZero = false;  // depth 0: through the part
    bool through = false;          // always through (a bore below a pocket)
};

void paintDrill(Ctx& c, DrillKeys k) {
    // The field of a counterbore or countersink shows that head, whatever is chosen now.
    if (!k.cbDia.empty() && (c.is(k.cbDia) || c.is(k.cbDepth))) k.head = DrillKeys::Head::Counterbore;
    if (!k.csDia.empty() && (c.is(k.csDia) || c.is(k.csAngle))) k.head = DrillKeys::Head::Countersink;
    const bool cb = k.head == DrillKeys::Head::Counterbore, cs = k.head == DrillKeys::Head::Countersink;

    const double x0 = 8, x1 = 92, y0 = 17, y1 = 58, cx = 50;
    const double D = c.num(k.dia, k.diaDefault, 0.01);
    double depth = k.depth.empty() ? 0 : c.num(k.depth, k.depthDefault, 0);
    const bool through = k.through || (k.throughWhenZero && depth <= 1e-9);
    const double cbD = cb ? std::max(c.num(k.cbDia, k.cbDiaDefault, 0.01), D) : D;
    const double csD = cs ? std::max(c.num(k.csDia, k.csDiaDefault, 0.01), D) : D;
    const double maxD = std::max({D, cbD, csD});
    if (through || depth <= 1e-9) depth = maxD * 1.2;
    const double s = std::min(44.0 / maxD, 34.0 / depth);  // mm to drawing units

    const double rD = std::max(3.0, D * s / 2);
    const double holeH = through ? (y1 - y0) + 2 : std::clamp(depth * s, 8.0, 38.0);
    const double yb = y0 + holeH;
    double rHead = rD, headH = 0;
    if (cb) {
        rHead = std::max(rD + 3.0, cbD * s / 2);
        headH = std::clamp(c.num(k.cbDepth, k.cbDepthDefault, 0) * s, 3.0, holeH - 4.0);
    } else if (cs) {
        rHead = std::max(rD + 3.0, csD * s / 2);
        const double a = c.num(k.csAngle, k.csAngleDefault, 30, 150);
        headH = std::min((rHead - rD) / std::tan(rad(a / 2)), holeH - 4.0);
    }
    const double ch = k.chamfer.empty() ? 0 : std::clamp(c.num(k.chamfer, 0.5, 0) * s, c.is(k.chamfer) ? 2.0 : 0.0, rD);

    // The hole's outline, left wall down and right wall up.
    QPolygonF hole;
    auto both = [&](std::vector<QPointF> left) {
        for (const auto& q : left) hole << q;
        for (auto it = left.rbegin(); it != left.rend(); ++it) hole << QPointF(2 * cx - it->x(), it->y());
    };
    const double top = y0 - 1;  // a little above the face, so the cut is clean
    if (cb) both({{cx - rHead, top}, {cx - rHead, y0 + headH}, {cx - rD, y0 + headH}, {cx - rD, yb}});
    else if (cs) both({{cx - rHead, top}, {cx - rHead, y0}, {cx - rD, y0 + headH}, {cx - rD, yb}});
    else if (ch > 0) both({{cx - rD - ch, top}, {cx - rD - ch, y0}, {cx - rD, y0 + ch}, {cx - rD, yb}});
    else both({{cx - rD, top}, {cx - rD, yb}});
    QPainterPath part, cut;
    part.addRect(QRectF(QPointF(x0, y0), QPointF(x1, y1)));
    cut.addPolygon(hole);
    cut.closeSubpath();
    c.body(part.subtracted(cut));
    c.centreLine({cx, y0 - 8}, {cx, y1 + 4});

    const double rMax = std::max(rHead, rD + ch);
    if (!k.dia.empty()) c.linear(k.dia, {cx - rD, yb - 5}, {cx + rD, yb - 5}, {});
    if (!k.depth.empty()) c.vertical(k.depth, cx + rMax + 7, y0, through ? y1 : yb, cx + rMax, through ? x1 : cx + rD);
    if (cb) {
        c.linear(k.cbDia, {cx - rHead, y0}, {cx + rHead, y0}, {0, -9});
        c.linear(k.cbDepth, {cx - rHead, y0}, {cx - rHead, y0 + headH}, {-6, 0});
    }
    if (cs) {
        c.linear(k.csDia, {cx - rHead, y0}, {cx + rHead, y0}, {0, -9});
        const double a = c.num(k.csAngle, k.csAngleDefault, 30, 150);
        const double apexY = y0 + rHead / std::tan(rad(a / 2));
        if (c.is(k.csAngle)) {
            c.dashed({cx - rD, y0 + headH}, {cx, apexY});
            c.dashed({cx + rD, y0 + headH}, {cx, apexY});
        }
        c.angle(k.csAngle, {cx, apexY}, std::min(apexY - y0 - 2, std::hypot(rHead, apexY - y0) * 0.75), 90 - a / 2, a);
    }
    if (ch > 0) c.linear(k.chamfer, {cx + rD, y0}, {cx + rD + ch, y0}, {0, -7});
}

// ----- Sides and profiles -----

void paintExtrude(Ctx& c) {
    const std::string extent = c.text("extent", "one");
    const bool two = extent == "two" || c.is("distance2");
    const bool sym = extent == "symmetric" && !two;
    const double d1 = c.num("distance", 10, 0.01), d2 = c.num("distance2", 10, 0.01);
    double up = 30, down = 0;
    if (two) {
        up = 24;
        down = std::clamp(24 * d2 / d1, 6.0, 24.0);
        if (down >= 24) up = std::clamp(24 * d1 / d2, 6.0, 24.0);
    } else if (sym) up = down = 16;
    const double base = 8 + up + (two || sym ? 4 : 18);
    const double left = 28, right = 66;
    double taper = c.num("taper", 0, -30, 30);
    if (c.is("taper") && std::abs(taper) < 4) taper = 10;
    const double shrinkUp = up * std::tan(rad(taper)), shrinkDown = down * std::tan(rad(taper));
    QPolygonF solid{{left + shrinkUp, base - up}, {right - shrinkUp, base - up}, {right, base}, {right - shrinkDown, base + down},
                    {left + shrinkDown, base + down}, {left, base}};
    c.body(solid);
    // The profile the solid grows from.
    c.p.setPen(Ctx::pen(c.outline, 2.4));
    c.p.drawLine(QPointF(left, base), QPointF(right, base));
    const double dx = right + 9;
    if (sym) c.linear("distance", {right, base - up}, {right, base + down}, {9, 0});
    else c.vertical("distance", dx, base - up, base, right - shrinkUp, right);
    if (two) c.linear("distance2", {dx, base}, {dx, base + down}, {});
    c.dashed({left, base}, {left, base - up - 2});
    c.angle("taper", {left, base}, std::min(up - 4, 20.0), 90 - taper, taper);
}

void paintRevolve(Ctx& c, const std::string& key) {
    const QPointF o(34, 34);
    double a = c.num(key, 360, -360, 360);
    if (std::abs(a) < 8) a = a < 0 ? -8 : 8;
    const double r1 = 9, r2 = 22;
    QPainterPath ring;
    const int steps = std::max(8, static_cast<int>(std::abs(a) / 5));
    for (int i = 0; i <= steps; ++i) {
        const QPointF q = polar(o, r2, a * i / steps);
        if (i == 0) ring.moveTo(q);
        else ring.lineTo(q);
    }
    for (int i = steps; i >= 0; --i) ring.lineTo(polar(o, r1, a * i / steps));
    ring.closeSubpath();
    c.body(ring);
    c.p.setPen(Ctx::pen(c.outline, 2.4));
    c.p.drawLine(polar(o, r1, 0), polar(o, r2, 0));  // the profile
    c.p.setBrush(c.outline);
    c.p.setPen(Qt::NoPen);
    c.p.drawEllipse(o, 1.6, 1.6);  // the axis, seen end-on
    c.angle(key, o, 27, 0, a);
    c.label(key, {80, 34}, QString::number(c.num(key, 360), 'g', 4) + QString::fromUtf8("°"));
}

void paintCorner(Ctx& c, bool round) {
    const double x0 = 12, x1 = 84, y0 = 18, y1 = 58, r = 20;
    QPainterPath path;
    path.moveTo(x0, y1);
    path.lineTo(x0, y0);
    path.lineTo(x1 - r, y0);
    if (round) path.arcTo(QRectF(x1 - 2 * r, y0, 2 * r, 2 * r), 90, -90);
    else path.lineTo(x1, y0 + r);
    path.lineTo(x1, y1);
    path.closeSubpath();
    c.body(path);
    c.dashed({x1 - r, y0}, {x1, y0});
    c.dashed({x1, y0}, {x1, y0 + r});
    if (round) {
        const QPointF centre(x1 - r, y0 + r);
        c.leader("radius", centre, polar(centre, r, 45));
    } else {
        c.linear("distance", {x1 - r, y0}, {x1, y0}, {0, -8});
        c.linear("distance", {x1, y0}, {x1, y0 + r}, {8, 0});
    }
}

void paintShell(Ctx& c) {
    const double t = std::clamp(c.num("thickness", 2, 0.01) * 2.0, 3.0, 13.0);
    const double x0 = 16, x1 = 84, y0 = 16, y1 = 58;
    QPainterPath outer, inner;
    outer.addRect(QRectF(QPointF(x0, y0), QPointF(x1, y1)));
    inner.addRect(QRectF(QPointF(x0 + t, y0 - 1), QPointF(x1 - t, y1 - t)));
    c.body(outer.subtracted(inner));
    c.dashed({x0, y0}, {x1, y0});  // the removed face
    c.linear("thickness", {x0, y0}, {x0 + t, y0}, {0, -8});
    c.linear("thickness", {x1 - t - 8, y1 - t}, {x1 - t - 8, y1}, {});
}

QPainterPath wave(double x0, double x1, double y, double amp, double shift = 0) {
    QPainterPath path;
    for (int i = 0; i <= 40; ++i) {
        const double x = x0 + (x1 - x0) * i / 40.0;
        const QPointF q(x, y + amp * std::sin((x - x0) / (x1 - x0) * kPi * 1.6) + shift);
        if (i == 0) path.moveTo(q);
        else path.lineTo(q);
    }
    return path;
}

void paintThicken(Ctx& c) {
    const double t = std::clamp(c.num("thickness", 2, 0.01) * 2.5, 3.0, 16.0);
    const bool both = c.text("both") == "true";
    const QPainterPath top = wave(10, 86, 30, 6, both ? -t / 2 : 0), bottom = wave(10, 86, 30, 6, both ? t / 2 : t);
    QPainterPath band = top;
    const QPainterPath back = bottom.toReversed();
    for (int i = 0; i < back.elementCount(); ++i) band.lineTo(back.elementAt(i).x, back.elementAt(i).y);
    band.closeSubpath();
    c.body(band);
    c.p.setPen(Ctx::pen(c.outline, 2.2));
    c.p.setBrush(Qt::NoBrush);
    c.p.drawPath(wave(10, 86, 30, 6));  // the surface
    const QPointF a = top.pointAtPercent(1.0), b = bottom.pointAtPercent(1.0);
    c.linear("thickness", a, b, {7, 0});
}

void paintSurfaceOffset(Ctx& c, bool extend) {
    if (extend) {
        c.p.setPen(Ctx::pen(c.outline, 2.2));
        c.p.setBrush(Qt::NoBrush);
        const QPainterPath s = wave(8, 60, 40, 5);
        c.p.drawPath(s);
        const QPointF end = s.pointAtPercent(1.0);
        QPen pn = Ctx::pen(c.outline, 2.2);
        pn.setStyle(Qt::DashLine);
        c.p.setPen(pn);
        c.p.drawLine(end, end + QPointF(26, -4));
        c.linear("distance", end, end + QPointF(26, -4), {0, -12});
        return;
    }
    c.p.setPen(Ctx::pen(c.outline, 2.2));
    c.p.setBrush(Qt::NoBrush);
    c.p.drawPath(wave(10, 88, 46, 5));
    QPen pn = Ctx::pen(c.outline, 1.6);
    pn.setStyle(Qt::DashLine);
    c.p.setPen(pn);
    c.p.drawPath(wave(10, 88, 46, 5, -20));
    const QPainterPath s = wave(10, 88, 46, 5);
    const QPointF q = s.pointAtPercent(0.5);
    c.linear("distance", q, q - QPointF(0, 20), {});
}

void paintDraft(Ctx& c) {
    double a = c.num("angle", 5, -30, 30);
    if (c.is("angle") && std::abs(a) < 5) a = 8;
    const double y0 = 14, y1 = 54, h = y1 - y0, sh = h * std::tan(rad(a));
    QPolygonF solid{{26 + sh, y0}, {74 - sh, y0}, {74, y1}, {26, y1}};
    c.body(solid);
    c.dashed({26, y1}, {26, y0 - 2});
    c.p.setPen(Ctx::pen(c.outline, 2.0));
    c.p.drawLine(QPointF(10, y1), QPointF(90, y1));  // the hinge (neutral) plane
    // The pull direction.
    c.p.setPen(Ctx::pen(c.faint, 1.2));
    c.p.drawLine(QPointF(88, y1 - 4), QPointF(88, y0));
    c.arrow({88, y0 - 2}, {0, -1}, c.faint);
    c.angle("angle", {26, y1}, 24, 90 - a, a);
}

// ----- Primitives -----

void paintBox(Ctx& c) {
    double W = c.num("width", 20, 0.01), D = c.num("depth", 20, 0.01), H = c.num("height", 20, 0.01);
    const double m = std::max({W, D, H});
    W = std::max(W, m * 0.3), D = std::max(D, m * 0.3), H = std::max(H, m * 0.3);
    // X to the left and down, Y to the right and down, Z up.
    auto iso = [](double x, double y, double z) { return QPointF((y - x) * 0.866, (x + y) * 0.5 - z); };
    std::vector<QPointF> all;
    for (double x : {0.0, W})
        for (double y : {0.0, D})
            for (double z : {0.0, H}) all.push_back(iso(x, y, z));
    double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;
    for (const auto& q : all) minX = std::min(minX, q.x()), maxX = std::max(maxX, q.x()), minY = std::min(minY, q.y()),
                              maxY = std::max(maxY, q.y());
    const double s = std::min(62.0 / (maxX - minX), 46.0 / (maxY - minY));
    const QPointF shift(50 - (minX + maxX) / 2 * s, 30 - (minY + maxY) / 2 * s);
    auto P = [&](double x, double y, double z) { return iso(x, y, z) * s + shift; };
    c.body(QPolygonF{P(0, 0, H), P(W, 0, H), P(W, D, H), P(0, D, H)}, true);  // top
    c.body(QPolygonF{P(W, 0, 0), P(W, D, 0), P(W, D, H), P(W, 0, H)});        // X side
    c.body(QPolygonF{P(0, D, 0), P(W, D, 0), P(W, D, H), P(0, D, H)});        // Y side
    c.linear("width", P(0, D, 0), P(W, D, 0), QPointF(0.866, 0.5) * 6);
    c.linear("depth", P(W, 0, 0), P(W, D, 0), QPointF(-0.866, 0.5) * 6);
    c.linear("height", P(0, D, 0), P(0, D, H), {7, 0});
}

void paintCylinder(Ctx& c, const std::string& type) {
    const bool cone = type == "cone";
    const double R = c.num("radius", 10, 0.01), H = c.num("height", 20, 0.01);
    const double Rt = cone ? c.num("topRadius", 0, 0) : R;
    const double s = std::min(24.0 / std::max(R, Rt), 40.0 / H);
    const double rb = std::clamp(R * s, 6.0, 24.0), rt = cone ? std::clamp(Rt * s, Rt > 1e-9 ? 3.0 : 0.0, 24.0) : rb;
    const double h = std::clamp(H * s, 12.0, 40.0), cx = 46, yb = 32 + h / 2, yt = 32 - h / 2;
    const double e = 0.28;  // ellipse squash
    QPainterPath side;
    side.moveTo(cx - rt, yt);
    side.lineTo(cx - rb, yb);
    side.arcTo(QRectF(cx - rb, yb - rb * e, 2 * rb, 2 * rb * e), 180, 180);
    side.lineTo(cx + rt, yt);
    side.arcTo(QRectF(cx - rt, yt - rt * e, 2 * rt, 2 * rt * e), 0, -180);
    side.closeSubpath();
    c.body(side);
    if (rt > 0.5) {
        QPainterPath topCap;
        topCap.addEllipse(QRectF(cx - rt, yt - rt * e, 2 * rt, 2 * rt * e));
        c.body(topCap, true);
    }
    c.leader("radius", {cx, yb}, {cx + rb, yb});
    if (cone) c.leader("topRadius", {cx, yt}, {cx + std::max(rt, 2.0), yt});
    else c.leader("radius", {cx, yt}, {cx + rt, yt});
    c.linear("height", {cx + std::max(rb, rt), yt}, {cx + std::max(rb, rt), yb}, {8, 0});
}

void paintSphere(Ctx& c) {
    const QPointF o(50, 32);
    const double r = 24;
    QPainterPath ball;
    ball.addEllipse(o, r, r);
    c.body(ball);
    QPen pn = Ctx::pen(c.outline, 1.0);
    pn.setStyle(Qt::DashLine);
    c.p.setPen(pn);
    c.p.setBrush(Qt::NoBrush);
    c.p.drawEllipse(o, r, r * 0.3);
    c.leader("radius", o, polar(o, r, 35));
}

void paintTorus(Ctx& c) {
    const double R = c.num("radius", 20, 0.01), r = c.num("tubeRadius", 5, 0.01);
    const double s = 38.0 / (R + r);
    const double tr = std::clamp(r * s, 3.0, 16.0), Rr = std::clamp(R * s, tr + 2, 38.0 - tr);
    const QPointF o(50, 32);
    QPainterPath sec;
    sec.addEllipse(o + QPointF(-Rr, 0), tr, tr);
    sec.addEllipse(o + QPointF(Rr, 0), tr, tr);
    c.body(sec);
    c.centreLine({50, 6}, {50, 60});
    c.leader("radius", o + QPointF(0, tr + 6), o + QPointF(Rr, tr + 6));
    c.dashed(o + QPointF(Rr, 0), o + QPointF(Rr, tr + 7));
    c.leader("tubeRadius", o + QPointF(Rr, 0), polar(o + QPointF(Rr, 0), tr, 50));
}

// ----- Patterns -----

void paintRectPattern(Ctx& c) {
    int n1 = static_cast<int>(std::lround(c.num("count", 3, 1, 1000))), n2 = static_cast<int>(std::lround(c.num("count2", 1, 1, 1000)));
    const int shown1 = std::clamp(n1, (c.is("spacing") || c.is("count")) ? 2 : 1, 5);
    const int shown2 = std::clamp(n2, (c.is("spacing2") || c.is("count2")) ? 2 : 1, 3);
    const double sz = 8, gap = std::min(15.0, 66.0 / std::max(1, shown1 - 1 + 1));
    const double gap2 = 15, x0 = 16, y0 = 50;
    for (int j = 0; j < shown2; ++j)
        for (int i = 0; i < shown1; ++i) {
            const QRectF r(x0 + i * gap - sz / 2, y0 - j * gap2 - sz / 2, sz, sz);
            QPainterPath item;
            item.addRect(r);
            const bool mark = (c.is("count") && j == 0) || (c.is("count2") && i == 0);
            c.p.setPen(Ctx::pen(mark ? c.accent : c.outline, 1.0));
            c.p.setBrush(i == 0 && j == 0 ? c.fill2 : c.fill);
            c.p.drawPath(item);
        }
    if (shown1 > 1) c.linear("spacing", {x0, y0 + sz / 2}, {x0 + gap, y0 + sz / 2}, {0, 6});
    if (shown2 > 1) c.linear("spacing2", {x0 - sz / 2, y0}, {x0 - sz / 2, y0 - gap2}, {-5, 0});
    c.label("count", {x0 + shown1 * gap + 8, y0}, QString::fromUtf8("×%1").arg(n1));
    c.label("count2", {x0 + 12, y0 - shown2 * gap2 - 2}, QString::fromUtf8("×%1").arg(n2));
}

void paintCircPattern(Ctx& c) {
    const int n = static_cast<int>(std::lround(c.num("count", 6, 1, 1000)));
    double a = c.num("angle", 360, -360, 360);
    if (c.is("angle") && std::abs(a) < 30) a = 90;
    const bool full = std::abs(std::abs(a) - 360) < 1e-6;
    const QPointF o(40, 32);
    const double r = 20;
    QPen pn = Ctx::pen(c.faint, 1.0);
    pn.setStyle(Qt::DashLine);
    c.p.setPen(pn);
    c.p.setBrush(Qt::NoBrush);
    c.p.drawEllipse(o, r, r);
    const int shown = std::clamp(n, 1, 16);
    for (int i = 0; i < shown; ++i) {
        const double at = shown == 1 ? 0 : a * i / (full ? shown : shown - 1);
        const QPointF q = polar(o, r, at);
        QPainterPath item;
        item.addEllipse(q, 3.4, 3.4);
        c.p.setPen(Ctx::pen(c.is("count") ? c.accent : c.outline, 1.0));
        c.p.setBrush(i == 0 ? c.fill2 : c.fill);
        c.p.drawPath(item);
    }
    c.p.setBrush(c.outline);
    c.p.setPen(Qt::NoPen);
    c.p.drawEllipse(o, 1.5, 1.5);
    c.angle("angle", o, r + 7, 0, a);
    c.label("count", {84, 32}, QString::fromUtf8("×%1").arg(n));
}

// ----- Planes -----

void paintPlane(Ctx& c, bool withAngle) {
    const double y0 = 54, off = 24;
    double a = withAngle ? c.num("angle", 0, -80, 80) : 0;
    if (withAngle && c.is("angle") && std::abs(a) < 8) a = 20;
    c.p.setPen(Ctx::pen(c.outline, 2.4));
    c.p.drawLine(QPointF(10, y0), QPointF(78, y0));  // the reference, edge-on
    const QPointF hinge(22, y0 - off);
    QPen pn = Ctx::pen(c.accent, 2.4);
    if (!c.is("offset") && !c.is("angle")) pn.setColor(c.outline);
    c.p.setPen(pn);
    c.p.drawLine(hinge, polar(hinge, 56, a));
    c.linear("offset", {86, y0}, {86, y0 - off}, {});
    if (withAngle) {
        c.dashed(hinge, hinge + QPointF(58, 0));
        c.angle("angle", hinge, 34, 0, a);
    }
}

void paintMove(Ctx& c) {
    double a = c.num("angle", 0, -360, 360);
    if (c.is("angle") && std::abs(a) < 10) a = 40;
    const QPointF o(34, 40);
    auto square = [&](double deg) {
        QPolygonF q;
        for (const QPointF& v : {QPointF(18, -6), QPointF(32, -6), QPointF(32, 6), QPointF(18, 6)}) {
            const double r = std::hypot(v.x(), v.y()), t = std::atan2(-v.y(), v.x()) * 180 / kPi;
            q << polar(o, r, t + deg);
        }
        return q;
    };
    QPen pn = Ctx::pen(c.faint, 1.0);
    pn.setStyle(Qt::DashLine);
    c.p.setPen(pn);
    c.p.setBrush(Qt::NoBrush);
    c.p.drawPolygon(square(0));
    c.body(square(a));
    c.p.setBrush(c.outline);
    c.p.setPen(Qt::NoPen);
    c.p.drawEllipse(o, 1.5, 1.5);
    c.angle("angle", o, 25, 0, a);
}

// ----- Printing generators -----

void paintGear(Ctx& c) {
    const bool side = c.is("width") || c.is("helixAngle");
    const double m = c.num("module", 1, 0.05), z = c.num("teeth", 20, 3, 1000);
    if (side) {
        const double width = c.num("width", 6, 0.1);
        const double w = std::clamp(width / (m * z) * 48, 8.0, 44.0), x0 = 50 - w / 2, y0 = 10, y1 = 54;
        c.body(QPolygonF{{x0, y0}, {x0 + w, y0}, {x0 + w, y1}, {x0, y1}});
        const std::string style = c.text("style", "spur");
        double helix = style == "spur" && !c.is("helixAngle") ? 0 : c.num("helixAngle", 20, 0, 45);
        const bool herring = style == "herringbone";
        c.p.setPen(Ctx::pen(c.outline, 1.0));
        const double slant = (herring ? w / 2 : w) * std::tan(rad(helix));
        for (double y = y0 + 6; y < y1 - 2; y += 8) {
            if (herring) {
                c.p.drawLine(QPointF(x0, y), QPointF(x0 + w / 2, y - slant));
                c.p.drawLine(QPointF(x0 + w / 2, y - slant), QPointF(x0 + w, y));
            } else c.p.drawLine(QPointF(x0, y), QPointF(x0 + w, y - slant));
        }
        c.linear("width", {x0, y1}, {x0 + w, y1}, {0, 6});
        const double ya = y0 + 6 + 8 * 3;
        c.dashed({x0, ya}, {x0 + w + 2, ya});
        c.angle("helixAngle", {x0, ya}, std::min(w, 22.0) - 2, 0, helix);
        return;
    }
    const QPointF o(38, 32);
    const double ro = 26, rr = 21.5, rp = 24;
    const int n = static_cast<int>(std::clamp(z, 6.0, 40.0));
    QPainterPath gear;
    for (int i = 0; i < n; ++i) {
        const double step = 360.0 / n, a0 = i * step;
        const QPointF pts[] = {polar(o, rr, a0 - step * 0.30), polar(o, ro, a0 - step * 0.14), polar(o, ro, a0 + step * 0.14),
                               polar(o, rr, a0 + step * 0.30), polar(o, rr, a0 + step * 0.70)};
        for (int k = 0; k < 5; ++k) {
            if (i == 0 && k == 0) gear.moveTo(pts[k]);
            else gear.lineTo(pts[k]);
        }
    }
    gear.closeSubpath();
    const double bore = c.num("bore", 5, 0);
    QPainterPath hole;
    const double rb = bore > 1e-9 ? std::clamp(bore / (m * z) * rp, 3.0, 14.0) : (c.is("bore") ? 5.0 : 0.0);
    if (rb > 0) hole.addEllipse(o, rb, rb);
    c.p.setPen(Ctx::pen(c.is("teeth") ? c.accent : c.outline, c.is("teeth") ? 1.4 : 1.0));
    c.p.setBrush(c.fill);
    c.p.drawPath(gear.subtracted(hole));
    QPen pn = Ctx::pen(c.faint, 1.0);
    pn.setStyle(Qt::DashDotLine);
    c.p.setPen(pn);
    c.p.setBrush(Qt::NoBrush);
    c.p.drawEllipse(o, rp, rp);  // the pitch circle
    if (rb > 0) c.linear("bore", o - QPointF(rb, 0), o + QPointF(rb, 0), {});
    c.angle("module", o, ro + 3.5, 90 - 180.0 / n, 360.0 / n);
    c.label("teeth", {80, 32}, QString("z = %1").arg(static_cast<int>(z)));
    c.label("module", {80, 12}, QString("m = %1").arg(m, 0, 'g', 3));
}

void paintGrille(Ctx& c) {
    const double margin = c.num("margin", 3, 0), cell = c.num("cellSize", 4, 0.1), bar = c.num("bar", 2, 0.1);
    const double x0 = 8, x1 = 92, y0 = 8, y1 = 58;
    const double s = std::min(84.0 / (2 * margin + 4 * cell + 3 * bar), 50.0 / (2 * margin + 2 * cell + bar));
    const double m = std::clamp(margin * s, 3.0, 20.0), cs = std::max(cell * s, 4.0), b = std::max(bar * s, 2.0);
    QPainterPath face, holes;
    face.addRect(QRectF(QPointF(x0, y0), QPointF(x1, y1)));
    for (double y = y0 + m; y + cs <= y1 - m + 0.01; y += cs + b)
        for (double x = x0 + m; x + cs <= x1 - m + 0.01; x += cs + b) holes.addRect(QRectF(x, y, cs, cs));
    c.body(face.subtracted(holes));
    c.dashed({x0 + m, y0}, {x0 + m, y1});
    const double ym = y0 + m + cs / 2;
    c.linear("margin", {x0, ym}, {x0 + m, ym}, {});
    c.linear("cellSize", {x0 + m, y0 + m}, {x0 + m + cs, y0 + m}, {0, -3});
    c.linear("bar", {x0 + m + cs, ym + cs + b / 2}, {x0 + m + cs + b, ym + cs + b / 2}, {});
}

void paintKnurl(Ctx& c) {
    const double pitch = c.num("pitch", 1, 0.05), depth = c.num("depth", 0.5, 0.01);
    const double p = 16, d = std::clamp(depth / pitch * p, 3.0, 14.0), base = 40;
    QPolygonF poly;
    poly << QPointF(8, 58);
    for (double x = 8; x <= 92 + 0.01; x += p / 2)
        poly << QPointF(x, std::fmod(std::round((x - 8) / (p / 2)), 2.0) == 0 ? base - d : base);
    poly << QPointF(92, 58);
    c.body(poly);
    c.linear("pitch", {8 + 2 * p, base - d}, {8 + 3 * p, base - d}, {0, -10});
    c.vertical("depth", 92 - 2, base - d, base, 8 + 4 * p, 8 + 4.5 * p);
}

void paintThread(Ctx& c) {
    const double pitch = c.num("pitch", 0.5, 0.05);
    const double x0 = 12, x1 = 88, cy = 32, rOut = 16, rIn = 11;
    const double p = std::clamp(pitch * 8, 6.0, 14.0);
    const bool partial = c.is("threadLength");
    const double tx0 = partial ? 44 : x0;
    QPolygonF poly;
    poly << QPointF(x0, cy - (partial ? rOut - 1 : rIn));
    if (partial) poly << QPointF(tx0, cy - rOut + 1);
    for (double x = tx0; x <= x1 + 0.01; x += p / 2) poly << QPointF(x, std::fmod(std::round((x - tx0) / (p / 2)), 2.0) == 0 ? cy - rIn : cy - rOut);
    poly << QPointF(x1, cy + rIn);
    for (double x = x1; x >= tx0 - 0.01; x -= p / 2) poly << QPointF(x, std::fmod(std::round((x - tx0) / (p / 2)), 2.0) == 0 ? cy + rIn : cy + rOut);
    if (partial) poly << QPointF(tx0, cy + rOut - 1);
    poly << QPointF(x0, cy + (partial ? rOut - 1 : rIn));
    c.body(poly);
    c.centreLine({x0 - 4, cy}, {x1 + 4, cy});
    c.linear("pitch", {tx0 + p / 4 + p, cy - rOut}, {tx0 + p / 4 + 2 * p, cy - rOut}, {0, -6});
    c.linear("length", {x0, cy + rOut}, {x1, cy + rOut}, {0, 8});
    c.linear("depth", {x0, cy + rOut}, {x1, cy + rOut}, {0, 8});
    c.linear("threadLength", {tx0, cy + rOut}, {x1, cy + rOut}, {0, 8});
}

void paintSnapFit(Ctx& c) {
    const double L = c.num("length", 10, 0.1), T = c.num("thickness", 1.5, 0.05), Tt = c.num("tipThickness", T * 0.6, 0.05);
    const double hookD = c.num("hookDepth", 1, 0.05);
    double ins = c.num("insertionAngle", 30, 5, 80), ret = c.num("retentionAngle", 90, 30, 90);
    const double s = std::clamp(62.0 / L, 1.0, 30.0);
    const double t = std::clamp(T * s, 4.0, 12.0), tt = std::clamp(Tt * s, 3.0, t), hd = std::clamp(hookD * s, 4.0, 14.0);
    const double xr = 18, yb = 48, len = 62, xh = xr + len * 0.72;
    const double slope = hd / std::tan(rad(ins));
    const double lean = (90 - ret) > 0.5 ? hd * std::tan(rad(90 - ret)) : 0;
    const double tipX = std::min(xr + len, 96.0);
    QPolygonF beam{{xr, yb - t}, {xh, yb - tt}, {xh + lean, yb - tt - hd}, {tipX - slope, yb - tt - hd}, {tipX, yb}, {xr, yb}};
    c.body(QPolygonF{{4, 14}, {xr, 14}, {xr, 60}, {4, 60}}, true);  // the part it grows from
    c.body(beam);
    c.linear("length", {xr, yb}, {tipX, yb}, {0, 8});
    c.linear("thickness", {xr + 5, yb - t}, {xr + 5, yb}, {});
    c.linear("tipThickness", {xh - 6, yb - tt}, {xh - 6, yb}, {});
    c.vertical("hookDepth", xh - 12, yb - tt - hd, yb - tt, xh + lean, xh);
    c.dashed({tipX - 14, yb}, {tipX, yb});
    c.angle("insertionAngle", {tipX, yb}, 12, 180 - ins, ins);
    c.angle("retentionAngle", {xh, yb - tt}, 9, 0, ret);
}

// ----- Purchased parts -----

// Side view of a screw: the head on the left, the length under the head (overall for countersunk).
void paintPartScrew(Ctx& c) {
    const std::string size = c.text("size", "M3"), head = c.text("head", "socket");
    double d = 3;
    try {
        d = std::stod(size.size() > 1 ? size.substr(1) : "3");
    } catch (...) {
    }
    const double L = c.num("length", 10, 1, 300);
    const double rs = 6.5, len = std::clamp(L / d * rs * 1.2, 26.0, 62.0), cy = 28;
    const double hx0 = head == "countersunk" ? 26 : 14, x0 = 26;
    if (head == "countersunk") {
        c.body(QPolygonF{{x0 - 1, cy - rs * 2.2}, {x0 + rs * 1.2, cy - rs}, {x0 + rs * 1.2, cy + rs}, {x0 - 1, cy + rs * 2.2}});
        c.body(QPolygonF{{x0 + rs * 1.2, cy - rs}, {x0 + len, cy - rs}, {x0 + len, cy + rs}, {x0 + rs * 1.2, cy + rs}});
        c.linear("length", {x0 - 1, cy + rs * 2.2}, {x0 + len, cy + rs * 2.2}, {0, 6});
        return;
    }
    QPainterPath h;
    if (head == "button") {
        h.moveTo(x0, cy - rs * 1.9);
        h.cubicTo(hx0 + 2, cy - rs * 1.9, hx0 + 2, cy + rs * 1.9, x0, cy + rs * 1.9);
        h.closeSubpath();
    } else if (head == "hex") {
        h.addRect(QRectF(QPointF(hx0 + 3, cy - rs * 2), QPointF(x0, cy + rs * 2)));
    } else {
        h.addRoundedRect(QRectF(QPointF(hx0, cy - rs * 1.8), QPointF(x0, cy + rs * 1.8)), 1.5, 1.5);
    }
    c.body(h);
    c.body(QPolygonF{{x0, cy - rs}, {x0 + len - 1.5, cy - rs}, {x0 + len, cy - rs + 1.5}, {x0 + len, cy + rs - 1.5},
                     {x0 + len - 1.5, cy + rs}, {x0, cy + rs}});
    c.centreLine({hx0 - 3, cy}, {x0 + len + 4, cy});
    c.linear("length", {x0, cy + rs}, {x0 + len, cy + rs}, {0, 14});
}

// A bar with its cross-section beside it.
void paintPartProfile(Ctx& c) {
    const std::string size = c.text("size", "20x20");
    const bool tall = size == "20x40";
    const double sx = 6, sy = tall ? 16 : 22, sw = 16, sh = tall ? 32 : 16;
    QPainterPath sec;
    sec.addRoundedRect(QRectF(sx, sy, sw, sh), 1.5, 1.5);
    QPainterPath cutouts;
    const double so = 4;
    for (double y = sy + sw / 2; y < sy + sh; y += 16) {
        cutouts.addRect(QRectF(sx - 0.1, y - so / 2, 3, so));
        cutouts.addRect(QRectF(sx + sw - 2.9, y - so / 2, 3, so));
        cutouts.addEllipse(QPointF(sx + sw / 2, y), 1.5, 1.5);
    }
    cutouts.addRect(QRectF(sx + sw / 2 - so / 2, sy - 0.1, so, 3));
    cutouts.addRect(QRectF(sx + sw / 2 - so / 2, sy + sh - 2.9, so, 3));
    c.body(sec.subtracted(cutouts));
    const double L = c.num("length", 300, 1, 6000), x0 = 30, x1 = std::clamp(30 + L / 6, 46.0, 94.0);
    const double y0 = 24, y1 = 40;
    c.body(QPolygonF{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}});
    c.p.setPen(Ctx::pen(c.outline, 1.0));
    c.p.drawLine(QPointF(x0, 30), QPointF(x1, 30));
    c.p.drawLine(QPointF(x0, 34), QPointF(x1, 34));
    c.linear("length", {x0, y1}, {x1, y1}, {0, 10});
}

// Side view of a stepper motor: shaft and pilot on the left of the flange.
void paintPartStepper(Ctx& c) {
    const double frame = c.text("frame", "42") == "56" ? 56 : 42;
    const double Lb = c.num("bodyLength", frame == 56 ? 56 : 40, 15, 200);
    const double sl = c.num("shaftLength", frame == 56 ? 21 : 24, 3, 100);
    const double s = 36.0 / frame, xf = 38, yt = 14, yb = 50;
    const double xb = std::min(xf + Lb * s, 94.0), xs = std::max(xf - sl * s, 6.0);
    const double cap = std::min(0.2 * frame * s, (xb - xf) / 3);
    c.body(QPolygonF{{xf, yt}, {xb, yt}, {xb, yb}, {xf, yb}});
    c.body(QPolygonF{{xf + cap, yt}, {xb - cap, yt}, {xb - cap, yb}, {xf + cap, yb}}, true);
    c.body(QPolygonF{{xf - 2, 25}, {xf, 25}, {xf, 39}, {xf - 2, 39}});
    c.body(QPolygonF{{xs, 30}, {xf - 2, 30}, {xf - 2, 34}, {xs, 34}});
    c.centreLine({xs - 3, 32}, {xb + 3, 32});
    c.linear("bodyLength", {xf, yb}, {xb, yb}, {0, 8});
    c.linear("shaftLength", {xs, 30}, {xf, 30}, {0, -18});
}

// A rail seen from the side with its carriage.
void paintPartRail(Ctx& c) {
    const double L = c.num("length", 300, 10, 4000), off = c.num("carriageOffset", 0, -L / 2, L / 2);
    const double x0 = 8, x1 = 92, s = (x1 - x0) / L, cl = std::clamp(35 * s, 8.0, 30.0);
    // A centred carriage is drawn aside when its own field is shown, so the offset is visible.
    double cx = 50 + off * s;
    if (c.is("carriageOffset") && std::abs(cx - 50) < 12) cx = 50 + (off < 0 ? -18 : 18);
    c.body(QPolygonF{{x0, 38}, {x1, 38}, {x1, 46}, {x0, 46}});
    c.p.setPen(Ctx::pen(c.outline, 1.0));
    for (double x = x0 + 6; x < x1 - 2; x += 12) c.p.drawLine(QPointF(x, 38), QPointF(x, 46));
    c.body(QPolygonF{{cx - cl / 2, 28}, {cx + cl / 2, 28}, {cx + cl / 2, 40}, {cx - cl / 2, 40}}, true);
    c.dashed({50, 14}, {50, 50});
    c.linear("length", {x0, 46}, {x1, 46}, {0, 8});
    c.linear("carriageOffset", {50, 28}, {cx, 28}, {0, -10});
}

// Which drawings exist: feature type to its keys.
const std::map<std::string, std::set<std::string>>& table() {
    static const std::map<std::string, std::set<std::string>> t = {
        {"hole", {"diameter", "depth", "cbDiameter", "cbDepth", "csDiameter", "csAngle"}},
        {"bolt_hole", {"diameter", "depth", "cbDiameter", "cbDepth", "csDiameter"}},
        {"insert_hole", {"diameter", "depth", "chamfer", "reliefDiameter", "reliefDepth"}},
        {"magnet_pocket", {"diameter", "depth"}},
        {"bearing_pocket", {"outerDiameter", "depth", "boreDiameter"}},
        {"extrude", {"distance", "distance2", "taper"}},
        {"revolve", {"angle"}},
        {"surface_revolve", {"angle"}},
        {"fillet", {"radius"}},
        {"chamfer", {"distance"}},
        {"shell", {"thickness"}},
        {"thicken", {"thickness"}},
        {"offset_surface", {"distance"}},
        {"extend_surface", {"distance"}},
        {"draft", {"angle"}},
        {"box", {"width", "depth", "height"}},
        {"cylinder", {"radius", "height"}},
        {"cone", {"radius", "topRadius", "height"}},
        {"sphere", {"radius"}},
        {"torus", {"radius", "tubeRadius"}},
        {"pattern_rect", {"count", "spacing", "count2", "spacing2"}},
        {"pattern_circ", {"count", "angle"}},
        {"construction_plane", {"offset", "angle"}},
        {"sketch", {"offset"}},
        {"split_face", {"offset"}},
        {"move", {"angle"}},
        {"gear", {"module", "teeth", "width", "bore", "helixAngle"}},
        {"vent_grille", {"margin", "cellSize", "bar"}},
        {"knurl", {"pitch", "depth"}},
        {"thread", {"pitch", "length", "depth", "threadLength"}},
        {"snap_fit", {"length", "thickness", "tipThickness", "hookDepth", "insertionAngle", "retentionAngle"}},
        {"part_screw", {"length"}},
        {"part_profile", {"length"}},
        {"part_stepper", {"bodyLength", "shaftLength"}},
        {"part_rail", {"length", "carriageOffset"}},
    };
    return t;
}

}  // namespace

bool has(const std::string& featureType, const std::string& key) {
    auto it = table().find(featureType);
    return it != table().end() && it->second.count(key) != 0;
}

std::vector<std::pair<std::string, std::string>> all() {
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& [type, keys] : table())
        for (const auto& k : keys) out.emplace_back(type, k);
    return out;
}

void paint(QPainter& p, const QRectF& rect, const std::string& type, const std::string& key, const Values& values) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const double s = std::min(rect.width() / kW, rect.height() / kH);
    p.translate(rect.center().x() - kW * s / 2, rect.center().y() - kH * s / 2);
    p.scale(s, s);

    Ctx c{p, key, values, {}, {}, {}, {}, {}, {}};
    const bool dark = theme::isDark();
    c.fill = theme::color(theme::Role::Muted);
    c.fill.setAlpha(dark ? 90 : 60);
    c.fill2 = theme::color(theme::Role::Muted);
    c.fill2.setAlpha(dark ? 55 : 30);
    c.outline = theme::color(theme::Role::Strong);
    c.faint = theme::color(theme::Role::Subtle);
    c.faint.setAlpha(170);
    c.accent = theme::color(theme::Role::Accent);

    using H = DrillKeys::Head;
    if (type == "hole") {
        DrillKeys k{"diameter", "depth", "cbDiameter", "cbDepth", "csDiameter", "csAngle", {}};
        const std::string t = c.text("holeType", "simple");
        k.head = t == "counterbore" ? H::Counterbore : t == "countersink" ? H::Countersink : H::None;
        paintDrill(c, k);
    } else if (type == "bolt_hole") {
        DrillKeys k{"diameter", "depth", "cbDiameter", "cbDepth", "csDiameter", {}, {}};
        const std::string t = c.text("head", "none");
        k.head = t == "counterbore" ? H::Counterbore : t == "countersink" ? H::Countersink : H::None;
        k.diaDefault = 3.4, k.cbDiaDefault = 6.5, k.cbDepthDefault = 3.4, k.csDiaDefault = 6.7, k.depthDefault = 0;
        k.throughWhenZero = true;
        paintDrill(c, k);
    } else if (type == "insert_hole") {
        DrillKeys k{"diameter", "depth", "reliefDiameter", "reliefDepth", {}, {}, "chamfer"};
        k.head = c.text("relief") == "true" ? H::Counterbore : H::None;
        k.diaDefault = 4, k.depthDefault = 5.7, k.cbDiaDefault = 5.5, k.cbDepthDefault = 2;
        paintDrill(c, k);
    } else if (type == "magnet_pocket") {
        DrillKeys k{"diameter", "depth", {}, {}, {}, {}, {}};
        k.diaDefault = 6, k.depthDefault = 3;
        paintDrill(c, k);
    } else if (type == "bearing_pocket") {
        DrillKeys k{"boreDiameter", {}, "outerDiameter", "depth", {}, {}, {}};
        k.head = H::Counterbore;
        k.diaDefault = 8, k.cbDiaDefault = 22, k.cbDepthDefault = 7;
        k.through = true;
        paintDrill(c, k);
    } else if (type == "extrude") paintExtrude(c);
    else if (type == "revolve" || type == "surface_revolve") paintRevolve(c, "angle");
    else if (type == "fillet") paintCorner(c, true);
    else if (type == "chamfer") paintCorner(c, false);
    else if (type == "shell") paintShell(c);
    else if (type == "thicken") paintThicken(c);
    else if (type == "offset_surface") paintSurfaceOffset(c, false);
    else if (type == "extend_surface") paintSurfaceOffset(c, true);
    else if (type == "draft") paintDraft(c);
    else if (type == "box") paintBox(c);
    else if (type == "cylinder" || type == "cone") paintCylinder(c, type);
    else if (type == "sphere") paintSphere(c);
    else if (type == "torus") paintTorus(c);
    else if (type == "pattern_rect") paintRectPattern(c);
    else if (type == "pattern_circ") paintCircPattern(c);
    else if (type == "construction_plane") paintPlane(c, true);
    else if (type == "sketch" || type == "split_face") paintPlane(c, false);
    else if (type == "move") paintMove(c);
    else if (type == "gear") paintGear(c);
    else if (type == "vent_grille") paintGrille(c);
    else if (type == "knurl") paintKnurl(c);
    else if (type == "thread") paintThread(c);
    else if (type == "snap_fit") paintSnapFit(c);
    else if (type == "part_screw") paintPartScrew(c);
    else if (type == "part_profile") paintPartProfile(c);
    else if (type == "part_stepper") paintPartStepper(c);
    else if (type == "part_rail") paintPartRail(c);
    c.flush();
    p.restore();
}

}  // namespace diagrams

ParamDiagram::ParamDiagram(std::string featureType, std::string key, const diagrams::Values* values, QWidget* field,
                           QWidget* parent)
    : QWidget(parent), type_(std::move(featureType)), key_(std::move(key)), values_(values), field_(field) {
    setFixedSize(sizeHint());
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
        const bool f = now && field_ && (now == field_ || field_->isAncestorOf(now));
        if (f != focused_) {
            focused_ = f;
            update();
        }
    });
    connect(theme::Notifier::instance(), &theme::Notifier::changed, this, qOverload<>(&QWidget::update));
}

void ParamDiagram::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.setPen(QPen(focused_ ? theme::color(theme::Role::Accent) : theme::color(theme::Role::Border), focused_ ? 1.5 : 1.0));
    p.setBrush(theme::color(theme::Role::Base));
    p.drawRoundedRect(r, 4, 4);
    if (values_) diagrams::paint(p, r.adjusted(3, 3, -3, -3), type_, key_, *values_);
}

}  // namespace modeler::app
