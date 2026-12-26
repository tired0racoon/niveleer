// Niveleer brand: app mark, wordmark and splash, drawn in code (original artwork
// of this project, MIT). See docs/branding.md for the palette and usage rules.
// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QRectF>
#include <QString>

class QPainter;

namespace modeler::app::brand {

inline const QString kName = QStringLiteral("Niveleer");

// Palette (also listed in docs/branding.md).
inline const QColor kSky{0x2f, 0x9b, 0xf0};    // tile, top-left
inline const QColor kDeep{0x0b, 0x2a, 0x4a};   // tile, bottom-right; dark backgrounds
inline const QColor kBubble{0xf2, 0xa9, 0x00}; // the level bubble; the one warm accent
inline const QColor kFaceTop{0xff, 0xff, 0xff};
inline const QColor kFaceLeft{0xd6, 0xe6, 0xf6};
inline const QColor kFaceRight{0x9d, 0xc0, 0xe4};

// The app mark: a rounded tile with an isometric cube whose top face carries a
// level bubble. Small sizes (< 32 px) drop the fine details.
void paintMark(QPainter& p, const QRectF& r);
QPixmap mark(int size);
QIcon appIcon();

// Splash / about artwork: mark, wordmark, tagline and version on a dark field.
QPixmap splash(const QString& version, const QString& tagline);
// Mark followed by the wordmark, on a transparent background (for README/About).
QPixmap lockup(int height, bool onDark);

// Writes niveleer.ico, PNG sizes, the splash and the lockups into dir.
bool writeAssets(const QString& dir, QString* error);

}  // namespace modeler::app::brand
