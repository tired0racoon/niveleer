// What a package's self-test steps get from MainWindow::runSmokeTest: the
// step runner and the simulated mouse on the view, so packages write their
// steps in their own files (see smokeInterface, smokePrint, smokeCommands,
// smokeAnalysis).
// SPDX-License-Identifier: MIT
#pragma once

#include <QPointF>
#include <QString>
#include <QTextStream>

#include <functional>

class QWidget;

namespace modeler::app {

struct SmokeKit {
    // Runs one named step; an exception or an error in an event handler fails it.
    std::function<void(const QString& name, const std::function<void()>& fn)> step;
    std::function<void()> pump;                               // lets events and painting happen
    std::function<void(const char* name)> shot;               // window picture (NIVELEER_SMOKE_SHOTS)
    std::function<void(QWidget* w, const char* name)> shotWidget;
    std::function<void(QPointF p, Qt::KeyboardModifiers m)> click;  // in view coordinates
    std::function<void(QPointF p)> hover;
    std::function<void(Qt::MouseButton b, QPointF from, QPointF to, Qt::KeyboardModifiers m)> drag;
    std::function<QPointF()> center;                          // middle of the view
    QTextStream* out = nullptr;                               // progress lines ("     ...")
};

}  // namespace modeler::app
