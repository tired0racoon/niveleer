// SPDX-License-Identifier: MIT
#include "interface_icons.h"

#include "theme.h"

#include <QApplication>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QStyle>
#include <QStyleOption>

#include <functional>

namespace modeler::app {

namespace {

using Draw = std::function<void(QPainter&)>;

QColor ink() { return theme::color(theme::Role::Text); }
QColor soft() { return theme::color(theme::Role::Muted); }
QColor accent() { return theme::color(theme::Role::Accent); }
QPen line(const QColor& c, double w = 4.5) { return QPen(c, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin); }

// Paints on a 64 x 64 canvas when shown, so a theme switch repaints it.
class LineEngine final : public QIconEngine {
public:
    explicit LineEngine(Draw d) : draw_(std::move(d)) {}
    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        const qreal dpr = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        QPixmap pm = pixmap(rect.size() * dpr, mode, state);
        pm.setDevicePixelRatio(dpr);
        painter->drawPixmap(rect, pm);
    }
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        const QString key = QString("%1:%2:%3").arg(std::min(size.width(), size.height())).arg(int(mode)).arg(theme::isDark());
        if (auto it = cache_.find(key); it != cache_.end()) return *it;
        const int s = std::max(1, std::min(size.width(), size.height()));
        QPixmap pm(s, s);
        pm.fill(Qt::transparent);
        {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing);
            p.scale(s / 64.0, s / 64.0);
            draw_(p);
        }
        if (mode == QIcon::Disabled) {
            QStyleOption opt;
            opt.palette = QApplication::palette();
            pm = QApplication::style()->generatedIconPixmap(mode, pm, &opt);
        }
        (void)state;
        cache_.insert(key, pm);
        return pm;
    }
    QSize actualSize(const QSize& size, QIcon::Mode, QIcon::State) override {
        const int s = std::min(size.width(), size.height());
        return {s, s};
    }
    bool isNull() override { return false; }  // without it buttons that ask treat the icon as missing
    QIconEngine* clone() const override { return new LineEngine(draw_); }

private:
    Draw draw_;
    QHash<QString, QPixmap> cache_;
};

void eyeShape(QPainter& p, const QColor& c) {
    QPainterPath eye;
    eye.moveTo(6, 32);
    eye.cubicTo(18, 14, 46, 14, 58, 32);
    eye.cubicTo(46, 50, 18, 50, 6, 32);
    p.setPen(line(c, 4));
    p.setBrush(Qt::NoBrush);
    p.drawPath(eye);
}

const QHash<QString, Draw>& drawings() {
    static const QHash<QString, Draw> map = {
        {"eye",
         [](QPainter& p) {
             eyeShape(p, ink());
             p.setPen(Qt::NoPen);
             p.setBrush(accent());
             p.drawEllipse(QPointF(32, 32), 8, 8);
         }},
        {"eye-off",
         [](QPainter& p) {
             eyeShape(p, soft());
             p.setPen(line(soft(), 4));
             p.drawLine(QPointF(12, 52), QPointF(52, 12));
         }},
        {"search",
         [](QPainter& p) {
             p.setPen(line(soft(), 5));
             p.setBrush(Qt::NoBrush);
             p.drawEllipse(QPointF(27, 27), 15, 15);
             p.drawLine(QPointF(38, 38), QPointF(54, 54));
         }},
        {"finish",
         [](QPainter& p) {
             p.setPen(line(theme::color(theme::Role::Success), 7));
             p.drawPolyline(QPolygonF({QPointF(12, 34), QPointF(26, 48), QPointF(52, 18)}));
         }},
        {"dock-close",
         [](QPainter& p) {
             p.setPen(line(soft(), 6));
             p.drawLine(QPointF(14, 14), QPointF(50, 50));
             p.drawLine(QPointF(50, 14), QPointF(14, 50));
         }},
        {"dock-float",
         [](QPainter& p) {
             p.setPen(line(soft(), 5));
             p.setBrush(Qt::NoBrush);
             p.drawRect(QRectF(8, 22, 34, 34));
             p.drawPolyline(QPolygonF({QPointF(24, 22), QPointF(24, 8), QPointF(56, 8), QPointF(56, 40), QPointF(42, 40)}));
         }},
        {"dock-menu",
         [](QPainter& p) {
             p.setPen(line(soft(), 7));
             p.drawPolyline(QPolygonF({QPointF(12, 24), QPointF(32, 44), QPointF(52, 24)}));
         }},
        {"cancel",
         [](QPainter& p) {
             p.setPen(line(theme::color(theme::Role::Error), 6));
             p.drawLine(QPointF(16, 16), QPointF(48, 48));
             p.drawLine(QPointF(48, 16), QPointF(16, 48));
         }},
        {"show-constraints",
         [](QPainter& p) {
             // A line with a horizontal sign and a perpendicular corner.
             p.setPen(line(ink(), 4));
             p.drawLine(QPointF(8, 46), QPointF(56, 46));
             p.drawLine(QPointF(14, 46), QPointF(14, 10));
             p.setPen(line(accent(), 3));
             p.drawRect(QRectF(14, 36, 10, 10));
             QFont f;
             f.setPixelSize(22);
             f.setBold(true);
             p.setFont(f);
             p.setPen(accent());
             p.drawText(QRectF(28, 10, 30, 30), Qt::AlignCenter, "H");
         }},
        {"show-dimensions",
         [](QPainter& p) {
             p.setPen(line(soft(), 3));
             p.drawLine(QPointF(8, 14), QPointF(8, 54));
             p.drawLine(QPointF(56, 14), QPointF(56, 54));
             p.setPen(line(accent(), 3.5));
             p.drawLine(QPointF(10, 44), QPointF(54, 44));
             p.setBrush(accent());
             p.drawPolygon(QPolygonF({QPointF(10, 44), QPointF(18, 39), QPointF(18, 49)}));
             p.drawPolygon(QPolygonF({QPointF(54, 44), QPointF(46, 39), QPointF(46, 49)}));
             QFont f;
             f.setPixelSize(20);
             f.setBold(true);
             p.setFont(f);
             p.setPen(ink());
             p.drawText(QRectF(8, 8, 48, 28), Qt::AlignCenter, "25");
         }},
        {"show-points",
         [](QPainter& p) {
             p.setPen(line(soft(), 3.5));
             p.drawPolyline(QPolygonF({QPointF(12, 50), QPointF(28, 16), QPointF(52, 40)}));
             p.setPen(line(ink(), 3));
             p.setBrush(accent());
             for (const QPointF c : {QPointF(12, 50), QPointF(28, 16), QPointF(52, 40)}) p.drawEllipse(c, 6.5, 6.5);
         }},
        {"snap",
         [](QPainter& p) {
             // A cursor point pulled onto a grid crossing.
             p.setPen(line(soft(), 2.5));
             for (double v : {16.0, 32.0, 48.0}) {
                 p.drawLine(QPointF(v, 6), QPointF(v, 58));
                 p.drawLine(QPointF(6, v), QPointF(58, v));
             }
             p.setPen(line(accent(), 4));
             p.setBrush(Qt::NoBrush);
             p.drawEllipse(QPointF(32, 32), 9, 9);
             p.setPen(Qt::NoPen);
             p.setBrush(accent());
             p.drawEllipse(QPointF(32, 32), 4, 4);
         }},
        {"look-at",
         [](QPainter& p) {
             // A plane seen straight on with the eye's line of sight.
             p.setPen(line(ink(), 3.5));
             p.setBrush(theme::color(theme::Role::AccentSoft));
             p.drawRect(QRectF(26, 10, 30, 44));
             p.setPen(line(accent(), 4));
             p.drawLine(QPointF(6, 32), QPointF(36, 32));
             p.setBrush(accent());
             p.setPen(Qt::NoPen);
             p.drawPolygon(QPolygonF({QPointF(42, 32), QPointF(32, 25), QPointF(32, 39)}));
         }},
        {"section-plane",
         [](QPainter& p) {
             // A block with its front half taken away at a plane.
             p.setPen(line(ink(), 3.5));
             p.setBrush(Qt::NoBrush);
             p.drawPolygon(QPolygonF({QPointF(30, 14), QPointF(54, 14), QPointF(54, 46), QPointF(30, 46)}));
             p.setPen(line(soft(), 2.5));
             p.drawPolyline(QPolygonF({QPointF(30, 14), QPointF(12, 24), QPointF(12, 56), QPointF(30, 46)}));
             QColor cut = theme::color(theme::Role::Error);
             cut.setAlpha(110);
             p.setPen(line(theme::color(theme::Role::Error), 3));
             p.setBrush(cut);
             p.drawPolygon(QPolygonF({QPointF(30, 14), QPointF(30, 46), QPointF(40, 52), QPointF(40, 20)}));
         }},
    };
    return map;
}

}  // namespace

QIcon uiIcon(const QString& name) {
    static QHash<QString, QIcon> cache;
    if (auto it = cache.find(name); it != cache.end()) return *it;
    const auto& d = drawings();
    auto di = d.find(name);
    QIcon ic(new LineEngine(di != d.end() ? *di : Draw([](QPainter& p) {
        p.setPen(line(soft(), 3));
        p.drawRoundedRect(QRectF(12, 12, 40, 40), 6, 6);
    })));
    cache.insert(name, ic);
    return ic;
}

}  // namespace modeler::app
