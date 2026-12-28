// The publication panel: everything a 3D model catalogue's upload form asks
// for, prepared from the open design (libs/publish). The listing and the
// panel's choices are kept in the document (extras "publish" and
// "publish-app"), each edit an undo step. Nothing is uploaded from here.
// SPDX-License-Identifier: MIT
#include "publish_panel.h"

#include "background_task.h"
#include "icons.h"
#include "main_window.h"
#include "panel_figures.h"
#include "publish_text.h"
#include "render_panel.h"
#include "render_scenes.h"
#include "render_set.h"
#include "theme.h"
#include "viewport.h"

#include "modeler/pluginhost/plugin_manager.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QDateTime>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>

namespace modeler::app {

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }
std::string ss(const QString& s) { return s.toStdString(); }

constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kKindRole = Qt::UserRole + 2;
constexpr int kCaptionRole = Qt::UserRole + 3;
constexpr int kIssueRole = Qt::UserRole + 4;

QLabel* heading(const QString& text, QWidget* parent) { return ui::sectionTitle(text, parent); }

// The first sentence; the rest opens with the question mark.
QWidget* hint(const QString& text, QWidget* parent) {
    auto* h = new ui::HelpText(parent);
    h->setText(text);
    return h;
}

QLabel* label(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setWordWrap(true);
    theme::style(l, "color: {strong};");
    return l;
}

// A name above its field, across the page.
void addField(QVBoxLayout* v, const QString& name, QWidget* field, QWidget* page) {
    v->addWidget(label(name, page));
    v->addWidget(field);
}

QScrollArea* scrolled(QWidget* page) { return ui::scrolling(page); }

QString kindLabel(const QString& kind) {
    if (kind == "cover") return pub("Cover");
    if (kind == "view") return pub("View");
    if (kind == "orientation") return pub("Print orientation");
    if (kind == "photo") return pub("Photo of the print");
    if (kind == "turntable") return pub("Turntable");
    return kind;
}

QString categoryText(const std::string& id, const std::string& english) {
    static const std::map<std::string, const char*> names = {
        {"tools", QT_TRANSLATE_NOOP("Publish", "Tools and workshop")},
        {"organizers", QT_TRANSLATE_NOOP("Publish", "Storage and organizers")},
        {"household", QT_TRANSLATE_NOOP("Publish", "Household")},
        {"kitchen", QT_TRANSLATE_NOOP("Publish", "Kitchen")},
        {"mechanical", QT_TRANSLATE_NOOP("Publish", "Mechanical parts")},
        {"replacement", QT_TRANSLATE_NOOP("Publish", "Replacement and spare parts")},
        {"electronics", QT_TRANSLATE_NOOP("Publish", "Electronics enclosures and mounts")},
        {"printer-parts", QT_TRANSLATE_NOOP("Publish", "3D printer parts and upgrades")},
        {"garden", QT_TRANSLATE_NOOP("Publish", "Garden and outdoor")},
        {"automotive", QT_TRANSLATE_NOOP("Publish", "Automotive")},
        {"office", QT_TRANSLATE_NOOP("Publish", "Office and desk")},
        {"education", QT_TRANSLATE_NOOP("Publish", "Education and science")},
        {"toys", QT_TRANSLATE_NOOP("Publish", "Toys and games")},
        {"art", QT_TRANSLATE_NOOP("Publish", "Art and decor")},
        {"other", QT_TRANSLATE_NOOP("Publish", "Other")},
    };
    const auto it = names.find(id);
    return it != names.end() ? pub(it->second) : qs(english);
}

QIcon severityIcon(publish::Severity s) {
    QPixmap pm(14, 14);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(theme::color(s == publish::Severity::Error     ? theme::Role::Error
                            : s == publish::Severity::Warning ? theme::Role::Warning
                                                              : theme::Role::Info));
    p.drawEllipse(QRectF(1.5, 1.5, 11, 11));
    p.setPen(QPen(Qt::white, 1.8));
    if (s == publish::Severity::Info) {
        p.drawLine(QPointF(7, 6.2), QPointF(7, 10.5));
        p.drawPoint(QPointF(7, 4));
    } else {
        p.drawLine(QPointF(7, 3.8), QPointF(7, 8));
        p.drawPoint(QPointF(7, 10.4));
    }
    return QIcon(pm);
}

const char* kTabs[] = {"listing", "pictures", "sources", "check"};

}  // namespace

PublishPanel::PublishPanel(MainWindow* w, QWidget* parent) : QWidget(parent), w_(w) {
    setObjectName("publishPanel");
    commitTimer_ = new QTimer(this);
    commitTimer_->setSingleShot(true);
    commitTimer_->setInterval(700);
    connect(commitTimer_, &QTimer::timeout, this, &PublishPanel::commit);
    checkTimer_ = new QTimer(this);
    checkTimer_->setSingleShot(true);
    checkTimer_->setInterval(350);
    connect(checkTimer_, &QTimer::timeout, this, [this] { check(); });
    builder_ = new BackgroundTask(this);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(ui::kMargin, ui::kMargin, ui::kMargin, ui::kMargin);
    v->setSpacing(ui::kGap);
    v->addLayout(ui::panelHeader(icons::icon("publish"), pub("Publish on a model catalogue"), this));
    v->addWidget(hint(pub("Prepare the files, pictures and text a catalogue's upload form asks for. Niveleer does not "
                          "upload anything: you fill the site's form in your browser with the upload helper."),
                      this));

    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel(pub("Site"), this));
    targetBox_ = new QComboBox(this);
    for (const auto& t : publish::builtinTargets())
        targetBox_->addItem(t.id == "generic" ? pub("Any site (generic ZIP)") : qs(t.name), qs(t.id));
    targetBox_->setToolTip(pub("The site decides the image rules, the licences on offer and the file formats"));
    row->addWidget(targetBox_, 1);
    v->addLayout(row);
    rules_ = new QLabel(this);
    rules_->setWordWrap(true);
    rules_->setTextFormat(Qt::RichText);
    theme::style(rules_, "color: {muted};");
    v->addWidget(rules_);
    status_ = new QPushButton(this);
    status_->setFlat(true);
    status_->setCursor(Qt::PointingHandCursor);
    status_->setToolTip(pub("Show what the check found"));
    theme::style(status_, "QPushButton { text-align: left; padding: 2px 4px; }");
    connect(status_, &QPushButton::clicked, this, [this] { showTab("check"); });
    status_->hide();  // until the first check
    v->addWidget(status_);

    tabs_ = new QTabWidget(this);
    tabs_->setDocumentMode(true);
    theme::style(tabs_->tabBar(), "QTabBar::tab { padding: 5px 7px; border: none; border-bottom: 2px solid transparent; color: {strong}; } "
                                  "QTabBar::tab:selected { border-bottom-color: {accent}; color: {text}; font-weight: bold; } QTabBar::tab:hover { color: {accent}; }");
    tabs_->addTab(scrolled(createListingPage()), pub("Listing"));
    tabs_->addTab(scrolled(createPicturesPage()), pub("Pictures"));
    tabs_->addTab(scrolled(createSourcesPage()), pub("Sources"));
    tabs_->addTab(scrolled(createCheckPage()), pub("Package"));
    v->addWidget(tabs_, 1);

    connect(targetBox_, &QComboBox::activated, this, [this] {
        target_ = targetBox_->currentData().toString();
        updateRules();
        updateLicenseText();
        updateCounters();
        updateImageRules();
        scheduleCommit();
        scheduleCheck();
    });
}

PublishPanel::~PublishPanel() = default;

const publish::Target* PublishPanel::target() const {
    const auto* t = publish::findBuiltinTarget(ss(target_));
    return t ? t : publish::findBuiltinTarget("generic");
}

QString PublishPanel::documentPath() const { return w_->filePath_; }

QString PublishPanel::baseFolder() const {
    const QString path = documentPath();
    const QString name = QString::fromStdString(publish::withDefaults(listing_, w_->model_, {}).title).simplified();
    if (!path.isEmpty()) {
        const QFileInfo fi(path);
        return fi.absoluteDir().filePath(fi.completeBaseName() + "-publish");
    }
    QString safe = name;
    safe.replace(QRegularExpression(QStringLiteral("[^\\w\\- ]")), QStringLiteral("_"));
    if (safe.isEmpty()) safe = QStringLiteral("model");
    return QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath("Niveleer/" + safe + "-publish");
}

// ----- the listing page -----

QWidget* PublishPanel::createListingPage() {
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 4, 6);
    v->setSpacing(ui::kGap);
    auto edited = [this] {
        if (loading_) return;
        readWidgets();
        updateCounters();
        scheduleCommit();
        scheduleCheck();
    };

    v->addWidget(heading(pub("Title and text"), page));
    auto* titleRow = new QHBoxLayout;
    title_ = new QLineEdit(page);
    title_->setPlaceholderText(pub("What it is, in a few words: \"Wall hook for bikes\""));
    titleCount_ = new QLabel(page);
    theme::style(titleCount_, "color: {subtle};");
    titleRow->addWidget(title_, 1);
    titleRow->addWidget(titleCount_);
    v->addWidget(new QLabel(pub("Title"), page));
    v->addLayout(titleRow);
    connect(title_, &QLineEdit::textEdited, this, edited);

    auto* sumHead = new QHBoxLayout;
    sumHead->addWidget(new QLabel(pub("Summary"), page));
    sumHead->addStretch(1);
    summaryCount_ = new QLabel(page);
    theme::style(summaryCount_, "color: {subtle};");
    sumHead->addWidget(summaryCount_);
    v->addLayout(sumHead);
    summary_ = new QPlainTextEdit(page);
    summary_->setPlaceholderText(pub("One or two sentences shown under the title"));
    summary_->setFixedHeight(summary_->fontMetrics().lineSpacing() * 3 + 12);
    v->addWidget(summary_);
    connect(summary_, &QPlainTextEdit::textChanged, this, edited);

    auto* descHead = new QHBoxLayout;
    descHead->addWidget(new QLabel(pub("Description (Markdown)"), page));
    descHead->addStretch(1);
    auto* draft = new QPushButton(pub("Draft from the Model"), page);
    draft->setObjectName("publishDraft");
    draft->setToolTip(pub("Writes the description from the design: size, parts, hardware to buy and variants. "
                          "In English, as the catalogues are read worldwide; edit it afterwards."));
    connect(draft, &QPushButton::clicked, this, &PublishPanel::draftDescription);
    descHead->addWidget(draft);
    v->addLayout(descHead);
    description_ = new QPlainTextEdit(page);
    description_->setMinimumHeight(description_->fontMetrics().lineSpacing() * 8);
    v->addWidget(description_);
    connect(description_, &QPlainTextEdit::textChanged, this, edited);

    v->addWidget(new QLabel(pub("Tags (comma separated)"), page));
    tags_ = new QLineEdit(page);
    tags_->setPlaceholderText(pub("hook, wall mount, bike"));
    v->addWidget(tags_);
    connect(tags_, &QLineEdit::textEdited, this, edited);
    tagSuggestions_ = new QWidget(page);
    ui::wrapping(tagSuggestions_);
    v->addWidget(tagSuggestions_);

    category_ = new QComboBox(page);
    for (const auto& [id, label] : publish::genericCategories()) category_->addItem(categoryText(id, label), qs(id));
    connect(category_, &QComboBox::activated, this, [this, edited] {
        edited();
        updateTagSuggestions();
    });
    addField(v, pub("Category"), category_, page);
    siteCategory_ = new QLineEdit(page);
    siteCategory_->setPlaceholderText(pub("The site's own category, if you know it"));
    connect(siteCategory_, &QLineEdit::textEdited, this, edited);
    addField(v, pub("On the site"), siteCategory_, page);
    author_ = new QLineEdit(page);
    author_->setPlaceholderText(pub("Your name or nickname, for the licence"));
    connect(author_, &QLineEdit::textEdited, this, edited);
    addField(v, pub("Author"), author_, page);
    for (auto* c : {category_, targetBox_}) {
        c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        c->setMinimumContentsLength(12);
    }

    v->addWidget(heading(pub("What others may do"), page));
    license_ = new QComboBox(page);
    for (const auto& l : publish::licenses()) license_->addItem(qs(l.name), qs(l.id));
    license_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    license_->setMinimumContentsLength(16);
    connect(license_, &QComboBox::activated, this, [this, edited] {
        edited();
        updateLicenseText();
    });
    v->addWidget(license_);
    licenseRights_ = new QWidget(page);
    ui::wrapping(licenseRights_, 92);
    v->addWidget(licenseRights_);
    licenseText_ = new QLabel(page);
    licenseText_->setWordWrap(true);
    licenseText_->setTextFormat(Qt::RichText);
    v->addWidget(licenseText_);

    v->addWidget(heading(pub("Print settings"), page));
    material_ = new QComboBox(page);
    material_->setEditable(true);
    material_->addItems({"PLA", "PETG", "ABS", "ASA", "TPU", "PA (Nylon)", "PC"});
    connect(material_, &QComboBox::currentTextChanged, this, edited);
    layer_ = new QDoubleSpinBox(page);
    layer_->setRange(0.04, 1.0);
    layer_->setSingleStep(0.04);
    layer_->setDecimals(2);
    layer_->setSuffix(pub(" mm"));
    connect(layer_, &QDoubleSpinBox::valueChanged, this, edited);
    perimeters_ = new QSpinBox(page);
    perimeters_->setRange(1, 20);
    connect(perimeters_, &QSpinBox::valueChanged, this, edited);
    infill_ = new QSpinBox(page);
    infill_->setRange(0, 100);
    infill_->setSingleStep(5);
    infill_->setSuffix(QStringLiteral(" %"));
    connect(infill_, &QSpinBox::valueChanged, this, edited);
    nozzle_ = new QDoubleSpinBox(page);
    nozzle_->setRange(0.1, 2.0);
    nozzle_->setSingleStep(0.2);
    nozzle_->setDecimals(2);
    nozzle_->setSuffix(pub(" mm"));
    connect(nozzle_, &QDoubleSpinBox::valueChanged, this, edited);
    {
        auto read = [this](const std::string& key) -> std::optional<double> {
            if (key == "layer") return layer_->value();
            if (key == "walls") return perimeters_->value();
            if (key == "infill") return infill_->value();
            if (key == "nozzle") return nozzle_->value();
            return std::nullopt;
        };
        auto* host = new QWidget(page);
        auto* fields = ui::wrapping(host, 226);
        auto add = [&](const QString& name, ui::Figure figure, QWidget* editor) {
            auto* f = new ui::FigureField(name, std::move(figure), ui::number(editor), host);
            f->setMinimumWidth(222);
            fields->addWidget(f);
            return f->figure();
        };
        add(pub("Material"), [](QPainter& p, const QRectF& r, bool) { ui::figures::spool(p, r, theme::color(theme::Role::Accent)); }, material_);
        connect(layer_, &QDoubleSpinBox::valueChanged, add(pub("Layer height"), ui::figures::value("process", "layer", read), layer_), qOverload<>(&QWidget::update));
        connect(perimeters_, &QSpinBox::valueChanged, add(pub("Perimeters"), ui::figures::value("process", "walls", read), perimeters_), qOverload<>(&QWidget::update));
        connect(infill_, &QSpinBox::valueChanged, add(pub("Infill"), ui::figures::value("process", "infill", read), infill_), qOverload<>(&QWidget::update));
        connect(nozzle_, &QDoubleSpinBox::valueChanged, add(pub("Nozzle"), ui::figures::value("printer", "nozzle", read), nozzle_), qOverload<>(&QWidget::update));
        v->addWidget(host);
    }
    auto* supportCards = new ui::ChoiceCards(page);
    supportCards->setExclusive(false);
    supports_ = supportCards->add("supports", pub("Needs supports"), ui::figures::picture("supports"));
    supportCards->setCompact(true);
    v->addWidget(supportCards);
    supportsWhere_ = new QLineEdit(page);
    supportsWhere_->setPlaceholderText(pub("where: \"touching the bed only\""));
    connect(supports_, &QAbstractButton::toggled, this, [this, edited](bool on) {
        supportsWhere_->setVisible(on);
        edited();
    });
    supportsWhere_->hide();
    connect(supportsWhere_, &QLineEdit::textEdited, this, edited);
    v->addWidget(supportsWhere_);
    printer_ = new QLineEdit(page);
    printer_->setPlaceholderText(pub("optional"));
    connect(printer_, &QLineEdit::textEdited, this, edited);
    addField(v, pub("Printer"), printer_, page);
    orientation_ = new QLineEdit(page);
    orientation_->setPlaceholderText(pub("how it lies on the bed"));
    connect(orientation_, &QLineEdit::textEdited, this, edited);
    addField(v, pub("Orientation"), orientation_, page);

    v->addWidget(heading(pub("Variants"), page));
    v->addWidget(hint(pub("Sizes published as their own files, e.g. S, M and L: each rebuilds the design with other parameter values."), page));
    auto* varRow = new QHBoxLayout;
    variants_ = new QListWidget(page);
    variants_->setMaximumHeight(90);
    varRow->addWidget(variants_, 1);
    auto* varButtons = new QVBoxLayout;
    auto* addVar = new QPushButton(pub("Add"), page);
    addVar->setToolTip(pub("A new variant with the first parameter of the design"));
    auto* delVar = new QPushButton(pub("Remove"), page);
    varButtons->addWidget(addVar);
    varButtons->addWidget(delVar);
    varButtons->addStretch(1);
    varRow->addLayout(varButtons);
    v->addLayout(varRow);
    connect(addVar, &QPushButton::clicked, this, [this] {
        const auto& params = w_->doc_.parameters().all();
        const char* names[] = {"S", "M", "L", "XL"};
        const QString name = listing_.variants.size() < 4 ? QString(names[listing_.variants.size()])
                                                          : pub("Variant %1").arg(listing_.variants.size() + 1);
        addVariant(name, params.empty() ? QString() : qs(params.front().name),
                   params.empty() ? QString() : qs(params.front().expression));
    });
    connect(delVar, &QPushButton::clicked, this, [this] {
        const int r = variants_->currentRow();
        if (r < 0 || r >= int(listing_.variants.size())) return;
        listing_.variants.erase(listing_.variants.begin() + r);
        fillVariants();
        scheduleCommit();
        scheduleCheck();
    });
    connect(variants_, &QListWidget::currentRowChanged, this, &PublishPanel::showVariant);
    variantEditor_ = new QWidget(page);
    auto* ve = new QVBoxLayout(variantEditor_);
    ve->setContentsMargins(0, 0, 0, 0);
    auto* nameRow = new QHBoxLayout;
    nameRow->addWidget(new QLabel(pub("Name"), variantEditor_));
    variantName_ = new QLineEdit(variantEditor_);
    nameRow->addWidget(variantName_, 1);
    ve->addLayout(nameRow);
    connect(variantName_, &QLineEdit::textEdited, this, [this](const QString& text) {
        const int r = variants_->currentRow();
        if (r < 0 || r >= int(listing_.variants.size())) return;
        listing_.variants[r].name = ss(text.trimmed());
        if (auto* it = variants_->item(r)) it->setText(text);
        scheduleCommit();
    });
    variantRows_ = new QVBoxLayout;
    ve->addLayout(variantRows_);
    auto* addParam = new QPushButton(pub("Add a Parameter"), variantEditor_);
    connect(addParam, &QPushButton::clicked, this, [this] {
        const int r = variants_->currentRow();
        if (r < 0 || r >= int(listing_.variants.size())) return;
        auto& vr = listing_.variants[r];
        for (const auto& p : w_->doc_.parameters().all())
            if (!vr.parameters.count(p.name)) {
                vr.parameters[p.name] = p.expression;
                break;
            }
        showVariant(r);
        scheduleCommit();
        scheduleCheck();
    });
    ve->addWidget(addParam, 0, Qt::AlignLeft);
    v->addWidget(variantEditor_);

    v->addWidget(heading(pub("Assembly notes (Markdown)"), page));
    assembly_ = new QPlainTextEdit(page);
    assembly_->setPlaceholderText(pub("How the parts go together, which screws to use..."));
    assembly_->setFixedHeight(assembly_->fontMetrics().lineSpacing() * 4 + 12);
    connect(assembly_, &QPlainTextEdit::textChanged, this, edited);
    v->addWidget(assembly_);

    v->addWidget(heading(pub("Other"), page));
    ai_ = new QCheckBox(pub("Made with an AI tool"), page);
    ai_->setToolTip(pub("Some sites ask to mark designs made with the help of an AI tool"));
    connect(ai_, &QCheckBox::toggled, this, edited);
    v->addWidget(ai_);
    auto* paidRow = new QHBoxLayout;
    paid_ = new QCheckBox(pub("Sold, not free"), page);
    price_ = new QDoubleSpinBox(page);
    price_->setRange(0, 10000);
    price_->setDecimals(2);
    currency_ = new QLineEdit(page);
    currency_->setPlaceholderText(QStringLiteral("USD"));
    currency_->setMaximumWidth(60);
    paidRow->addWidget(paid_);
    paidRow->addWidget(price_);
    paidRow->addWidget(currency_);
    paidRow->addStretch(1);
    connect(paid_, &QCheckBox::toggled, this, [this, edited](bool on) {
        price_->setEnabled(on);
        currency_->setEnabled(on);
        edited();
    });
    connect(price_, &QDoubleSpinBox::valueChanged, this, edited);
    connect(currency_, &QLineEdit::textEdited, this, edited);
    v->addLayout(paidRow);
    v->addStretch(1);
    return page;
}

void PublishPanel::fillVariants() {
    const int keep = variants_->currentRow();
    QSignalBlocker b(variants_);
    variants_->clear();
    for (const auto& vr : listing_.variants) variants_->addItem(qs(vr.name));
    const int row = std::min(std::max(keep, 0), int(listing_.variants.size()) - 1);
    variants_->setCurrentRow(row);
    showVariant(row);
}

void PublishPanel::showVariant(int row) {
    while (QLayoutItem* it = variantRows_->takeAt(0)) {
        if (it->layout()) {
            while (QLayoutItem* c = it->layout()->takeAt(0)) {
                delete c->widget();
                delete c;
            }
        }
        delete it->widget();
        delete it;
    }
    const bool valid = row >= 0 && row < int(listing_.variants.size());
    variantEditor_->setVisible(valid);
    if (!valid) return;
    const auto& vr = listing_.variants[row];
    variantName_->setText(qs(vr.name));
    const auto& params = w_->doc_.parameters().all();
    for (const auto& [name, value] : vr.parameters) {
        auto* line = new QHBoxLayout;
        auto* pick = new QComboBox(variantEditor_);
        for (const auto& p : params) pick->addItem(qs(p.name), qs(p.name));
        if (pick->findData(qs(name)) < 0) pick->addItem(qs(name), qs(name));
        pick->setCurrentIndex(pick->findData(qs(name)));
        pick->setToolTip(pub("The parameter this variant changes"));
        auto* val = new QLineEdit(qs(value), variantEditor_);
        val->setToolTip(pub("Its value in this variant, e.g. \"60 mm\""));
        auto* del = new QToolButton(variantEditor_);
        del->setText(QString::fromUtf8("✕"));
        del->setToolTip(pub("Remove this parameter from the variant"));
        line->addWidget(pick, 1);
        line->addWidget(val, 1);
        line->addWidget(del);
        variantRows_->addLayout(line);
        const std::string key = name;
        connect(pick, &QComboBox::activated, this, [this, row, key, pick, val] {
            auto& p = listing_.variants[row].parameters;
            p.erase(key);
            const std::string nk = ss(pick->currentData().toString());
            // A new parameter starts from the design's own value.
            std::string value = ss(val->text());
            for (const auto& prm : w_->doc_.parameters().all())
                if (prm.name == nk) value = prm.expression;
            p[nk] = value;
            QTimer::singleShot(0, this, [this, row] { showVariant(row); });
            scheduleCommit();
            scheduleCheck();
        });
        connect(val, &QLineEdit::textEdited, this, [this, row, key](const QString& text) {
            listing_.variants[row].parameters[key] = ss(text.trimmed());
            scheduleCommit();
        });
        connect(del, &QToolButton::clicked, this, [this, row, key] {
            listing_.variants[row].parameters.erase(key);
            QTimer::singleShot(0, this, [this, row] { showVariant(row); });
            scheduleCommit();
            scheduleCheck();
        });
    }
}

void PublishPanel::addVariant(const QString& name, const QString& parameter, const QString& value) {
    publish::Variant vr;
    vr.name = ss(name);
    if (!parameter.isEmpty()) vr.parameters[ss(parameter)] = ss(value);
    listing_.variants.push_back(vr);
    fillVariants();
    variants_->setCurrentRow(int(listing_.variants.size()) - 1);
    scheduleCommit();
    scheduleCheck();
}

void PublishPanel::updateTagSuggestions() {
    auto* row = tagSuggestions_->layout();
    while (QLayoutItem* it = row->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    std::vector<std::string> ideas;
    auto idea = [&](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (s.empty() || s.size() > 24) return;
        if (std::find(ideas.begin(), ideas.end(), s) != ideas.end()) return;
        if (std::find(listing_.tags.begin(), listing_.tags.end(), s) != listing_.tags.end()) return;
        ideas.push_back(s);
    };
    static const std::map<std::string, std::vector<std::string>> byCategory = {
        {"tools", {"tool", "workshop"}},       {"organizers", {"organizer", "storage"}},
        {"household", {"household", "home"}},  {"kitchen", {"kitchen"}},
        {"mechanical", {"mechanical", "engineering"}}, {"replacement", {"replacement part", "spare part"}},
        {"electronics", {"enclosure", "electronics"}}, {"printer-parts", {"3d printer", "upgrade"}},
        {"garden", {"garden", "outdoor"}},     {"automotive", {"car", "automotive"}},
        {"office", {"desk", "office"}},        {"education", {"education"}},
        {"toys", {"toy"}},                     {"art", {"decor"}}};
    if (auto it = byCategory.find(listing_.category); it != byCategory.end())
        for (const auto& t : it->second) idea(t);
    idea("functional");
    idea(listing_.print.material);
    idea("parametric");
    if (!listing_.print.supports) idea("no supports");
    for (const auto& n : publish::modelFacts(w_->model_).bodyNames)
        if (ideas.size() < 3 && n.find_first_of("0123456789") == std::string::npos) idea(n);
    if (ideas.size() > 3) ideas.resize(3);  // one row in the narrow panel
    for (const auto& t : ideas) {
        auto* b = new QToolButton(tagSuggestions_);
        b->setText(QStringLiteral("+ ") + qs(t));
        b->setAutoRaise(true);
        b->setToolTip(pub("Add this tag"));
        theme::style(b, "QToolButton { border: 1px solid {border}; border-radius: 8px; padding: 0 5px; }");
        connect(b, &QToolButton::clicked, this, [this, t] {
            readWidgets();
            listing_.tags.push_back(t);
            QStringList l;
            for (const auto& x : listing_.tags) l << qs(x);
            loading_ = true;
            tags_->setText(l.join(", "));
            loading_ = false;
            // The button goes away with the list: rebuild it after this click.
            QTimer::singleShot(0, this, &PublishPanel::updateTagSuggestions);
            scheduleCommit();
            scheduleCheck();
        });
        row->addWidget(b);
    }
}

// What a licence allows, as pictures with a tick or a cross; the words are below.
void showRights(QWidget* host, const QList<std::pair<ui::Figure, QString>>& rights) {
    while (QLayoutItem* it = host->layout()->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    for (const auto& [figure, text] : rights) {
        auto* w = new QWidget(host);
        auto* v = new QVBoxLayout(w);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(2);
        auto* f = new ui::FigureView(figure, nullptr, w, QSize(84, 54));
        f->setToolTip(text);
        v->addWidget(f, 0, Qt::AlignHCenter);
        auto* l = new QLabel(text, w);
        l->setWordWrap(true);
        l->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
        theme::style(l, "color: {strong};");
        QFont font = l->font();
        font.setPointSizeF(font.pointSizeF() * 0.9);
        l->setFont(font);
        v->addWidget(l, 1);
        w->setMinimumWidth(88);
        host->layout()->addWidget(w);
    }
}

void PublishPanel::updateLicenseText() {
    const auto* lic = publish::findLicense(ss(license_->currentData().toString()));
    if (!lic) {
        licenseText_->clear();
        return;
    }
    QList<std::pair<ui::Figure, QString>> rights{
        {ui::figures::permission("share", lic->redistribution), lic->redistribution ? pub("Others may share the files") : pub("Others may not share the files")},
        {ui::figures::permission("change", lic->derivatives), lic->derivatives ? pub("may publish changed versions (remixes)") : pub("may not publish changed versions")},
        {ui::figures::permission("sell", lic->commercial), lic->commercial ? pub("may sell prints or the files") : pub("may not sell prints or the files")}};
    if (lic->shareAlike) rights.push_back({ui::figures::picture("same-terms"), pub("changed versions must use the same licence")});
    if (lic->attribution) rights.push_back({ui::figures::picture("credit"), pub("they must credit you as the author")});
    showRights(licenseRights_, rights);
    QString text;
    if (lic->id == "ARR") text = pub("Others may download and print it for themselves, but not share, change or sell the files.");
    const auto* t = target();
    if (t && t->id != "generic") {
        const std::string label = t->licenseLabel(lic->id);
        text += (text.isEmpty() ? QString() : QStringLiteral("<br>")) + (label.empty() ? QStringLiteral("<span style='color:%1'>%2</span>")
                                              .arg(theme::hex(theme::Role::Error), pub("%1 does not offer this licence.").arg(qs(t->name)))
                                        : pub("On %1 it is called \"%2\".").arg(qs(t->name), qs(label)));
    }
    text += QStringLiteral(" <a href='%1'>%2</a>").arg(qs(lic->url), pub("Full text"));
    licenseText_->setText(text);
    licenseText_->setOpenExternalLinks(true);
}

void PublishPanel::updateCounters() {
    const auto* t = target();
    auto count = [&](QLabel* label, const QString& text, const char* key) {
        const publish::FieldRule* r = t ? t->field(key) : nullptr;
        const int n = int(text.size());
        if (r && r->maxLength > 0) {
            label->setText(QStringLiteral("%1 / %2").arg(n).arg(r->maxLength));
            theme::style(label, n > r->maxLength ? "color: {error};" : "color: {subtle};");
        } else {
            label->setText(QString::number(n));
            theme::style(label, "color: {subtle};");
        }
    };
    count(titleCount_, title_->text(), "title");
    count(summaryCount_, summary_->toPlainText(), "summary");
}

// ----- the pictures page -----

QWidget* PublishPanel::createPicturesPage() {
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 4, 6);
    v->setSpacing(ui::kGap);
    imageRules_ = new QLabel(page);
    imageRules_->setWordWrap(true);
    imageRules_->setTextFormat(Qt::RichText);
    v->addWidget(imageRules_);

    v->addWidget(heading(pub("Cover"), page));
    v->addWidget(hint(pub("The cover shows the part at its true size in a scene; the views (iso, front, top, back) and "
                          "a picture of the print orientation are made in the studio. Each picture is marked "
                          "\"3D render\", as the catalogues ask."),
                      page));
    scenes_ = new QButtonGroup(this);
    auto* scenesHost = new QWidget(page);
    auto* grid = ui::wrapping(scenesHost, 104);
    v->addWidget(scenesHost);
    QStringList ids{QStringLiteral("studio")};
    for (const auto& s : scenes::all()) ids << s.id;
    for (const QString& id : ids) {
        const scenes::Info* info = scenes::find(id);
        auto* b = new QToolButton(page);
        b->setIcon(QIcon(scenes::thumbnail(info ? id : QString(), QSize(148, 104))));
        b->setText(info ? scenes::label(*info) : pub("Studio"));
        ui::makeTile(b, {74, 52});
        b->setProperty("scene", id);
        b->setToolTip(info ? pub("Cover in the scene \"%1\", at the part's true size").arg(b->text())
                           : pub("Cover in the studio: the model alone on a soft floor"));
        ui::setTileText(b, b->text());
        scenes_->addButton(b);
        grid->addWidget(b);
    }
    scenes_->setExclusive(true);

    sizeBox_ = new QComboBox(page);
    for (const auto& s : renderSetSizes())
        sizeBox_->addItem(QStringLiteral("%1  (%2 x %3)").arg(QString::fromLatin1(s.id)).arg(s.size.width()).arg(s.size.height()),
                          s.size);
    addField(v, pub("Size"), sizeBox_, page);
    v->addWidget(heading(pub("Quality"), page));
    quality_ = new ui::ChoiceCards(page);
    quality_->add("48", pub("Draft"), ui::figures::picture("quality-1"), pub("Draft (fast)"));
    quality_->add("256", pub("Good"), ui::figures::picture("quality-2"));
    quality_->add("768", pub("Best"), ui::figures::picture("quality-3"), pub("Best (slow)"));
    quality_->setCurrent("256");
    quality_->setCompact(true);
    v->addWidget(quality_);
    auto* extras = new ui::ChoiceCards(page);
    extras->setExclusive(false);
    turntable_ = extras->add("turntable", pub("Turntable"), ui::figures::picture("spin"));
    extras->setCompact(true);
    turntable_->setToolTip(pub("Also a turntable (one turn around the model)") + "\n" + pub("A video and an animated GIF; the package takes them where the site accepts them"));
    v->addWidget(extras);
    mediaLabel_ = new QLabel(page);
    mediaLabel_->setWordWrap(true);
    mediaLabel_->setTextFormat(Qt::RichText);
    theme::style(mediaLabel_, "");
    v->addWidget(mediaLabel_);
    auto* rrow = new QHBoxLayout;
    renderButton_ = new QPushButton(pub("Make Renders"), page);
    renderButton_->setObjectName("publishRender");
    ui::makePrimary(renderButton_);
    stopButton_ = new QPushButton(pub("Stop"), page);
    stopButton_->setEnabled(false);
    rrow->addWidget(renderButton_);
    rrow->addWidget(stopButton_);
    rrow->addStretch(1);
    v->addLayout(rrow);
    renderProgress_ = new QProgressBar(page);
    renderProgress_->setVisible(false);
    v->addWidget(renderProgress_);
    connect(stopButton_, &QPushButton::clicked, this, [this] { stopRender_ = true; });
    connect(renderButton_, &QPushButton::clicked, this, [this] {
        RenderOptions o;
        if (auto* b = scenes_->checkedButton()) o.scene = b->property("scene").toString();
        o.size = sizeBox_->currentData().toSize();
        o.passes = quality_->current().toInt();
        o.turntable = turntable_->isChecked();
        o.turntableSamples = std::max(4, o.passes / 10);
        makeRenders(o);
    });
    if (w_->plugins_.renderers().empty()) {
        renderButton_->setEnabled(false);
        renderButton_->setToolTip(pub("Rendering needs the Render plugin (Settings > Plugins). Without renders the package gets simple drawn views."));
    }

    v->addWidget(heading(pub("Pictures in upload order"), page));
    v->addWidget(hint(pub("Drag to change the order. The cover comes first on the site."), page));
    images_w_ = new QListWidget(page);
    images_w_->setViewMode(QListView::ListMode);
    images_w_->setFlow(QListView::LeftToRight);
    images_w_->setWrapping(true);
    images_w_->setResizeMode(QListView::Adjust);
    images_w_->setIconSize(QSize(112, 102));
    images_w_->setGridSize(QSize(120, 110));
    images_w_->setUniformItemSizes(true);
    images_w_->setWordWrap(true);
    images_w_->setDragDropMode(QAbstractItemView::InternalMove);
    images_w_->setDefaultDropAction(Qt::MoveAction);
    images_w_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    images_w_->setMinimumHeight(260);
    images_w_->setContextMenuPolicy(Qt::CustomContextMenu);
    v->addWidget(images_w_);
    auto deferReorder = [this] { QTimer::singleShot(0, this, &PublishPanel::imagesReordered); };
    connect(images_w_->model(), &QAbstractItemModel::rowsMoved, this, deferReorder);
    connect(images_w_->model(), &QAbstractItemModel::rowsRemoved, this, deferReorder);

    auto* irow = new QHBoxLayout;
    auto* cover = new QPushButton(pub("Make Cover"), page);
    cover->setToolTip(pub("The selected picture goes first and becomes the cover"));
    auto* kind = new QPushButton(pub("Kind"), page);
    auto* kindMenu = new QMenu(kind);
    for (const char* kd : {"cover", "view", "orientation", "photo"}) {
        QAction* a = kindMenu->addAction(kindLabel(kd));
        connect(a, &QAction::triggered, this, [this, kd] {
            for (auto* it : images_w_->selectedItems()) {
                const int r = images_w_->row(it);
                if (r >= 0 && r < int(images_.size())) images_[r].kind = kd;
            }
            fillImages();
            scheduleCommit();
            scheduleCheck();
        });
    }
    kind->setMenu(kindMenu);
    auto* remove = new QPushButton(pub("Remove"), page);
    auto* photos = new QPushButton(pub("Add Print Photos..."), page);
    photos->setToolTip(pub("Photos of the real printed part: many sites ask for them"));
    irow->addWidget(cover);
    irow->addWidget(kind);
    irow->addWidget(remove);
    irow->addStretch(1);
    v->addLayout(irow);
    v->addWidget(photos, 0, Qt::AlignLeft);
    connect(cover, &QPushButton::clicked, this, [this] { setCover(images_w_->currentRow()); });
    connect(remove, &QPushButton::clicked, this, [this] {
        std::set<int> rows;
        for (auto* it : images_w_->selectedItems()) rows.insert(images_w_->row(it));
        for (auto it = rows.rbegin(); it != rows.rend(); ++it)
            if (*it >= 0 && *it < int(images_.size())) images_.erase(images_.begin() + *it);
        fillImages();
        scheduleCommit();
        scheduleCheck();
    });
    connect(photos, &QPushButton::clicked, this, [this] {
        const QStringList files = QFileDialog::getOpenFileNames(this, pub("Photos of the Print"), QString(),
                                                                pub("Pictures (*.png *.jpg *.jpeg *.webp)"));
        if (!files.isEmpty()) addPhotos(files);
    });
    connect(images_w_, &QListWidget::customContextMenuRequested, this, [this, kindMenu, cover, remove](const QPoint& pos) {
        if (!images_w_->itemAt(pos)) return;
        QMenu m;
        m.addAction(cover->text(), cover, &QPushButton::click);
        QMenu* km = m.addMenu(pub("Kind"));
        for (QAction* a : kindMenu->actions()) km->addAction(a);
        m.addAction(remove->text(), remove, &QPushButton::click);
        m.exec(images_w_->viewport()->mapToGlobal(pos));
    });
    v->addStretch(1);
    return page;
}

void PublishPanel::fillImages() {
    QSignalBlocker b(images_w_->model());
    images_w_->clear();
    for (const auto& im : images_) {
        auto* it = new QListWidgetItem(images_w_);
        // Pictures are large: keep a small copy per file and change time.
        static QHash<QString, QPixmap> thumbs;
        const QFileInfo fi(im.path);
        const QString key = im.path + QLatin1Char('|') + QString::number(fi.lastModified().toMSecsSinceEpoch());
        QPixmap pm = thumbs.value(key);
        if (pm.isNull() && fi.exists()) {
            QPixmap full(im.path);
            if (!full.isNull()) {
                pm = full.scaled(QSize(224, 168), Qt::KeepAspectRatio, Qt::SmoothTransformation);
                thumbs.insert(key, pm);
            }
        }
        // The picture with its kind written under it (a list in a wrapping
        // row puts item text beside the icon, so the caption is drawn in).
        QPixmap tile(images_w_->iconSize());
        tile.fill(Qt::transparent);
        {
            QPainter g(&tile);
            g.setRenderHint(QPainter::SmoothPixmapTransform);
            const QRect pic(0, 0, tile.width(), tile.height() - 18);
            if (!pm.isNull()) {
                const QPixmap s = pm.scaled(pic.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
                g.drawPixmap(pic.x() + (pic.width() - s.width()) / 2, pic.y() + (pic.height() - s.height()) / 2, s);
            } else {
                g.fillRect(pic.adjusted(4, 4, -4, -4), theme::color(theme::Role::Thumb));
            }
            QFont f = g.font();
            f.setPointSizeF(7.5);
            f.setBold(im.kind == "cover" || &im == &images_.front());
            g.setFont(f);
            g.setPen(theme::color(im.kind == "photo" ? theme::Role::Success : theme::Role::Text));
            const QString text = (&im == &images_.front() ? QString::fromUtf8("1 · ") : QString()) + kindLabel(im.kind);
            g.drawText(QRect(0, tile.height() - 17, tile.width(), 17), Qt::AlignCenter,
                       g.fontMetrics().elidedText(text, Qt::ElideRight, tile.width()));
        }
        it->setIcon(QIcon(tile));
        it->setToolTip(kindLabel(im.kind) + QStringLiteral("\n") + QDir::toNativeSeparators(im.path));
        it->setData(kPathRole, im.path);
        it->setData(kKindRole, im.kind);
        it->setData(kCaptionRole, im.caption);
        it->setFlags(it->flags() | Qt::ItemIsDragEnabled);
        if (!QFileInfo::exists(im.path)) it->setForeground(theme::color(theme::Role::Error));
    }
    updateImageRules();
}

void PublishPanel::imagesReordered() {
    if (images_w_->count() == 0 && !images_.empty() && loading_) return;
    std::vector<Image> next;
    for (int i = 0; i < images_w_->count(); ++i) {
        auto* it = images_w_->item(i);
        next.push_back({it->data(kPathRole).toString(), it->data(kKindRole).toString(), it->data(kCaptionRole).toString()});
    }
    if (next.size() != images_.size()) {
        // Removed rows are handled by the Remove button; a half-done drop waits for its end.
        if (next.size() < images_.size()) return;
    }
    bool same = next.size() == images_.size();
    for (std::size_t i = 0; same && i < next.size(); ++i) same = next[i].path == images_[i].path;
    if (same) return;
    images_ = std::move(next);
    // The first picture of a reordered list that has a cover elsewhere: the user moved it to the front on purpose.
    updateImageRules();
    scheduleCommit();
    scheduleCheck();
}

void PublishPanel::setCover(int row) {
    if (row < 0 || row >= int(images_.size())) return;
    // One cover: the others become views. A photo stays a photo (sites count
    // the photos), it just goes first.
    for (auto& im : images_)
        if (im.kind == "cover") im.kind = "view";
    Image c = images_[row];
    if (c.kind != "photo") c.kind = "cover";
    images_.erase(images_.begin() + row);
    images_.insert(images_.begin(), c);
    fillImages();
    images_w_->setCurrentRow(0);
    scheduleCommit();
    scheduleCheck();
}

void PublishPanel::updateMedia() {
    if (!mediaLabel_) return;
    const auto* t = target();
    QStringList lines;
    for (const auto& m : media_) {
        const bool gif = m.kind == "turntable-gif";
        const bool ok = t && (gif ? t->images.gifAllowed : t->images.videoAllowed);
        const QString name = QFileInfo(m.path).fileName();
        lines << QStringLiteral("<span style='color:%1'>%2</span> ")
                     .arg(theme::hex(ok ? theme::Role::Success : theme::Role::Warning), ok ? QString::fromUtf8("✔") : QString::fromUtf8("•")) +
                     (gif ? pub("Animated GIF %1") : pub("Video %1")).arg(name) + QStringLiteral(": ") +
                     (ok ? pub("goes into the package") : gif ? pub("the site does not take GIFs, left out") : pub("the site does not take videos, left out"));
    }
    mediaLabel_->setText(lines.join("<br>"));
    mediaLabel_->setVisible(!lines.isEmpty());
}

int PublishPanel::imageCount(const QString& kind) const {
    if (kind.isEmpty()) return int(images_.size());
    return int(std::count_if(images_.begin(), images_.end(), [&](const Image& i) { return i.kind == kind; }));
}

void PublishPanel::addPhotos(const QStringList& files) {
    for (const QString& f : files) {
        const QString path = QFileInfo(f).absoluteFilePath();
        if (std::any_of(images_.begin(), images_.end(), [&](const Image& i) { return i.path == path; })) continue;
        images_.push_back({path, QStringLiteral("photo"), QString()});
    }
    fillImages();
    scheduleCommit();
    scheduleCheck();
}

void PublishPanel::updateImageRules() {
    const auto* t = target();
    if (!t) return;
    const auto& r = t->images;
    const int photos = imageCount("photo");
    const int total = imageCount();
    auto mark = [](bool ok) {
        return QStringLiteral("<span style='color:%1'>%2</span>")
            .arg(theme::hex(ok ? theme::Role::Success : theme::Role::Error), ok ? QString::fromUtf8("✔") : QString::fromUtf8("✖"));
    };
    QStringList lines;
    lines << QStringLiteral("<b>%1</b>").arg(pub("What %1 asks for").arg(t->id == "generic" ? pub("any site") : qs(t->name)));
    if (r.min > 0) lines << mark(total >= r.min) + " " + pub("at least %1 pictures (now %2)").arg(r.min).arg(total);
    if (r.minPhotos > 0)
        lines << (r.minPhotosAdvice ? QString::fromUtf8("<span style='color:%1'>•</span>").arg(theme::hex(theme::Role::Warning))
                                    : mark(photos >= r.minPhotos)) +
                     " " +
                     (r.minPhotosAdvice ? pub("%1 real photos of the print recommended (now %2)")
                                        : pub("%1 real photos of the print needed (now %2)"))
                         .arg(r.minPhotos)
                         .arg(photos);
    if (r.minWidth > 0) lines << QString::fromUtf8("• ") + pub("at least %1 x %2 pixels").arg(r.minWidth).arg(r.minHeight);
    if (!r.aspect.empty()) lines << QString::fromUtf8("• ") + pub("shape %1 preferred").arg(qs(r.aspect));
    if (r.max > 0) lines << mark(total <= r.max) + " " + pub("at most %1 pictures").arg(r.max);
    if (!r.rendersAllowed) lines << QString::fromUtf8("• ") + pub("renders are not accepted: use photos");
    if (!r.aiImagesAllowed) lines << QString::fromUtf8("• ") + pub("no AI-made pictures (renders of the model are fine)");
    if (total == 0) lines << QString::fromUtf8("• ") + pub("without pictures the package gets four simple drawn views");
    imageRules_->setText(lines.join("<br>"));
    updateMedia();
}

bool PublishPanel::makeRenders(const RenderOptions& o) {
    if (rendering_ || !w_->renderPanel_ || w_->plugins_.renderers().empty()) return false;
    flush();
    rendering_ = true;
    stopRender_ = false;
    renderButton_->setEnabled(false);
    stopButton_->setEnabled(true);
    renderProgress_->setVisible(true);
    renderProgress_->setRange(0, 0);
    RenderSetRequest rq;
    rq.scene = o.scene.isEmpty() ? QStringLiteral("studio") : o.scene;
    rq.size = o.size;
    rq.frames = o.passes;
    rq.turntable = o.turntable;
    rq.turntableFrames = o.turntableFrames;
    rq.turntableSamples = o.turntableSamples;
    rq.turntableSize = o.turntableSize;
    rq.outDir = QDir(baseFolder()).filePath("renders");
    rq.baseName = QStringLiteral("render");
    const RenderSetResult r = renderSet(*w_->renderPanel_, rq, [this](int done, int total, const QString& what) {
        renderProgress_->setRange(0, total);
        renderProgress_->setValue(done);
        renderProgress_->setFormat(pub("%1 of %2: %3").arg(done).arg(total).arg(what));
        return !stopRender_;
    });
    rendering_ = false;
    renderButton_->setEnabled(true);
    stopButton_->setEnabled(false);
    renderProgress_->setVisible(false);
    // The new renders replace the old ones; photos stay where they are, after the renders.
    std::vector<Image> next, media;
    for (const auto& f : r.files) {
        QString kind;
        if (f.kind == "cover") kind = "cover";
        else if (f.kind.startsWith("view-")) kind = "view";
        else if (f.kind == "orientation") kind = "orientation";
        else if (f.kind == "turntable-video" || f.kind == "turntable-gif") media.push_back({f.path, f.kind, QString()});
        if (!kind.isEmpty()) next.push_back({f.path, kind, QString()});
    }
    if (o.turntable && !stopRender_) {
        media_ = std::move(media);
        updateMedia();
        scheduleCommit();
    }
    if (!next.empty()) {
        for (const auto& im : images_)
            if (im.kind == "photo") next.push_back(im);
        images_ = std::move(next);
        fillImages();
        scheduleCommit();
        scheduleCheck();
    }
    if (!r.warnings.isEmpty()) w_->statusBar()->showMessage(r.warnings.join("; "), 8000);
    return r.ok && !stopRender_;
}

// ----- the sources page -----

QWidget* PublishPanel::createSourcesPage() {
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 4, 6);
    v->setSpacing(ui::kGap);
    v->addWidget(heading(pub("Imported parts and their licences"), page));
    v->addWidget(hint(pub("Parts that came from somewhere else decide what your listing may allow: a part that may not be "
                          "shared stays out of the files, a non-commercial part forbids selling. Double-click a row to "
                          "say where it is from."),
                      page));
    sources_ = new QTreeWidget(page);
    sources_->setHeaderLabels({pub("Part"), pub("Source"), pub("Licence"), pub("Use")});
    sources_->setRootIsDecorated(false);
    sources_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    sources_->header()->setStretchLastSection(false);
    sources_->header()->setMinimumSectionSize(40);
    sources_->setMinimumHeight(180);
    v->addWidget(sources_);
    connect(sources_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it) {
        editSource(sources_->indexOfTopLevelItem(it));
    });
    auto* buttons = new QWidget(page);
    auto* row = ui::wrapping(buttons);
    auto* edit = new QPushButton(pub("Where Is It From?..."), page);
    auto* add = new QPushButton(pub("Add a Source..."), page);
    add->setToolTip(pub("A part you rebuilt from somebody's drawing or model"));
    auto* remove = new QPushButton(pub("Remove"), page);
    row->addWidget(edit);
    row->addWidget(add);
    row->addWidget(remove);
    v->addWidget(buttons);
    connect(edit, &QPushButton::clicked, this, [this] { editSource(sources_->indexOfTopLevelItem(sources_->currentItem())); });
    connect(add, &QPushButton::clicked, this, [this] { editSource(-1); });
    connect(remove, &QPushButton::clicked, this, [this] {
        auto* it = sources_->currentItem();
        if (!it) return;
        const int entry = it->data(0, kIssueRole).toInt();
        auto entries = publish::readProvenance(w_->doc_);
        if (entry < 0 || entry >= int(entries.size())) return;
        entries.erase(entries.begin() + entry);
        setSources(entries, pub("Remove part source"));
    });
    v->addStretch(1);
    return page;
}

void PublishPanel::fillSources() {
    sources_->clear();
    const auto entries = publish::readProvenance(w_->doc_);
    std::set<std::string> recorded;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto& e = entries[i];
        recorded.insert(e.featureId);
        const auto t = publish::effectiveTerms(e);
        const auto* known = publish::findKnownSource(e.source);
        QString use = e.usage == "reference" ? pub("for fitting") : e.usage == "included" ? pub("as is") : pub("changed");
        auto* it = new QTreeWidgetItem(sources_, {qs(e.title.empty() ? e.featureId : e.title),
                                                  known ? publishSourceShortName(*known) : qs(e.source),
                                                  t.licenseId.empty() ? (t.known ? pub("source's terms") : pub("unknown"))
                                                                      : qs(t.licenseId),
                                                  use});
        it->setData(0, kIssueRole, int(i));
        it->setData(0, kPathRole, qs(e.featureId));
        it->setToolTip(0, qs(t.text));
        if (!t.known) it->setIcon(0, severityIcon(publish::Severity::Warning));
        else if (!t.redistribution && e.usage != "reference") it->setIcon(0, severityIcon(publish::Severity::Error));
    }
    // Imports without a recorded source.
    for (const auto& f : w_->doc_.features())
        if (f.type == "import" && !recorded.count(f.id)) {
            auto* it = new QTreeWidgetItem(sources_, {qs(f.name), pub("not recorded"), QString(), QString()});
            it->setData(0, kIssueRole, -1);
            it->setData(0, kPathRole, qs(f.id));
            it->setIcon(0, severityIcon(publish::Severity::Info));
            it->setToolTip(0, pub("Double-click to say where this imported part comes from"));
            for (int c = 0; c < 4; ++c) it->setForeground(c, theme::color(theme::Role::Muted));
        }
    for (int c = 1; c < 4; ++c) sources_->resizeColumnToContents(c);
}

bool PublishPanel::editSource(int row) {
    auto entries = publish::readProvenance(w_->doc_);
    publish::ProvenanceEntry e;
    int index = -1;
    if (row >= 0 && row < sources_->topLevelItemCount()) {
        auto* it = sources_->topLevelItem(row);
        index = it->data(0, kIssueRole).toInt();
        if (index >= 0 && index < int(entries.size())) e = entries[index];
        else {
            index = -1;
            e.featureId = ss(it->data(0, kPathRole).toString());
            e.title = ss(it->text(0));
        }
    }
    ProvenanceDialog dlg(e, false, this);
    if (dlg.exec() != QDialog::Accepted) return false;
    if (index >= 0) entries[index] = dlg.entry();
    else entries.push_back(dlg.entry());
    setSources(entries, pub("Edit part source"));
    return true;
}

void PublishPanel::setSources(const std::vector<publish::ProvenanceEntry>& entries, const QString& label) {
    flush();
    writing_ = true;
    {
        core::UndoTransaction t(w_->undo_, ss(label));
        publish::writeProvenance(w_->doc_, entries);
    }
    writing_ = false;
    w_->setModified(true);
    w_->updateActions();
    fillSources();
    scheduleCheck();
}

// ----- the check and build page -----

QWidget* PublishPanel::createCheckPage() {
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 4, 6);
    v->setSpacing(ui::kGap);
    v->addWidget(heading(pub("Check against the site's rules"), page));
    v->addWidget(hint(pub("Red: the site will refuse it. Orange: worth fixing. Blue: for your information. "
                          "The Fix button goes where it can be fixed."),
                      page));
    issues_ = new QWidget(page);
    issues_->setObjectName("publishIssues");
    issuesLayout_ = new QVBoxLayout(issues_);
    issuesLayout_->setContentsMargins(0, 2, 0, 2);
    issuesLayout_->setSpacing(4);
    v->addWidget(issues_);

    v->addWidget(heading(pub("Build the package"), page));
    v->addWidget(hint(pub("A folder with the model files (3MF, STL per part, STEP), the pictures in upload order, the "
                          "listing text, a print card, the licence and the parts list."),
                      page));
    auto* orow = new QHBoxLayout;
    outEdit_ = new QLineEdit(page);
    outEdit_->setToolTip(pub("The package folder"));
    auto* browse = new QPushButton(pub("Browse..."), page);
    orow->addWidget(outEdit_, 1);
    orow->addWidget(browse);
    v->addWidget(new QLabel(pub("Folder"), page));
    v->addLayout(orow);
    connect(browse, &QPushButton::clicked, this, &PublishPanel::browseOutput);
    connect(outEdit_, &QLineEdit::editingFinished, this, [this] {
        if (loading_) return;
        outDir_ = outEdit_->text().trimmed();
        scheduleCommit();
    });
    zipBox_ = new QCheckBox(pub("Also one ZIP file with everything"), page);
    connect(zipBox_, &QCheckBox::toggled, this, [this](bool on) {
        if (loading_) return;
        zip_ = on;
        scheduleCommit();
    });
    v->addWidget(zipBox_);
    auto* brow = new QHBoxLayout;
    buildButton_ = new QPushButton(pub("Build Package"), page);
    buildButton_->setObjectName("publishBuild");
    buildButton_->setDefault(true);
    ui::makePrimary(buildButton_);
    brow->addWidget(buildButton_);
    brow->addStretch(1);
    v->addLayout(brow);
    connect(buildButton_, &QPushButton::clicked, this, [this] {
        outDir_ = outEdit_->text().trimmed();
        startBuild(outDir_, zipBox_->isChecked());
    });
    auto* prow = new QHBoxLayout;
    buildProgress_ = new QProgressBar(page);
    buildProgress_->setRange(0, 0);
    buildProgress_->setVisible(false);
    cancelBuild_ = new QPushButton(pub("Stop"), page);
    cancelBuild_->setToolTip(pub("Stop the build; the files written so far stay in the folder"));
    cancelBuild_->setVisible(false);
    connect(cancelBuild_, &QPushButton::clicked, this, [this] {
        if (stopBuild_) stopBuild_->store(true);
    });
    prow->addWidget(buildProgress_, 1);
    prow->addWidget(cancelBuild_);
    v->addLayout(prow);
    buildResult_ = new QLabel(page);
    buildResult_->setWordWrap(true);
    v->addWidget(buildResult_);
    auto* rrow = new QHBoxLayout;
    uploadButton_ = new QPushButton(pub("Upload Helper..."), page);
    uploadButton_->setToolTip(pub("The site's upload page, each field with a Copy button and the files to drag onto the form"));
    uploadButton_->setEnabled(false);
    openFolder_ = new QPushButton(pub("Open Folder"), page);
    openFolder_->setEnabled(false);
    rrow->addWidget(uploadButton_);
    rrow->addWidget(openFolder_);
    rrow->addStretch(1);
    v->addLayout(rrow);
    connect(uploadButton_, &QPushButton::clicked, this, &PublishPanel::showUploadHelper);
    connect(openFolder_, &QPushButton::clicked, this, [this] {
        if (result_) QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdWString(result_->dir.wstring())));
    });
    v->addStretch(1);
    return page;
}

void PublishPanel::browseOutput() {
    const QString dir = QFileDialog::getExistingDirectory(this, pub("Package Folder"), outEdit_->text());
    if (dir.isEmpty()) return;
    outEdit_->setText(QDir(dir).filePath(target_));
    outDir_ = outEdit_->text();
    scheduleCommit();
}

std::vector<publish::ImageInput> PublishPanel::imageInputs() const {
    std::vector<publish::ImageInput> out;
    for (const auto& im : images_) {
        publish::ImageInput in;
        in.path = std::filesystem::path(im.path.toStdWString());
        in.kind = ss(im.kind);
        in.caption = ss(im.caption);
        out.push_back(in);
    }
    for (const auto& m : media_) {
        publish::ImageInput in;
        in.path = std::filesystem::path(m.path.toStdWString());
        in.kind = ss(m.kind);
        out.push_back(in);
    }
    return out;
}

publish::CheckReport PublishPanel::check() {
    checkTimer_->stop();
    readWidgets();
    publish::CheckOptions co;
    co.documentPath = std::filesystem::path(documentPath().toStdWString());
    const bool haveView = std::any_of(images_.begin(), images_.end(), [](const Image& i) { return i.kind != "photo"; });
    co.plannedRenders = haveView ? 0 : 4;
    co.stepAvailable = w_->plugins_.findExporter(".step") != nullptr;
    publish::Listing l = listing_;
    l.photos.clear();  // the photos are among the images
    publish::CheckReport report;
    try {
        report = publish::checkListing(w_->model_, l, *target(), imageInputs(), co);
    } catch (const std::exception& e) {
        report.issues.push_back({publish::Severity::Error, "check.failed", e.what(), ""});
    }
    showReport(report);
    return report;
}

void PublishPanel::showReport(const publish::CheckReport& report) {
    while (QLayoutItem* it = issuesLayout_->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    int errors = 0, warnings = 0;
    std::vector<publish::Issue> sorted = report.issues;
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return int(a.severity) > int(b.severity); });
    for (const auto& i : sorted) {
        if (i.severity == publish::Severity::Error) ++errors;
        if (i.severity == publish::Severity::Warning) ++warnings;
        // One row: the mark, a plain headline with the library's sentence
        // (the details) under it, and a button to where it can be fixed.
        auto* row = new QWidget(issues_);
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        auto* icon = new QLabel(row);
        icon->setPixmap(severityIcon(i.severity).pixmap(14, 14));
        icon->setAlignment(Qt::AlignTop);
        h->addWidget(icon, 0, Qt::AlignTop);
        auto* texts = new QVBoxLayout;
        texts->setSpacing(0);
        auto* head = new QLabel(publishIssueHeadline(i), row);
        head->setWordWrap(true);
        texts->addWidget(head);
        if (const QString text = publishIssueText(i); !text.isEmpty() && text != publishIssueHeadline(i)) {
            auto* detail = new QLabel(text, row);
            detail->setWordWrap(true);
            theme::style(detail, "color: {muted};");
            texts->addWidget(detail);
        }
        h->addLayout(texts, 1);
        const bool fixable = i.code.rfind("field.", 0) == 0 || i.code.rfind("tags.", 0) == 0 ||
                             i.code.rfind("image", 0) == 0 || i.code.rfind("license.", 0) == 0 ||
                             i.code.rfind("provenance.", 0) == 0 || i.code.rfind("listing.", 0) == 0 ||
                             i.code.rfind("variant.", 0) == 0;
        if (fixable && i.severity != publish::Severity::Info) {
            auto* fix = new QPushButton(pub("Fix"), row);
            fix->setToolTip(pub("Go to where this can be fixed"));
            const publish::Issue copy = i;
            connect(fix, &QPushButton::clicked, this, [this, copy] { fixIssue(copy); });
            h->addWidget(fix, 0, Qt::AlignTop);
        }
        issuesLayout_->addWidget(row);
    }
    if (report.issues.empty()) issuesLayout_->addWidget(new QLabel(pub("Nothing to fix"), issues_));
    QString text;
    if (errors) text = QString::fromUtf8("✖ ") + pub("%n problem(s) the site will refuse", nullptr, errors);
    else text = QString::fromUtf8("✔ ") + pub("Ready for %1").arg(target()->id == "generic" ? pub("any site") : qs(target()->name));
    if (warnings) text += QStringLiteral(", ") + pub("%n warning(s)", nullptr, warnings);
    status_->setText(text);
    status_->setVisible(!text.isEmpty());
    theme::style(status_, errors ? "QPushButton { text-align: left; padding: 2px 4px; color: {error}; font-weight: bold; }"
                                 : "QPushButton { text-align: left; padding: 2px 4px; color: {success}; font-weight: bold; }");
    updateImageRules();
}

void PublishPanel::fixIssue(const publish::Issue& i) {
    const std::string& s = i.subject;
    QWidget* focus = nullptr;
    QString tab = "listing";
    if (i.code.rfind("image", 0) == 0) tab = "pictures";
    else if (i.code.rfind("provenance.", 0) == 0 || (i.code.rfind("license.", 0) == 0 && s != "license")) tab = "sources";
    else if (s == "title") focus = title_;
    else if (s == "summary") focus = summary_;
    else if (s == "description") focus = description_;
    else if (s == "tags") focus = tags_;
    else if (s == "category") focus = siteCategory_;
    else if (s == "license") focus = license_;
    else if (s == "price" || s == "paid") focus = paid_;
    else if (s == "aiAssisted") focus = ai_;
    else if (i.code.rfind("variant.", 0) == 0) focus = variants_;
    showTab(tab);
    if (focus) {
        focus->setFocus(Qt::OtherFocusReason);
        if (auto* scroll = qobject_cast<QScrollArea*>(tabs_->currentWidget())) scroll->ensureWidgetVisible(focus);
    }
}

void PublishPanel::scheduleCheck() {
    if (!loading_) checkTimer_->start();
}

void PublishPanel::startBuild(const QString& outDir, bool zip) {
    if (builder_->busy()) return;
    flush();
    const auto report = check();
    (void)report;
    QString dir = outDir.trimmed();
    if (dir.isEmpty()) dir = QDir(baseFolder()).filePath(target_);
    outEdit_->setText(dir);
    outDir_ = dir;
    zip_ = zip;
    publish::PackageOptions po;
    po.targetId = ss(target_);
    po.outDir = std::filesystem::path(dir.toStdWString());
    po.documentPath = std::filesystem::path(documentPath().toStdWString());
    po.zip = zip;
    po.images = imageInputs();
    po.generateViews = true;
    publish::Listing l = listing_;
    l.photos.clear();
    po.listing = l;
    if (sdk::IExporter* exporter = w_->plugins_.findExporter(".step")) {
        po.stepWriter = [exporter](const std::vector<kernel::Body>& bodies, const std::string& title,
                                   const std::filesystem::path& path) {
            std::vector<pluginhost::ExportMessage> messages;
            const bool ok = pluginhost::exportBodies(*exporter, bodies, title, path, "{}", messages);
            std::string text;
            for (const auto& m : messages) text += (text.empty() ? "" : "; ") + m.text;
            return ok ? std::string() : (text.empty() ? std::string("export failed") : text);
        };
    }
    stopBuild_ = std::make_shared<std::atomic<bool>>(false);
    auto stop = stopBuild_;
    QPointer<PublishPanel> self(this);
    po.progress = [stop, self](int done, int total, const std::string& step, const std::string& detail) {
        const QString what = publishStepText(step, detail);
        QMetaObject::invokeMethod(
            qApp,
            [self, done, total, what] {
                if (!self || !self->buildProgress_->isVisible()) return;
                self->buildProgress_->setRange(0, total);
                self->buildProgress_->setValue(done);
                self->buildProgress_->setFormat(QStringLiteral("%1 / %2").arg(done).arg(total));
                self->buildResult_->setText(what);
            },
            Qt::QueuedConnection);
        return !stop->load();
    };
    buildButton_->setEnabled(false);
    buildProgress_->setRange(0, 0);
    buildProgress_->setVisible(true);
    cancelBuild_->setVisible(true);
    buildResult_->setText(pub("Building the package..."));
    uploadButton_->setEnabled(false);
    openFolder_->setEnabled(false);
    // The worker gets its own copy of the design and builds it from scratch,
    // so the window stays free to use meanwhile.
    auto doc = std::make_shared<core::Document>(w_->doc_);
    const features::FeatureRegistry* registry = &w_->registry_;
    builder_->submit([this, doc, registry, po]() -> std::function<void()> {
        auto result = std::make_shared<publish::PackageResult>();
        try {
            features::Model model(*doc, *registry);
            model.recompute();
            *result = publish::buildPackage(model, po);
        } catch (const std::exception& e) {
            result->error = e.what();
        }
        return [this, result] { buildFinished(result); };
    });
}

bool PublishPanel::building() const { return builder_->busy(); }

void PublishPanel::stopBuild() {
    if (stopBuild_) stopBuild_->store(true);
}

void PublishPanel::buildFinished(std::shared_ptr<publish::PackageResult> result) {
    buildButton_->setEnabled(true);
    buildProgress_->setVisible(false);
    cancelBuild_->setVisible(false);
    if (result->cancelled) {
        buildResult_->setText(pub("Stopped. The files written so far are in the folder."));
        emit built(false);
        return;
    }
    result_ = *result;
    if (!result->ok()) {
        buildResult_->setText(QStringLiteral("<span style='color:%1'>%2</span>")
                                  .arg(theme::hex(theme::Role::Error), pub("The package could not be written: %1").arg(qs(result->error))));
        emit built(false);
        return;
    }
    int models = 0, pictures = 0;
    for (const auto& f : result->files) {
        if (f.kind == "model") ++models;
        if (f.kind == "image") ++pictures;
    }
    const QString dir = QDir::toNativeSeparators(QString::fromStdWString(result->dir.wstring()));
    QString text = pub("Done: %1 model files and %2 pictures in %3.").arg(models).arg(pictures).arg(dir);
    if (!result->zipPath.empty()) text += " " + pub("ZIP: %1").arg(QString::fromStdWString(result->zipPath.filename().wstring()));
    if (!result->report.ok()) text += " " + pub("The check still finds problems: see the list above.");
    buildResult_->setText(text);
    showReport(result->report);
    uploadButton_->setEnabled(true);
    openFolder_->setEnabled(true);
    w_->statusBar()->showMessage(pub("Package built: %1").arg(dir), 8000);
    emit built(true);
}

UploadHelper* PublishPanel::createUploadHelper() {
    if (!result_ || !result_->ok()) return nullptr;
    const auto* t = publish::findBuiltinTarget(result_->report.targetId.empty() ? ss(target_) : result_->report.targetId);
    return new UploadHelper(t ? *t : *target(), *result_, this);
}

void PublishPanel::showUploadHelper() {
    if (helper_) helper_->close();
    UploadHelper* h = createUploadHelper();
    if (!h) return;
    h->setAttribute(Qt::WA_DeleteOnClose);
    helper_ = h;
    h->show();  // modeless: the browser and the helper side by side
}

// ----- document <-> panel -----

publish::Json PublishPanel::appState() const {
    publish::Json images = publish::Json::array();
    for (const auto& im : images_) images.push_back({{"path", ss(im.path)}, {"kind", ss(im.kind)}, {"caption", ss(im.caption)}});
    publish::Json mediaJson = publish::Json::array();
    for (const auto& m : media_) mediaJson.push_back({{"path", ss(m.path)}, {"kind", ss(m.kind)}});
    return {{"target", ss(target_)}, {"images", images}, {"media", mediaJson}, {"outDir", ss(outDir_)}, {"zip", zip_}};
}

void PublishPanel::load() {
    const std::filesystem::path path(documentPath().toStdWString());
    listing_ = publish::withDefaults(publish::readListing(w_->doc_), w_->model_, path);
    const auto app = w_->doc_.extra("publish-app");
    images_.clear();
    media_.clear();
    target_ = QStringLiteral("printables");
    outDir_.clear();
    zip_ = true;
    if (app.is_object()) {
        target_ = qs(app.value("target", std::string("printables")));
        outDir_ = qs(app.value("outDir", std::string()));
        if (app.contains("media") && app["media"].is_array())
            for (const auto& m : app["media"])
                if (m.is_object())
                    media_.push_back({qs(m.value("path", std::string())), qs(m.value("kind", std::string("turntable-video"))), QString()});
        zip_ = app.value("zip", true);
        if (app.contains("images") && app["images"].is_array())
            for (const auto& im : app["images"])
                if (im.is_object())
                    images_.push_back({qs(im.value("path", std::string())), qs(im.value("kind", std::string("view"))),
                                       qs(im.value("caption", std::string()))});
    }
    // Photos stored by the command line that the panel does not list yet.
    const QDir base = path.empty() ? QDir() : QFileInfo(documentPath()).absoluteDir();
    for (const auto& p : listing_.photos) {
        const QString abs = QDir::isAbsolutePath(qs(p)) ? qs(p) : base.filePath(qs(p));
        if (std::none_of(images_.begin(), images_.end(), [&](const Image& i) { return i.path == abs; }))
            images_.push_back({abs, QStringLiteral("photo"), QString()});
    }
    if (!publish::findBuiltinTarget(ss(target_))) target_ = QStringLiteral("printables");
    loaded_ = true;
    dirty_ = false;
    fill();
}

void PublishPanel::fill() {
    loading_ = true;
    targetBox_->setCurrentIndex(std::max(0, targetBox_->findData(target_)));
    auto setText = [](QPlainTextEdit* e, const std::string& s) {
        if (e->toPlainText() != qs(s)) e->setPlainText(qs(s));
    };
    if (title_->text() != qs(listing_.title)) title_->setText(qs(listing_.title));
    setText(summary_, listing_.summary);
    setText(description_, listing_.description);
    QStringList tags;
    for (const auto& t : listing_.tags) tags << qs(t);
    tags_->setText(tags.join(", "));
    category_->setCurrentIndex(std::max(0, category_->findData(qs(listing_.category))));
    const auto sc = listing_.siteCategories.find(ss(target_));
    siteCategory_->setText(sc != listing_.siteCategories.end() ? qs(sc->second) : QString());
    author_->setText(qs(listing_.author));
    const auto* lic = publish::findLicense(listing_.license);
    license_->setCurrentIndex(std::max(0, license_->findData(lic ? qs(lic->id) : QString("CC-BY-4.0"))));
    material_->setCurrentText(qs(listing_.print.material));
    layer_->setValue(listing_.print.layerHeight);
    perimeters_->setValue(listing_.print.perimeters);
    infill_->setValue(int(std::lround(listing_.print.infill)));
    nozzle_->setValue(listing_.print.nozzle);
    supports_->setChecked(listing_.print.supports);
    supportsWhere_->setText(qs(listing_.print.supportsWhere));
    supportsWhere_->setEnabled(listing_.print.supports);
    printer_->setText(qs(listing_.print.printer));
    orientation_->setText(qs(listing_.print.orientation));
    setText(assembly_, listing_.assemblyNotes);
    ai_->setChecked(listing_.aiAssisted);
    paid_->setChecked(listing_.paid);
    price_->setValue(listing_.price);
    price_->setEnabled(listing_.paid);
    currency_->setText(qs(listing_.currency));
    currency_->setEnabled(listing_.paid);
    outEdit_->setText(outDir_.isEmpty() ? QDir::toNativeSeparators(QDir(baseFolder()).filePath(target_)) : outDir_);
    zipBox_->setChecked(zip_);
    // The scene of the design's own render settings, else the desk.
    const auto render = w_->doc_.extra("render");
    const QString scene = render.is_object() ? qs(render.value("scene", std::string())) : QString();
    const QString want = scene.isEmpty() ? QStringLiteral("desk") : scene;
    for (auto* b : scenes_->buttons())
        if (b->property("scene").toString() == want) b->setChecked(true);
    fillVariants();
    fillImages();
    fillSources();
    loading_ = false;
    updateRules();
    updateLicenseText();
    updateCounters();
    updateTagSuggestions();
    scheduleCheck();
}

void PublishPanel::readWidgets() {
    if (!loaded_) return;
    listing_.title = ss(title_->text().trimmed());
    listing_.summary = ss(summary_->toPlainText().trimmed());
    listing_.description = ss(description_->toPlainText());
    listing_.tags.clear();
    for (const QString& t : tags_->text().split(',', Qt::SkipEmptyParts))
        if (!t.trimmed().isEmpty()) listing_.tags.push_back(ss(t.trimmed()));
    listing_.category = ss(category_->currentData().toString());
    const QString site = siteCategory_->text().trimmed();
    if (site.isEmpty()) listing_.siteCategories.erase(ss(target_));
    else listing_.siteCategories[ss(target_)] = ss(site);
    listing_.author = ss(author_->text().trimmed());
    listing_.license = ss(license_->currentData().toString());
    listing_.print.material = ss(material_->currentText().trimmed());
    listing_.print.layerHeight = layer_->value();
    listing_.print.perimeters = perimeters_->value();
    listing_.print.infill = infill_->value();
    listing_.print.nozzle = nozzle_->value();
    listing_.print.supports = supports_->isChecked();
    listing_.print.supportsWhere = ss(supportsWhere_->text().trimmed());
    listing_.print.printer = ss(printer_->text().trimmed());
    listing_.print.orientation = ss(orientation_->text().trimmed());
    listing_.assemblyNotes = ss(assembly_->toPlainText().trimmed());
    listing_.aiAssisted = ai_->isChecked();
    listing_.paid = paid_->isChecked();
    listing_.price = price_->value();
    listing_.currency = ss(currency_->text().trimmed());
}

void PublishPanel::scheduleCommit() {
    if (loading_ || !loaded_) return;
    dirty_ = true;
    commitTimer_->start();
}

void PublishPanel::flush() {
    if (dirty_) commit();
}

void PublishPanel::commit() {
    commitTimer_->stop();
    if (!dirty_ || !loaded_) return;
    dirty_ = false;
    readWidgets();
    // The listing keeps the photo paths too, for the command line.
    listing_.photos.clear();
    for (const auto& im : images_)
        if (im.kind == "photo") listing_.photos.push_back(ss(im.path));
    const auto app = appState();
    if (publish::hasListing(w_->doc_) && publish::readListing(w_->doc_) == listing_ && w_->doc_.extra("publish-app") == app)
        return;
    writing_ = true;
    try {
        core::UndoTransaction t(w_->undo_, ss(pub("Edit listing")));
        publish::writeListing(w_->doc_, listing_);
        w_->doc_.setExtra("publish-app", app);
    } catch (...) {
    }
    writing_ = false;
    w_->setModified(true);
    w_->updateActions();
}

void PublishPanel::documentChanged() {
    if (writing_) return;
    if (!isVisible() && !loaded_) return;
    commitTimer_->stop();
    dirty_ = false;
    if (!isVisible()) {
        loaded_ = false;  // read again when shown
        return;
    }
    // A modelling step does not touch the listing: only the check follows it.
    const auto stored = publish::withDefaults(publish::readListing(w_->doc_), w_->model_,
                                              std::filesystem::path(documentPath().toStdWString()));
    if (loaded_ && stored == listing_ && w_->doc_.extra("publish-app") == appState()) {
        fillSources();
        scheduleCheck();
        return;
    }
    load();
}

void PublishPanel::activate() {
    if (!loaded_) load();
    else scheduleCheck();
}

void PublishPanel::showTab(const QString& id) {
    for (int i = 0; i < 4; ++i)
        if (id == kTabs[i]) tabs_->setCurrentIndex(i);
}

QString PublishPanel::currentTab() const {
    const int i = tabs_->currentIndex();
    return i >= 0 && i < 4 ? QString(kTabs[i]) : QString();
}

void PublishPanel::setTarget(const QString& id) {
    const int i = targetBox_->findData(id);
    if (i < 0) return;
    targetBox_->setCurrentIndex(i);
    emit targetBox_->activated(i);
}

void PublishPanel::setFieldText(const QString& key, const QString& value) {
    if (key == "title") title_->setText(value);
    else if (key == "summary") summary_->setPlainText(value);
    else if (key == "description") description_->setPlainText(value);
    else if (key == "tags") tags_->setText(value);
    else if (key == "author") author_->setText(value);
    else if (key == "assembly") assembly_->setPlainText(value);
    else if (key == "category") category_->setCurrentIndex(std::max(0, category_->findData(value)));
    else if (key == "license") {
        const auto* lic = publish::findLicense(ss(value));
        license_->setCurrentIndex(std::max(0, license_->findData(lic ? qs(lic->id) : value)));
        updateLicenseText();
    }
    readWidgets();
    updateCounters();
    scheduleCommit();
    scheduleCheck();
}

void PublishPanel::draftDescription() {
    readWidgets();
    const std::string text = publish::draftDescription(w_->model_, listing_);
    description_->setPlainText(qs(text));  // textChanged writes it
    readWidgets();
    scheduleCommit();
}

void PublishPanel::updateRules() {
    const auto* t = target();
    if (!t) return;
    QStringList lines;
    if (t->id == "generic") {
        lines << pub("A folder (and ZIP) for any site: 3MF, STL and STEP files, pictures, listing text, print card and licence.");
    } else {
        QStringList files;
        for (const auto& f : t->files.include) files << QString::fromStdString(f).toUpper();
        lines << pub("<b>%1</b> gets %2 files.").arg(qs(t->name), files.join(", "));
        QStringList pics;
        if (t->images.min > 0) pics << pub("at least %n picture(s)", nullptr, t->images.min);
        if (t->images.minPhotos > 0)
            pics << (t->images.minPhotosAdvice ? pub("%n real photo(s) of the print recommended", nullptr, t->images.minPhotos)
                                               : pub("%n real photo(s) of the print required", nullptr, t->images.minPhotos));
        if (!t->images.aspect.empty()) pics << pub("%1 shape").arg(qs(t->images.aspect));
        if (!pics.isEmpty()) lines << pub("Pictures: %1.").arg(pics.join(", "));
        if (t->files.threeMfProfile) lines << pub("It wants a 3MF project with a slicer print profile: slice the 3MF once and save it as a project.");
        if (t->files.maxFileMB > 0) lines << pub("Files up to %1 MB each.").arg(t->files.maxFileMB);
        if (!t->paidSupported) lines << pub("Free models only here.");
        if (!t->checked.empty()) lines << QStringLiteral("<span style='color:%1'>%2</span>")
                                              .arg(theme::hex(theme::Role::Subtle), pub("Rules checked %1; sites change them, so look at the form too.")
                                                                                         .arg(qs(t->checked.substr(0, 10))));
    }
    rules_->setText(lines.join("<br>"));
    QStringList notes;
    for (std::size_t k = 0; k < t->notes.size(); ++k)
        notes << QString::fromUtf8("• ") + publishSiteText(*t, "notes", t->notes[k], int(k));
    for (std::size_t k = 0; k < t->images.rules.size(); ++k)
        notes << QString::fromUtf8("• ") + publishSiteText(*t, "rules", t->images.rules[k], int(k));
    rules_->setToolTip(notes.join("\n"));
    // The site's own category applies to the chosen site.
    loading_ = true;
    const auto sc = listing_.siteCategories.find(ss(target_));
    siteCategory_->setText(sc != listing_.siteCategories.end() ? qs(sc->second) : QString());
    siteCategory_->setPlaceholderText(pub("The category on %1, if you know it").arg(t->id == "generic" ? pub("the site") : qs(t->name)));
    if (outDir_.isEmpty()) outEdit_->setText(QDir::toNativeSeparators(QDir(baseFolder()).filePath(target_)));
    loading_ = false;
}

}  // namespace modeler::app
