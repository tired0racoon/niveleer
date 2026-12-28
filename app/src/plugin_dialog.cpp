// SPDX-License-Identifier: MIT
#include "plugin_dialog.h"
#include "descriptor_ui.h"
#include "icons.h"
#include "panel_kit.h"
#include "theme.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <set>

namespace modeler::app {

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

// Descriptions of the built-in plugins, translated; others are shown as written.
const char* const kBuiltInTexts[] = {
    QT_TRANSLATE_NOOP("Plugins", "Exchange formats"),
    QT_TRANSLATE_NOOP("Plugins", "Render"),
    QT_TRANSLATE_NOOP("Plugins",
                      "Import and export: STEP, IGES and BREP keep exact geometry for other CAD systems; STL, 3MF, OBJ, "
                      "PLY and glTF carry meshes for 3D printing, games and the web."),
    QT_TRANSLATE_NOOP("Plugins",
                      "Photo-like pictures of the model: physically based materials (plastic, metal, ceramic, glass), "
                      "studio lighting and soft shadows, computed on the processor."),
};

QString text(const std::string& s) {
    for (const char* t : kBuiltInTexts)
        if (s == t) return QCoreApplication::translate("Plugins", t);
    // Other built-in plugins keep their texts in their own .ts files ("Plugins" context).
    return s.empty() ? QString() : QCoreApplication::translate("Plugins", s.c_str());
}

template <class T>
QStringList formats(const std::vector<T*>& items) {
    QStringList out;
    for (auto* i : items)
        for (const QString& e : QString::fromUtf8(i->fileExtensions()).split(';', Qt::SkipEmptyParts)) {
            const QString up = e.toUpper();
            if (!out.contains(up)) out << up;
        }
    return out;
}

// The picture of what a plugin brings: its first command, a renderer or file formats.
QIcon pluginIcon(const pluginhost::PluginRecord& r) {
    for (const auto& c : r.commands)
        if (!c.icon.empty()) return descriptors::svgIcon(c.icon);
    if (!r.renderers.empty()) return icons::icon("render");
    if (!r.importers.empty() || !r.exporters.empty()) return icons::icon("import");
    return icons::icon("plugins");
}

}  // namespace

QString PluginDialog::provides(const pluginhost::PluginRecord& r) {
    QStringList parts;
    if (!r.importers.empty()) parts << tr("Import: %1").arg(formats(r.importers).join(", "));
    if (!r.exporters.empty()) parts << tr("Export: %1").arg(formats(r.exporters).join(", "));
    for (auto* rr : r.renderers) parts << tr("Renderer: %1").arg(QString::fromUtf8(rr->displayName()));
    // SDK 4: commands (translated through the "Commands" context) and history features.
    QStringList commands;
    for (const auto& c : r.commands) commands << QCoreApplication::translate("Commands", c.name.c_str());
    if (!commands.isEmpty()) parts << tr("Commands: %1").arg(commands.join(", "));
    if (!r.features.empty() && commands.isEmpty()) parts << tr("History features: %1").arg(r.features.size());
    if (!r.featureError.empty()) parts << tr("Features refused: %1").arg(qs(r.featureError));
    return parts.join(" · ");
}

PluginDialog::PluginDialog(pluginhost::PluginManager& plugins, QString installDir, QWidget* parent)
    : QDialog(parent), plugins_(plugins), installDir_(std::move(installDir)) {
    setWindowTitle(tr("Plugins"));
    resize(760, 480);

    list_ = new QTreeWidget(this);
    list_->setColumnCount(4);
    list_->setHeaderLabels({tr("Plugin"), tr("Version"), tr("Kind"), tr("Adds")});
    list_->setRootIsDecorated(false);
    list_->setIconSize({26, 26});
    theme::style(list_, "QTreeView::item { padding: 4px 2px; }");
    list_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    list_->header()->setSectionResizeMode(3, QHeaderView::Stretch);
    connect(list_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        if (filling_ || column != 0) return;
        const std::string id = item->data(0, Qt::UserRole).toString().toStdString();
        if (id.empty()) return;
        std::string error;
        const bool on = item->checkState(0) == Qt::Checked;
        if (!plugins_.setEnabled(id, on, &error))
            QMessageBox::warning(this, tr("Plugins"), tr("The plugin could not be started: %1").arg(qs(error)));
        // Refill later: the item whose check state is changing is still in use up the stack.
        QTimer::singleShot(0, this, &PluginDialog::fill);
        emit pluginsChanged();
    });
    connect(list_, &QTreeWidget::currentItemChanged, this, &PluginDialog::showDetails);

    details_ = new QLabel(this);
    details_->setWordWrap(true);
    details_->setTextFormat(Qt::RichText);
    details_->setMinimumHeight(90);
    details_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    theme::style(details_, "background: {panel}; border: 1px solid {border}; border-radius: 6px; padding: 8px;");

    auto* hint = new ui::HelpText(this);
    hint->setText(tr("Tick a plugin to switch it on, untick to switch it off; this takes effect at once. "
                               "Built-in plugins can be switched off but not removed."));

    auto* installButton = new QPushButton(icons::icon("import"), tr("Install from File..."), this);
    connect(installButton, &QPushButton::clicked, this, &PluginDialog::install);
    removeButton_ = new QPushButton(icons::icon("delete"), tr("Remove"), this);
    connect(removeButton_, &QPushButton::clicked, this, &PluginDialog::remove);
    auto* folder = new QPushButton(icons::icon("folder"), tr("Open Plugin Folder"), this);
    connect(folder, &QPushButton::clicked, this, [this] {
        QDir().mkpath(installDir_);
        QDesktopServices::openUrl(QUrl::fromLocalFile(installDir_));
    });
    auto* close = new QPushButton(tr("Close"), this);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(installButton);
    buttons->addWidget(removeButton_);
    buttons->addWidget(folder);
    buttons->addStretch(1);
    buttons->addWidget(close);

    auto* lay = new QVBoxLayout(this);
    lay->addWidget(hint);
    lay->addWidget(list_, 1);
    lay->addWidget(details_);
    lay->addLayout(buttons);
    fill();
}

void PluginDialog::fill() {
    filling_ = true;
    const QString current = list_->currentItem() ? list_->currentItem()->data(0, Qt::UserRole).toString() : QString();
    list_->clear();
    for (const auto& r : plugins_.plugins()) {
        auto* item = new QTreeWidgetItem(list_);
        item->setText(0, text(r.name));
        item->setIcon(0, pluginIcon(r));
        item->setData(0, Qt::UserRole, qs(r.id));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(0, r.enabled ? Qt::Checked : Qt::Unchecked);
        item->setText(1, qs(r.version));
        item->setText(2, r.builtIn ? tr("Built in") : tr("Installed"));
        QString adds = r.loaded ? provides(r) : r.enabled ? tr("Error: %1").arg(qs(r.error)) : tr("Switched off");
        item->setText(3, adds);
        if (r.enabled && !r.loaded) item->setForeground(3, theme::color(theme::Role::Error));
        else if (!r.enabled) item->setForeground(3, theme::color(theme::Role::Subtle));
        if (qs(r.id) == current) list_->setCurrentItem(item);
    }
    // Files that are not working plugins.
    std::set<std::string> seen;
    for (const auto& e : plugins_.errors()) {
        const std::string file = e.path.filename().string();
        bool listed = false;
        for (const auto& r : plugins_.plugins()) listed = listed || r.path == e.path;
        if (listed || !seen.insert(file).second) continue;
        auto* item = new QTreeWidgetItem(list_);
        item->setText(0, qs(file));
        item->setText(2, tr("Not loaded"));
        item->setText(3, qs(e.message));
        item->setForeground(3, theme::color(theme::Role::Error));
    }
    if (!list_->currentItem() && list_->topLevelItemCount()) list_->setCurrentItem(list_->topLevelItem(0));
    filling_ = false;
    showDetails();
}

void PluginDialog::showDetails() {
    const QTreeWidgetItem* item = list_->currentItem();
    const pluginhost::PluginRecord* r =
        item ? plugins_.plugin(item->data(0, Qt::UserRole).toString().toStdString()) : nullptr;
    removeButton_->setEnabled(r && !r->builtIn);
    if (!r) {
        details_->setText(item ? item->text(3).toHtmlEscaped() : QString());
        return;
    }
    QString html = QString("<b>%1</b> %2<br>").arg(text(r->name).toHtmlEscaped(), qs(r->version).toHtmlEscaped());
    if (!r->description.empty()) html += text(r->description).toHtmlEscaped() + "<br>";
    if (r->loaded) html += "<span style='color:" + theme::hex(theme::Role::Success) + "'>" + provides(*r).toHtmlEscaped() + "</span><br>";
    html += QString("<span style='color:" + theme::hex(theme::Role::Muted) + "'>%1 · %2 · %3</span>")
                .arg(tr("License %1").arg(qs(r->license)).toHtmlEscaped(), qs(r->id).toHtmlEscaped(),
                     QDir::toNativeSeparators(QString::fromStdWString(r->path.wstring())).toHtmlEscaped());
    details_->setText(html);
}

bool PluginDialog::installFile(const QString& path, QString* error) {
    std::string err;
    const auto id = plugins_.install(path.toStdWString(), installDir_.toStdWString(), err);
    if (error) *error = qs(err);
    fill();
    emit pluginsChanged();
    if (!id) return false;
    for (int i = 0; i < list_->topLevelItemCount(); ++i)
        if (list_->topLevelItem(i)->data(0, Qt::UserRole).toString() == qs(*id)) list_->setCurrentItem(list_->topLevelItem(i));
    return err.empty();
}

void PluginDialog::install() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Install Plugin"), QString(), tr("Niveleer plugin (*.dll *.so *.dylib)"));
    if (path.isEmpty()) return;
    QString error;
    if (!installFile(path, &error))
        QMessageBox::warning(this, tr("Plugins"), tr("%1 was not installed: %2").arg(QFileInfo(path).fileName(), error));
}

void PluginDialog::remove() {
    const QTreeWidgetItem* item = list_->currentItem();
    if (!item) return;
    const std::string id = item->data(0, Qt::UserRole).toString().toStdString();
    const pluginhost::PluginRecord* r = plugins_.plugin(id);
    if (!r || r->builtIn) return;
    if (QMessageBox::question(this, tr("Remove Plugin"), tr("Remove %1? Its file is deleted.").arg(text(r->name))) !=
        QMessageBox::Yes)
        return;
    std::string error;
    if (!plugins_.uninstall(id, error)) QMessageBox::warning(this, tr("Plugins"), qs(error));
    fill();
    emit pluginsChanged();
}

}  // namespace modeler::app
