// Publishing from the window: the publication panel in the right dock
// (File > Publish..., the Model and Print tabs), the "where is this part
// from?" question after an import, and the self-test of both.
// SPDX-License-Identifier: MIT
#include "main_window.h"
#include "publish_panel.h"
#include "publish_text.h"
#include "smoke_kit.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QMimeData>
#include <QSettings>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextStream>
#include <QThread>
#include <QUrl>
#include <QClipboard>

#if defined(_WIN32)
#  include <windows.h>
#  include <shellapi.h>
// Some library headers include windows.h with the clipboard part of winuser.h
// switched off, so the three calls the self-test needs are declared here.
extern "C" {
__declspec(dllimport) BOOL WINAPI OpenClipboard(HWND);
__declspec(dllimport) HANDLE WINAPI GetClipboardData(UINT);
__declspec(dllimport) BOOL WINAPI CloseClipboard(void);
}
#  ifndef CF_HDROP
#    define CF_HDROP 15
#  endif
#endif

namespace modeler::app {

void MainWindow::initPublish() {
    publish_ = new PublishPanel(this);
    publishDock_ = new QDockWidget(tr("Publish"), this);
    publishDock_->setObjectName("publishDock");
    publishDock_->setWidget(publish_);
    publishDock_->setMinimumWidth(420);
    addDockWidget(Qt::RightDockWidgetArea, publishDock_);
    tabifyDockWidget(panelDock_, publishDock_);
    publishDock_->hide();
    connect(publishDock_, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (visible) publish_->activate();
        else publish_->flush();
    });
    QAction* act = actions_["publish"];
    addToolbarGroup("Model", tr("Share"), {act});
    addToolbarGroup("Print", tr("Share"), {act});
}

void MainWindow::showPublishPanel() {
    if (!publishDock_) return;
    if (sketchActive()) finishSketch();
    endCommand();
    publishDock_->show();
    publishDock_->raise();
    publish_->activate();
}

void MainWindow::publishRefreshed() {
    if (publish_) publish_->documentChanged();
}

void MainWindow::askProvenance(const QString& path, const std::vector<std::string>& featureIds,
                               const std::vector<std::string>& names) {
    // Never in the self-test or scripted runs, and not when the user said so.
    if (!interactive_ || featureIds.empty() || !QSettings().value("publish/askSource", true).toBool()) return;
    publish::ProvenanceEntry e;
    e.featureId = featureIds.front();
    e.title = names.size() == 1 && !names.front().empty() ? names.front() : QFileInfo(path).completeBaseName().toStdString();
    e.source = "own";
    ProvenanceDialog dlg(e, true, this);
    const bool saved = dlg.exec() == QDialog::Accepted;
    if (dlg.dontAskAgain()) QSettings().setValue("publish/askSource", false);
    if (!saved) return;
    const publish::ProvenanceEntry filled = dlg.entry();
    auto entries = publish::readProvenance(doc_);
    // The bodies of one file share its source: one entry per import feature.
    for (std::size_t i = 0; i < featureIds.size(); ++i) {
        publish::ProvenanceEntry x = filled;
        x.featureId = featureIds[i];
        if (featureIds.size() > 1 && i < names.size() && !names[i].empty()) x.title = names[i];
        entries.push_back(x);
    }
    runCommand(tr("Part source"), [&] { publish::writeProvenance(doc_, entries); });
}

void MainWindow::smokePublish(SmokeKit& kit) {
    QTextStream& out = *kit.out;
    kit.step("publish: fill a listing, render pictures, check, build a package and open the upload helper", [&] {
        modified_ = false;
        newDocument();
        runCommand("Box", [&] {
            doc_.setParameter({"width", "60 mm", core::ValueKind::Length, ""});
            doc_.addFeature("box", {{"width", "width"}, {"depth", "40"}, {"height", "15"}});
        });
        showPublishPanel();
        kit.pump();
        if (!publishDock_->isVisible()) throw std::runtime_error("the publication panel did not open");
        PublishPanel& p = *publish_;
        p.setTarget("printables");
        p.setFieldText("title", "Smoke Test Bracket");
        p.setFieldText("summary", "A bracket made by the self-test.");
        p.setFieldText("tags", "bracket, test");
        p.setFieldText("author", "Niveleer self-test");
        p.setFieldText("license", "CC-BY-SA-4.0");
        p.addVariant("Wide", "width", "90 mm");
        p.draftDescription();
        p.flush();
        const auto stored = publish::readListing(doc_);
        if (stored.title != "Smoke Test Bracket" || stored.license != "CC-BY-SA-4.0" || stored.variants.size() != 1)
            throw std::runtime_error("the listing was not stored in the document");
        if (stored.description.find("60 x 40 x 15 mm") == std::string::npos)
            throw std::runtime_error("the drafted description lacks the size: " + stored.description.substr(0, 120));
        if (undo_.undoLabel() != pub("Edit listing").toStdString()) throw std::runtime_error("the listing edit is not an undo step");
        kit.shotWidget(publishDock_, "publish-listing");

        // A part with unknown terms: the check warns about it.
        {
            publish::ProvenanceEntry e;
            e.title = "Bought motor model";
            e.source = "vendor";
            ProvenanceDialog dlg(e, true, this);
            dlg.setSource("catalog-remix");
            dlg.setLicense("CC-BY-NC-4.0");
            dlg.setUrl("https://example.org/model");
            dlg.setAuthor("Someone");
            dlg.setUsage("reference");
            dlg.show();
            kit.pump();
            kit.shotWidget(&dlg, "publish-provenance");
            const auto filled = dlg.entry();
            if (filled.source != "catalog-remix" || filled.license != "CC-BY-NC-4.0" || filled.usage != "reference")
                throw std::runtime_error("the provenance dialog did not fill the entry");
            runCommand("Part source", [&] { publish::writeProvenance(doc_, {filled}); });
        }
        p.showTab("sources");
        kit.pump();
        kit.shotWidget(publishDock_, "publish-sources");

        // Pictures: a fast render set, then a photo of the print.
        const QString work = QDir(QDir::tempPath()).filePath("niveleer-smoke-publish");
        QDir(work).removeRecursively();
        QDir().mkpath(work);
        if (!plugins_.renderers().empty()) {
            PublishPanel::RenderOptions o;
            o.scene = "workbench";
            o.size = QSize(200, 150);
            o.passes = 4;
            o.turntable = true;  // the video (and the GIF where the renderer makes one)
            o.turntableFrames = 4;
            o.turntableSamples = 1;
            o.turntableSize = QSize(160, 120);
            QElapsedTimer t;
            t.start();
            if (!p.makeRenders(o)) throw std::runtime_error("the renders failed");
            out << "     publish renders: " << p.imageCount() << " pictures, " << p.mediaCount() << " animations in "
                << t.elapsed() << " ms\n";
            if (p.imageCount("cover") != 1 || p.imageCount("view") < 4) throw std::runtime_error("the renders did not add a cover and views");
        }
        const QString photo = QDir(work).filePath("print-photo.png");
        {
            QImage img(1600, 1200, QImage::Format_RGB32);
            img.fill(QColor(120, 140, 160));
            img.save(photo);
        }
        p.addPhotos({photo});
        if (p.imageCount("photo") != 1) throw std::runtime_error("the photo was not added");
        p.setCover(p.imageCount() - 1);  // the photo goes first and stays a photo
        if (p.imageCount("cover") != 0 || p.imageCount("photo") != 1) throw std::runtime_error("the photo did not become the cover");
        p.flush();
        p.showTab("pictures");
        kit.pump();
        kit.shotWidget(publishDock_, "publish-pictures");

        // The check: the share-alike listing licence over a non-commercial part is refused.
        const auto report = p.check();
        bool licenceIssue = false;
        for (const auto& i : report.issues) licenceIssue |= i.code.rfind("provenance.", 0) == 0 || i.code.rfind("license.", 0) == 0;
        if (!licenceIssue) throw std::runtime_error("the check did not look at the imported part");
        out << "     publish check: " << report.issues.size() << " findings, ok " << report.ok() << "\n";

        // Every finding the library can report has its own wording in the interface.
        for (const auto& [code, meaning] : publish::issueCodes()) {
            publish::Issue probe{publish::Severity::Warning, code, "UNTRANSLATED", "title", {"a", "b", "c", "d", "e", "f"}};
            if (publishIssueHeadline(probe) == "UNTRANSLATED" || publishIssueText(probe) == "UNTRANSLATED")
                throw std::runtime_error("no interface wording for the finding " + code);
        }

        // Build in the background into a temp folder: first stopped at once, then whole.
        const QString pkg = QDir(work).filePath("printables");
        p.showTab("check");
        QElapsedTimer t;
        t.start();
        p.startBuild(QDir(work).filePath("stopped"), false);
        p.stopBuild();
        while (p.building() && t.elapsed() < 60000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
            QThread::msleep(10);
        }
        if (p.lastResult()) throw std::runtime_error("a stopped build left a result");
        p.startBuild(pkg, true);
        t.start();
        while (p.building() && t.elapsed() < 180000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
            QThread::msleep(20);
        }
        if (p.building()) throw std::runtime_error("the package build did not finish in time");
        const auto& r = p.lastResult();
        if (!r || !r->ok()) throw std::runtime_error("the package build failed: " + (r ? r->error : std::string("no result")));
        for (const char* f : {"listing.md", "listing.json", "README.md", "LICENSE.txt", "bom.md", "report.json"})
            if (!QFileInfo::exists(QDir(pkg).filePath(f))) throw std::runtime_error(std::string("the package has no ") + f);
        int models = 0, pictures = 0;
        for (const auto& f : r->files) {
            if (f.kind == "model") ++models;
            if (f.kind == "image") ++pictures;
        }
        if (models < 2 || pictures < 2) throw std::runtime_error("the package lacks model files or pictures");
        if (r->zipPath.empty() || !QFileInfo::exists(QString::fromStdWString(r->zipPath.wstring())))
            throw std::runtime_error("the ZIP was not written");
        out << "     publish package: " << r->files.size() << " files in " << t.elapsed() << " ms\n";
        kit.pump();
        kit.shotWidget(publishDock_, "publish-check");

        UploadHelper* h = p.createUploadHelper();
        if (!h) throw std::runtime_error("no upload helper after the build");
        h->show();
        kit.pump();
        if (h->fieldCount() < 4 || h->fileCount() < models + pictures)
            throw std::runtime_error("the upload helper lacks fields or files");
        {
            // Dragging several rows out gives the browser file addresses: text/uri-list,
            // which Qt turns into CF_HDROP on Windows. The clipboard uses the same
            // conversion, so it shows what a browser's drop target receives.
            QModelIndexList rows;
            for (int k = 0; k < h->files()->count(); ++k) rows << h->files()->model()->index(k, 0);
            QMimeData* md = h->files()->model()->mimeData(rows);
            if (!md || !md->hasUrls() || md->urls().size() != h->files()->count())
                throw std::runtime_error("the files cannot be dragged out as file addresses");
            for (const QUrl& u : md->urls())
                if (!u.isLocalFile() || !QFileInfo::exists(u.toLocalFile()))
                    throw std::runtime_error("a dragged file address does not exist: " + u.toString().toStdString());
            if (!h->files()->model()->mimeTypes().contains("text/uri-list")) throw std::runtime_error("no text/uri-list");
            int media = 0;
            for (const auto& f : r->files) media += f.kind == "media";
            out << "     upload helper: " << h->fieldCount() << " fields, " << md->urls().size() << " files to drag ("
                << media << " animations)";
#if defined(_WIN32)
            const QString before = QApplication::clipboard()->text();
            QApplication::clipboard()->setMimeData(md);  // takes it
            md = nullptr;
            kit.pump();
            UINT dropped = 0;
            if (OpenClipboard(nullptr)) {
                if (HANDLE hd = GetClipboardData(CF_HDROP)) dropped = DragQueryFileW(static_cast<HDROP>(hd), 0xFFFFFFFF, nullptr, 0);
                CloseClipboard();
            }
            QApplication::clipboard()->setText(before);
            out << ", CF_HDROP with " << dropped << " files";
            if (dropped != UINT(h->files()->count())) throw std::runtime_error("Windows does not see the files as a file drop (CF_HDROP)");
#endif
            out << "\n";
            delete md;
        }
        kit.shotWidget(h, "publish-upload-helper");
        delete h;

        // Undo takes the part source back; the panel follows.
        undo_.undo();
        refresh();
        modified_ = false;
        publishDock_->hide();
        newDocument();
    });
}

}  // namespace modeler::app
