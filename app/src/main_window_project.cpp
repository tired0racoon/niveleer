// Projects in the main window: opening designs and versions from the project
// panel, saving versions, adding the design in the window to the project.
// SPDX-License-Identifier: MIT
#include "main_window.h"
#include "project_panel.h"
#include "viewport.h"

#include <QBuffer>
#include <QFileInfo>
#include <QMessageBox>
#include <QStatusBar>

namespace modeler::app {

namespace {
QString qs(const std::string& s) { return QString::fromUtf8(s.data(), qsizetype(s.size())); }
}  // namespace

QString MainWindow::currentDesignName() const {
    if (designId_.isEmpty() || !projectPanel_ || !projectPanel_->project()) return {};
    try {
        if (auto d = projectPanel_->project()->design(designId_.toStdString())) return qs(d->name);
    } catch (...) {
    }
    return designId_;
}

void MainWindow::openDesign(const QString& designId, int version) {
    io::Project* project = projectPanel_ ? projectPanel_->project() : nullptr;
    if (!project) return;
    const auto d = project->design(designId.toStdString());
    if (!d) return;
    const int number = version ? version : d->latest();
    if (designId == designId_ && number == designVersion_ && !modified_) return;  // already open
    if (!confirmDiscard()) return;
    if (number == 0) {  // a design that was never saved: start it empty
        modified_ = false;  // confirmed above
        newDocument();
        designId_ = designId;
        designVersion_ = 0;
        projectPanel_->setCurrent(designId_, 0, false);
        updateTitle();
        return;
    }
    try {
        loadDocument(project->load(designId.toStdString(), number));
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Open failed"), qs(e.what()));
        return;
    }
    filePath_.clear();
    designId_ = designId;
    designVersion_ = number;
    projectPanel_->setCurrent(designId_, designVersion_, false);
    updateTitle();
    if (number != d->latest())
        statusBar()->showMessage(tr("Opened v%1 of %2: saving makes v%3 from it, the newer versions stay.")
                                     .arg(number)
                                     .arg(d->latest())
                                     .arg(d->latest() + 1),
                                 8000);
    else
        statusBar()->showMessage(tr("Opened %1 v%2").arg(qs(d->name)).arg(number), 3000);
}

void MainWindow::newProjectDesign() {
    io::Project* project = projectPanel_ ? projectPanel_->project() : nullptr;
    if (!project || !confirmDiscard()) return;
    std::string id;
    try {
        id = project->addDesign(tr("Part").toStdString());
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("New Design"), qs(e.what()));
        return;
    }
    modified_ = false;  // confirmed above
    newDocument();
    designId_ = QString::fromStdString(id);
    designVersion_ = 0;
    projectPanel_->reload();
    projectPanel_->setCurrent(designId_, 0, false);
    updateTitle();
    if (interactive_) projectPanel_->startRename(designId_);
}

bool MainWindow::saveProjectVersion() {
    io::Project* project = projectPanel_ ? projectPanel_->project() : nullptr;
    if (!project || designId_.isEmpty()) return false;
    std::string png;
    const QImage thumb = viewport_->snapshot(320, 240);
    if (!thumb.isNull()) {
        QByteArray bytes;
        QBuffer buf(&bytes);
        buf.open(QIODevice::WriteOnly);
        thumb.save(&buf, "PNG");
        png.assign(bytes.constData(), std::size_t(bytes.size()));
    }
    try {
        designVersion_ = project->saveVersion(designId_.toStdString(), documentToSave(), png);
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Save failed"), qs(e.what()));
        return false;
    }
    setModified(false);
    projectPanel_->reload();
    projectPanel_->setCurrent(designId_, designVersion_, false);
    updateTitle();
    statusBar()->showMessage(tr("Saved %1 v%2").arg(currentDesignName()).arg(designVersion_), 4000);
    return true;
}

bool MainWindow::addToProject() {
    io::Project* project = projectPanel_ ? projectPanel_->project() : nullptr;
    if (!project) return false;
    const QString base = filePath_.isEmpty() ? tr("Part") : QFileInfo(filePath_).completeBaseName();
    try {
        designId_ = QString::fromStdString(project->addDesign(base.toStdString()));
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Save failed"), qs(e.what()));
        return false;
    }
    filePath_.clear();
    designVersion_ = 0;
    if (!saveProjectVersion()) return false;
    if (interactive_ && base == tr("Part")) projectPanel_->startRename(designId_);
    return true;
}

}  // namespace modeler::app
