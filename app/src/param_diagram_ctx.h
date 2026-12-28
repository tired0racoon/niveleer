// The sheet a schematic drawing is made on: 100 x 64 units, the part in grey,
// the field's own dimension in the accent colour, the others faintly. Shared by
// the drawings of the built-in commands (param_diagram.cpp), of the generators
// (param_diagram_generators.cpp) and of the choices (choice_pictures.cpp).
// SPDX-License-Identifier: MIT
#pragma once

#include "param_diagram.h"
#include "theme.h"

#include <QApplication>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace modeler::app::diagrams {

inline constexpr double kW = 100.0, kH = 64.0;  // the drawing's own units, fitted into the widget
inline constexpr double kPi = 3.14159265358979323846;

inline double rad(double deg) { return deg * kPi / 180.0; }
// A point at `deg` (counter-clockwise from the right, as on paper) and distance r from c.
inline QPointF polar(QPointF c, double r, double deg) { return {c.x() + r * std::cos(rad(deg)), c.y() - r * std::sin(rad(deg))}; }
inline QPointF unit(QPointF v) {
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

// Sets up the sheet and its colours in `rect`, then draws. The dimensions are
// drawn by Ctx::flush, which `draw` calls when it wants them.
void onSheet(QPainter& p, const QRectF& rect, const std::string& key, const Values& values, const std::function<void(Ctx&)>& draw);
// The built-in commands' drawings; also the pictures of their choices.
void paintBuiltin(Ctx& c, const std::string& type);

// The generators' fields, and the keys that mean the same in every command
// (position, direction, rotation, clearance, ...).
const std::map<std::string, std::set<std::string>>& generatorTable();
bool isShared(const std::string& key);
bool paintGenerator(Ctx& c, const std::string& type);  // false: no drawing

}  // namespace modeler::app::diagrams
