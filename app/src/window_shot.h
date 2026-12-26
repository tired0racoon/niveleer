// SPDX-License-Identifier: MIT
#pragma once

#include <QImage>
#include <QString>

class QWidget;

namespace modeler::app {

// Screenshot of a top-level window including its OpenGL viewport (QWidget::grab
// cannot read native GL surfaces). Windows only; returns false elsewhere.
bool saveWindowShot(QWidget* window, const QString& path);
QImage grabWindowImage(QWidget* window);

}  // namespace modeler::app
