// U2 print workspace: the hooks of the main window (see print_workspace.h)
// and its self-test steps.
// SPDX-License-Identifier: MIT
#include "main_window.h"

#include "calibration_dialog.h"
#include "print_workspace.h"
#include "printer_dialog.h"
#include "slicer_launch.h"
#include "smoke_kit.h"
#include "theme.h"
#include "viewport.h"

#include "modeler/mesh/color.h"
#if __has_include("modeler/generators/fasteners.h")
#  include "modeler/generators/fasteners.h"
#  define MODELER_PRINT_SMOKE_FASTENERS 1
#endif

#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QSettings>
#include <QStackedWidget>
#include <QTabWidget>

#include <cmath>
#include <stdexcept>

namespace modeler::app {

void MainWindow::initPrintWorkspace() { print_ = new PrintWorkspace(this); }

void MainWindow::updatePrintPlan() {
    if (print_) print_->designChanged();
}

void MainWindow::smokePrint(SmokeKit& kit) { print_->smoke(kit); }

namespace {

void require(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
}

}  // namespace

void PrintWorkspace::smoke(SmokeKit& kit) {
    MainWindow& w = *w_;
    QTextStream& out = *kit.out;
    std::string boxA, boxB;
    const QString tmp = QDir::tempPath() + "/niveleer-smoke-print-" + QString::number(QCoreApplication::applicationPid());
    QDir().mkpath(tmp);
    std::vector<QString> userFiles;  // profiles written by the test, removed at the end

    auto planOf = [&](const std::string& id) -> const print::PlannedBody& {
        const auto* b = plan().find(id);
        require(b != nullptr, "no plan for " + id);
        return *b;
    };
    auto layoutOf = [&](const std::string& id) -> print::BodyPlacement {
        const auto stored = print::readLayout(w.doc_);
        if (const auto* pl = stored.find(id)) return *pl;
        const auto* pl = plan().layout.find(id);
        require(pl != nullptr, "no layout entry for " + id);
        return *pl;
    };
    auto height = [](const print::PlannedBody& b) {
        const auto box = print::meshBounds(b.mesh);
        return box.max.z - box.min.z;
    };
    auto footprintCentre = [&](const print::PlannedBody& b) {
        double minX = 1e300, maxX = -1e300, minY = 1e300, maxY = -1e300;
        for (const auto& q : b.footprint) {
            minX = std::min(minX, q.x), maxX = std::max(maxX, q.x);
            minY = std::min(minY, q.y), maxY = std::max(maxY, q.y);
        }
        const double off = sideBySide_ ? b.plate * platePitch() : 0;
        return gp_Pnt((minX + maxX) / 2 + off, (minY + maxY) / 2, height(b) / 2);
    };

    kit.step("print: the Print tab and the print view show a bed and two parts apart", [&] {
        w.modified_ = false;
        w.newDocument();
        w.runCommand("Box", [&] { boxA = w.doc_.addFeature("box", {{"width", "40"}, {"depth", "20"}, {"height", "10"}}); });
        w.runCommand("Box", [&] { boxB = w.doc_.addFeature("box", {{"width", "20"}, {"depth", "20"}, {"height", "30"}}); });
        // The Print tab of the toolbar.
        for (int i = 0; i < w.ribbon_->count(); ++i)
            if (w.ribbon_->widget(i)->property("tabId").toString() == "Print") w.ribbon_->setCurrentIndex(i);
        for (const char* key : {"print:view", "print:lay-flat", "print:auto-orient", "print:arrange", "print:plates",
                                "print:export-3mf", "print:export-zip", "print:open-slicer", "print:profiles"}) {
            require(w.actions_.count(key) && w.actions_[key]->property("englishText").isValid(),
                    std::string("missing action ") + key);
        }
        w.actions_["print:view"]->trigger();
        require(active_ && w.viewport_->printView(), "the print view did not start");
        require(w.viewport_->overlaySize("print-beds") > 0, "no bed is drawn");
        require(w.dockStack_->currentWidget() == panel_, "the print panel is not shown");
        const auto& a = planOf(boxA);
        const auto& b = planOf(boxB);
        require(a.placed && b.placed && a.plate == b.plate, "the parts are not on one plate");
        const double gap = print::convexDistance(a.footprint, b.footprint);
        out << "     gap between the parts: " << gap << " mm\n";
        require(gap >= plan().layout.spacing - 1e-3, "the parts overlap or are too close");
        require(std::abs(print::meshBounds(a.mesh).min.z) < 1e-3, "a part does not rest on the bed");
        kit.pump();
        for (const auto* p : {&a, &b}) {
            const QPointF s = w.viewport_->worldToScreen(footprintCentre(*p));
            const std::string under = w.viewport_->bodyAt(s.toPoint());
            require(under == p->id, "the view does not show " + p->id + " at its print place (found '" + under + "')");
        }
        kit.shot("print-view");
    });

    kit.step("print: lay a box on a side face by clicking it", [&] {
        w.actions_["print:lay-flat"]->trigger();
        require(layFlat_, "lay flat mode did not start");
        const auto& a = planOf(boxA);
        // A side face of box A that the camera sees.
        std::string face;
        QPointF at;
        kernel::Body copy;
        for (const auto& c : planBodies())
            if (c.id == boxA) copy = c;
        const gp_Trsf t = viewTransform(a);
        const gp_Dir view = w.viewport_->viewDirection();
        for (const auto& f : print::planarFaces(copy)) {
            gp_Vec n(f.normal.x, f.normal.y, f.normal.z);
            n.Transform(t);
            if (std::abs(n.Z()) > 0.1 || n.Dot(gp_Vec(view)) > -0.2) continue;
            GProp_GProps props;
            BRepGProp::SurfaceProperties(kernel::findByName(copy, f.name), props);
            const QPointF s = w.viewport_->worldToScreen(props.CentreOfMass().Transformed(t));
            PickedItem item;
            if (!w.viewport_->itemAt(s, item) || item.bodyId != boxA || item.name != f.name) continue;
            face = f.name;
            at = s;
            break;
        }
        require(!face.empty(), "no side face of the box is in sight");
        const double before = height(a);
        kit.click(at, Qt::NoModifier);
        kit.pump();
        const auto pl = layoutOf(boxA);
        require(pl.rest == print::RestMode::Face && pl.restFace == print::makeFaceRef(boxA, face),
                "the click did not lay the box on " + face);
        const double after = height(planOf(boxA));
        out << "     laid on " << QString::fromStdString(face) << ": height " << before << " -> " << after << " mm\n";
        require(std::abs(after - 20) < 1e-3 || std::abs(after - 40) < 1e-3, "the box does not lie on its side");
        require(w.undo_.canUndo(), "laying flat is not an undo step");
        kit.shot("print-lay-flat");
        w.actions_["print:lay-flat"]->trigger();
        require(!layFlat_, "lay flat mode did not end");
    });

    kit.step("print: auto orient, undo and redo", [&] {
        w.viewport_->clearSelection();
        w.actions_["print:auto-orient"]->trigger();
        for (const auto& id : {boxA, boxB})
            require(layoutOf(id).rest == print::RestMode::AutoOverhang, "auto orient did not apply to " + id);
        require(std::abs(height(planOf(boxA)) - 10) < 1e-3, "box A should lie on its largest face");
        w.actions_["undo"]->trigger();
        require(layoutOf(boxA).rest == print::RestMode::Face, "undo did not bring the picked face back");
        w.actions_["redo"]->trigger();
        require(layoutOf(boxA).rest == print::RestMode::AutoOverhang, "redo did not orient again");
    });

    kit.step("print: drag a part on the bed, turn it, exclude it", [&] {
        const auto& b = planOf(boxB);
        const double x0 = layoutOf(boxB).x;
        // Grab the part, move the mouse by what 25 mm along X are on the bed plane.
        const gp_Pnt c = footprintCentre(b);
        const gp_Pnt c0(c.X(), c.Y(), 0);
        const QPointF from = w.viewport_->worldToScreen(c);
        const QPointF to = from + (w.viewport_->worldToScreen(c0.Translated(gp_Vec(25, 0, 0))) - w.viewport_->worldToScreen(c0));
        kit.drag(Qt::LeftButton, from, to, Qt::NoModifier);
        kit.pump();
        const auto moved = layoutOf(boxB);
        out << "     dragged from x " << x0 << " to " << moved.x << " mm\n";
        require(moved.pinned && std::abs(moved.x - x0 - 25) < 6, "dragging did not move and pin the part");
        w.viewport_->setSelection({PickedItem{boxB, {}, {}}});
        kit.pump();
        require(selectedBodies().size() == 1, "the part is not selected");
        require(w.viewport_->handleCount() == 1, "no ring handle to turn the part");
        kit.shot("print-ring-handle");
        {
            // Pull the ring arrow a quarter turn around the part.
            QPointF grab, dir;
            require(w.viewport_->handleScreenAxis("print:rotate", grab, dir), "the ring handle has no place on screen");
            const auto& pb = planOf(boxB);
            const gp_Pnt mid = footprintCentre(pb);
            double minX = 1e300, maxX = -1e300, minY = 1e300, maxY = -1e300;
            for (const auto& q : pb.footprint) {
                minX = std::min(minX, q.x), maxX = std::max(maxX, q.x);
                minY = std::min(minY, q.y), maxY = std::max(maxY, q.y);
            }
            const double ringR = std::hypot(maxX - minX, maxY - minY) / 2 + 6;
            const double r0 = layoutOf(boxB).rotationZ;
            const QPointF quarter = w.viewport_->worldToScreen(gp_Pnt(mid.X() - ringR * 0.1, mid.Y() + ringR, 0.5));
            kit.drag(Qt::LeftButton, grab, quarter, Qt::NoModifier);
            kit.pump();
            const double turned = std::fmod(layoutOf(boxB).rotationZ - r0 + 360, 360);
            out << "     ring handle turned the part by " << turned << " degrees\n";
            require(turned > 45 && turned < 135, "pulling the ring arrow did not turn the part");
            w.viewport_->setSelection({PickedItem{boxB, {}, {}}});
            kit.pump();
        }
        const double r0 = layoutOf(boxB).rotationZ;
        w.actions_["print:rotate-left"]->trigger();
        require(std::abs(std::fmod(layoutOf(boxB).rotationZ - r0 + 360, 360) - 90) < 1e-6, "turn left did not turn by 90");
        w.viewport_->setSelection({PickedItem{boxB, {}, {}}});
        kit.pump();
        require(!w.actions_["print:exclude"]->isChecked(), "the part shows as excluded");
        w.actions_["print:exclude"]->trigger();  // checks it: exclude the selection
        require(planOf(boxB).excluded, "exclude did not work");
        require(plan().onPlate(0).size() == 1, "an excluded part is still on the plate");
        setExcluded({boxB}, false);
        require(!planOf(boxB).excluded && planOf(boxB).placed, "the part did not come back");
    });

    std::string smallId;
    kit.step("print: a small bed profile spreads the parts over two plates", [&] {
        ProfilesDialog dlg(userProfileDir(), plan().printer.id, plan().material.id, plan().process.id, &w);
        dlg.show();
        require(dlg.selectProfile(ProfilesDialog::Printers, "generic-180"), "no built-in printer generic-180");
        smallId = dlg.duplicateCurrent(ProfilesDialog::Printers);
        require(!smallId.empty(), "duplicating a printer failed");
        userFiles.push_back(userProfileDir() + "/printers/" + QString::fromStdString(smallId) + ".json");
        require(dlg.setName(ProfilesDialog::Printers, "Smoke 50 mm"), "the copy is not editable");
        require(dlg.setField(ProfilesDialog::Printers, "bedX", 50) && dlg.setField(ProfilesDialog::Printers, "bedY", 50),
                "the bed size could not be set");
        require(QFile::exists(userFiles.back()), "the profile was not saved");
        dlg.useCurrent(ProfilesDialog::Printers);
        kit.shotWidget(&dlg, "print-profiles-dialog");
        dlg.close();
        reloadProfiles();
        require(profiles_.printer(smallId) && std::abs(profiles_.printer(smallId)->bedX - 50) < 1e-9,
                "the edited profile did not load");
        setProfiles(dlg.printerId(), plan().material.id, plan().process.id);
        arrange(true);
        const auto& p = plan();
        out << "     plates: " << p.plateCount << "\n";
        require(p.printer.id == smallId, "the printer was not chosen");
        require(print::readLayout(w.doc_).printerId == smallId, "the printer is not stored in the layout");
        require(p.plateCount >= 2 && p.notPlaced.empty(), "the parts were not spread over two plates");
        require(overlapping().empty(), "parts overlap after arranging");
        setSideBySide(true);
        setCurrentPlate(1);
        kit.shot("print-two-plates");
        kit.shotWidget(panel_, "print-panel");
        // The same in the dark theme.
        const theme::Mode mode = theme::storedMode();
        theme::setMode(theme::Mode::Dark);
        kit.pump();
        kit.shot("print-two-plates-dark");
        theme::setMode(mode);
        kit.pump();
        setSideBySide(false);
        require(w.viewport_->overlaySize("print-beds") > 0, "no bed in the one-plate view");
        setSideBySide(true);
    });

    kit.step("print: the filament estimate follows the changes", [&] {
        const double before = plan().total.mass;
        require(before > 0, "no estimate");
        require(totals_[0]->text().contains(formatEstimate(plan().total, true).toHtmlEscaped().left(4)),
                "the panel does not show the estimate");
        std::string other;
        for (const auto& m : profiles_.materials)
            if (std::abs(m.density - plan().material.density) > 0.05) other = m.id;
        require(!other.empty(), "no second material");
        setProfiles(plan().printer.id, other, plan().process.id);
        const double after = plan().total.mass;
        out << "     mass " << before << " g -> " << after << " g (" << QString::fromStdString(other) << ")\n";
        require(std::abs(after - before) > 1e-6, "the estimate did not change with the material");
        double sum = 0;
        for (const auto& e : plan().plateEstimates) sum += e.mass;
        require(std::abs(sum - after) < 1e-6, "plate estimates do not add up to the total");
    });

    kit.step("print: export 3MF and a ZIP of STL files", [&] {
        // A face colour travels to the 3MF.
        w.runCommand("Colour", [&] { mesh::setFaceColor(w.doc_, boxA, boxA + ":zmax", mesh::Rgba{220, 40, 40, 255}); });
        const QString all = tmp + "/all.3mf";
        std::vector<QString> files;
        require(exportThreeMf(all, {-1, false}, &files).isEmpty(), "3MF export failed");
        const auto read = print::readThreeMf(std::filesystem::path(all.toStdWString()));
        require(read.objects.size() == 2 && read.items.size() == 2, "the 3MF does not hold both parts");
        bool colored = false;
        for (const auto& o : read.objects) colored = colored || !o.triangleColors.empty();
        require(colored, "the face colour is missing in the 3MF");
        require(!read.metadataPrusa.empty() || !read.metadataOrca.empty(), "no slicer metadata");
        const QString one = tmp + "/plate.3mf";
        require(exportThreeMf(one, {plate_, false}).isEmpty(), "plate export failed");
        require(print::readThreeMf(std::filesystem::path(one.toStdWString())).objects.size() == 1,
                "the plate file should hold one part");
        files.clear();
        require(exportThreeMf(tmp + "/split.3mf", {-1, true}, &files).isEmpty() && files.size() == 2,
                "one file per plate failed");
        const QString zip = tmp + "/parts.zip";
        require(exportStlZip(zip, {-1, false}).isEmpty(), "ZIP export failed");
        int stl = 0;
        for (const auto& [name, data] : print::readZipEntries(std::filesystem::path(zip.toStdWString())))
            if (QString::fromStdString(name).endsWith(".stl")) ++stl;
        require(stl == 2, "the ZIP does not hold two STL files");
        out << "     3MF objects: " << read.objects.size() << ", STL files: " << stl << "\n";
    });

    kit.step("print: open the plate in a slicer (a stand-in program)", [&] {
        const QString fake = tmp + "/FakeSlicer.exe";
        {
            QFile f(fake);
            require(f.open(QIODevice::WriteOnly), "cannot write the stand-in slicer");
        }
        print::SlicerInfo s;
        s.id = "prusaslicer";
        s.name = "Fake Slicer";
        s.executable = std::filesystem::path(fake.toStdWString());
        QString program;
        QStringList args;
        slicers::setDetectionForTests(std::vector<print::SlicerInfo>{s});
        slicers::setLauncherForTests([&](const QString& p, const QStringList& a) {
            program = p;
            args = a;
            return true;
        });
        const QString file = openInSlicer();
        slicers::setLauncherForTests({});
        require(!file.isEmpty() && QFile::exists(file), "no plate file was written");
        require(QDir::cleanPath(program) == QDir::cleanPath(fake) || program.contains("FakeSlicer"), "the slicer was not started");
        require(args.join(' ').contains(QFileInfo(file).fileName()), "the slicer did not get the plate file");
        require(!print::readThreeMf(std::filesystem::path(file.toStdWString())).objects.empty(), "the plate file is empty");
        require(w.actions_["print:open-slicer"]->text().contains("Fake Slicer"), "the last slicer is not the default button");
        QFile::remove(file);
        // Nothing found: no crash, no file, no program started.
        slicers::setDetectionForTests(std::vector<print::SlicerInfo>{});
        QSettings().remove("print/lastSlicer");
        require(openInSlicer().isEmpty(), "a slicer was opened although none exists");
        slicers::setDetectionForTests(std::nullopt);
        QSettings().remove("print/lastSlicerName");
        updateActions();
    });

#ifdef MODELER_PRINT_SMOKE_FASTENERS
    kit.step("print: fit calibration sets the clearance", [&] {
        w.modified_ = false;
        w.actions_["print:calibrate"]->trigger();
        bool hasTest = false;
        for (const auto& f : w.doc_.features()) hasTest = hasTest || f.type == "tolerance_test";
        require(hasTest, "no test piece was added");
        require(active_, "the test piece is not shown on the bed");
        const auto& p = plan();
        std::size_t onBed = 0;
        for (const auto& b : p.bodies) onBed += b.placed ? 1 : 0;
        require(onBed >= 10 && p.notPlaced.empty(), "the test piece is not on the bed");
        require(overlapping().empty(), "the pegs in their holes count as overlaps");
        kit.shot("print-calibration-piece");
        FitCalibrationDialog dlg(calibrationClearances(), 0.2, &w);
        require(dlg.stationCount() == 9, "the dialog should list nine stations");
        require(dlg.select(0.25), "station 0.25 mm not found");
        dlg.show();
        kit.shotWidget(&dlg, "print-calibration-dialog");
        dlg.close();
        const std::string material = plan().material.id;
        applyFitClearance(dlg.clearance());
        userFiles.push_back(userProfileDir() + "/materials/" + QString::fromStdString(material) + ".json");
        const auto c = generators::documentFitClearance(w.doc_);
        require(c && std::abs(*c - 0.25) < 1e-9, "fit_clearance was not set");
        require(profiles_.material(material) && std::abs(profiles_.material(material)->fitClearance - 0.25) < 1e-9,
                "the material does not remember the clearance");
        w.modified_ = false;
        w.newDocument();
        const auto fresh = generators::documentFitClearance(w.doc_);
        require(fresh && std::abs(*fresh - 0.25) < 1e-9, "a new design does not start with the calibrated clearance");
    });
#endif

    kit.step("print: back to the design", [&] {
        setActive(false);
        require(!w.viewport_->printView() && w.viewport_->overlaySize("print-beds") == 0, "the print view did not end");
        require(w.dockStack_->currentWidget() != panel_, "the print panel is still shown");
        // Leave no trace for the steps after this one.
        QSettings().remove("print/fitClearance");
        for (const auto& f : userFiles) QFile::remove(f);
        reloadProfiles();
        QDir(tmp).removeRecursively();
        for (int i = 0; i < w.ribbon_->count(); ++i)
            if (w.ribbon_->widget(i)->property("tabId").toString() == "Model") w.ribbon_->setCurrentIndex(i);
        w.modified_ = false;
        w.newDocument();
    });
}

}  // namespace modeler::app
