// SPDX-License-Identifier: MIT
#include "ai_icons.h"

#include "theme.h"

#include <QPainterPath>
#include <QPixmap>

#include <algorithm>
#include <functional>
#include <map>

namespace modeler::app {

namespace {

using theme::Role;

QColor grey() { return theme::color(Role::Muted); }
QColor accent() { return theme::color(Role::Accent); }

// Everything is drawn on a 24 x 24 field.
QPainterPath bubble(const QRectF& r) {
    QPainterPath p;
    p.addRoundedRect(r, 4, 4);
    QPainterPath tail;
    tail.addPolygon(QPolygonF({QPointF(r.left() + 4, r.bottom() - 1), QPointF(r.left() + 4, r.bottom() + 4), QPointF(r.left() + 10, r.bottom() - 1)}));
    return p.united(tail);
}

void spark(QPainter& p, QPointF c, double s, const QColor& color) {
    QPainterPath path;
    path.moveTo(c + QPointF(0, -s));
    path.quadTo(c, c + QPointF(s, 0));
    path.quadTo(c, c + QPointF(0, s));
    path.quadTo(c, c + QPointF(-s, 0));
    path.quadTo(c, c + QPointF(0, -s));
    p.fillPath(path, color);
}

void cube(QPainter& p, QPointF c, double s, const QColor& color) {
    const double w = s * 0.87, h = s * 0.5;
    const QPointF top = c + QPointF(0, -s), mid = c, left = c + QPointF(-w, -h), right = c + QPointF(w, -h);
    p.setPen(Qt::NoPen);
    p.setBrush(color.lighter(135));
    p.drawPolygon(QPolygonF({top, right, mid, left}));
    p.setBrush(color);
    p.drawPolygon(QPolygonF({left, mid, c + QPointF(0, s), c + QPointF(-w, h)}));
    p.setBrush(color.darker(125));
    p.drawPolygon(QPolygonF({mid, right, c + QPointF(w, h), c + QPointF(0, s)}));
}

void round(QPainter& p, const QRectF& r, double radius, const QColor& c) {
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawRoundedRect(r, radius, radius);
}

QPen line(const QColor& c, double w) { return QPen(c, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin); }

using Draw = void (*)(QPainter&);

const std::map<QString, Draw>& table() {
    static const std::map<QString, Draw> t{
        {"assistant",
         [](QPainter& p) {
             p.fillPath(bubble({2, 4, 18, 13}), grey());
             spark(p, {11, 10.5}, 5, theme::color(Role::Base));
             spark(p, {19.5, 5}, 4.5, accent());
         }},
        {"ask",
         [](QPainter& p) {
             cube(p, {9, 13.5}, 8, grey());
             p.fillPath(bubble({11, 2, 12, 8.5}), accent());
             p.setPen(line(theme::color(Role::Base), 1.6));
             p.drawLine(QPointF(14, 6.2), QPointF(20, 6.2));
         }},
        {"send",
         [](QPainter& p) {
             p.setPen(Qt::NoPen);
             p.setBrush(theme::color(Role::Base));
             p.drawPolygon(QPolygonF({QPointF(12, 3), QPointF(19.5, 11.5), QPointF(4.5, 11.5)}));
             p.drawRoundedRect(QRectF(9.8, 10, 4.4, 11), 1.2, 1.2);
         }},
        {"stop", [](QPainter& p) { round(p, {6, 6, 12, 12}, 2, theme::color(Role::Base)); }},
        {"picture",
         [](QPainter& p) {
             round(p, {2, 4, 20, 16}, 2.5, grey());
             p.setBrush(theme::color(Role::Base));
             p.drawEllipse(QPointF(7.5, 9), 2, 2);
             p.setBrush(accent());
             p.drawPolygon(QPolygonF({QPointF(4.5, 17.5), QPointF(13.5, 8.5), QPointF(19.5, 17.5)}));
         }},
        {"view",
         [](QPainter& p) {
             round(p, {2, 6.5, 20, 14}, 2.5, grey());
             round(p, {8, 3.5, 8, 5}, 1.5, grey());
             p.setBrush(theme::color(Role::Base));
             p.drawEllipse(QPointF(12, 13.5), 5.4, 5.4);
             cube(p, {12, 13.5}, 3.7, accent());
         }},
        {"new",
         [](QPainter& p) {
             p.fillPath(bubble({2, 3.5, 18, 13}), grey());
             p.setPen(line(accent(), 3));
             p.drawLine(QPointF(18.5, 13.5), QPointF(18.5, 22));
             p.drawLine(QPointF(14.2, 17.8), QPointF(22.8, 17.8));
         }},
        {"history",
         [](QPainter& p) {
             p.setPen(Qt::NoPen);
             p.setBrush(grey());
             p.drawEllipse(QPointF(12, 12), 10, 10);
             p.setPen(line(theme::color(Role::Base), 2.4));
             p.drawPolyline(QPolygonF({QPointF(12, 6.5), QPointF(12, 12.5), QPointF(16, 14.8)}));
         }},
        {"clock",
         [](QPainter& p) {
             p.setPen(Qt::NoPen);
             p.setBrush(grey());
             p.drawEllipse(QPointF(12, 12), 10, 10);
             p.setBrush(theme::color(Role::Warning));
             p.drawPie(QRectF(4.5, 4.5, 15, 15), 90 * 16, -240 * 16);
         }},
        {"more",
         [](QPainter& p) {
             p.setPen(Qt::NoPen);
             p.setBrush(grey());
             for (double x : {5.0, 12.0, 19.0}) p.drawEllipse(QPointF(x, 12), 2.3, 2.3);
         }},
        {"read",
         [](QPainter& p) {
             cube(p, {10.5, 11}, 9, grey());
             p.setPen(line(accent(), 2.4));
             p.setBrush(theme::color(Role::Base));
             p.drawEllipse(QPointF(16.5, 15.5), 4, 4);
             p.drawLine(QPointF(19.6, 18.6), QPointF(22, 21));
         }},
        {"edit",
         [](QPainter& p) {
             cube(p, {10.5, 13}, 9, grey());
             p.setPen(Qt::NoPen);
             p.setBrush(accent());
             p.drawPolygon(QPolygonF({QPointF(19, 1.5), QPointF(22.5, 5), QPointF(13.5, 14), QPointF(9, 15), QPointF(10, 10.5)}));
         }},
        {"look",
         [](QPainter& p) {
             QPainterPath eye;
             eye.moveTo(1.5, 12);
             eye.quadTo(12, 0.5, 22.5, 12);
             eye.quadTo(12, 23.5, 1.5, 12);
             p.fillPath(eye, grey());
             p.setPen(Qt::NoPen);
             p.setBrush(theme::color(Role::Base));
             p.drawEllipse(QPointF(12, 12), 5, 5);
             p.setBrush(accent());
             p.drawEllipse(QPointF(12, 12), 3.2, 3.2);
         }},
        {"point",
         [](QPainter& p) {
             cube(p, {10, 11}, 9, grey());
             p.setPen(line(theme::color(Role::Base), 1));
             p.setBrush(accent());
             p.drawPolygon(QPolygonF({QPointF(11, 9), QPointF(22.5, 15), QPointF(17.3, 16.7), QPointF(15, 22)}));
         }},
        {"guide",
         [](QPainter& p) {
             round(p, {3, 3, 17, 18}, 2, grey());
             round(p, {6, 3, 3, 18}, 0, accent());
             p.setPen(line(theme::color(Role::Base), 1.6));
             p.drawLine(QPointF(12, 8), QPointF(17, 8));
             p.drawLine(QPointF(12, 12), QPointF(17, 12));
         }},
        {"save",
         [](QPainter& p) {
             round(p, {2, 14, 20, 7}, 2, grey());
             p.setPen(Qt::NoPen);
             p.setBrush(accent());
             p.drawRect(QRectF(10, 2, 4, 9));
             p.drawPolygon(QPolygonF({QPointF(6, 10), QPointF(18, 10), QPointF(12, 16.5)}));
         }},
        {"command",
         [](QPainter& p) {
             round(p, {2, 3.5, 20, 17}, 2.5, grey());
             p.setPen(line(theme::color(Role::Base), 2.2));
             p.drawPolyline(QPolygonF({QPointF(6.5, 8.5), QPointF(10, 12), QPointF(6.5, 15.5)}));
             p.setPen(line(accent(), 2.6));
             p.drawLine(QPointF(12.5, 15.5), QPointF(17.5, 15.5));
         }},
        {"file",
         [](QPainter& p) {
             p.setPen(Qt::NoPen);
             p.setBrush(grey());
             p.drawPolygon(QPolygonF({QPointF(4, 2), QPointF(14, 2), QPointF(20, 8), QPointF(20, 22), QPointF(4, 22)}));
             p.setBrush(accent());
             p.drawPolygon(QPolygonF({QPointF(14, 2), QPointF(20, 8), QPointF(14, 8)}));
         }},
        {"web",
         [](QPainter& p) {
             p.setPen(Qt::NoPen);
             p.setBrush(grey());
             p.drawEllipse(QPointF(12, 12), 10, 10);
             p.setPen(QPen(accent(), 1.8));
             p.setBrush(Qt::NoBrush);
             p.drawEllipse(QPointF(12, 12), 4.5, 9.8);
             p.drawLine(QPointF(2.5, 12), QPointF(21.5, 12));
         }},
        {"search",
         [](QPainter& p) {
             p.setPen(line(grey(), 3));
             p.setBrush(theme::color(Role::AccentSoft));
             p.drawEllipse(QPointF(10, 10), 6.5, 6.5);
             p.setPen(line(accent(), 3.6));
             p.drawLine(QPointF(15.5, 15.5), QPointF(20.5, 20.5));
         }},
        {"warning",
         [](QPainter& p) {
             p.setPen(line(theme::color(Role::Warning), 2));
             p.setBrush(theme::color(Role::Warning));
             p.drawPolygon(QPolygonF({QPointF(12, 3.5), QPointF(21.5, 20), QPointF(2.5, 20)}));
             p.setPen(line(theme::color(Role::Base), 2.4));
             p.drawLine(QPointF(12, 9), QPointF(12, 14));
             p.drawPoint(QPointF(12, 17.5));
         }},
        {"done",
         [](QPainter& p) {
             p.setPen(line(theme::color(Role::Success), 3.2));
             p.drawPolyline(QPolygonF({QPointF(4.5, 12.5), QPointF(10, 18), QPointF(19.5, 6.5)}));
         }},
        {"failed",
         [](QPainter& p) {
             p.setPen(line(theme::color(Role::Error), 3.2));
             p.drawLine(QPointF(6, 6), QPointF(18, 18));
             p.drawLine(QPointF(18, 6), QPointF(6, 18));
         }},
        {"copy",
         [](QPainter& p) {
             round(p, {3, 2, 13, 15}, 2, grey());
             p.setPen(QPen(theme::color(Role::Base), 1.4));
             p.setBrush(accent());
             p.drawRoundedRect(QRectF(8, 7, 13, 15), 2, 2);
         }},
        {"undo",
         [](QPainter& p) {
             p.setPen(line(grey(), 3.4));
             p.setBrush(Qt::NoBrush);
             QPainterPath path;
             path.moveTo(7, 8);
             path.lineTo(14, 8);
             path.cubicTo(22, 8, 22, 19.5, 14, 19.5);
             path.lineTo(8, 19.5);
             p.drawPath(path);
             p.setPen(Qt::NoPen);
             p.setBrush(accent());
             p.drawPolygon(QPolygonF({QPointF(1.5, 8), QPointF(9.5, 1.5), QPointF(9.5, 14.5)}));
         }},
        {"close",
         [](QPainter& p) {
             p.setPen(line(grey(), 2.8));
             p.drawLine(QPointF(6, 6), QPointF(18, 18));
             p.drawLine(QPointF(18, 6), QPointF(6, 18));
         }},
        {"key",
         [](QPainter& p) {
             p.setPen(line(grey(), 3.4));
             p.drawLine(QPointF(10, 14), QPointF(21, 3));
             p.drawLine(QPointF(17, 7), QPointF(20.5, 10.5));
             p.setPen(line(accent(), 3.4));
             p.setBrush(Qt::NoBrush);
             p.drawEllipse(QPointF(7.5, 16.5), 4.4, 4.4);
         }},
        {"offline",
         [](QPainter& p) {
             p.setPen(Qt::NoPen);
             p.setBrush(grey());
             p.drawEllipse(QPointF(12, 12), 10, 10);
             p.setPen(QPen(theme::color(Role::Base), 1.6));
             p.setBrush(Qt::NoBrush);
             p.drawEllipse(QPointF(12, 12), 4.5, 9.8);
             p.drawLine(QPointF(2.5, 12), QPointF(21.5, 12));
             p.setPen(line(theme::color(Role::Error), 3));
             p.drawLine(QPointF(4, 20), QPointF(20, 4));
         }},
    };
    return t;
}

QIcon rendered(const std::function<void(QPainter&)>& draw) {
    QIcon icon;
    for (int size : {16, 20, 24, 32, 48, 64}) {
        QPixmap pm(size, size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(size / 24.0, size / 24.0);
        draw(p);
        p.end();
        icon.addPixmap(pm);
    }
    return icon;
}

}  // namespace

QIcon aiIcon(const QString& name) {
    const auto it = table().find(name);
    return it == table().end() ? QIcon() : rendered(it->second);
}

void paintAiIcon(QPainter& p, const QRectF& r, const QString& name) {
    const auto it = table().find(name);
    if (it == table().end()) return;
    p.save();
    const double s = std::min(r.width(), r.height()) / 24;
    p.translate(r.center() - QPointF(12, 12) * s);
    p.scale(s, s);
    it->second(p);
    p.restore();
}

QIcon aiClientIcon(assist::AiClient client) {
    return rendered([client](QPainter& p) {
        round(p, {1.5, 1.5, 21, 21}, 5, grey());
        QFont f;
        f.setPixelSize(14);
        f.setBold(true);
        p.setFont(f);
        p.setPen(theme::color(Role::Base));
        // Told apart by the letters of the name.
        p.drawText(QRectF(1.5, 1, 21, 21), Qt::AlignCenter,
                   client == assist::AiClient::Claude ? "Cl" : client == assist::AiClient::OpenCode ? "oc" : "Cx");
        round(p, {5, 18.6, 14, 2}, 1, accent());
    });
}

}  // namespace modeler::app
