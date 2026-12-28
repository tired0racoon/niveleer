// The dialogs of publishing: "Where is this part from?" (provenance of an
// imported part) and the upload helper shown after a package is built.
// SPDX-License-Identifier: MIT
#include "icons.h"
#include "panel_figures.h"
#include "publish_panel.h"
#include "publish_text.h"
#include "theme.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace modeler::app {

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

QLabel* caption(const QString& text, QWidget* parent) { return ui::sectionTitle(text, parent); }

// The generic sources are translated; named libraries keep their names.
QString sourceName(const publish::KnownSource& s) {
    if (s.id == "own") return pub("My own work");
    if (s.id == "vendor") return pub("A component maker's CAD download");
    if (s.id == "catalog-remix") return pub("A model from a 3D model catalogue (remix)");
    if (s.id == "standard") return pub("Drawn by me from a standard's dimensions");
    return qs(s.name);
}

QString sourceTerms(const publish::KnownSource& s) {
    if (s.id == "own") return pub("Made by you: no third-party terms.");
    if (s.id == "grabcad")
        return pub("Usually personal use only: commercial use needs the author's permission and the files may not be shared further.");
    if (s.id == "misumi") return pub("For designing with the supplier's parts: the data may not be changed or shared.");
    if (s.id == "vendor") return pub("Usually: use it in your own designs, but do not share the model itself. Check the download page.");
    if (s.id == "kicad")
        return pub("CC BY-SA 4.0 with an exception: designs that use the models need not be share-alike; copies of the models keep the licence.");
    if (s.id == "freecad-library") return pub("CC BY 3.0: use, change and sell with credit to the author.");
    if (s.id == "catalog-remix") return pub("The licence the original author chose on the catalogue page: choose it above.");
    if (s.id == "standard") return pub("Your own drawing of a standard part: no third-party file is used.");
    return qs(s.terms);
}

}  // namespace

QString publishSourceShortName(const publish::KnownSource& s) {
    if (s.id == "own") return pub("Own work");
    if (s.id == "vendor") return pub("Maker's CAD");
    if (s.id == "catalog-remix") return pub("Catalogue remix");
    if (s.id == "standard") return pub("Standard");
    if (s.id == "freecad-library") return QStringLiteral("FreeCAD library");
    if (s.id == "kicad") return QStringLiteral("KiCad");
    if (s.id == "grabcad") return QStringLiteral("GrabCAD");
    if (s.id == "misumi") return QStringLiteral("Misumi");
    return qs(s.name);
}

// ----- ProvenanceDialog -----

ProvenanceDialog::ProvenanceDialog(const publish::ProvenanceEntry& entry, bool onImport, QWidget* parent)
    : QDialog(parent), base_(entry) {
    setWindowTitle(pub("Where Is This Part From?"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(ui::kMargin + 4, ui::kMargin, ui::kMargin + 4, ui::kMargin);
    v->setSpacing(ui::kGap);
    v->addLayout(ui::panelHeader(icons::icon("body"), qs(entry.title), this));
    auto* intro = new ui::HelpText(this);
    intro->setText(onImport ? pub("Say where this part comes from, and Niveleer checks whether you may publish it. "
                                  "If you publish the design later, the site will ask the same. You can skip this and "
                                  "fill it in later in the publish panel.")
                            : pub("Where the part comes from and what its licence allows."));
    v->addWidget(intro);

    auto* form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setHorizontalSpacing(12);
    source_ = new QComboBox(this);
    for (const auto& s : publish::knownSources()) source_->addItem(sourceName(s), qs(s.id));
    source_->addItem(pub("Somewhere else (describe it)"), QString());
    other_ = new QLineEdit(this);
    other_->setPlaceholderText(pub("e.g. a customer's drawing, a friend's model"));
    title_ = new QLineEdit(qs(entry.title), this);
    url_ = new QLineEdit(qs(entry.url), this);
    url_->setPlaceholderText(pub("Address of the page you downloaded it from"));
    author_ = new QLineEdit(qs(entry.author), this);
    license_ = new QComboBox(this);
    license_->addItem(pub("The source's usual terms"), QString());
    for (const auto& l : publish::licenses()) license_->addItem(qs(l.name), qs(l.id));
    form->addRow(pub("Source"), source_);
    form->addRow(QString(), other_);
    form->addRow(pub("What it is"), title_);
    form->addRow(pub("Address"), url_);
    form->addRow(pub("Author"), author_);
    form->addRow(pub("Licence"), license_);
    v->addLayout(form);

    v->addWidget(caption(pub("What its licence allows"), this));
    rights_ = new QWidget(this);
    ui::wrapping(rights_, 110);
    v->addWidget(rights_);
    terms_ = new QLabel(this);
    terms_->setWordWrap(true);
    theme::style(terms_, "color: {muted};");
    v->addWidget(terms_);

    v->addWidget(caption(pub("How the design uses it"), this));
    usage_ = new ui::ChoiceCards(this);
    usage_->add("modified", pub("Changed"), ui::figures::picture("use-modified"),
                pub("Its geometry is in the published model and you changed it"));
    usage_->add("included", pub("Used as is"), ui::figures::picture("use-included"),
                pub("Its geometry is in the published model unchanged"));
    usage_->add("reference", pub("Only for fitting"), ui::figures::picture("use-reference"),
                pub("It was used to fit or measure only: it is left out of the files and the listing links to it"));
    usage_->setCurrent(qs(entry.usage));
    if (usage_->current().isEmpty()) usage_->setCurrent("modified");
    v->addWidget(usage_);

    if (onImport) {
        dontAsk_ = new QCheckBox(pub("Do not ask after imports (File > Publish still lists the imported parts)"), this);
        v->addWidget(dontAsk_);
    }
    auto* buttons = new QDialogButtonBox(this);
    ui::makePrimary(buttons->addButton(pub("Save"), QDialogButtonBox::AcceptRole));
    buttons->addButton(onImport ? pub("Skip") : pub("Cancel"), QDialogButtonBox::RejectRole);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);

    // The entry's source: a known id, or free text.
    const auto* known = publish::findKnownSource(entry.source);
    if (known) source_->setCurrentIndex(source_->findData(qs(known->id)));
    else if (!entry.source.empty()) {
        source_->setCurrentIndex(source_->count() - 1);
        other_->setText(qs(entry.source));
    } else {
        source_->setCurrentIndex(source_->findData(QStringLiteral("own")));
    }
    if (const auto* lic = publish::findLicense(entry.license)) license_->setCurrentIndex(license_->findData(qs(lic->id)));
    connect(source_, &QComboBox::currentIndexChanged, this, &ProvenanceDialog::updateTerms);
    connect(license_, &QComboBox::currentIndexChanged, this, &ProvenanceDialog::updateTerms);
    updateTerms();
    resize(560, sizeHint().height());
}

void ProvenanceDialog::updateTerms() {
    const QString id = source_->currentData().toString();
    other_->setVisible(id.isEmpty());
    const auto e = entry();
    const auto t = publish::effectiveTerms(e);
    QString text;
    if (const auto* s = publish::findKnownSource(id.toStdString())) text = sourceTerms(*s);
    QList<std::pair<ui::Figure, QString>> rights;
    if (!t.known) {
        text += (text.isEmpty() ? QString() : QStringLiteral(" ")) +
                pub("The terms are unknown: the check will warn until you choose a licence.");
    } else {
        rights = {{ui::figures::permission("share", t.redistribution), t.redistribution ? pub("may be shared") : pub("may not be shared")},
                  {ui::figures::permission("change", t.modification), t.modification ? pub("may be changed") : pub("may not be changed")},
                  {ui::figures::permission("sell", t.commercial), t.commercial ? pub("may be sold") : pub("may not be sold")}};
        if (t.attribution) rights.push_back({ui::figures::picture("credit"), pub("the author must be named")});
        if (t.shareAlike) rights.push_back({ui::figures::picture("same-terms"), pub("changed versions keep its licence")});
    }
    showRights(rights_, rights);
    rights_->setVisible(!rights.isEmpty());
    terms_->setText(text);
}

publish::ProvenanceEntry ProvenanceDialog::entry() const {
    publish::ProvenanceEntry e = base_;
    const QString id = source_->currentData().toString();
    e.source = id.isEmpty() ? other_->text().trimmed().toStdString() : id.toStdString();
    e.title = title_->text().trimmed().toStdString();
    e.url = url_->text().trimmed().toStdString();
    e.author = author_->text().trimmed().toStdString();
    e.license = license_->currentData().toString().toStdString();
    e.usage = usage_->current().toStdString();
    return e;
}

bool ProvenanceDialog::dontAskAgain() const { return dontAsk_ && dontAsk_->isChecked(); }

void ProvenanceDialog::setSource(const QString& id) {
    const int i = source_->findData(id);
    source_->setCurrentIndex(i >= 0 ? i : source_->count() - 1);
    if (i < 0) other_->setText(id);
}
void ProvenanceDialog::setLicense(const QString& id) {
    const auto* lic = publish::findLicense(id.toStdString());
    license_->setCurrentIndex(lic ? license_->findData(qs(lic->id)) : 0);
}
void ProvenanceDialog::setUrl(const QString& url) { url_->setText(url); }
void ProvenanceDialog::setAuthor(const QString& author) { author_->setText(author); }
void ProvenanceDialog::setUsage(const QString& usage) {
    usage_->setCurrent(usage);
    updateTerms();
}

// ----- FileDragList -----

FileDragList::FileDragList(QWidget* parent) : QListWidget(parent) {
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setDragEnabled(true);
    setDragDropMode(QAbstractItemView::DragOnly);
    setDefaultDropAction(Qt::CopyAction);
}

QStringList FileDragList::mimeTypes() const { return {QStringLiteral("text/uri-list")}; }

QMimeData* FileDragList::mimeData(const QList<QListWidgetItem*>& items) const {
    auto* mime = new QMimeData;
    QList<QUrl> urls;
    for (auto* it : items) urls << QUrl::fromLocalFile(it->data(PathRole).toString());
    mime->setUrls(urls);
    return mime;
}

// ----- UploadHelper -----

UploadHelper::UploadHelper(const publish::Target& target, const publish::PackageResult& result, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(pub("Upload to %1").arg(qs(target.name)));
    auto* v = new QVBoxLayout(this);

    auto* steps = new QLabel(pub("<b>1.</b> Open the upload form in your browser and sign in.<br>"
                                 "<b>2.</b> Drag the files from the list on the left onto the form (select several with Ctrl).<br>"
                                 "<b>3.</b> Copy each field on the right into the field of the same name, top to bottom.<br>"
                                 "<b>4.</b> Look at the preview on the site, then publish."),
                             this);
    steps->setWordWrap(true);
    theme::style(steps, "color: {strong};");
    v->addWidget(steps);

    auto* top = new QHBoxLayout;
    const QString dir = QString::fromStdWString(result.dir.wstring());
    auto* open = new QPushButton(pub("Open the Upload Page"), this);
    open->setDefault(true);
    ui::makePrimary(open);
    const QString url = qs(target.uploadUrl.empty() ? target.homepage : target.uploadUrl);
    open->setToolTip(url);
    open->setEnabled(!url.isEmpty());
    connect(open, &QPushButton::clicked, this, [url] { QDesktopServices::openUrl(QUrl(url)); });
    auto* folder = new QPushButton(pub("Open Folder"), this);
    folder->setToolTip(QDir::toNativeSeparators(dir));
    connect(folder, &QPushButton::clicked, this, [dir] { QDesktopServices::openUrl(QUrl::fromLocalFile(dir)); });
    top->addWidget(open);
    top->addWidget(folder);
    top->addStretch(1);
    v->addLayout(top);
    if (target.uploadUrlUncertain && !target.homepage.empty()) {
        auto* note = new QLabel(pub("The address of the form is not confirmed; if it has moved, start from %1.").arg(qs(target.homepage)), this);
        note->setWordWrap(true);
        theme::style(note, "color: {muted};");
        v->addWidget(note);
    }

    auto* split = new QSplitter(Qt::Horizontal, this);
    // Files to drag: the model files, the pictures in upload order, the video.
    auto* left = new QWidget(split);
    auto* lv = new QVBoxLayout(left);
    lv->setContentsMargins(0, 0, 0, 0);
    lv->addWidget(caption(pub("Files: drag them onto the form"), left));
    files_ = new FileDragList(left);
    files_->setIconSize(QSize(40, 30));
    auto addFile = [&](const QString& path, const QString& label) {
        auto* it = new QListWidgetItem(label, files_);
        it->setData(FileDragList::PathRole, path);
        it->setToolTip(QDir::toNativeSeparators(path));
        const QString ext = QFileInfo(path).suffix().toLower();
        if (ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "webp") {
            QPixmap pm(path);
            if (!pm.isNull()) it->setIcon(QIcon(pm.scaled(files_->iconSize(), Qt::KeepAspectRatio, Qt::SmoothTransformation)));
        }
    };
    for (const auto& f : result.files)
        if (f.kind == "model") {
            // "files/variants/wide/stl/Body1.stl" -> "variants/wide/stl/Body1.stl": parts of variants share names.
            QString shown = qs(f.path);
            if (shown.startsWith("files/")) shown = shown.mid(6);
            addFile(QDir(dir).filePath(qs(f.path)), shown);
        }
    for (const auto& f : result.files)
        if (f.kind == "image") addFile(QDir(dir).filePath(qs(f.path)), qs(f.path).section('/', -1));
    for (const auto& f : result.files)
        if (f.kind == "media") addFile(QDir(dir).filePath(qs(f.path)), qs(f.path).section('/', -1));
    lv->addWidget(files_, 1);
    if (!target.files.note.empty()) {
        auto* note = new QLabel(publishSiteText(target, "filesNote", target.files.note), left);
        note->setWordWrap(true);
        theme::style(note, "color: {muted};");
        lv->addWidget(note);
    }

    // Fields to copy, in the site's order.
    auto* scroll = new QScrollArea(split);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* page = new QWidget(scroll);
    auto* pv = new QVBoxLayout(page);
    pv->setContentsMargins(6, 0, 6, 0);
    int n = 0;
    for (const auto& b : publish::listingBlocks(result.listing, target)) {
        if (b.key == "files" || b.key == "images") continue;
        ++n;
        auto* head = new QHBoxLayout;
        // The field in the interface language; the site's own label beside it, as it reads on the form.
        const QString name = publishFieldName(b.key);
        const QString site = qs(b.label);
        auto* label = caption(QStringLiteral("%1. %2").arg(n).arg(name), page);
        if (site.compare(name, Qt::CaseInsensitive) != 0)
            label->setText(label->text() + QStringLiteral("  <span style='font-weight:normal'>%1</span>")
                                                .arg(pub("(on the form: \"%1\")").arg(site.toHtmlEscaped())));
        label->setTextFormat(Qt::RichText);
        head->addWidget(label);
        QString hintText;
        const publish::FieldRule* rule = target.field(b.key);
        const auto& l = result.listing;
        if (b.key == "title" || b.key == "summary") {
            const int count = int(qs(b.key == "title" ? l.title : l.summary).size());
            hintText = rule && rule->maxLength > 0 ? pub("%1 of %2 characters").arg(count).arg(rule->maxLength) : QString();
        } else if (b.key == "description") {
            hintText = target.markdown ? pub("Markdown") : pub("formatted text editor: set the headings there");
            if (rule && !rule->note.empty()) hintText = publishSiteText(target, "fields.description", rule->note);
        } else if (b.key == "category") {
            hintText = l.siteCategories.count(target.id) ? QString() : pub("generic category: pick the closest one in the site's list");
        } else if (b.key == "tags") {
            if (rule && rule->max > 0) hintText = pub("%1 of %2").arg(l.tags.size()).arg(rule->max);
        } else if (b.key == "license") {
            hintText = publishSiteText(target, "licenseNote", target.licenseNote);
        } else if (rule && !rule->note.empty()) {
            const std::string key = "fields." + b.key;
            hintText = publishSiteText(target, key.c_str(), rule->note);
        }
        if (!hintText.isEmpty()) {
            auto* note = new QLabel(hintText, page);
            theme::style(note, "color: {subtle};");
            note->setWordWrap(true);
            head->addWidget(note, 1);
        } else {
            head->addStretch(1);
        }
        const QString text = qs(b.text);
        auto* copy = new QPushButton(pub("Copy"), page);
        copy->setObjectName(QStringLiteral("copy-%1").arg(qs(b.key)));
        connect(copy, &QPushButton::clicked, copy, [copy, text] {
            QApplication::clipboard()->setText(text);
            copy->setText(pub("Copied"));
            QTimer::singleShot(1500, copy, [copy] { copy->setText(pub("Copy")); });
        });
        head->addWidget(copy);
        pv->addLayout(head);
        if (text.contains('\n') || text.size() > 90) {
            auto* box = new QPlainTextEdit(text, page);
            box->setReadOnly(true);
            const int lines = std::min(10, int(text.count('\n')) + 2);
            box->setFixedHeight(box->fontMetrics().lineSpacing() * lines + 12);
            pv->addWidget(box);
        } else {
            auto* line = new QLineEdit(text, page);
            line->setReadOnly(true);
            line->setCursorPosition(0);
            pv->addWidget(line);
        }
    }
    fields_ = n;
    pv->addStretch(1);
    scroll->setWidget(page);
    split->addWidget(left);
    split->addWidget(scroll);
    split->setStretchFactor(0, 2);
    split->setStretchFactor(1, 3);
    v->addWidget(split, 1);

    auto* buttons = new QDialogButtonBox(this);
    buttons->addButton(pub("Close"), QDialogButtonBox::RejectRole);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);
    resize(980, 680);
}

int UploadHelper::fileCount() const { return files_ ? files_->count() : 0; }

}  // namespace modeler::app
