// Print workspace: 3MF and STL exports, opening a plate in a slicer, and the
// fit calibration (test piece, "Which peg fit?", the clearance kept for the
// design, the material and new designs).
// SPDX-License-Identifier: MIT
#include "calibration_dialog.h"
#include "main_window.h"
#include "print_text.h"
#include "print_workspace.h"
#include "slicer_launch.h"

#include "modeler/features/fit.h"
#include "modeler/mesh/color.h"
#include "modeler/mesh/texture.h"
#if __has_include("modeler/generators/fasteners.h")
#  include "modeler/generators/fasteners.h"
#  define MODELER_PRINT_HAS_FASTENERS 1
#endif

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>

#include <algorithm>
#include <cmath>

namespace modeler::app {

namespace {

QString designStem(MainWindow* w, const QString& name, const QString& file) {
    QString stem = !name.isEmpty() ? name : !file.isEmpty() ? QFileInfo(file).completeBaseName() : pt("design");
    stem.replace(QRegularExpression(R"([\\/:*?"<>|])"), "_");
    (void)w;
    return stem;
}

bool hasEntriesFor(const core::Json& extra, const std::string& bodyId) {
    if (!extra.is_object()) return false;
    for (auto it = extra.begin(); it != extra.end(); ++it) {
        const std::string& k = it.key();
        if (k == bodyId || k.rfind(bodyId + "|", 0) == 0) return true;
    }
    return false;
}

}  // namespace

// ----- Exports -----

QString PrintWorkspace::exportThreeMf(const QString& path, const ExportRequest& r, std::vector<QString>* files) {
    QApplication::setOverrideCursor(Qt::WaitCursor);
    struct Restore {
        ~Restore() { QApplication::restoreOverrideCursor(); }
    } restore;
    print::PrintPlan p;
    try {
        // The fine mesh for the file, the places of the view.
        p = buildPlan(editableLayout(), 0.01, false);
    } catch (const std::exception& e) {
        return QString::fromUtf8(e.what());
    }
    // Face colours and textures from the mesh library: the parts are meshed
    // where they lie on the bed, textured faces displaced, every triangle
    // coloured.
    const core::Json colors = w_->doc_.extra(mesh::kColorsExtra);
    const core::Json textures = w_->doc_.extra(mesh::kTexturesExtra);
    const auto bodies = planBodies();
    for (auto& b : p.bodies) {
        if (!b.solid || b.excluded || !b.placed) continue;
        if (!hasEntriesFor(colors, b.id) && !hasEntriesFor(textures, b.id)) continue;
        const auto src = std::find_if(bodies.begin(), bodies.end(), [&](const kernel::Body& k) { return k.id == b.id; });
        if (src == bodies.end()) continue;
        try {
            kernel::Body onBed = *src;
            onBed.shape = src->shape.Moved(TopLoc_Location(print::toTrsf(b.transform)));
            mesh::TextureOptions to;
            to.nozzle = p.printer.nozzleDiameter;
            const mesh::TextureResult tex = mesh::texturedMesh(onBed, textures, to);
            const mesh::Rgba fallback = mesh::parseColor(b.color).value_or(mesh::Rgba{});
            const mesh::ColoredMesh cm = mesh::coloredMesh(tex.mesh, colors, fallback);
            kernel::Mesh km;
            km.positions = cm.positions;
            km.indices = cm.indices;
            b.mesh = std::move(km);
            b.palette.clear();
            for (const auto& c : cm.palette) b.palette.push_back(mesh::formatColor(c));
            b.triangleColors = cm.triangleColor;
            if (!b.palette.empty()) b.color = b.palette.front();
        } catch (const std::exception&) {
            // Keep the plain mesh of the plan.
        }
    }
    print::PlanExportOptions o;
    o.plate = r.plate;
    o.separateFiles = r.separateFiles;
    o.slicerMetadata = true;
    o.title = designStem(w_, w_->currentDesignName(), w_->filePath_).toStdString();
    const auto res = print::exportThreeMf(p, std::filesystem::path(path.toStdWString()), o);
    if (!res.ok()) return QString::fromStdString(res.error);
    if (files)
        for (const auto& f : res.files) files->push_back(QString::fromStdWString(f.wstring()));
    return {};
}

QString PrintWorkspace::exportStlZip(const QString& path, const ExportRequest& r) {
    QApplication::setOverrideCursor(Qt::WaitCursor);
    struct Restore {
        ~Restore() { QApplication::restoreOverrideCursor(); }
    } restore;
    try {
        const print::PrintPlan p = buildPlan(editableLayout(), 0.01, false);
        print::PlanExportOptions o;
        o.plate = r.plate;
        o.title = designStem(w_, w_->currentDesignName(), w_->filePath_).toStdString();
        const auto res = print::exportStlZip(p, std::filesystem::path(path.toStdWString()), o);
        return res.ok() ? QString() : QString::fromStdString(res.error);
    } catch (const std::exception& e) {
        return QString::fromUtf8(e.what());
    }
}

void PrintWorkspace::exportThreeMfInteractive(const ExportRequest& r) {
    const QString stem = designStem(w_, w_->currentDesignName(), w_->filePath_);
    const int plates = plan().plateCount;
    const QString suggested =
        stem + (r.plate >= 0 && plates > 1 ? "-" + pt("plate%1").arg(r.plate + 1) : QString()) + ".3mf";
    QSettings s;
    const QString dir = s.value("print/exportDir", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString();
    const QString path = QFileDialog::getSaveFileName(w_, pt("Export 3MF for Printing"), dir + "/" + suggested,
                                                      pt("3MF files (*.3mf)"));
    if (path.isEmpty()) return;
    s.setValue("print/exportDir", QFileInfo(path).absolutePath());
    std::vector<QString> files;
    const QString err = exportThreeMf(path, r, &files);
    if (!err.isEmpty()) {
        QMessageBox::warning(w_, pt("Export failed"), err);
        return;
    }
    w_->statusBar()->showMessage(pt("Saved %1").arg(QStringList(files.begin(), files.end()).join(", ")), 8000);
}

void PrintWorkspace::exportStlZipInteractive() {
    const QString stem = designStem(w_, w_->currentDesignName(), w_->filePath_);
    QSettings s;
    const QString dir = s.value("print/exportDir", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString();
    const QString path = QFileDialog::getSaveFileName(w_, pt("Export STL Files for Printing"), dir + "/" + stem + ".zip",
                                                      pt("ZIP archives (*.zip)"));
    if (path.isEmpty()) return;
    s.setValue("print/exportDir", QFileInfo(path).absolutePath());
    const QString err = exportStlZip(path, {-1, false});
    if (!err.isEmpty()) {
        QMessageBox::warning(w_, pt("Export failed"), err);
        return;
    }
    w_->statusBar()->showMessage(pt("Saved %1").arg(path), 8000);
}

// ----- Slicers -----

void PrintWorkspace::updateSlicerActions() {
    slicerMenu_->clear();
    const auto list = slicers::available();
    const auto preferred = slicers::preferred();
    if (list.empty()) {
        QAction* none = slicerMenu_->addAction(pt("No slicer found"));
        none->setEnabled(false);
    }
    for (const auto& s : list) {
        const QString id = QString::fromStdString(s.id);
        QString label = pt("Open in %1").arg(QString::fromStdString(s.name));
        if (!s.version.empty()) label += "  (" + QString::fromStdString(s.version) + ")";
        QAction* a = slicerMenu_->addAction(label, this, [this, id] { openInSlicer(id); });
        a->setCheckable(true);
        a->setChecked(preferred && preferred->id == s.id);
        a->setToolTip(QDir::toNativeSeparators(QString::fromStdWString(s.executable.wstring())));
    }
    slicerMenu_->addSeparator();
    slicerMenu_->addAction(pt("Browse for a Slicer Program..."), this, [this] { browseForSlicer(); });
    slicerMenu_->addAction(pt("Look for Slicers Again"), this, [this] {
        slicers::available(true);
        updateActions();
    });
}

void PrintWorkspace::browseForSlicer() {
#if defined(_WIN32)
    const QString filter = pt("Programs (*.exe)");
#elif defined(__APPLE__)
    const QString filter = pt("Applications (*.app)");
#else
    const QString filter = pt("All files (*)");
#endif
    const QString path = QFileDialog::getOpenFileName(w_, pt("Choose a Slicer Program"), {}, filter);
    if (path.isEmpty()) return;
    slicers::setCustom(path);
    updateActions();
}

QString PrintWorkspace::openInSlicer(const QString& slicerId) {
    std::optional<print::SlicerInfo> slicer = slicerId.isEmpty() ? slicers::preferred() : slicers::find(slicerId);
    if (!slicer) {
        if (!w_->interactive_) return {};
        QMessageBox box(QMessageBox::Information, pt("No Slicer Found"),
                        pt("No slicer was found on this computer. Choose the program of your slicer, or export a "
                           "3MF file and open it yourself."),
                        QMessageBox::Cancel, w_);
        QPushButton* browse = box.addButton(pt("Browse for a Slicer Program..."), QMessageBox::AcceptRole);
        QPushButton* exportButton = box.addButton(pt("Export 3MF..."), QMessageBox::ActionRole);
        box.button(QMessageBox::Cancel)->setText(pt("Cancel"));
        box.exec();
        if (box.clickedButton() == exportButton) exportThreeMfInteractive({plate_, false});
        if (box.clickedButton() != browse) return {};
        browseForSlicer();
        slicer = slicers::custom();
        if (!slicer) return {};
    }
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/niveleer-print";
    QDir().mkpath(dir);
    const QString stem = designStem(w_, w_->currentDesignName(), w_->filePath_);
    const QString file = dir + "/" + stem + (plan().plateCount > 1 ? "-" + pt("plate%1").arg(plate_ + 1) : QString()) + ".3mf";
    const QString err = exportThreeMf(file, {plate_, false});
    if (!err.isEmpty()) {
        if (w_->interactive_) QMessageBox::warning(w_, pt("Export failed"), err);
        return {};
    }
    QString launchError;
    if (!slicers::open(*slicer, file, &launchError)) {
        if (w_->interactive_) QMessageBox::warning(w_, pt("Open in Slicer"), launchError);
        return {};
    }
    w_->statusBar()->showMessage(pt("Opened in %1: %2").arg(QString::fromStdString(slicer->name), file), 8000);
    updateActions();
    return file;
}

// ----- Fit calibration -----

std::vector<double> PrintWorkspace::calibrationClearances() const {
    double start = 0.1, stop = 0.5, step = 0.05;
    for (const auto& f : w_->doc_.features()) {
        if (f.type != "tolerance_test") continue;
        auto read = [&](const char* key, double& out) {
            if (!f.params.contains(key)) return;
            const auto& v = f.params[key];
            if (v.is_number()) out = v.get<double>();
            else if (v.is_string())
                if (auto len = w_->evalLength(v.get<std::string>())) out = *len;
        };
        read("start", start);
        read("stop", stop);
        read("step", step);
    }
#ifdef MODELER_PRINT_HAS_FASTENERS
    try {
        return generators::testClearances(start, stop, step);
    } catch (const std::exception&) {
    }
#endif
    std::vector<double> out;
    for (int i = 0; start + step * i <= stop + 1e-9 && i < 100; ++i) out.push_back(std::round((start + step * i) * 1000) / 1000);
    return out;
}

void PrintWorkspace::addCalibrationPiece() {
#ifdef MODELER_PRINT_HAS_FASTENERS
    // A new design with the test piece alone on the bed.
    if (w_->modified_ && !w_->confirmDiscard()) return;
    w_->modified_ = false;
    w_->newDocument();
    w_->runCommand(pt("Fit Calibration Piece"), [&] {
        const std::string fid = w_->doc_.addFeature(
            "tolerance_test", {{"start", "0.1 mm"}, {"stop", "0.5 mm"}, {"step", "0.05 mm"}}, "Tolerance test");
        w_->model_.recompute();
        // Printed in place: the pegs stand in their holes, so every part
        // keeps its designed position, centred on the bed, pinned.
        print::PrintLayout layout = print::readLayout(w_->doc_);
        const print::PrinterProfile pr = profiles_.printerOrDefault(layout.printerId);
        const double cx = pr.bedX / 2, cy = (pr.bedShape == print::BedShape::Circular ? pr.bedX : pr.bedY) / 2;
        std::vector<const kernel::Body*> parts;
        for (const auto& b : w_->model_.bodies())
            if (b.id == fid || b.id.rfind(fid + ".", 0) == 0) parts.push_back(&b);
        const kernel::Body* plateBody = nullptr;
        for (const auto* b : parts)
            if (b->id == fid) plateBody = b;
        if (!plateBody) return;
        const auto [plo, phi] = kernel::boundingBox(*plateBody);
        const double px = (plo.x + phi.x) / 2, py = (plo.y + phi.y) / 2;
        for (const auto* b : parts) {
            const auto [lo, hi] = kernel::boundingBox(*b);
            print::BodyPlacement pl;
            pl.bodyId = b->id;
            pl.rest = print::RestMode::AsDesigned;
            pl.x = cx + (lo.x + hi.x) / 2 - px;
            pl.y = cy + (lo.y + hi.y) / 2 - py;
            pl.placed = true;
            pl.pinned = true;
            if (auto* old = layout.find(b->id)) *old = pl;
            else layout.bodies.push_back(pl);
        }
        print::writeLayout(w_->doc_, layout);
    });
    setActive(true);
    w_->statusBar()->showMessage(pt("Print the test piece, then choose Fit Calibration > Which Peg Fit? to tell "
                                    "Niveleer which peg came out freely."),
                                 15000);
#endif
}

void PrintWorkspace::askCalibrationResult() {
    double current = plan().material.fitClearance;
#ifdef MODELER_PRINT_HAS_FASTENERS
    if (auto c = generators::documentFitClearance(w_->doc_)) current = *c;
#endif
    FitCalibrationDialog dlg(calibrationClearances(), current, w_);
    if (dlg.exec() != QDialog::Accepted) return;
    applyFitClearance(dlg.clearance());
}

void PrintWorkspace::applyFitClearance(double clearance) {
#ifdef MODELER_PRINT_HAS_FASTENERS
    w_->runCommand(pt("Set Fit Clearance"), [&] { generators::setDocumentFitClearance(w_->doc_, clearance); });
#endif
    // The material remembers it (a built-in material gets a user copy with
    // the same id, which takes its place).
    print::MaterialProfile m = plan().material;
    m.fitClearance = std::round(clearance * 1000) / 1000;
    const QString file = userProfileDir() + "/materials/" + QString::fromStdString(m.id) + ".json";
    QDir().mkpath(QFileInfo(file).absolutePath());
    try {
        print::saveProfile(std::filesystem::path(file.toStdWString()), m);
    } catch (const std::exception& e) {
        if (w_->interactive_) QMessageBox::warning(w_, pt("Fit Calibration"), QString::fromUtf8(e.what()));
    }
    reloadProfiles();
    QSettings().setValue("print/fitClearance", m.fitClearance);
    w_->statusBar()->showMessage(pt("Fit clearance set to %1 mm per side").arg(m.fitClearance, 0, 'f', 2), 8000);
    designChanged();
}

void PrintWorkspace::applyNewDocumentClearance() {
#ifdef MODELER_PRINT_HAS_FASTENERS
    // A new, empty design starts with the calibrated clearance.
    if (!w_->doc_.features().empty()) return;
    const QVariant v = QSettings().value("print/fitClearance");
    if (!v.isValid()) return;
    if (generators::documentFitClearance(w_->doc_)) return;
    try {
        generators::setDocumentFitClearance(w_->doc_, v.toDouble());
    } catch (const std::exception&) {
    }
#endif
}

}  // namespace modeler::app
