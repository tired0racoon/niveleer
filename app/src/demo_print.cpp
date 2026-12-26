// `niveleer --demo-print <dir> [design.mdl]`: the path from a design to the
// slicer. Opens a design (the teapot from examples/teapot3 by default), lays
// its parts out on the bed of the default printer, runs the print check with a
// heat map, writes the plate as 3MF and as a ZIP of STL files, lists the
// slicers found on this computer, and saves a picture of every step and a log.
// Nothing is opened in a slicer. Exit code: the number of failed steps.
// SPDX-License-Identifier: MIT
#include "analysis_panel.h"
#include "analysis_tools.h"
#include "customize_dialog.h"
#include "texture_panel.h"
#include "main_window.h"
#include "print_workspace.h"
#include "viewport.h"
#include "window_shot.h"

#include "modeler/print/slicers.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>

#include <functional>
#include <stdexcept>

namespace modeler::app {

namespace {

// examples/teapot3/teapot3.mdl next to the working folder or above the program.
QString findExampleDesign() {
    const QString rel = QStringLiteral("examples/teapot3/teapot3.mdl");
    QStringList roots{QDir::currentPath()};
    QDir d(QCoreApplication::applicationDirPath());
    for (int i = 0; i < 5; ++i) {
        roots << d.absolutePath();
        if (!d.cdUp()) break;
    }
    for (const QString& r : roots)
        if (QFileInfo::exists(r + "/" + rel)) return r + "/" + rel;
    return {};
}

}  // namespace

int MainWindow::runPrintDemo(const QString& outDir, const QString& designPath) {
    interactive_ = false;
    QTextStream out(stdout);
    QDir().mkpath(outDir);
    QFile logFile(outDir + "/print-demo-log.txt");
    if (!logFile.open(QIODevice::WriteOnly | QIODevice::Text)) out << "cannot write " << logFile.fileName() << "\n";
    QTextStream log(&logFile);
    log.setEncoding(QStringConverter::Utf8);
    setGeometry(40, 40, 1440, 900);
    show();

    int failures = 0, shotNo = 0;
    auto pump = [&] {
        for (int i = 0; i < 3; ++i) {
            QCoreApplication::processEvents();
            viewport_->repaint();
        }
    };
    auto note = [&](const QString& text) {
        out << text << "\n";
        log << text << "\n";
        out.flush();
        log.flush();
    };
    auto shot = [&](const QString& name) {
        pump();
        grabWindowImage(this).save(QString("%1/%2-%3.png").arg(outDir).arg(++shotNo, 2, 10, QChar('0')).arg(name));
    };
    auto step = [&](const QString& name, const std::function<void()>& body) {
        QElapsedTimer t;
        t.start();
        try {
            body();
            note(QString("ok   %1 (%2 s)").arg(name).arg(t.elapsed() / 1000.0, 0, 'f', 1));
        } catch (const std::exception& e) {
            ++failures;
            note(QString("FAIL %1: %2").arg(name, QString::fromUtf8(e.what())));
        }
    };
    pump();

    const QString design = designPath.isEmpty() ? findExampleDesign() : designPath;
    step("open the design", [&] {
        if (design.isEmpty()) throw std::runtime_error("examples/teapot3/teapot3.mdl not found; pass a design");
        if (!openFile(design)) throw std::runtime_error("cannot open " + design.toStdString());
        if (model_.bodies().empty()) throw std::runtime_error("the design has no bodies");
        note(QString("     %1: %2 bodies").arg(QFileInfo(design).fileName()).arg(model_.bodies().size()));
        viewport_->setStandardView(V3d_XposYnegZpos);
        viewport_->fitAll();
        shot("design");
    });

    step("lay the parts out", [&] {
        print_->setActive(true);
        pump();
        std::vector<std::string> ids;
        for (const auto& b : model_.bodies()) ids.push_back(b.id);
        print_->setRestMode(ids, print::RestMode::AutoOverhang);
        print_->arrange(true);
        pump();
        const print::PrintPlan& plan = print_->plan();
        if (!plan.notPlaced.empty()) throw std::runtime_error("some parts have no place on the bed");
        note(QString("     printer: %1, material: %2, plates: %3")
                 .arg(QString::fromStdString(plan.printer.name), QString::fromStdString(plan.material.name))
                 .arg(plan.plateCount));
        note(QString("     filament: %1 g, %2 m, cost %3")
                 .arg(plan.total.mass, 0, 'f', 1)
                 .arg(plan.total.filamentLength / 1000.0, 0, 'f', 2)
                 .arg(plan.total.cost, 0, 'f', 2));
        for (const auto& w : plan.warnings) note("     warning: " + QString::fromStdString(w));
        shot("print-layout");
    });

    step("print check", [&] {
        analysis_->runCheckNow();
        if (!analysis_->waitIdle(300000)) throw std::runtime_error("the check did not finish");
        pump();
        if (!analysis_->hasReport()) throw std::runtime_error("no report");
        const auto& issues = analysis_->report().issues;
        note(QString("     issues: %1").arg(issues.size()));
        std::string heat;
        for (const auto& i : issues) {
            note(QString("     - %1: %2").arg(QString::fromStdString(i.checkId), QString::fromStdString(i.message)));
            if (heat.empty() || i.checkId == "overhangs") heat = i.checkId;  // overhangs show best
        }
        if (!heat.empty()) {
            analysis_->setHeatMap(true, heat);
            if (!viewport_->decorationsPlaced("heat")) throw std::runtime_error("the heat map is off the plate");
            viewport_->setStandardView(V3d_XnegYnegZpos);
            shot("print-check-" + QString::fromStdString(heat));
            analysis_->setHeatMap(false, {});
        }
    });

    step("export the plate", [&] {
        std::vector<QString> files;
        const QString mf = outDir + "/plate.3mf";
        if (QString err = print_->exportThreeMf(mf, {}, &files); !err.isEmpty()) throw std::runtime_error(err.toStdString());
        if (QFileInfo(mf).size() == 0) throw std::runtime_error("plate.3mf is empty");
        const QString zip = outDir + "/plate-stl.zip";
        if (QString err = print_->exportStlZip(zip, {}); !err.isEmpty()) throw std::runtime_error(err.toStdString());
        note(QString("     plate.3mf: %1 KB, plate-stl.zip: %2 KB")
                 .arg(QFileInfo(mf).size() / 1024)
                 .arg(QFileInfo(zip).size() / 1024));
    });

    step("find slicers", [&] {
        const auto slicers = print::detectSlicers();
        if (slicers.empty()) note("     none found; the plate.3mf above opens in any 3MF slicer");
        for (const auto& s : slicers)
            note(QString("     %1 %2: %3")
                     .arg(QString::fromStdString(s.name), QString::fromStdString(s.version),
                          QString::fromStdWString(s.executable.wstring())));
    });

    note(failures == 0 ? "PRINT DEMO PASSED" : QString("PRINT DEMO: %1 step(s) failed").arg(failures));
    modified_ = false;
    return failures;
}

}  // namespace modeler::app
