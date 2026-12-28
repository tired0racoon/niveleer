// SPDX-License-Identifier: MIT
#include "project_panel.h"
#include "theme.h"

#include "icons.h"
#include "panel_figures.h"
#include "panel_kit.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <fstream>
#include <sstream>

namespace modeler::app {

namespace {

constexpr int kIdRole = Qt::UserRole + 1;
constexpr int kVersionRole = Qt::UserRole + 2;
const QSize kThumb(112, 84);

QString qs(const std::string& s) { return QString::fromUtf8(s.data(), qsizetype(s.size())); }
std::string su(const QString& s) { return s.toUtf8().toStdString(); }
std::filesystem::path pathOf(const QString& s) { return std::filesystem::path(s.toStdWString()); }
QString qpath(const std::filesystem::path& p) { return QString::fromStdWString(p.wstring()); }

QString when(std::int64_t secs) {
    if (secs <= 0) return {};
    const QDateTime t = QDateTime::fromSecsSinceEpoch(secs);
    const QDate today = QDate::currentDate();
    const QString time = QLocale().toString(t.time(), QLocale::ShortFormat);
    if (t.date() == today) return ProjectPanel::tr("today %1").arg(time);
    if (t.date() == today.addDays(-1)) return ProjectPanel::tr("yesterday %1").arg(time);
    return QLocale().toString(t, QLocale::ShortFormat);
}

std::string readBytes(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool isDesignFile(const QString& path) {
    return path.endsWith(".mdl", Qt::CaseInsensitive) || path.endsWith(".json", Qt::CaseInsensitive);
}

}  // namespace

ProjectPanel::ProjectPanel(QWidget* parent) : QWidget(parent) {
    setAcceptDrops(true);

    header_ = new QToolButton(this);
    header_->setPopupMode(QToolButton::InstantPopup);
    header_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    header_->setIcon(icons::icon("folder"));
    header_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    theme::style(header_, "QToolButton { font-weight: 600; text-align: left; padding: 3px 6px; }");
    auto* menu = new QMenu(header_);
    connect(menu, &QMenu::aboutToShow, this, [this, menu] {
        menu->clear();
        menu->addAction(icons::icon("new"), tr("New Project..."), this, &ProjectPanel::newProjectDialog);
        menu->addAction(icons::icon("open"), tr("Open Project..."), this, &ProjectPanel::openProjectDialog);
        QMenu* recent = menu->addMenu(tr("Recent Projects"));
        for (const QString& dir : recentProjects())
            recent->addAction(QDir::toNativeSeparators(dir), this, [this, dir] {
                QString err;
                if (!openProject(dir, &err)) QMessageBox::warning(this, tr("Project"), err);
            });
        recent->setEnabled(!recent->isEmpty());
        if (project_) {
            menu->addSeparator();
            menu->addAction(icons::icon("edit"), tr("Rename Project..."), this, [this] {
                bool ok = false;
                const QString name = QInputDialog::getText(this, tr("Rename Project"), tr("Name:"), QLineEdit::Normal,
                                                           qs(project_->name()), &ok);
                if (!ok || name.trimmed().isEmpty()) return;
                try {
                    project_->rename(su(name));
                } catch (const std::exception& e) {
                    fail(tr("Rename failed"), e);
                }
                updateHeader();
                emit projectChanged();
            });
            menu->addAction(icons::icon("folder"), tr("Show in Folder"), this,
                            [this] { showInFolder(qpath(project_->dir())); });
            menu->addAction(tr("Close Project"), this, &ProjectPanel::closeProject);
        }
    });
    header_->setMenu(menu);

    // --- No project: what a project is, and how to get one.
    auto* empty = new QWidget(this);
    {
        // One design above the other: what a project keeps.
        auto* picture = new ui::FigureView(ui::figures::picture("project"), nullptr, empty, QSize(168, 104));
        auto* intro = ui::note(tr("A project keeps several designs together, each with all its saved versions. "
                                  "Saving adds a version; any version opens with a double click."),
                               empty);
        auto* create = new QPushButton(icons::icon("new"), tr("New Project..."), empty);
        ui::makePrimary(create);
        auto* open = new QPushButton(icons::icon("open"), tr("Open Project..."), empty);
        connect(create, &QPushButton::clicked, this, &ProjectPanel::newProjectDialog);
        connect(open, &QPushButton::clicked, this, &ProjectPanel::openProjectDialog);
        recent_ = new QListWidget(empty);
        recent_->setFrameShape(QFrame::NoFrame);
        theme::style(recent_, "QListWidget { background: transparent; } QListWidget::item { padding: 3px; }");
        connect(recent_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
            const QString dir = item->data(kIdRole).toString();
            QTimer::singleShot(0, this, [this, dir] {  // the list is refilled when the project opens
                QString err;
                if (!openProject(dir, &err)) QMessageBox::warning(this, tr("Project"), err);
            });
        });
        auto* lay = new QVBoxLayout(empty);
        lay->setContentsMargins(ui::kGap, ui::kGap, ui::kGap, 0);
        lay->setSpacing(ui::kGap);
        lay->addWidget(picture, 0, Qt::AlignHCenter);
        lay->addWidget(intro);
        auto* buttons = new QWidget(empty);
        auto* flow = ui::wrapping(buttons);
        flow->addWidget(create);
        flow->addWidget(open);
        lay->addWidget(buttons);
        lay->addWidget(ui::sectionTitle(tr("Recent projects"), empty));
        lay->addWidget(recent_, 1);
    }

    // --- An open project: designs above, versions of the picked one below.
    auto* full = new QWidget(this);
    {
        newDesignButton_ = new QPushButton(icons::icon("new"), tr("New Design"), full);
        newDesignButton_->setToolTip(tr("Start an empty design in this project"));
        connect(newDesignButton_, &QPushButton::clicked, this, &ProjectPanel::newDesignRequested);
        saveButton_ = new QPushButton(icons::icon("save"), tr("Save Version"), full);
        connect(saveButton_, &QPushButton::clicked, this, &ProjectPanel::saveRequested);

        designList_ = new QListWidget(full);
        designList_->setViewMode(QListView::IconMode);
        designList_->setIconSize(kThumb);
        designList_->setGridSize(QSize(kThumb.width() + 18, kThumb.height() + 40));
        designList_->setResizeMode(QListView::Adjust);
        designList_->setMovement(QListView::Static);
        designList_->setWordWrap(true);
        designList_->setUniformItemSizes(true);
        ui::makePictureList(designList_);
        designList_->setEditTriggers(QAbstractItemView::EditKeyPressed | QAbstractItemView::SelectedClicked);
        designList_->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(designList_, &QListWidget::currentItemChanged, this, [this] {
            if (!filling_) fillVersions();
        });
        connect(designList_, &QListWidget::itemDoubleClicked, this,
                [this](QListWidgetItem* item) { emit openRequested(item->data(kIdRole).toString(), 0); });
        connect(designList_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
            if (filling_ || !project_) return;
            const QString id = item->data(kIdRole).toString();
            const QString name = item->text().trimmed();
            QTimer::singleShot(0, this, [this, id, name] {  // the item may be rebuilt below
                if (!project_) return;
                try {
                    if (!name.isEmpty()) project_->renameDesign(su(id), su(name));
                } catch (const std::exception& e) {
                    fail(tr("Rename failed"), e);
                }
                reload();
                emit designRenamed(id);
            });
        });
        connect(designList_, &QListWidget::customContextMenuRequested, this, &ProjectPanel::designMenu);

        versionsTitle_ = ui::sectionTitle(QString(), full);
        versionList_ = new QTreeWidget(full);
        versionList_->setColumnCount(3);
        versionList_->setHeaderLabels({tr("Version"), tr("Saved"), tr("Comment")});
        versionList_->setRootIsDecorated(false);
        versionList_->setIconSize(QSize(48, 36));
        versionList_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        versionList_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        versionList_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        versionList_->header()->setSectionResizeMode(2, QHeaderView::Stretch);
        versionList_->setContextMenuPolicy(Qt::CustomContextMenu);
        versionList_->setToolTip(tr("Double-click a version to open it, or its comment to edit it"));
        connect(versionList_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int column) {
            if (column == 2) {
                versionList_->editItem(item, 2);
                return;
            }
            emit openRequested(item->data(0, kIdRole).toString(), item->data(0, kVersionRole).toInt());
        });
        connect(versionList_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
            if (filling_ || column != 2 || !project_) return;
            try {
                project_->setComment(su(item->data(0, kIdRole).toString()), item->data(0, kVersionRole).toInt(),
                                     su(item->text(2)));
            } catch (const std::exception& e) {
                fail(tr("Comment not saved"), e);
            }
        });
        connect(versionList_, &QTreeWidget::customContextMenuRequested, this, &ProjectPanel::versionMenu);

        auto* lower = new QWidget(full);
        auto* lowerLay = new QVBoxLayout(lower);
        lowerLay->setContentsMargins(0, 0, 0, 0);
        lowerLay->setSpacing(2);
        lowerLay->addWidget(versionsTitle_);
        lowerLay->addWidget(versionList_, 1);
        auto* split = new QSplitter(Qt::Vertical, full);
        split->addWidget(designList_);
        split->addWidget(lower);
        split->setStretchFactor(0, 3);
        split->setStretchFactor(1, 2);
        split->setChildrenCollapsible(false);

        auto* lay = new QVBoxLayout(full);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(ui::kGap);
        auto* buttons = new QWidget(full);
        auto* flow = ui::wrapping(buttons);
        flow->addWidget(newDesignButton_);
        flow->addWidget(saveButton_);
        lay->addWidget(buttons);
        lay->addWidget(split, 1);
    }

    stack_ = new QStackedWidget(this);
    stack_->addWidget(empty);
    stack_->addWidget(full);
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(ui::kGap, ui::kGap, ui::kGap, ui::kGap);
    lay->setSpacing(ui::kGap);
    lay->addWidget(header_);
    lay->addWidget(stack_, 1);

    // Reopen the last project.
    const QString last = QSettings().value("projects/last").toString();
    if (!last.isEmpty() && io::Project::isProject(pathOf(last))) openProject(last);
    updateHeader();
    fillRecent();
}

QString ProjectPanel::defaultRoot() {
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/Niveleer Projects";
}

QStringList ProjectPanel::recentProjects() const {
    QStringList out;
    for (const QString& dir : QSettings().value("projects/recent").toStringList())
        if (io::Project::isProject(pathOf(dir))) out << dir;
    return out;
}

void ProjectPanel::remember(const QString& dir) {
    if (!remember_) return;
    QSettings s;
    QStringList recent = s.value("projects/recent").toStringList();
    recent.removeAll(dir);
    recent.prepend(dir);
    while (recent.size() > 8) recent.removeLast();
    s.setValue("projects/recent", recent);
    s.setValue("projects/last", dir);
}

bool ProjectPanel::fail(const QString& what, const std::exception& e) {
    QMessageBox::warning(this, what, qs(e.what()));
    return false;
}

bool ProjectPanel::openProject(const QString& dir, QString* error) {
    try {
        project_.emplace(io::Project::open(pathOf(dir)));
    } catch (const std::exception& e) {
        if (error) *error = qs(e.what());
        return false;
    }
    remember(QDir::cleanPath(dir));
    currentId_.clear();
    reload();
    updateHeader();
    emit projectChanged();
    return true;
}

bool ProjectPanel::createProject(const QString& dir, const QString& name, QString* error) {
    try {
        project_.emplace(io::Project::create(pathOf(dir), su(name)));
    } catch (const std::exception& e) {
        if (error) *error = qs(e.what());
        return false;
    }
    remember(QDir::cleanPath(dir));
    currentId_.clear();
    reload();
    updateHeader();
    emit projectChanged();
    return true;
}

void ProjectPanel::closeProject() {
    project_.reset();
    designs_.clear();
    currentId_.clear();
    if (remember_) QSettings().remove("projects/last");
    updateHeader();
    fillRecent();
    emit projectChanged();
}

void ProjectPanel::newProjectDialog() {
    bool ok = false;
    QString name = QInputDialog::getText(this, tr("New Project"), tr("Project name:"), QLineEdit::Normal,
                                         tr("My Project"), &ok)
                       .trimmed();
    if (!ok || name.isEmpty()) return;
    QString safe = name;
    safe.replace(QRegularExpression(R"([\\/:*?"<>|])"), "-");
    QString dir = defaultRoot() + "/" + safe;
    for (int i = 2; QFileInfo::exists(dir); ++i) dir = defaultRoot() + "/" + safe + " " + QString::number(i);
    QString err;
    if (!createProject(dir, name, &err)) QMessageBox::warning(this, tr("New Project"), err);
}

void ProjectPanel::openProjectDialog() {
    QDir().mkpath(defaultRoot());
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Open Project"), defaultRoot());
    if (dir.isEmpty()) return;
    if (!io::Project::isProject(pathOf(dir))) {
        const auto r = QMessageBox::question(this, tr("Open Project"),
                                             tr("This folder is not a project yet. Make it one?"));
        if (r != QMessageBox::Yes) return;
        QString err;
        if (!createProject(dir, QFileInfo(dir).fileName(), &err)) QMessageBox::warning(this, tr("Open Project"), err);
        return;
    }
    QString err;
    if (!openProject(dir, &err)) QMessageBox::warning(this, tr("Open Project"), err);
}

void ProjectPanel::updateHeader() {
    header_->setText(project_ ? qs(project_->name()) : tr("No project"));
    header_->setToolTip(project_ ? QDir::toNativeSeparators(qpath(project_->dir())) : tr("Open or start a project"));
    stack_->setCurrentIndex(project_ ? 1 : 0);
}

void ProjectPanel::fillRecent() {
    recent_->clear();
    for (const QString& dir : recentProjects()) {
        QString name = QFileInfo(dir).fileName();
        try {
            name = qs(io::Project::open(pathOf(dir)).name());
        } catch (...) {
        }
        auto* item = new QListWidgetItem(icons::icon("folder"), name, recent_);
        item->setData(kIdRole, dir);
        item->setToolTip(QDir::toNativeSeparators(dir));
    }
}

void ProjectPanel::reload() {
    if (!project_) return;
    designs_ = project_->designs();
    fillDesigns();
}

void ProjectPanel::setCurrent(const QString& designId, int version, bool modified) {
    const bool changed = designId != currentId_ || version != currentVersion_ || modified != currentModified_;
    currentId_ = designId;
    currentVersion_ = version;
    currentModified_ = modified;
    saveButton_->setText(currentId_.isEmpty() ? tr("Add to Project") : tr("Save Version"));
    saveButton_->setToolTip(currentId_.isEmpty() ? tr("Keep the design in the window as a new design of this project")
                                                 : tr("Save the design as its next version (Ctrl+S)"));
    if (changed && project_) fillDesigns();
}

QString ProjectPanel::selectedDesign() const {
    const QListWidgetItem* item = designList_->currentItem();
    return item ? item->data(kIdRole).toString() : QString();
}

void ProjectPanel::startRename(const QString& designId) {
    for (int i = 0; i < designList_->count(); ++i)
        if (designList_->item(i)->data(kIdRole).toString() == designId) {
            designList_->setCurrentItem(designList_->item(i));
            designList_->scrollToItem(designList_->item(i));
            designList_->editItem(designList_->item(i));
        }
}

QIcon ProjectPanel::designIcon(const io::DesignInfo& d, bool current) const {
    QPixmap pm(kThumb);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(pm.rect()).adjusted(1.5, 1.5, -1.5, -1.5);
    QPainterPath clip;
    clip.addRoundedRect(r, 6, 6);
    p.fillPath(clip, theme::color(theme::Role::Thumb));
    const io::VersionInfo* v = d.version(0);
    QImage thumb;
    if (v && !v->thumbnail.empty()) thumb.load(qpath(v->thumbnail));
    if (!thumb.isNull()) {
        p.save();
        p.setClipPath(clip);
        const QImage scaled = thumb.scaled(r.size().toSize(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        p.drawImage(QPointF(r.center().x() - scaled.width() / 2.0, r.center().y() - scaled.height() / 2.0), scaled);
        p.restore();
    } else {
        icons::icon("body").paint(&p, QRect(int(r.center().x()) - 18, int(r.center().y()) - 18, 36, 36));
    }
    p.setPen(QPen(current ? icons::kAccent : theme::color(theme::Role::Border), current ? 2.5 : 1));
    p.setBrush(Qt::NoBrush);
    p.drawPath(clip);
    // Version badge.
    const QString badge = d.latest() ? QString("v%1").arg(d.latest()) : tr("new");
    QFont f = font();
    f.setPointSizeF(7.5);
    f.setBold(true);
    p.setFont(f);
    const QFontMetricsF fm(f);
    const QRectF b(r.right() - fm.horizontalAdvance(badge) - 12, r.bottom() - 17, fm.horizontalAdvance(badge) + 8, 14);
    p.setPen(Qt::NoPen);
    p.setBrush(current ? icons::kAccent : theme::color(theme::Role::Muted));
    p.drawRoundedRect(b, 7, 7);
    p.setPen(Qt::white);
    p.drawText(b, Qt::AlignCenter, badge);
    if (current && currentModified_) {
        p.setPen(Qt::NoPen);
        p.setBrush(icons::kWarn);
        p.drawEllipse(QPointF(r.left() + 9, r.top() + 9), 4, 4);
    }
    QIcon icon(pm);
    icon.addPixmap(pm, QIcon::Selected);  // no selection tint over the picture
    return icon;
}

void ProjectPanel::fillDesigns() {
    filling_ = true;
    const QString keep = designList_->currentItem() ? designList_->currentItem()->data(kIdRole).toString() : currentId_;
    designList_->clear();
    QListWidgetItem* select = nullptr;
    for (const auto& d : designs_) {
        const bool current = qs(d.id) == currentId_;
        auto* item = new QListWidgetItem(designIcon(d, current), qs(d.name), designList_);
        item->setData(kIdRole, qs(d.id));
        item->setFlags(item->flags() | Qt::ItemIsEditable);
        if (current) {
            QFont f = item->font();
            f.setBold(true);
            item->setFont(f);
        }
        item->setToolTip(d.latest() ? tr("%1\nversion %2, saved %3\nDouble-click to open")
                                          .arg(qs(d.name))
                                          .arg(d.latest())
                                          .arg(when(d.changedAt()))
                                    : tr("%1\nnot saved yet").arg(qs(d.name)));
        if (qs(d.id) == keep) select = item;
    }
    if (!select && designList_->count()) select = designList_->item(0);
    if (select) designList_->setCurrentItem(select);
    filling_ = false;
    fillVersions();
}

void ProjectPanel::fillVersions() {
    filling_ = true;
    versionList_->clear();
    const QString id = selectedDesign();
    const io::DesignInfo* d = nullptr;
    for (const auto& x : designs_)
        if (qs(x.id) == id) d = &x;
    if (!d) {
        versionsTitle_->setText(tr("Versions"));
        filling_ = false;
        return;
    }
    versionsTitle_->setText(tr("Versions of %1").arg(qs(d->name)));
    for (auto it = d->versions.rbegin(); it != d->versions.rend(); ++it) {
        auto* item = new QTreeWidgetItem(versionList_);
        const bool open = qs(d->id) == currentId_ && it->number == currentVersion_;
        item->setText(0, QString("v%1").arg(it->number));
        item->setText(1, when(it->savedAt));
        item->setText(2, qs(it->comment));
        item->setData(0, kIdRole, qs(d->id));
        item->setData(0, kVersionRole, it->number);
        item->setFlags(item->flags() | Qt::ItemIsEditable);
        QImage thumb;
        if (!it->thumbnail.empty()) thumb.load(qpath(it->thumbnail));
        item->setIcon(0, thumb.isNull() ? icons::icon("body")
                                        : QIcon(QPixmap::fromImage(thumb.scaled(QSize(48, 36), Qt::KeepAspectRatio,
                                                                                Qt::SmoothTransformation))));
        item->setToolTip(0, tr("Features in the timeline: %1").arg(it->features));
        if (open) {
            QFont f = item->font(0);
            f.setBold(true);
            for (int c = 0; c < 3; ++c) item->setFont(c, f);
            item->setText(0, QString("v%1 ●").arg(it->number));
        }
    }
    if (d->versions.empty()) {
        auto* item = new QTreeWidgetItem(versionList_);
        item->setText(0, tr("Not saved yet"));
        item->setFlags(Qt::NoItemFlags);
    }
    filling_ = false;
}

void ProjectPanel::designMenu(const QPoint& pos) {
    QListWidgetItem* item = designList_->itemAt(pos);
    QMenu menu(this);
    if (item) {
        const QString id = item->data(kIdRole).toString();
        menu.addAction(icons::icon("open"), tr("Open"), this, [this, id] { emit openRequested(id, 0); });
        menu.addAction(icons::icon("edit"), tr("Rename"), this, [this, item] { designList_->editItem(item); });
        menu.addAction(tr("Duplicate"), this, [this, id] { duplicate(id, 0); });
        menu.addAction(icons::icon("folder"), tr("Show in Folder"), this, [this, id] {
            if (auto d = project_->design(su(id))) showInFolder(qpath(d->dir));
        });
        menu.addSeparator();
        menu.addAction(icons::icon("delete"), tr("Remove..."), this, [this, id] { removeDesign(id); });
    } else {
        menu.addAction(icons::icon("new"), tr("New Design"), this, &ProjectPanel::newDesignRequested);
        menu.addAction(icons::icon("open"), tr("Add Design Files..."), this, [this] {
            const QStringList files = QFileDialog::getOpenFileNames(this, tr("Add Design Files"), {},
                                                                    tr("Niveleer designs (*.mdl *.json)"));
            for (const QString& f : files) {
                try {
                    project_->importDesign(pathOf(f), {});
                } catch (const std::exception& e) {
                    fail(tr("Not added"), e);
                }
            }
            reload();
        });
    }
    menu.exec(designList_->viewport()->mapToGlobal(pos));
}

void ProjectPanel::versionMenu(const QPoint& pos) {
    QTreeWidgetItem* item = versionList_->itemAt(pos);
    if (!item || !(item->flags() & Qt::ItemIsEnabled)) return;
    const QString id = item->data(0, kIdRole).toString();
    const int version = item->data(0, kVersionRole).toInt();
    const auto d = project_->design(su(id));
    QMenu menu(this);
    menu.addAction(icons::icon("open"), tr("Open v%1").arg(version), this, [this, id, version] {
        emit openRequested(id, version);
    });
    auto* restore = menu.addAction(tr("Make It the Newest"), this, [this, id, version] { restoreVersion(id, version); });
    restore->setEnabled(d && version != d->latest());
    restore->setToolTip(tr("Saves this version again on top, so the design continues from it"));
    menu.addAction(tr("New Design from v%1").arg(version), this, [this, id, version] { duplicate(id, version); });
    menu.addAction(icons::icon("edit"), tr("Edit Comment"), this, [this, item] { versionList_->editItem(item, 2); });
    menu.exec(versionList_->viewport()->mapToGlobal(pos));
}

void ProjectPanel::restoreVersion(const QString& id, int version) {
    try {
        const auto d = project_->design(su(id));
        const io::VersionInfo* v = d ? d->version(version) : nullptr;
        if (!v) return;
        const std::string thumb = v->thumbnail.empty() ? std::string() : readBytes(v->thumbnail);
        project_->saveVersion(su(id), project_->load(su(id), version), thumb, su(tr("Restored from v%1").arg(version)));
    } catch (const std::exception& e) {
        fail(tr("Not restored"), e);
        return;
    }
    reload();
    if (id == currentId_) emit openRequested(id, 0);
}

void ProjectPanel::duplicate(const QString& id, int version) {
    QString newId;
    try {
        const auto d = project_->design(su(id));
        if (!d) return;
        newId = qs(project_->duplicateDesign(su(id), version, su(tr("%1 copy").arg(qs(d->name)))));
    } catch (const std::exception& e) {
        fail(tr("Not copied"), e);
        return;
    }
    reload();
    startRename(newId);
}

void ProjectPanel::removeDesign(const QString& id) {
    const auto d = project_->design(su(id));
    if (!d) return;
    const auto r = QMessageBox::question(
        this, tr("Remove Design"),
        tr("Remove \"%1\" with all its versions from the project?\nIt is moved to the project's .trash folder.")
            .arg(qs(d->name)));
    if (r != QMessageBox::Yes) return;
    try {
        project_->removeDesign(su(id));
    } catch (const std::exception& e) {
        fail(tr("Not removed"), e);
        return;
    }
    reload();
    emit designRemoved(id);
}

void ProjectPanel::showInFolder(const QString& path) {
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void ProjectPanel::dragEnterEvent(QDragEnterEvent* e) {
    if (!project_ || !e->mimeData()->hasUrls()) return;
    for (const QUrl& url : e->mimeData()->urls())
        if (isDesignFile(url.toLocalFile())) {
            e->acceptProposedAction();
            return;
        }
}

void ProjectPanel::dropEvent(QDropEvent* e) {
    if (!project_) return;
    QString last;
    for (const QUrl& url : e->mimeData()->urls()) {
        const QString f = url.toLocalFile();
        if (!isDesignFile(f)) continue;
        try {
            last = qs(project_->importDesign(pathOf(f), {}));
        } catch (const std::exception& ex) {
            fail(tr("Not added"), ex);
        }
    }
    e->acceptProposedAction();
    reload();
    if (!last.isEmpty())
        for (int i = 0; i < designList_->count(); ++i)
            if (designList_->item(i)->data(kIdRole).toString() == last) designList_->setCurrentItem(designList_->item(i));
}

}  // namespace modeler::app
