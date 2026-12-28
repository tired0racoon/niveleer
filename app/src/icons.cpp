// SPDX-License-Identifier: MIT
#include "icons.h"

#include "descriptor_ui.h"
#include "theme.h"

#include <QApplication>
#include <QHash>
#include <QIconEngine>
#include <QStyle>
#include <QStyleOption>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

#include <cmath>
#include <functional>
#include <string>

namespace modeler::app::icons {

namespace {

using Draw = std::function<void(QPainter&)>;

QColor kOutline{0x2b, 0x37, 0x46};
QColor kTop{0xd6, 0xe0, 0xea};
QColor kLeft{0xa9, 0xb8, 0xc8};
QColor kRight{0x83, 0x95, 0xa9};

// Line and face colours for the light or the dark theme.
void usePalette(bool dark) {
    if (dark) {
        kOutline = QColor(0xd2, 0xda, 0xe3);
        kTop = QColor(0x7d, 0x90, 0xa5);
        kLeft = QColor(0x5f, 0x72, 0x87);
        kRight = QColor(0x4a, 0x5b, 0x6e);
    } else {
        kOutline = QColor(0x2b, 0x37, 0x46);
        kTop = QColor(0xd6, 0xe0, 0xea);
        kLeft = QColor(0xa9, 0xb8, 0xc8);
        kRight = QColor(0x83, 0x95, 0xa9);
    }
}

// Draws an icon when it is shown, in the colours of the theme in effect, so
// every icon follows a theme switch without being set again.
class DrawEngine final : public QIconEngine {
public:
    explicit DrawEngine(Draw draw) : draw_(std::move(draw)) {}
    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        const qreal dpr = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        QPixmap pm = pixmap(rect.size() * dpr, mode, state);
        pm.setDevicePixelRatio(dpr);
        painter->drawPixmap(rect, pm);
    }
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        const bool dark = theme::isDark();
        const QString key = QString("%1x%2:%3:%4").arg(size.width()).arg(size.height()).arg(int(mode)).arg(dark);
        auto it = cache_.find(key);
        if (it != cache_.end()) return *it;
        const int s = std::max(1, std::min(size.width(), size.height()));
        QPixmap pm(s, s);
        pm.fill(Qt::transparent);
        {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing);
            p.scale(s / 64.0, s / 64.0);
            usePalette(dark);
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
    QIconEngine* clone() const override { return new DrawEngine(draw_); }

private:
    Draw draw_;
    QHash<QString, QPixmap> cache_;
};

QIcon render(const Draw& draw) { return QIcon(new DrawEngine(draw)); }

QPen outline(double w = 2.5) { return QPen(kOutline, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin); }

void poly(QPainter& p, std::initializer_list<QPointF> pts, const QColor& fill, const QPen& pen = outline()) {
    p.setPen(pen);
    p.setBrush(fill);
    p.drawPolygon(QPolygonF(QList<QPointF>(pts)));
}

// Isometric cube in the box (x0, y0) .. (x0 + 2a, y0 + 4a) with a = s / 2.
struct Cube {
    QPointF top, left, right, centre, bottom, bl, br;
};
Cube cubeAt(double cx, double cy, double s) {
    // cx, cy: centre of the hexagon; s: half width.
    const double h = s * 0.55;
    Cube c;
    c.top = {cx, cy - 2 * h};
    c.left = {cx - s, cy - h};
    c.right = {cx + s, cy - h};
    c.centre = {cx, cy};
    c.bl = {cx - s, cy + h};
    c.br = {cx + s, cy + h};
    c.bottom = {cx, cy + 2 * h};
    return c;
}
void drawCube(QPainter& p, const Cube& c, QColor top = kTop, QColor left = kLeft, QColor right = kRight) {
    poly(p, {c.top, c.right, c.centre, c.left}, top);
    poly(p, {c.left, c.centre, c.bottom, c.bl}, left);
    poly(p, {c.centre, c.right, c.br, c.bottom}, right);
}
Cube bigCube() { return cubeAt(32, 34, 22); }

void drawCylinder(QPainter& p, double cx, double top, double bottom, double rx, double ry, QColor body = kLeft) {
    QPainterPath side;
    side.moveTo(cx - rx, top);
    side.lineTo(cx - rx, bottom);
    side.arcTo(QRectF(cx - rx, bottom - ry, 2 * rx, 2 * ry), 180, 180);
    side.lineTo(cx + rx, top);
    side.closeSubpath();
    QLinearGradient g(cx - rx, 0, cx + rx, 0);
    g.setColorAt(0, body.lighter(115));
    g.setColorAt(1, body.darker(130));
    p.setPen(outline());
    p.setBrush(g);
    p.drawPath(side);
    p.setBrush(kTop);
    p.drawEllipse(QRectF(cx - rx, top - ry, 2 * rx, 2 * ry));
}

void drawSphere(QPainter& p, QPointF c, double r) {
    QRadialGradient g(c - QPointF(r * 0.35, r * 0.4), r * 1.3);
    g.setColorAt(0, QColor(0xf2, 0xf6, 0xfa));
    g.setColorAt(1, kRight);
    p.setPen(outline());
    p.setBrush(g);
    p.drawEllipse(c, r, r);
    p.setPen(QPen(kOutline, 1.2, Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QRectF(c.x() - r, c.y() - r * 0.3, 2 * r, r * 0.6));
}

void arrow(QPainter& p, QPointF from, QPointF to, const QColor& color, double w = 4) {
    p.setPen(QPen(color, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawLine(from, to);
    QLineF l(to, from);
    QLineF a = l;
    a.setLength(10);
    a.setAngle(l.angle() + 30);
    QLineF b = l;
    b.setLength(10);
    b.setAngle(l.angle() - 30);
    p.drawLine(a);
    p.drawLine(b);
}

const QColor kDimX{0xd3, 0x2f, 0x2f};
const QColor kDimY{0x2e, 0x8b, 0x3e};
const QColor kDimZ{0x1e, 0x6f, 0xd8};

void doubleArrow(QPainter& p, QPointF a, QPointF b, const QColor& color) {
    const QPointF m = (a + b) / 2;
    arrow(p, m, a, color, 3.5);
    arrow(p, m, b, color, 3.5);
}

void curvedArrow(QPainter& p, bool clockwise) {
    p.setPen(QPen(kOutline, 5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    QPainterPath path;
    if (!clockwise) {
        path.moveTo(50, 46);
        path.cubicTo(52, 22, 30, 14, 16, 28);
        p.drawPath(path);
        p.drawLine(QPointF(16, 28), QPointF(14, 14));
        p.drawLine(QPointF(16, 28), QPointF(29, 30));
    } else {
        path.moveTo(14, 46);
        path.cubicTo(12, 22, 34, 14, 48, 28);
        p.drawPath(path);
        p.drawLine(QPointF(48, 28), QPointF(50, 14));
        p.drawLine(QPointF(48, 28), QPointF(35, 30));
    }
}

void page(QPainter& p) {
    poly(p, {{14, 6}, {40, 6}, {52, 18}, {52, 58}, {14, 58}}, QColor(0xfa, 0xfb, 0xfc));
    poly(p, {{40, 6}, {40, 18}, {52, 18}}, kTop);
}

void viewBoxIcon(QPainter& p, int face) {
    // face: 0 top, 1 front (left side in iso), 2 right
    Cube c = bigCube();
    drawCube(p, c, face == 0 ? kAccent : kTop, face == 1 ? kAccent : kLeft, face == 2 ? kAccent : kRight);
}

void twoShapes(QPainter& p, const QColor& a, const QColor& b) {
    p.setPen(outline());
    p.setBrush(a);
    p.drawRoundedRect(QRectF(6, 10, 32, 32), 3, 3);
    p.setBrush(b);
    p.drawEllipse(QPointF(40, 38), 17, 17);
}

// A wavy sheet: its left edge starts at (x, y), w wide, slanted in depth.
void sheet(QPainter& p, double x, double y, double w) {
    QPainterPath s;
    s.moveTo(x, y + 8);
    s.cubicTo(x + w * 0.3, y, x + w * 0.6, y + 14, x + w, y + 6);
    s.lineTo(x + w + 6, y - 6);
    s.cubicTo(x + w * 0.6 + 6, y + 2, x + w * 0.3 + 6, y - 12, x + 6, y - 4);
    s.closeSubpath();
    QLinearGradient g(x, 0, x + w, 0);
    g.setColorAt(0, kTop);
    g.setColorAt(1, kLeft);
    p.setPen(outline(2));
    p.setBrush(g);
    p.drawPath(s);
}

const QHash<QString, Draw>& drawings() {
    static const QHash<QString, Draw> map = {
        {"new", [](QPainter& p) {
             page(p);
             p.setPen(QPen(kAccent, 5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(33, 30), QPointF(33, 48));
             p.drawLine(QPointF(24, 39), QPointF(42, 39));
         }},
        {"open", [](QPainter& p) {
             poly(p, {{6, 16}, {24, 16}, {29, 21}, {54, 21}, {54, 52}, {6, 52}}, QColor(0xf3, 0xc9, 0x6b));
             poly(p, {{6, 52}, {14, 30}, {60, 30}, {54, 52}}, QColor(0xf8, 0xdc, 0x95));
         }},
        {"save", [](QPainter& p) {
             poly(p, {{8, 8}, {48, 8}, {56, 16}, {56, 56}, {8, 56}}, kAccent);
             poly(p, {{18, 8}, {44, 8}, {44, 24}, {18, 24}}, QColor(0xe8, 0xf1, 0xfb));
             poly(p, {{16, 36}, {48, 36}, {48, 56}, {16, 56}}, QColor(0xfa, 0xfb, 0xfc));
         }},
        {"export", [](QPainter& p) {
             drawCube(p, cubeAt(26, 38, 17));
             arrow(p, QPointF(36, 26), QPointF(58, 6), kAccent, 5);
         }},
        {"publish", [](QPainter& p) {
             // A cube packed in an open box, with an arrow up: ready to share.
             drawCube(p, cubeAt(32, 40, 13));
             poly(p, {{8, 34}, {56, 34}, {52, 60}, {12, 60}}, QColor(0xe0, 0xb8, 0x7a));
             poly(p, {{8, 34}, {2, 26}, {20, 26}, {24, 34}}, QColor(0xf0, 0xcf, 0x98));
             poly(p, {{56, 34}, {62, 26}, {44, 26}, {40, 34}}, QColor(0xf0, 0xcf, 0x98));
             arrow(p, QPointF(32, 24), QPointF(32, 2), kAccent, 5);
         }},
        {"render", [](QPainter& p) {
             // A glossy ball on a floor with its shadow, and a light.
             p.setPen(Qt::NoPen);
             p.setBrush(QColor(0, 0, 0, 50));
             p.drawEllipse(QRectF(10, 50, 40, 8));
             drawSphere(p, QPointF(30, 34), 19);
             p.setBrush(QColor(255, 255, 255, 220));
             p.drawEllipse(QRectF(19, 22, 9, 7));
             QPainterPath star;
             const QPointF c(52, 12);
             for (int i = 0; i < 8; ++i) {
                 const double a = i * M_PI / 4, r = i % 2 ? 3.0 : 10.0;
                 const QPointF q = c + QPointF(std::cos(a) * r, std::sin(a) * r);
                 if (i == 0) star.moveTo(q);
                 else star.lineTo(q);
             }
             star.closeSubpath();
             p.setPen(QPen(kWarn.darker(140), 1.2));
             p.setBrush(kWarn);
             p.drawPath(star);
         }},
        {"plugins", [](QPainter& p) {
             // A puzzle piece.
             QPainterPath piece;
             piece.addRoundedRect(QRectF(10, 18, 34, 34), 4, 4);
             QPainterPath knob;
             knob.addEllipse(QRectF(19, 6, 16, 16));
             knob.addEllipse(QRectF(38, 27, 16, 16));
             piece = piece.united(knob);
             QPainterPath hole;
             hole.addEllipse(QRectF(2, 27, 14, 16));
             piece = piece.subtracted(hole);
             p.setPen(outline(2));
             QLinearGradient g(0, 6, 0, 52);
             g.setColorAt(0, kTop);
             g.setColorAt(1, kAccent);
             p.setBrush(g);
             p.drawPath(piece);
         }},
        {"undo", [](QPainter& p) { curvedArrow(p, false); }},
        {"redo", [](QPainter& p) { curvedArrow(p, true); }},
        {"parameters", [](QPainter& p) {
             p.setPen(outline(3));
             for (int i = 0; i < 3; ++i) {
                 const double y = 16 + i * 16;
                 p.drawLine(QPointF(8, y), QPointF(56, y));
                 const double x = i == 0 ? 20 : i == 1 ? 42 : 28;
                 p.setBrush(i == 1 ? kAccent : kTop);
                 p.drawEllipse(QPointF(x, y), 6, 6);
             }
         }},
        {"box", [](QPainter& p) { drawCube(p, bigCube()); }},
        {"cylinder", [](QPainter& p) { drawCylinder(p, 32, 14, 50, 20, 8); }},
        {"sphere", [](QPainter& p) { drawSphere(p, QPointF(32, 32), 24); }},
        {"combine", [](QPainter& p) { twoShapes(p, kLeft, kJoin.lighter(150)); }},
        {"join", [](QPainter& p) {
             QPainterPath a, b;
             a.addRoundedRect(QRectF(6, 10, 32, 32), 3, 3);
             b.addEllipse(QPointF(40, 38), 17, 17);
             p.setPen(outline());
             p.setBrush(kJoin.lighter(140));
             p.drawPath(a.united(b));
         }},
        {"cut", [](QPainter& p) {
             QPainterPath a, b;
             a.addRoundedRect(QRectF(6, 10, 32, 32), 3, 3);
             b.addEllipse(QPointF(40, 38), 17, 17);
             p.setPen(outline());
             p.setBrush(kLeft);
             p.drawPath(a.subtracted(b));
             p.setPen(QPen(kCut, 2.5, Qt::DashLine));
             p.setBrush(Qt::NoBrush);
             p.drawEllipse(QPointF(40, 38), 17, 17);
         }},
        {"intersect", [](QPainter& p) {
             QPainterPath a, b;
             a.addRoundedRect(QRectF(6, 10, 32, 32), 3, 3);
             b.addEllipse(QPointF(40, 38), 17, 17);
             p.setPen(QPen(kOutline, 1.5, Qt::DashLine));
             p.setBrush(Qt::NoBrush);
             p.drawPath(a);
             p.drawPath(b);
             p.setPen(outline());
             p.setBrush(kAccent.lighter(130));
             p.drawPath(a.intersected(b));
         }},
        {"split", [](QPainter& p) {
             Cube lo = cubeAt(30, 42, 20), hi = cubeAt(34, 22, 20);
             // Lower half: only the slab below the cut.
             poly(p, {lo.left, lo.centre, lo.bottom, lo.bl}, kLeft);
             poly(p, {lo.centre, lo.right, lo.br, lo.bottom}, kRight);
             poly(p, {lo.top, lo.right, lo.centre, lo.left}, kAccent.lighter(150));
             poly(p, {hi.top, hi.right, hi.centre, hi.left}, kTop);
             poly(p, {hi.left, hi.centre, QPointF(hi.centre.x(), hi.centre.y() + 6), QPointF(hi.left.x(), hi.left.y() + 6)},
                  kLeft);
             poly(p, {hi.centre, hi.right, QPointF(hi.right.x(), hi.right.y() + 6), QPointF(hi.centre.x(), hi.centre.y() + 6)},
                  kRight);
         }},
        {"fillet", [](QPainter& p) {
             QPainterPath s;
             s.moveTo(10, 56);
             s.lineTo(10, 30);
             s.arcTo(QRectF(10, 10, 40, 40), 180, -90);
             s.lineTo(56, 10);
             s.lineTo(56, 56);
             s.closeSubpath();
             p.setPen(outline());
             p.setBrush(kLeft);
             p.drawPath(s);
             p.setPen(QPen(kAccent, 5, Qt::SolidLine, Qt::RoundCap));
             p.setBrush(Qt::NoBrush);
             p.drawArc(QRectF(10, 10, 40, 40), 180 * 16, -90 * 16);
         }},
        {"chamfer", [](QPainter& p) {
             poly(p, {{10, 56}, {10, 28}, {28, 10}, {56, 10}, {56, 56}}, kLeft);
             p.setPen(QPen(kAccent, 5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(10, 28), QPointF(28, 10));
         }},
        {"fit", [](QPainter& p) {
             p.setPen(QPen(kOutline, 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
             for (auto [x, y, dx, dy] : {std::tuple{8, 8, 1, 1}, {56, 8, -1, 1}, {8, 56, 1, -1}, {56, 56, -1, -1}}) {
                 p.drawLine(QPointF(x, y), QPointF(x + dx * 14, y));
                 p.drawLine(QPointF(x, y), QPointF(x, y + dy * 14));
             }
             drawCube(p, cubeAt(32, 33, 13));
         }},
        {"home", [](QPainter& p) {
             poly(p, {{32, 6}, {58, 30}, {50, 30}, {50, 56}, {14, 56}, {14, 30}, {6, 30}}, kTop);
             poly(p, {{26, 56}, {26, 40}, {38, 40}, {38, 56}}, kAccent);
         }},
        {"view-top", [](QPainter& p) { viewBoxIcon(p, 0); }},
        {"view-front", [](QPainter& p) { viewBoxIcon(p, 1); }},
        {"view-right", [](QPainter& p) { viewBoxIcon(p, 2); }},
        {"wireframe", [](QPainter& p) {
             Cube c = bigCube();
             p.setPen(QPen(kOutline, 2.5));
             p.setBrush(Qt::NoBrush);
             p.drawPolygon(QPolygonF({c.top, c.right, c.br, c.bottom, c.bl, c.left}));
             p.drawLine(c.left, c.centre);
             p.drawLine(c.right, c.centre);
             p.drawLine(c.centre, c.bottom);
             p.setPen(QPen(kOutline, 1.5, Qt::DashLine));
             const QPointF back(c.centre.x(), c.top.y() + (c.bottom.y() - c.centre.y()));
             p.drawLine(c.top, back);
             p.drawLine(c.bl, back);
             p.drawLine(c.br, back);
         }},
        {"perspective", [](QPainter& p) {
             // A box whose receding edges meet towards a vanishing point.
             poly(p, {{10, 26}, {40, 26}, {50, 14}, {26, 14}}, kTop);
             poly(p, {{40, 26}, {50, 14}, {50, 44}, {40, 58}}, kLeft);
             poly(p, {{10, 26}, {40, 26}, {40, 58}, {10, 58}}, kAccent.lighter(150));
             p.setPen(QPen(kOutline, 1.5, Qt::DashLine));
             p.drawLine(QPointF(50, 14), QPointF(60, 4));
             p.drawLine(QPointF(26, 14), QPointF(34, 6));
         }},
        {"select-body", [](QPainter& p) {
             drawCube(p, bigCube(), kAccent.lighter(160), kAccent.lighter(130), kAccent);
         }},
        {"select-auto", [](QPainter& p) {
             // A cube with one face and one edge picked: whatever is under the cursor.
             Cube c = bigCube();
             drawCube(p, c, kTop, kLeft, kAccent);
             p.setPen(QPen(QColor(0xf5, 0x8a, 0x1f), 5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(c.centre, c.bottom);
         }},
        {"select-face", [](QPainter& p) { drawCube(p, bigCube(), kTop, kLeft, kAccent); }},
        {"select-edge", [](QPainter& p) {
             Cube c = bigCube();
             drawCube(p, c);
             p.setPen(QPen(kAccent, 6, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(c.centre, c.bottom);
         }},
        {"body", [](QPainter& p) { drawCube(p, bigCube()); }},
        {"grid", [](QPainter& p) {
             // A tilted ground grid with the origin axes.
             p.setPen(QPen(QColor(0x9a, 0xa6, 0xb4), 2));
             for (int i = 0; i <= 4; ++i) {
                 const double t = i / 4.0;
                 p.drawLine(QPointF(4 + 28 * t, 40 - 14 * t), QPointF(32 + 28 * t, 54 - 14 * t));
                 p.drawLine(QPointF(4 + 28 * t, 40 + 14 * t), QPointF(32 + 28 * t, 26 + 14 * t));
             }
             p.setPen(QPen(QColor(0xd3, 0x2f, 0x2f), 3.5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(32, 40), QPointF(52, 50));
             p.setPen(QPen(QColor(0x2e, 0x9d, 0x4f), 3.5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(32, 40), QPointF(52, 30));
             p.setPen(QPen(icons::kAccent, 3.5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(32, 40), QPointF(32, 8));
         }},
        {"folder", [](QPainter& p) {
             poly(p, {{6, 14}, {24, 14}, {30, 20}, {58, 20}, {58, 52}, {6, 52}}, kTop);
         }},
        {"marker", [](QPainter& p) {
             p.setPen(Qt::NoPen);
             p.setBrush(kAccent);
             p.drawRoundedRect(QRectF(26, 4, 12, 56), 4, 4);
             poly(p, {{14, 4}, {50, 4}, {32, 20}}, kAccent, QPen(kAccent.darker(130), 2));
         }},
        {"edit", [](QPainter& p) {
             poly(p, {{14, 50}, {16, 40}, {44, 12}, {52, 20}, {24, 48}}, QColor(0xf3, 0xc9, 0x6b));
             poly(p, {{14, 50}, {16, 40}, {24, 48}}, kTop);
         }},
        {"delete", [](QPainter& p) {
             poly(p, {{16, 18}, {48, 18}, {45, 58}, {19, 58}}, kTop);
             p.setPen(QPen(kCut, 5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(10, 14), QPointF(54, 14));
             p.drawLine(QPointF(26, 8), QPointF(38, 8));
         }},
        {"show", [](QPainter& p) {
             QPainterPath eye;
             eye.moveTo(4, 32);
             eye.quadTo(32, 6, 60, 32);
             eye.quadTo(32, 58, 4, 32);
             p.setPen(outline());
             p.setBrush(QColor(0xfa, 0xfb, 0xfc));
             p.drawPath(eye);
             p.setBrush(kAccent);
             p.drawEllipse(QPointF(32, 32), 10, 10);
         }},
        {"hide", [](QPainter& p) {
             QPainterPath eye;
             eye.moveTo(4, 32);
             eye.quadTo(32, 6, 60, 32);
             eye.quadTo(32, 58, 4, 32);
             p.setPen(outline());
             p.setBrush(kTop);
             p.drawPath(eye);
             p.setPen(QPen(kCut, 5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(10, 54), QPointF(54, 10));
         }},
        {"suppress", [](QPainter& p) {
             p.setPen(QPen(kOutline, 5));
             p.setBrush(Qt::NoBrush);
             p.drawEllipse(QPointF(32, 32), 22, 22);
             p.drawLine(QPointF(17, 47), QPointF(47, 17));
         }},
        // Dimension icons for the command panel: a light box with the measured
        // extent drawn as a coloured double arrow (X red, Y green, Z blue).
        {"dim-width", [](QPainter& p) {
             const Cube c = cubeAt(30, 30, 18);
             drawCube(p, c, kTop, kLeft.lighter(112), kRight.lighter(125));
             const QPointF off(5, 9);
             doubleArrow(p, c.bottom + off, c.br + off, kDimX);
         }},
        {"dim-depth", [](QPainter& p) {
             const Cube c = cubeAt(34, 30, 18);
             drawCube(p, c, kTop, kLeft.lighter(112), kRight.lighter(125));
             const QPointF off(-5, 9);
             doubleArrow(p, c.bl + off, c.bottom + off, kDimY);
         }},
        {"dim-height", [](QPainter& p) {
             const Cube c = cubeAt(28, 34, 18);
             drawCube(p, c, kTop, kLeft.lighter(112), kRight.lighter(125));
             doubleArrow(p, QPointF(56, c.right.y()), QPointF(56, c.br.y()), kDimZ);
         }},
        {"dim-radius", [](QPainter& p) {
             p.setPen(outline());
             p.setBrush(kTop);
             p.drawEllipse(QPointF(30, 34), 22, 22);
             p.setBrush(kOutline);
             p.drawEllipse(QPointF(30, 34), 3, 3);
             arrow(p, QPointF(30, 34), QPointF(30 + 22 * 0.72, 34 - 22 * 0.69), kAccent);
         }},
        {"dim-distance", [](QPainter& p) {
             p.setPen(QPen(kOutline, 4, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(12, 10), QPointF(12, 54));
             p.drawLine(QPointF(52, 10), QPointF(52, 54));
             doubleArrow(p, QPointF(16, 32), QPointF(48, 32), kAccent);
         }},
        {"dim-position", [](QPainter& p) {
             const QPointF o(22, 42);
             arrow(p, o, QPointF(56, 42), kDimX, 3.5);
             arrow(p, o, QPointF(22, 8), kDimZ, 3.5);
             arrow(p, o, QPointF(40, 26), kDimY, 3.5);
             p.setPen(outline(2));
             p.setBrush(kWarn);
             p.drawEllipse(o, 6, 6);
         }},
        {"dim-axis", [](QPainter& p) {
             p.setPen(QPen(kOutline, 2, Qt::DashLine));
             p.drawLine(QPointF(10, 54), QPointF(54, 10));
             arrow(p, QPointF(18, 46), QPointF(50, 14), kAccent, 5);
             p.setPen(outline(2));
             p.setBrush(kTop);
             p.drawEllipse(QPointF(18, 46), 6, 6);
         }},
        {"dim-normal", [](QPainter& p) {
             poly(p, {QPointF(6, 46), QPointF(36, 56), QPointF(58, 40), QPointF(28, 30)}, kTop);
             arrow(p, QPointF(32, 43), QPointF(32, 8), kAccent, 5);
         }},
        // ----- Sketch -----
        {"sketch", [](QPainter& p) {
             poly(p, {QPointF(4, 44), QPointF(30, 56), QPointF(60, 40), QPointF(34, 28)}, kTop);
             p.setPen(QPen(kAccent, 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
             p.drawLine(QPointF(16, 44), QPointF(30, 37));
             p.drawLine(QPointF(30, 37), QPointF(44, 43));
             p.setPen(QPen(kOutline, 3, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(40, 8), QPointF(28, 30));
             p.setBrush(kWarn);
             poly(p, {QPointF(38, 6), QPointF(46, 10), QPointF(32, 34), QPointF(26, 34), QPointF(26, 28)}, kWarn,
                  QPen(kOutline, 2));
         }},
        {"finish-sketch", [](QPainter& p) {
             p.setPen(QPen(kJoin, 8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
             p.drawLine(QPointF(12, 34), QPointF(26, 48));
             p.drawLine(QPointF(26, 48), QPointF(52, 16));
         }},
        {"line", [](QPainter& p) {
             p.setPen(QPen(kOutline, 4, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(12, 52), QPointF(52, 12));
             p.setPen(QPen(kOutline, 2));
             p.setBrush(kAccent);
             p.drawEllipse(QPointF(12, 52), 6, 6);
             p.drawEllipse(QPointF(52, 12), 6, 6);
         }},
        {"rectangle", [](QPainter& p) {
             p.setPen(QPen(kOutline, 4, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
             p.setBrush(QColor(0xe8, 0xf2, 0xfd));
             p.drawRect(QRectF(10, 16, 44, 32));
             p.setPen(QPen(kOutline, 2));
             p.setBrush(kAccent);
             p.drawEllipse(QPointF(10, 48), 5, 5);
             p.drawEllipse(QPointF(54, 16), 5, 5);
         }},
        {"circle", [](QPainter& p) {
             p.setPen(QPen(kOutline, 4));
             p.setBrush(QColor(0xe8, 0xf2, 0xfd));
             p.drawEllipse(QPointF(32, 32), 22, 22);
             p.setPen(QPen(kAccent, 3, Qt::DashLine));
             p.drawLine(QPointF(32, 32), QPointF(54, 32));
             p.setPen(QPen(kOutline, 2));
             p.setBrush(kAccent);
             p.drawEllipse(QPointF(32, 32), 4, 4);
         }},
        {"arc", [](QPainter& p) {
             p.setPen(QPen(kOutline, 4, Qt::SolidLine, Qt::RoundCap));
             p.setBrush(Qt::NoBrush);
             p.drawArc(QRectF(10, 14, 44, 44), 0 * 16, 180 * 16);
             p.setPen(QPen(kOutline, 2));
             p.setBrush(kAccent);
             p.drawEllipse(QPointF(10, 36), 5, 5);
             p.drawEllipse(QPointF(54, 36), 5, 5);
             p.drawEllipse(QPointF(32, 14), 5, 5);
         }},
        {"spline", [](QPainter& p) {
             QPainterPath path;
             path.moveTo(8, 48);
             path.cubicTo(20, 4, 40, 60, 56, 14);
             p.setPen(QPen(kOutline, 4, Qt::SolidLine, Qt::RoundCap));
             p.setBrush(Qt::NoBrush);
             p.drawPath(path);
             p.setPen(QPen(kOutline, 2));
             p.setBrush(kAccent);
             for (QPointF c : {QPointF(8, 48), QPointF(25, 30), QPointF(40, 36), QPointF(56, 14)}) p.drawEllipse(c, 4, 4);
         }},
        {"point", [](QPainter& p) {
             p.setPen(QPen(kOutline, 2));
             p.setBrush(kAccent);
             p.drawEllipse(QPointF(32, 32), 9, 9);
             p.setPen(QPen(kOutline, 2, Qt::DashLine));
             p.drawLine(QPointF(32, 8), QPointF(32, 20));
             p.drawLine(QPointF(32, 44), QPointF(32, 56));
             p.drawLine(QPointF(8, 32), QPointF(20, 32));
             p.drawLine(QPointF(44, 32), QPointF(56, 32));
         }},
        {"construction", [](QPainter& p) {
             p.setPen(QPen(kWarn.darker(120), 4, Qt::DashLine, Qt::RoundCap));
             p.drawLine(QPointF(10, 54), QPointF(54, 10));
             p.drawEllipse(QPointF(32, 32), 14, 14);
         }},
        {"select-tool", [](QPainter& p) {
             poly(p, {QPointF(18, 8), QPointF(18, 50), QPointF(28, 40), QPointF(36, 56), QPointF(43, 53),
                      QPointF(35, 37), QPointF(48, 37)},
                  Qt::white);
         }},
        {"dimension", [](QPainter& p) {
             p.setPen(QPen(kOutline, 2.5));
             p.drawLine(QPointF(10, 20), QPointF(10, 54));
             p.drawLine(QPointF(54, 20), QPointF(54, 54));
             doubleArrow(p, QPointF(12, 30), QPointF(52, 30), kAccent);
             QFont f;
             f.setPixelSize(16);
             f.setBold(true);
             p.setFont(f);
             p.setPen(kOutline);
             p.drawText(QRectF(10, 34, 44, 20), Qt::AlignCenter, "25");
         }},
        {"trim", [](QPainter& p) {
             p.setPen(QPen(kOutline, 4, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(8, 32), QPointF(28, 32));
             p.setPen(QPen(kCut, 4, Qt::DashLine, Qt::RoundCap));
             p.drawLine(QPointF(32, 32), QPointF(56, 32));
             p.setPen(QPen(kOutline, 4, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(30, 10), QPointF(30, 54));
         }},
        // ----- Constraints: small glyphs -----
        {"c-coincident", [](QPainter& p) {
             p.setPen(QPen(kOutline, 3));
             p.drawLine(QPointF(8, 50), QPointF(32, 32));
             p.drawLine(QPointF(32, 32), QPointF(56, 46));
             p.setBrush(kAccent);
             p.drawEllipse(QPointF(32, 32), 7, 7);
         }},
        {"c-horizontal", [](QPainter& p) {
             p.setPen(QPen(kOutline, 5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(8, 40), QPointF(56, 40));
             QFont f;
             f.setPixelSize(22);
             f.setBold(true);
             p.setFont(f);
             p.setPen(kAccent);
             p.drawText(QRectF(0, 6, 64, 28), Qt::AlignCenter, "H");
         }},
        {"c-vertical", [](QPainter& p) {
             p.setPen(QPen(kOutline, 5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(22, 8), QPointF(22, 56));
             QFont f;
             f.setPixelSize(22);
             f.setBold(true);
             p.setFont(f);
             p.setPen(kAccent);
             p.drawText(QRectF(28, 18, 34, 28), Qt::AlignCenter, "V");
         }},
        {"c-parallel", [](QPainter& p) {
             p.setPen(QPen(kOutline, 5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(12, 50), QPointF(38, 10));
             p.drawLine(QPointF(28, 54), QPointF(54, 14));
         }},
        {"c-perpendicular", [](QPainter& p) {
             p.setPen(QPen(kOutline, 5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(10, 52), QPointF(56, 52));
             p.drawLine(QPointF(30, 52), QPointF(30, 8));
             p.setPen(QPen(kAccent, 3));
             p.drawRect(QRectF(30, 40, 12, 12));
         }},
        {"c-tangent", [](QPainter& p) {
             p.setPen(QPen(kOutline, 4));
             p.setBrush(Qt::NoBrush);
             p.drawEllipse(QPointF(32, 38), 16, 16);
             p.setPen(QPen(kAccent, 5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(6, 22), QPointF(58, 22));
         }},
        {"c-equal", [](QPainter& p) {
             p.setPen(QPen(kOutline, 6, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(12, 24), QPointF(52, 24));
             p.drawLine(QPointF(12, 40), QPointF(52, 40));
         }},
        {"c-concentric", [](QPainter& p) {
             p.setPen(QPen(kOutline, 4));
             p.setBrush(Qt::NoBrush);
             p.drawEllipse(QPointF(32, 32), 24, 24);
             p.drawEllipse(QPointF(32, 32), 12, 12);
             p.setBrush(kAccent);
             p.drawEllipse(QPointF(32, 32), 4, 4);
         }},
        {"c-fix", [](QPainter& p) {
             p.setPen(QPen(kOutline, 3));
             p.setBrush(kWarn);
             p.drawRoundedRect(QRectF(14, 28, 36, 28), 4, 4);
             p.setBrush(Qt::NoBrush);
             p.setPen(QPen(kOutline, 5));
             p.drawArc(QRectF(20, 8, 24, 32), 0, 180 * 16);
         }},
        {"c-midpoint", [](QPainter& p) {
             p.setPen(QPen(kOutline, 4, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(8, 32), QPointF(56, 32));
             p.setPen(QPen(kOutline, 2));
             p.setBrush(kAccent);
             p.drawPolygon(QPolygonF({QPointF(32, 22), QPointF(42, 32), QPointF(32, 42), QPointF(22, 32)}));
         }},
        {"c-symmetric", [](QPainter& p) {
             p.setPen(QPen(kOutline, 3, Qt::DashDotLine));
             p.drawLine(QPointF(32, 6), QPointF(32, 58));
             p.setPen(QPen(kOutline, 2));
             p.setBrush(kAccent);
             p.drawEllipse(QPointF(14, 32), 6, 6);
             p.drawEllipse(QPointF(50, 32), 6, 6);
         }},
        {"c-pointOnCurve", [](QPainter& p) {
             p.setPen(QPen(kOutline, 4));
             p.setBrush(Qt::NoBrush);
             p.drawArc(QRectF(8, 16, 48, 48), 0, 180 * 16);
             p.setPen(QPen(kOutline, 2));
             p.setBrush(kAccent);
             p.drawEllipse(QPointF(15, 25), 6, 6);
         }},
        // ----- Solids from sketches -----
        {"extrude", [](QPainter& p) {
             poly(p, {QPointF(6, 46), QPointF(30, 58), QPointF(58, 46), QPointF(34, 34)}, kAccent.lighter(160));
             drawCube(p, cubeAt(32, 34, 16));
             arrow(p, QPointF(32, 30), QPointF(32, 4), kAccent, 4.5);
         }},
        {"revolve", [](QPainter& p) {
             p.setPen(QPen(kOutline, 2, Qt::DashDotLine));
             p.drawLine(QPointF(32, 4), QPointF(32, 60));
             drawCylinder(p, 32, 20, 46, 22, 8);
             p.setPen(QPen(kAccent, 4, Qt::SolidLine, Qt::RoundCap));
             p.setBrush(Qt::NoBrush);
             p.drawArc(QRectF(8, 6, 48, 14), 200 * 16, 300 * 16);
         }},
        {"sweep", [](QPainter& p) {
             QPainterPath path;
             path.moveTo(10, 54);
             path.cubicTo(10, 20, 40, 40, 54, 10);
             p.setPen(QPen(kRight, 14, Qt::SolidLine, Qt::RoundCap));
             p.setBrush(Qt::NoBrush);
             p.drawPath(path);
             p.setPen(QPen(kOutline, 2, Qt::DashLine));
             p.drawPath(path);
             p.setPen(QPen(kOutline, 2.5));
             p.setBrush(kAccent);
             p.drawEllipse(QPointF(10, 54), 8, 4);
         }},
        {"loft", [](QPainter& p) {
             p.setPen(outline());
             QPainterPath side;
             side.moveTo(8, 50);
             side.lineTo(22, 14);
             side.lineTo(42, 14);
             side.lineTo(56, 50);
             side.closeSubpath();
             p.setBrush(kLeft);
             p.drawPath(side);
             p.setBrush(kAccent.lighter(150));
             p.drawEllipse(QRectF(8, 44, 48, 12));
             p.setBrush(kTop);
             p.drawEllipse(QRectF(22, 10, 20, 8));
         }},
        {"shell", [](QPainter& p) {
             Cube c = bigCube();
             drawCube(p, c);
             poly(p, {QPointF(32, 16), QPointF(46, 23), QPointF(32, 30), QPointF(18, 23)}, kOutline.lighter(250));
         }},
        {"draft", [](QPainter& p) {
             poly(p, {QPointF(16, 10), QPointF(48, 10), QPointF(56, 54), QPointF(8, 54)}, kLeft);
             p.setPen(QPen(kAccent, 3, Qt::DashLine));
             p.drawLine(QPointF(16, 10), QPointF(16, 54));
         }},
        {"hole", [](QPainter& p) {
             drawCube(p, bigCube());
             p.setPen(outline(2));
             p.setBrush(kOutline);
             p.drawEllipse(QRectF(24, 18, 16, 8));
         }},
        {"move", [](QPainter& p) {
             arrow(p, QPointF(32, 32), QPointF(32, 6), kDimZ, 4);
             arrow(p, QPointF(32, 32), QPointF(58, 32), kDimX, 4);
             arrow(p, QPointF(32, 32), QPointF(12, 52), kDimY, 4);
             p.setPen(QPen(kOutline, 2));
             p.setBrush(kTop);
             p.drawEllipse(QPointF(32, 32), 6, 6);
         }},
        {"mirror", [](QPainter& p) {
             p.setPen(QPen(kAccent, 3, Qt::DashLine));
             p.drawLine(QPointF(32, 4), QPointF(32, 60));
             poly(p, {QPointF(8, 50), QPointF(26, 50), QPointF(26, 14)}, kLeft);
             poly(p, {QPointF(56, 50), QPointF(38, 50), QPointF(38, 14)}, kTop);
         }},
        {"pattern_rect", [](QPainter& p) {
             for (int i = 0; i < 3; ++i)
                 for (int j = 0; j < 3; ++j) {
                     p.setPen(outline(2));
                     p.setBrush(i == 0 && j == 0 ? kAccent : kLeft);
                     p.drawRect(QRectF(6 + i * 19, 6 + j * 19, 14, 14));
                 }
         }},
        {"pattern_circ", [](QPainter& p) {
             for (int i = 0; i < 6; ++i) {
                 const double a = i * M_PI / 3;
                 p.setPen(outline(2));
                 p.setBrush(i == 0 ? kAccent : kLeft);
                 p.drawEllipse(QPointF(32 + 21 * std::cos(a), 32 - 21 * std::sin(a)), 7, 7);
             }
         }},
        // Surfaces: a thin curved sheet (no volume) drawn as one shaded band.
        {"surface_extrude", [](QPainter& p) {
             sheet(p, 6, 46, 44);
             p.setPen(QPen(kAccent, 3, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(32, 38), QPointF(32, 8));
             poly(p, {{26, 12}, {32, 4}, {38, 12}}, kAccent, QPen(kAccent, 1));
         }},
        {"surface_revolve", [](QPainter& p) {
             QPainterPath s;
             s.moveTo(14, 14);
             s.cubicTo(24, 22, 24, 42, 14, 50);
             s.arcTo(QRectF(14, 44, 36, 12), 180, 180);
             s.cubicTo(40, 42, 40, 22, 50, 14);
             s.arcTo(QRectF(14, 8, 36, 12), 0, 180);
             QLinearGradient g(14, 0, 50, 0);
             g.setColorAt(0, kLeft.lighter(115));
             g.setColorAt(1, kRight);
             p.setPen(outline());
             p.setBrush(g);
             p.drawPath(s);
             p.setBrush(Qt::NoBrush);
             p.drawEllipse(QRectF(14, 8, 36, 12));
             p.setPen(QPen(kAccent, 2, Qt::DashLine));
             p.drawLine(QPointF(32, 4), QPointF(32, 60));
         }},
        {"surface_loft", [](QPainter& p) {
             QPainterPath s;
             s.moveTo(8, 48);
             s.cubicTo(20, 40, 30, 22, 26, 10);
             s.lineTo(54, 10);
             s.cubicTo(58, 22, 48, 40, 56, 48);
             s.closeSubpath();
             p.setPen(outline());
             p.setBrush(kTop);
             p.drawPath(s);
             p.setPen(QPen(kAccent, 3, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(8, 48), QPointF(56, 48));
             p.drawLine(QPointF(26, 10), QPointF(54, 10));
         }},
        {"patch", [](QPainter& p) {
             QPainterPath loop;
             loop.moveTo(10, 30);
             loop.cubicTo(14, 8, 48, 6, 54, 24);
             loop.cubicTo(60, 44, 30, 60, 14, 48);
             loop.closeSubpath();
             p.setPen(QPen(kAccent, 3.5));
             p.setBrush(kTop);
             p.drawPath(loop);
             p.setPen(QPen(kLeft, 1.5));
             for (int i = 0; i < 4; ++i) p.drawLine(QPointF(18 + i * 8, 20), QPointF(14 + i * 8, 46));
         }},
        {"stitch", [](QPainter& p) {
             poly(p, {{6, 20}, {30, 14}, {30, 50}, {6, 56}}, kLeft);
             poly(p, {{30, 14}, {58, 20}, {58, 56}, {30, 50}}, kRight);
             p.setPen(QPen(kAccent, 2.5, Qt::SolidLine, Qt::RoundCap));
             for (int y = 18; y < 50; y += 8) p.drawLine(QPointF(26, y + 2), QPointF(34, y + 6));
         }},
        {"thicken", [](QPainter& p) {
             poly(p, {{8, 34}, {36, 22}, {56, 30}, {28, 42}}, kTop);
             poly(p, {{8, 34}, {28, 42}, {28, 52}, {8, 44}}, kLeft);
             poly(p, {{28, 42}, {56, 30}, {56, 40}, {28, 52}}, kRight);
             p.setPen(QPen(kAccent, 3, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(46, 6), QPointF(46, 22));
             poly(p, {{41, 16}, {46, 24}, {51, 16}}, kAccent, QPen(kAccent, 1));
         }},
        {"offset_surface", [](QPainter& p) {
             sheet(p, 6, 50, 44);
             p.setOpacity(0.55);
             sheet(p, 6, 26, 44);
             p.setOpacity(1);
             p.setPen(QPen(kAccent, 2.5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(30, 48), QPointF(30, 30));
         }},
        {"extend_surface", [](QPainter& p) {
             sheet(p, 4, 38, 34);
             p.setPen(QPen(kAccent, 2.5, Qt::DashLine));
             p.setBrush(Qt::NoBrush);
             QPainterPath e;
             e.moveTo(42, 22);
             e.cubicTo(48, 18, 54, 22, 60, 20);
             e.moveTo(42, 46);
             e.cubicTo(48, 42, 54, 46, 60, 44);
             e.moveTo(60, 20);
             e.lineTo(60, 44);
             p.drawPath(e);
         }},
        {"trim_surface", [](QPainter& p) {
             sheet(p, 4, 38, 30);
             p.setOpacity(0.35);
             sheet(p, 34, 38, 22);
             p.setOpacity(1);
             p.setPen(QPen(kCut, 3));
             p.drawLine(QPointF(36, 6), QPointF(36, 58));
         }},
        {"mesh_to_brep", [](QPainter& p) {
             // Triangles on the left, smooth faces on the right.
             p.setPen(outline(1.5));
             p.setBrush(kLeft);
             for (int i = 0; i < 3; ++i) {
                 p.drawPolygon(QPolygonF({QPointF(4, 14 + i * 14), QPointF(16, 8 + i * 14), QPointF(16, 22 + i * 14)}));
                 p.drawPolygon(QPolygonF({QPointF(16, 8 + i * 14), QPointF(28, 14 + i * 14), QPointF(16, 22 + i * 14)}));
             }
             p.setPen(QPen(kAccent, 2.5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(30, 32), QPointF(38, 32));
             poly(p, {{36, 27}, {42, 32}, {36, 37}}, kAccent, QPen(kAccent, 1));
             poly(p, {{44, 14}, {60, 14}, {60, 52}, {44, 52}}, kTop);
         }},
        {"split_face", [](QPainter& p) {
             drawCube(p, bigCube());
             p.setPen(QPen(kCut, 3));
             p.drawLine(QPointF(43, 21), QPointF(43, 46));
         }},
        {"cone", [](QPainter& p) {
             QPainterPath side;
             side.moveTo(32, 8);
             side.lineTo(12, 48);
             side.arcTo(QRectF(12, 42, 40, 12), 180, 180);
             side.closeSubpath();
             QLinearGradient g(12, 0, 52, 0);
             g.setColorAt(0, kLeft.lighter(115));
             g.setColorAt(1, kLeft.darker(130));
             p.setPen(outline());
             p.setBrush(g);
             p.drawPath(side);
         }},
        {"torus", [](QPainter& p) {
             p.setPen(outline());
             QPainterPath ring;
             ring.addEllipse(QRectF(6, 16, 52, 32));
             ring.addEllipse(QRectF(22, 27, 20, 10));
             ring.setFillRule(Qt::OddEvenFill);
             QRadialGradient g(QPointF(26, 24), 40);
             g.setColorAt(0, QColor(0xf2, 0xf6, 0xfa));
             g.setColorAt(1, kRight);
             p.setBrush(g);
             p.drawPath(ring);
         }},
        {"construction_plane", [](QPainter& p) {
             QColor fill = kWarn;
             fill.setAlpha(110);
             poly(p, {QPointF(4, 40), QPointF(28, 54), QPointF(60, 34), QPointF(36, 20)}, fill);
             p.setPen(QPen(kOutline, 2, Qt::DashLine));
             p.drawLine(QPointF(32, 37), QPointF(32, 6));
         }},
        {"construction_axis", [](QPainter& p) {
             drawCylinder(p, 32, 18, 46, 14, 6);
             p.setPen(QPen(kWarn.darker(130), 3, Qt::DashDotLine, Qt::RoundCap));
             p.drawLine(QPointF(32, 2), QPointF(32, 62));
         }},
        {"construction_point", [](QPainter& p) {
             p.setPen(QPen(kOutline, 2.5));
             p.setBrush(Qt::NoBrush);
             p.drawEllipse(QPointF(32, 32), 20, 20);
             p.setPen(QPen(kOutline, 2));
             p.setBrush(kWarn);
             p.drawEllipse(QPointF(32, 32), 7, 7);
         }},
        {"remove", [](QPainter& p) {
             drawCube(p, bigCube());
             p.setPen(QPen(kCut, 6, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(14, 14), QPointF(50, 50));
             p.drawLine(QPointF(50, 14), QPointF(14, 50));
         }},
        {"hide-selected", [](QPainter& p) {
             QPainterPath eye;
             eye.moveTo(4, 32);
             eye.quadTo(32, 6, 60, 32);
             eye.quadTo(32, 58, 4, 32);
             p.setPen(outline());
             p.setBrush(kTop);
             p.drawPath(eye);
             p.setPen(QPen(kCut, 5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(10, 54), QPointF(54, 10));
         }},
        {"sketch-fillet", [](QPainter& p) {
             // A sharp corner (dashed) and the round one replacing it.
             p.setBrush(Qt::NoBrush);
             p.setPen(QPen(kOutline, 1.5, Qt::DashLine));
             p.drawLine(QPointF(30, 12), QPointF(12, 12));
             p.drawLine(QPointF(12, 12), QPointF(12, 30));
             p.setPen(QPen(kOutline, 4, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(30, 12), QPointF(56, 12));
             p.drawLine(QPointF(12, 30), QPointF(12, 56));
             QPainterPath arc;
             arc.moveTo(12, 30);
             arc.arcTo(QRectF(12, 12, 36, 36), 180, -90);
             p.setPen(QPen(kAccent, 4, Qt::SolidLine, Qt::RoundCap));
             p.drawPath(arc);
         }},
        {"offset", [](QPainter& p) {
             p.setPen(QPen(kOutline, 3.5, Qt::SolidLine, Qt::RoundCap));
             p.setBrush(Qt::NoBrush);
             p.drawRoundedRect(QRectF(20, 20, 24, 24), 4, 4);
             p.setPen(QPen(kAccent, 3.5, Qt::DashLine, Qt::RoundCap));
             p.drawRoundedRect(QRectF(8, 8, 48, 48), 12, 12);
         }},
        {"extend", [](QPainter& p) {
             p.setPen(QPen(kOutline, 4, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(8, 32), QPointF(28, 32));
             p.drawLine(QPointF(48, 10), QPointF(48, 54));
             p.setPen(QPen(kAccent, 4, Qt::DashLine, Qt::RoundCap));
             p.drawLine(QPointF(30, 32), QPointF(46, 32));
         }},
        {"project", [](QPainter& p) {
             drawCube(p, bigCube());
             p.setPen(QPen(kAccent, 3.5, Qt::DashLine, Qt::RoundCap));
             p.drawLine(QPointF(32, 34), QPointF(32, 60));
             poly(p, {QPointF(4, 56), QPointF(32, 62), QPointF(60, 56), QPointF(32, 50)}, QColor(30, 136, 229, 90));
         }},
        {"import", [](QPainter& p) {
             page(p);
             arrow(p, QPointF(33, 12), QPointF(33, 46), kAccent, 5);
         }},
        {"section", [](QPainter& p) {
             drawCylinder(p, 32, 14, 50, 20, 8);
             poly(p, {QPointF(32, 6), QPointF(32, 56), QPointF(52, 56), QPointF(52, 6)}, QColor(255, 255, 255, 210),
                  QPen(kCut, 2.5));
         }},
        {"rename", [](QPainter& p) {
             p.setPen(outline(2.5));
             p.setBrush(Qt::white);
             p.drawRoundedRect(QRectF(6, 20, 52, 24), 4, 4);
             p.setPen(QPen(kAccent, 3));
             p.drawLine(QPointF(40, 14), QPointF(40, 50));
             QFont f;
             f.setPixelSize(16);
             f.setBold(true);
             p.setFont(f);
             p.setPen(kOutline);
             p.drawText(QRectF(8, 20, 30, 24), Qt::AlignCenter, "Ab");
         }},
        {"dim-angle", [](QPainter& p) {
             p.setPen(QPen(kOutline, 4, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(10, 54), QPointF(56, 54));
             p.drawLine(QPointF(10, 54), QPointF(46, 14));
             p.setPen(QPen(kAccent, 3));
             p.setBrush(Qt::NoBrush);
             p.drawArc(QRectF(-14, 30, 48, 48), 0, 48 * 16);
         }},
        {"dim-count", [](QPainter& p) {
             QFont f;
             f.setPixelSize(30);
             f.setBold(true);
             p.setFont(f);
             p.setPen(kAccent);
             p.drawText(QRectF(0, 0, 64, 64), Qt::AlignCenter, "#");
         }},
        {"dim-thickness", [](QPainter& p) {
             poly(p, {QPointF(10, 10), QPointF(26, 10), QPointF(26, 54), QPointF(10, 54)}, kLeft);
             doubleArrow(p, QPointF(28, 32), QPointF(58, 32), kAccent);
             p.setPen(QPen(kOutline, 2));
             p.drawLine(QPointF(26, 10), QPointF(26, 54));
         }},
    };
    return map;
}

}  // namespace

QIcon icon(const QString& name) {
    static QHash<QString, QIcon> cache;
    auto it = cache.find(name);
    if (it != cache.end()) return *it;
    const auto& d = drawings();
    auto di = d.find(name);
    QIcon ic = render(di != d.end() ? *di : Draw([](QPainter& p) {
        p.setPen(outline());
        p.setBrush(kTop);
        p.drawRoundedRect(QRectF(10, 10, 44, 44), 8, 8);
    }));
    cache.insert(name, ic);
    return ic;
}

QIcon featureIcon(const std::string& type) {
    if (QIcon g = descriptors::typeIcon(type); !g.isNull()) return g;  // commands built from descriptors
    if (type == "pattern_rect" || type == "pattern_circ" || type == "split_face" || type == "construction_plane")
        return icon(QString::fromStdString(type));
    if (type == "combine") return icon("join");
    if (type == "split_body") return icon("split");
    return icon(QString::fromStdString(type));
}

namespace {
QIcon transform(const QIcon& base, const std::function<void(QPainter&, int)>& fn) {
    QIcon out;
    for (int size : {16, 24, 32, 48}) {
        QPixmap pm = base.pixmap(size, size);
        QPixmap res(pm.size());
        res.fill(Qt::transparent);
        QPainter p(&res);
        p.setRenderHint(QPainter::Antialiasing);
        fn(p, size);
        p.end();
        // fn receives an empty canvas; draw the source first where needed.
        out.addPixmap(res);
    }
    return out;
}
}  // namespace

QIcon faded(const QIcon& base) {
    return transform(base, [&](QPainter& p, int size) {
        QImage img = base.pixmap(size, size).toImage().convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < img.height(); ++y) {
            auto* line = reinterpret_cast<QRgb*>(img.scanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                const int g = qGray(line[x]);
                line[x] = qRgba(g, g, g, qAlpha(line[x]) * 2 / 5);
            }
        }
        p.drawImage(0, 0, img);
    });
}

QIcon badged(const QIcon& base, const QColor& color) {
    return transform(base, [&](QPainter& p, int size) {
        p.drawPixmap(0, 0, base.pixmap(size, size));
        const double r = size * 0.2;
        p.setPen(QPen(Qt::white, size / 16.0));
        p.setBrush(color);
        p.drawEllipse(QPointF(size - r - 1, size - r - 1), r, r);
    });
}

}  // namespace modeler::app::icons
