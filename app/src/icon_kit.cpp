// SPDX-License-Identifier: MIT
#include "icon_kit.h"

#include "theme.h"

#include <QApplication>
#include <QIconEngine>
#include <QLineF>
#include <QPixmap>
#include <QStyle>
#include <QStyleOption>

#include <algorithm>
#include <cmath>

namespace modeler::app::icons {

Palette pal;

Palette palette(bool dark) {
    Palette c;
    if (dark) {
        c.outline = QColor(0xd2, 0xda, 0xe3);
        c.top = QColor(0x8b, 0x9c, 0xaf);
        c.left = QColor(0x64, 0x76, 0x8a);
        c.right = QColor(0x48, 0x57, 0x68);
        c.accTop = QColor(0x7c, 0xc0, 0xff);
        c.accLeft = QColor(0x36, 0x93, 0xea);
        c.accRight = QColor(0x1f, 0x6a, 0xb8);
        c.accent = QColor(0x4e, 0xa4, 0xf2);
        c.cut = QColor(0xff, 0x6b, 0x60);
        c.hole = QColor(0x20, 0x26, 0x2d);
        c.paper = QColor(0x3a, 0x43, 0x4e);
    } else {
        c.outline = QColor(0x2b, 0x37, 0x46);
        c.top = QColor(0xd9, 0xe2, 0xec);
        c.left = QColor(0xa9, 0xb8, 0xc8);
        c.right = QColor(0x83, 0x95, 0xa9);
        c.accTop = QColor(0x8f, 0xcb, 0xfa);
        c.accLeft = QColor(0x2f, 0x94, 0xec);
        c.accRight = QColor(0x15, 0x6a, 0xbd);
        c.accent = QColor(0x1e, 0x88, 0xe5);
        c.cut = QColor(0xe0, 0x45, 0x3a);
        c.hole = QColor(0x3b, 0x49, 0x5a);
        c.paper = QColor(0xfa, 0xfb, 0xfc);
    }
    return c;
}

namespace {

class DrawEngine final : public QIconEngine {
public:
    explicit DrawEngine(Draw draw) : draw_(std::move(draw)) {}
    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        const qreal dpr = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        QPixmap pm = pixmap(rect.size() * dpr, mode, state);
        pm.setDevicePixelRatio(dpr);
        const QSizeF s = pm.deviceIndependentSize();  // square: centred in a rectangle that is not
        painter->drawPixmap(QPointF(rect.x() + (rect.width() - s.width()) / 2, rect.y() + (rect.height() - s.height()) / 2), pm);
    }
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State) override {
        const bool dark = theme::isDark();
        const int s = std::max(1, std::min(size.width(), size.height()));
        const QString key = QString("%1:%2:%3").arg(s).arg(int(mode)).arg(dark);
        if (auto it = cache_.find(key); it != cache_.end()) return *it;
        QPixmap pm(s, s);
        pm.fill(Qt::transparent);
        {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing);
            p.scale(s / 64.0, s / 64.0);
            pal = palette(dark);
            draw_(p);
        }
        if (mode == QIcon::Disabled) {
            QStyleOption opt;
            opt.palette = QApplication::palette();
            pm = QApplication::style()->generatedIconPixmap(mode, pm, &opt);
        }
        cache_.insert(key, pm);
        return pm;
    }
    QSize actualSize(const QSize& size, QIcon::Mode, QIcon::State) override {
        const int s = std::min(size.width(), size.height());
        return {s, s};
    }
    bool isNull() override { return false; }
    QIconEngine* clone() const override { return new DrawEngine(draw_); }

private:
    Draw draw_;
    QHash<QString, QPixmap> cache_;
};

}  // namespace

QIcon drawn(Draw draw) { return QIcon(new DrawEngine(std::move(draw))); }

QPen outline(double w) { return QPen(pal.outline, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin); }
QPen stroke(const QColor& c, double w) { return QPen(c, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin); }

void poly(QPainter& p, std::initializer_list<QPointF> pts, const QColor& fill, const QPen& pen) {
    p.setPen(pen);
    p.setBrush(fill);
    p.drawPolygon(QPolygonF(QList<QPointF>(pts)));
}

void ball(QPainter& p, QPointF c, double r, const QColor& fill) {
    p.setPen(outline());
    p.setBrush(fill);
    p.drawEllipse(c, r, r);
}

void tube(QPainter& p, const QPainterPath& path, const QColor& fill, double w) {
    p.setBrush(Qt::NoBrush);
    p.setPen(stroke(pal.outline, w + 2 * kLine));
    p.drawPath(path);
    p.setPen(stroke(fill, w));
    p.drawPath(path);
}

void tube(QPainter& p, QPointF a, QPointF b, const QColor& fill, double w) {
    QPainterPath path(a);
    path.lineTo(b);
    tube(p, path, fill, w);
}

void dashes(QPainter& p, const QPainterPath& path, const QColor& c, double w) {
    QPen pen(c, w, Qt::CustomDashLine, Qt::RoundCap, Qt::RoundJoin);
    pen.setDashPattern({7 / w, 7 / w});
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
}

void dashes(QPainter& p, QPointF a, QPointF b, const QColor& c, double w) {
    QPainterPath path(a);
    path.lineTo(b);
    dashes(p, path, c, w);
}

void head(QPainter& p, QPointF tip, double degrees, const QColor& color, double size) {
    const double a = degrees * M_PI / 180;
    const QPointF along(std::cos(a), -std::sin(a)), side(along.y(), -along.x());
    const QPointF back = tip - along * size * 0.9;
    p.setPen(stroke(color, 1.5));
    p.setBrush(color);
    p.drawPolygon(QPolygonF({tip, back + side * size * 0.62, back - side * size * 0.62}));
}

void arrow(QPainter& p, QPointF from, QPointF to, const QColor& color, double w) {
    const QLineF l(from, to);
    const double size = std::min(w * 2.8, l.length() * 0.75);
    p.setPen(QPen(color, w, Qt::SolidLine, Qt::FlatCap));
    p.drawLine(from, l.pointAt(1 - size * 0.7 / l.length()));
    head(p, to, l.angle(), color, size);
}

void doubleArrow(QPainter& p, QPointF a, QPointF b, const QColor& color, double w) {
    const QPointF m = (a + b) / 2;
    arrow(p, m, a, color, w);
    arrow(p, m, b, color, w);
}

Tone grey() { return {pal.top, pal.left, pal.right}; }
Tone blue() { return {pal.accTop, pal.accLeft, pal.accRight}; }

void box(QPainter& p, const Iso& iso, double x, double y, double z, double dx, double dy, double dz, const Tone& t) {
    const double X = x + dx, Y = y + dy, Z = z + dz;
    poly(p, {iso.at(x, y, Z), iso.at(X, y, Z), iso.at(X, Y, Z), iso.at(x, Y, Z)}, t.top);
    poly(p, {iso.at(x, y, Z), iso.at(X, y, Z), iso.at(X, y, z), iso.at(x, y, z)}, t.left);
    poly(p, {iso.at(X, y, Z), iso.at(X, Y, Z), iso.at(X, Y, z), iso.at(X, y, z)}, t.right);
}

Cube cubeAt(double cx, double cy, double s) {
    const double h = s * 0.55;
    return {{cx, cy - 2 * h}, {cx - s, cy - h}, {cx + s, cy - h}, {cx, cy}, {cx, cy + 2 * h}, {cx - s, cy + h}, {cx + s, cy + h}};
}
Cube bigCube() { return cubeAt(32, 32, 24); }

void drawCube(QPainter& p, const Cube& c, const Tone& t) {
    poly(p, {c.top, c.right, c.centre, c.left}, t.top);
    poly(p, {c.left, c.centre, c.bottom, c.bl}, t.left);
    poly(p, {c.centre, c.right, c.br, c.bottom}, t.right);
}
void drawCube(QPainter& p, const Cube& c) { drawCube(p, c, grey()); }

void cylinder(QPainter& p, double cx, double top, double bottom, double rx, double ry, const Tone& t) {
    QPainterPath side;
    side.moveTo(cx - rx, top);
    side.lineTo(cx - rx, bottom);
    side.arcTo(QRectF(cx - rx, bottom - ry, 2 * rx, 2 * ry), 180, 180);
    side.lineTo(cx + rx, top);
    side.closeSubpath();
    QLinearGradient g(cx - rx, 0, cx + rx, 0);
    g.setColorAt(0, t.left.lighter(108));
    g.setColorAt(1, t.right);
    p.setPen(outline());
    p.setBrush(g);
    p.drawPath(side);
    p.setBrush(t.top);
    p.drawEllipse(QRectF(cx - rx, top - ry, 2 * rx, 2 * ry));
}

void sphere(QPainter& p, QPointF c, double r, const Tone& t) {
    QRadialGradient g(c - QPointF(r * 0.35, r * 0.4), r * 1.35);
    g.setColorAt(0, t.top.lighter(108));
    g.setColorAt(0.55, t.left);
    g.setColorAt(1, t.right);
    p.setPen(outline());
    p.setBrush(g);
    p.drawEllipse(c, r, r);
}

void page(QPainter& p) {
    poly(p, {{12, 5}, {39, 5}, {52, 18}, {52, 59}, {12, 59}}, pal.top);
    poly(p, {{39, 5}, {39, 18}, {52, 18}}, pal.right);
}

void pointer(QPainter& p, QPointF tip, double size, const QColor& fill) {
    const double k = size / 30;
    QPolygonF shape;
    for (const QPointF& q : {QPointF(0, 0), QPointF(0, 26), QPointF(6.5, 20), QPointF(11.5, 30), QPointF(17, 27.5),
                             QPointF(12.5, 18), QPointF(20, 17.5)})
        shape << tip + q * k;
    p.setPen(outline());
    p.setBrush(fill);
    p.drawPolygon(shape);
}

void spark(QPainter& p, QPointF c, double r, const QColor& fill) {
    QPainterPath s(c + QPointF(0, -r));
    const double k = r * 0.16;
    s.quadTo(c + QPointF(k, -k), c + QPointF(r, 0));
    s.quadTo(c + QPointF(k, k), c + QPointF(0, r));
    s.quadTo(c + QPointF(-k, k), c + QPointF(-r, 0));
    s.quadTo(c + QPointF(-k, -k), c + QPointF(0, -r));
    p.setPen(outline());
    p.setBrush(fill);
    p.drawPath(s);
}

}  // namespace modeler::app::icons
