// SPDX-License-Identifier: MIT
#include "brand.h"

#include <QBuffer>
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QFontMetricsF>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>

#include <cmath>
#include <numbers>
#include <vector>

namespace modeler::app::brand {

namespace {

QPainterPath poly(std::initializer_list<QPointF> pts) {
    QPainterPath path;
    bool first = true;
    for (const QPointF& pt : pts) {
        if (first) path.moveTo(pt);
        else path.lineTo(pt);
        first = false;
    }
    path.closeSubpath();
    return path;
}

QFont wordFont(double pixelSize) {
    QFont f(QStringLiteral("Segoe UI"));
    f.setStyleStrategy(QFont::PreferAntialias);
    f.setWeight(QFont::DemiBold);
    f.setPixelSize(std::max(1, int(std::lround(pixelSize))));
    f.setLetterSpacing(QFont::PercentageSpacing, 102);
    return f;
}

// "Nivel" + "eer": the double e is the level's two marks, so it takes the accent.
void paintWordmark(QPainter& p, QPointF baseline, double px, const QColor& main) {
    const QFont f = wordFont(px);
    p.setFont(f);
    const QString a = QStringLiteral("Nivel"), b = QStringLiteral("eer");
    p.setPen(main);
    p.drawText(baseline, a);
    const double wa = QFontMetricsF(f).horizontalAdvance(a);
    p.setPen(kBubble);
    p.drawText(baseline + QPointF(wa, 0), b);
}

double wordmarkWidth(double px) {
    return QFontMetricsF(wordFont(px)).horizontalAdvance(QStringLiteral("Niveleer"));
}

}  // namespace

void paintMark(QPainter& p, const QRectF& r) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const double s = std::min(r.width(), r.height());
    const QPointF o = r.center() - QPointF(s / 2, s / 2);
    auto at = [&](double x, double y) { return o + QPointF(x * s, y * s); };
    const bool small = s < 32;

    // Tile.
    const QRectF tile(at(0.04, 0.04), QSizeF(0.92 * s, 0.92 * s));
    QLinearGradient bg(tile.topLeft(), tile.bottomRight());
    bg.setColorAt(0.0, kSky);
    bg.setColorAt(1.0, kDeep);
    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    p.drawRoundedRect(tile, 0.22 * s, 0.22 * s);
    if (!small) {
        // Soft sheen in the upper half.
        QLinearGradient sheen(tile.topLeft(), QPointF(tile.left(), tile.center().y()));
        sheen.setColorAt(0.0, QColor(255, 255, 255, 46));
        sheen.setColorAt(1.0, QColor(255, 255, 255, 0));
        p.setBrush(sheen);
        p.drawRoundedRect(tile, 0.22 * s, 0.22 * s);
    }

    // Datum line under the cube: the reference a level reads against.
    const double dy = small ? 0.84 : 0.83;
    if (!small) {
        QPen datum(QColor(255, 255, 255, 120), std::max(1.0, 0.018 * s), Qt::SolidLine, Qt::RoundCap);
        p.setPen(datum);
        p.drawLine(at(0.17, dy), at(0.83, dy));
        for (double x : {0.17, 0.33, 0.67, 0.83}) p.drawLine(at(x, dy - 0.03), at(x, dy));
    }

    // Isometric cube.
    const double cx = 0.5, cy = small ? 0.52 : 0.50;
    const double w = small ? 0.31 : 0.27;  // half width
    const double a = w / std::sqrt(3.0) * 2.0;  // centre-to-vertex for a regular hexagon
    const QPointF T = at(cx, cy - a), UR = at(cx + w, cy - a / 2), LR = at(cx + w, cy + a / 2), B = at(cx, cy + a),
                  LL = at(cx - w, cy + a / 2), UL = at(cx - w, cy - a / 2), C = at(cx, cy);
    if (!small) {
        // Contact shadow on the datum.
        QRadialGradient sh(at(cx, dy - 0.01), 0.30 * s);
        sh.setColorAt(0.0, QColor(0, 0, 0, 70));
        sh.setColorAt(1.0, QColor(0, 0, 0, 0));
        p.setPen(Qt::NoPen);
        p.setBrush(sh);
        p.drawEllipse(at(cx, dy - 0.01), 0.30 * s, 0.05 * s);
    }
    p.setPen(Qt::NoPen);
    p.setBrush(kFaceLeft);
    p.drawPath(poly({UL, C, B, LL}));
    p.setBrush(kFaceRight);
    p.drawPath(poly({C, UR, LR, B}));
    p.setBrush(kFaceTop);
    p.drawPath(poly({T, UR, C, UL}));
    if (!small) {
        QPen edge(QColor(11, 42, 74, 60), std::max(1.0, 0.008 * s));
        edge.setJoinStyle(Qt::RoundJoin);
        p.setPen(edge);
        p.setBrush(Qt::NoBrush);
        p.drawLine(C, B);
        p.drawLine(UL, C);
        p.drawLine(C, UR);
    }

    // Level vial lying on the top face along its long diagonal (the horizontal):
    // a glass tube with two marks and the bubble resting between them.
    const QPointF top = at(cx, cy - a / 2);
    const double vw = (small ? 0.70 : 0.64) * w * s, vh = (small ? 0.20 : 0.15) * w * s;
    const QRectF tube(top - QPointF(vw, vh), QSizeF(2 * vw, 2 * vh));
    if (!small) {
        QLinearGradient glass(tube.topLeft(), tube.bottomLeft());
        glass.setColorAt(0.0, QColor(0xcf, 0xe6, 0xfb));
        glass.setColorAt(1.0, QColor(0x9c, 0xc9, 0xf2));
        p.setPen(QPen(QColor(30, 136, 229, 200), std::max(1.0, 0.012 * s)));
        p.setBrush(glass);
        p.drawRoundedRect(tube, vh, vh);
    }
    const double bw = (small ? 0.62 : 0.40) * vw, bh = (small ? 1.0 : 0.62) * vh;
    const QRectF bubble(top - QPointF(bw, bh), QSizeF(2 * bw, 2 * bh));
    QLinearGradient bub(bubble.topLeft(), bubble.bottomLeft());
    bub.setColorAt(0.0, kBubble.lighter(140));
    bub.setColorAt(1.0, kBubble);
    p.setPen(Qt::NoPen);
    p.setBrush(small ? QBrush(kBubble) : QBrush(bub));
    p.drawRoundedRect(bubble, bh, bh);
    if (!small) {
        p.setPen(QPen(kDeep, std::max(1.0, 0.012 * s), Qt::SolidLine, Qt::RoundCap));
        for (double sx : {-1.0, 1.0}) {
            const double x = top.x() + sx * (bw + 0.05 * w * s);
            p.drawLine(QPointF(x, top.y() - vh * 0.75), QPointF(x, top.y() + vh * 0.75));
        }
    }
    p.restore();
}

QPixmap mark(int size) {
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    paintMark(p, QRectF(0, 0, size, size));
    return pm;
}

QIcon appIcon() {
    QIcon icon;
    for (int s : {16, 20, 24, 32, 40, 48, 64, 128, 256}) icon.addPixmap(mark(s));
    return icon;
}

QPixmap lockup(int height, bool onDark) {
    const double px = height * 0.56;
    const int w = int(height * 1.18 + wordmarkWidth(px) + height * 0.08);
    QPixmap pm(w, height);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    paintMark(p, QRectF(0, 0, height, height));
    paintWordmark(p, QPointF(height * 1.18, height * 0.70), px, onDark ? QColor(Qt::white) : kDeep);
    return pm;
}

QPixmap splash(const QString& version, const QString& tagline) {
    const int W = 560, H = 300;
    QPixmap pm(W, H);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    QLinearGradient bg(0, 0, W, H);
    bg.setColorAt(0.0, QColor(0x12, 0x3d, 0x66));
    bg.setColorAt(1.0, kDeep);
    p.fillRect(pm.rect(), bg);

    // Faint isometric grid on the right: the drafting table the cube stands on.
    p.setPen(QPen(QColor(255, 255, 255, 16), 1));
    const double step = 28, t = std::tan(std::numbers::pi / 6);
    for (double x = -H; x < W + H; x += step) {
        p.drawLine(QPointF(x, H), QPointF(x + H / t, 0));
        p.drawLine(QPointF(x, 0), QPointF(x + H / t, H));
    }
    QLinearGradient fade(0, 0, W * 0.6, 0);
    fade.setColorAt(0.0, QColor(0x12, 0x3d, 0x66, 255));
    fade.setColorAt(1.0, QColor(0x12, 0x3d, 0x66, 0));
    p.fillRect(QRectF(0, 0, W * 0.6, H), fade);

    paintMark(p, QRectF(36, 64, 132, 132));
    paintWordmark(p, QPointF(190, 136), 54, Qt::white);
    QFont f(QStringLiteral("Segoe UI"));
    f.setPixelSize(17);
    p.setFont(f);
    p.setPen(QColor(255, 255, 255, 200));
    p.drawText(QPointF(193, 166), tagline);
    f.setPixelSize(12);
    p.setFont(f);
    p.setPen(QColor(255, 255, 255, 130));
    p.drawText(QPointF(193, 188), QStringLiteral("v") + version + QStringLiteral("  ·  MIT"));

    // Datum line along the bottom with the bubble on it.
    p.setPen(QPen(QColor(255, 255, 255, 60), 1.5));
    p.drawLine(QPointF(36, H - 40), QPointF(W - 36, H - 40));
    p.setPen(Qt::NoPen);
    p.setBrush(kBubble);
    p.drawEllipse(QPointF(W / 2.0, H - 40), 5, 3);
    return pm;
}

bool writeAssets(const QString& dir, QString* error) {
    if (!QDir().mkpath(dir)) {
        if (error) *error = QStringLiteral("cannot create ") + dir;
        return false;
    }
    // ICO with PNG entries (supported since Windows Vista).
    const std::vector<int> sizes{16, 20, 24, 32, 40, 48, 64, 128, 256};
    std::vector<QByteArray> pngs;
    for (int s : sizes) {
        QByteArray bytes;
        QBuffer buf(&bytes);
        buf.open(QIODevice::WriteOnly);
        mark(s).save(&buf, "PNG");
        pngs.push_back(bytes);
    }
    QByteArray ico;
    auto u16 = [&](int v) { ico.append(char(v & 0xff)).append(char((v >> 8) & 0xff)); };
    auto u32 = [&](quint32 v) { u16(int(v & 0xffff)); u16(int(v >> 16)); };
    u16(0);
    u16(1);
    u16(int(sizes.size()));
    quint32 offset = 6 + 16 * quint32(sizes.size());
    for (size_t i = 0; i < sizes.size(); ++i) {
        ico.append(char(sizes[i] >= 256 ? 0 : sizes[i])).append(char(sizes[i] >= 256 ? 0 : sizes[i]));
        ico.append(char(0)).append(char(0));
        u16(1);
        u16(32);
        u32(quint32(pngs[i].size()));
        u32(offset);
        offset += quint32(pngs[i].size());
    }
    for (const QByteArray& png : pngs) ico.append(png);

    QFile f(dir + "/niveleer.ico");
    if (!f.open(QIODevice::WriteOnly) || f.write(ico) != ico.size()) {
        if (error) *error = QStringLiteral("cannot write ") + f.fileName();
        return false;
    }
    f.close();
    bool ok = true;
    for (int s : {16, 32, 48, 128, 256, 512}) ok &= mark(s).save(dir + QStringLiteral("/niveleer-%1.png").arg(s));
    ok &= splash(QStringLiteral("0.1.0"), QStringLiteral("Parametric 3D CAD")).save(dir + "/niveleer-splash.png");
    ok &= lockup(96, false).save(dir + "/niveleer-lockup.png");
    ok &= lockup(96, true).save(dir + "/niveleer-lockup-dark.png");
    if (!ok && error) *error = QStringLiteral("cannot write PNG files");
    return ok;
}

}  // namespace modeler::app::brand
