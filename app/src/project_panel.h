// The project panel: the designs of a project folder as thumbnails, and the saved
// versions of the picked design. One click picks, a double click opens; names and
// version comments are edited in place; .mdl files dropped on the panel are added.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/io/project.h"

#include <QWidget>

#include <memory>
#include <optional>

class QLabel;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QStackedWidget;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace modeler::app {

class ProjectPanel final : public QWidget {
    Q_OBJECT
public:
    explicit ProjectPanel(QWidget* parent = nullptr);

    io::Project* project() { return project_ ? &*project_ : nullptr; }
    bool openProject(const QString& dir, QString* error = nullptr);
    bool createProject(const QString& dir, const QString& name, QString* error = nullptr);
    void closeProject();
    // Re-reads the designs (after a save, a rename, ...), keeping the selection.
    void reload();
    // The design open in the window (empty: none of this project) and its version.
    void setCurrent(const QString& designId, int version, bool modified);
    QString selectedDesign() const;
    // Puts the design's name into edit mode, e.g. right after it was made.
    void startRename(const QString& designId);
    // Off in tests: opening and closing projects does not touch the recent list.
    void setRemember(bool on) { remember_ = on; }

    static QString defaultRoot();  // Documents/Niveleer Projects
    QStringList recentProjects() const;
    // Menus for the File menu: new, open, recent.
    void newProjectDialog();
    void openProjectDialog();

signals:
    void openRequested(const QString& designId, int version);  // version 0 = newest
    void newDesignRequested();
    void saveRequested();
    void projectChanged();  // opened, closed or renamed
    void designRenamed(const QString& designId);
    void designRemoved(const QString& designId);

protected:
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    void fillDesigns();
    void fillVersions();
    void fillRecent();
    void updateHeader();
    void remember(const QString& dir);
    QIcon designIcon(const io::DesignInfo& d, bool current) const;
    void designMenu(const QPoint& pos);
    void versionMenu(const QPoint& pos);
    void restoreVersion(const QString& id, int version);
    void duplicate(const QString& id, int version);
    void removeDesign(const QString& id);
    void showInFolder(const QString& path);
    bool fail(const QString& what, const std::exception& e);

    std::optional<io::Project> project_;
    std::vector<io::DesignInfo> designs_;
    QString currentId_;
    int currentVersion_ = 0;
    bool currentModified_ = false;
    bool filling_ = false;
    bool remember_ = true;

    QToolButton* header_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    QListWidget* recent_ = nullptr;
    QListWidget* designList_ = nullptr;
    QTreeWidget* versionList_ = nullptr;
    QLabel* versionsTitle_ = nullptr;
    QPushButton* newDesignButton_ = nullptr;
    QPushButton* saveButton_ = nullptr;
};

}  // namespace modeler::app
