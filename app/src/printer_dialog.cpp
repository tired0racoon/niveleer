// SPDX-License-Identifier: MIT
#include "printer_dialog.h"

#include "panel_figures.h"
#include "print_text.h"
#include "theme.h"

#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

namespace modeler::app {

namespace {

constexpr int kIdRole = Qt::UserRole + 1;

const char* folderOf(ProfilesDialog::Kind k) {
    return k == ProfilesDialog::Printers ? "printers" : k == ProfilesDialog::Materials ? "materials" : "processes";
}

QString qs(const std::string& s) { return QString::fromStdString(s); }

QDoubleSpinBox* number(double lo, double hi, int decimals, const char* suffix, double step = 1) {
    auto* b = new QDoubleSpinBox;
    b->setRange(lo, hi);
    b->setDecimals(decimals);
    b->setSingleStep(step);
    if (*suffix) b->setSuffix(" " + pt(suffix));
    b->setKeyboardTracking(false);
    return b;
}

QSpinBox* integer(int lo, int hi) {
    auto* b = new QSpinBox;
    b->setRange(lo, hi);
    b->setKeyboardTracking(false);
    return b;
}

template <class P>
P* findIn(std::vector<P>& v, const std::string& id) {
    auto it = std::find_if(v.begin(), v.end(), [&](const P& p) { return p.id == id; });
    return it == v.end() ? nullptr : &*it;
}

void swatch(QPushButton* b, const QString& color) {
    QPixmap pm(28, 14);
    pm.fill(QColor(color));
    b->setIcon(QIcon(pm));
    b->setIconSize(pm.size());
    b->setText(color.toUpper());
}

QIcon smallPicture(const std::function<void(QPainter&, const QRectF&)>& paint) {
    QPixmap pm(60, 44);
    pm.setDevicePixelRatio(2);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    paint(p, QRectF(0, 0, 30, 22));
    p.end();
    return ui::pictureIcon(pm);
}

}  // namespace

ProfilesDialog::ProfilesDialog(const QString& userDir, const std::string& printerId, const std::string& materialId,
                               const std::string& processId, QWidget* parent)
    : QDialog(parent), userDir_(userDir) {
    setWindowTitle(pt("Printer and Material Profiles"));
    setObjectName("printProfilesDialog");
    chosen_[Printers] = printerId;
    chosen_[Materials] = materialId;
    chosen_[Processes] = processId;
    lib_ = print::ProfileLibrary::load({}, userDir_.toStdWString());
    if (chosen_[Printers].empty()) chosen_[Printers] = lib_.printerOrDefault({}).id;
    if (chosen_[Materials].empty()) chosen_[Materials] = lib_.materialOrDefault({}).id;
    if (chosen_[Processes].empty()) chosen_[Processes] = lib_.processOrDefault({}).id;

    auto* v = new QVBoxLayout(this);
    tabs_ = new QTabWidget(this);
    tabs_->addTab(createPage(Printers), pt("Printers"));
    tabs_->addTab(createPage(Materials), pt("Materials"));
    tabs_->addTab(createPage(Processes), pt("Print settings"));
    v->addWidget(tabs_);
    auto* where = new QLabel(pt("Your profiles are saved in %1").arg(QDir::toNativeSeparators(userDir_)), this);
    where->setWordWrap(true);
    where->setTextInteractionFlags(Qt::TextSelectableByMouse);
    theme::style(where, "color: {subtle};");
    v->addWidget(where);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    buttons->button(QDialogButtonBox::Close)->setText(pt("Close"));
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);
    v->addWidget(buttons);
    for (Kind k : {Printers, Materials, Processes}) fillList(k, chosen_[k]);
    resize(820, 680);
}

QWidget* ProfilesDialog::createPage(Kind kind) {
    Page& pg = pages_[kind];
    auto* page = new QWidget;
    auto* h = new QHBoxLayout(page);
    h->setSpacing(ui::kSectionGap);
    auto* left = new QVBoxLayout;
    pg.list = new QListWidget(page);
    pg.list->setFixedWidth(240);
    pg.list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ui::makePictureList(pg.list);
    pg.list->setIconSize({30, 22});
    left->addWidget(pg.list, 1);
    auto* row = new QHBoxLayout;
    pg.duplicate = new QPushButton(pt("Duplicate"), page);
    pg.duplicate->setToolTip(pt("Make an editable copy of this profile"));
    pg.remove = new QPushButton(pt("Delete"), page);
    row->addWidget(pg.duplicate);
    row->addWidget(pg.remove);
    left->addLayout(row);
    h->addLayout(left);

    // The profile as a whole: its picture, name and state.
    auto* right = new QVBoxLayout;
    auto* head = new QHBoxLayout;
    head->setSpacing(ui::kSectionGap);
    std::function<std::optional<double>(const std::string&)> read = [this, kind](const std::string& key) -> std::optional<double> {
        const Page& p = pages_[kind];
        if (key == "round") return bedShape_ && bedShape_->current() == "round" ? 1.0 : 0.0;
        if (auto it = p.numbers.find(key); it != p.numbers.end()) return it->second->value();
        if (auto it = p.integers.find(key); it != p.integers.end()) return it->second->value();
        return std::nullopt;
    };
    ui::Figure whole = kind == Printers    ? ui::figures::value("printer", "", read)
                       : kind == Processes ? ui::figures::value("process", "", read)
                                           : ui::Figure([this](QPainter& p, const QRectF& r, bool) { ui::figures::spool(p, r, QColor(color_)); });
    pg.picture = new ui::FigureView(std::move(whole), nullptr, page, QSize(170, 122));
    head->addWidget(pg.picture, 0, Qt::AlignTop);
    auto* about = new QVBoxLayout;
    pg.name = new QLineEdit(page);
    pg.name->setToolTip(pt("Name"));
    QFont nf = pg.name->font();
    nf.setBold(true);
    pg.name->setFont(nf);
    about->addWidget(pg.name);
    pg.note = ui::note({}, page);
    about->addWidget(pg.note);
    about->addStretch(1);
    pg.use = new QPushButton(pt("Use for This Design"), page);
    pg.use->setToolTip(pt("The design is printed with this profile"));
    ui::makePrimary(pg.use);
    about->addWidget(pg.use, 0, Qt::AlignLeft);
    head->addLayout(about, 1);
    right->addLayout(head);

    // Its values, two beside each other.
    pg.form = new QWidget(page);
    auto* f = new QVBoxLayout(pg.form);
    f->setContentsMargins(0, 0, 0, 0);
    f->setSpacing(ui::kGap);
    QLayout* group = nullptr;
    auto section = [&](const QString& title) {
        f->addWidget(ui::sectionTitle(title, pg.form));
        auto* host = new QWidget(pg.form);
        group = ui::wrapping(host, 240);
        f->addWidget(host);
    };
    const char* drawings = kind == Printers ? "printer" : kind == Materials ? "material" : "process";
    auto field = [&](const std::string& key, const QString& label, QWidget* editor) {
        auto* w = new ui::FigureField(label, ui::figures::value(drawings, key, read), editor, pg.form);
        w->setMinimumWidth(228);
        pg.fields[key] = w;
        group->addWidget(w);
    };
    auto add = [&](const std::string& key, const QString& label, QDoubleSpinBox* box) {
        pg.numbers[key] = ui::number(box);
        field(key, label, box);
        connect(box, &QDoubleSpinBox::valueChanged, this, [this, kind] { markDirty(kind); });
    };
    auto addInt = [&](const std::string& key, const QString& label, QSpinBox* box) {
        pg.integers[key] = ui::number(box);
        field(key, label, box);
        connect(box, &QSpinBox::valueChanged, this, [this, kind] { markDirty(kind); });
    };
    auto cards = [&](std::initializer_list<std::array<QString, 3>> options) {
        auto* c = new ui::ChoiceCards(pg.form);
        for (const auto& o : options) c->add(o[0], o[1], ui::figures::picture(o[2].toStdString()));
        c->setCompact(true);
        f->addWidget(c);
        return c;
    };
    if (kind == Printers) {
        f->addWidget(ui::sectionTitle(pt("Bed shape"), pg.form));
        bedShape_ = cards({{"rectangular", pt("Rectangular"), "bed-rectangular"}, {"round", pt("Round"), "bed-round"}});
        connect(bedShape_, &ui::ChoiceCards::chosen, this, [this] {
            showBedShape();
            markDirty(Printers);
        });
        section(pt("Size"));
        add("bedX", pt("Bed width (X)"), number(20, 2000, 1, "mm"));
        add("bedY", pt("Bed depth (Y)"), number(20, 2000, 1, "mm"));
        add("bedZ", pt("Build height (Z)"), number(10, 2000, 1, "mm"));
        section(pt("Nozzle and layers"));
        add("nozzle", pt("Nozzle diameter"), number(0.1, 2.0, 2, "mm", 0.05));
        add("minLayer", pt("Thinnest layer"), number(0.01, 1.0, 2, "mm", 0.02));
        add("maxLayer", pt("Thickest layer"), number(0.01, 2.0, 2, "mm", 0.02));
        section(pt("Several plates"));
        addInt("maxPlates", pt("Plates at most"), integer(1, 64));
        f->addWidget(ui::sectionTitle(pt("Origin in the slicer"), pg.form));
        origin_ = cards({{"corner", pt("Corner"), "origin-corner"}, {"centre", pt("Centre"), "origin-centre"}});
        connect(origin_, &ui::ChoiceCards::chosen, this, [this] { markDirty(Printers); });
    } else if (kind == Materials) {
        auto* look = new QHBoxLayout;
        family_ = new QComboBox(pg.form);
        for (const char* fam : {"PLA", "PETG", "ABS", "ASA", "TPU", "PA", "Other"}) family_->addItem(fam, fam);
        family_->setToolTip(pt("Material type"));
        colorButton_ = new QPushButton(pg.form);
        colorButton_->setToolTip(pt("Colour"));
        look->addWidget(ui::number(family_));
        look->addWidget(colorButton_);
        look->addStretch(1);
        f->addWidget(ui::sectionTitle(pt("Material type"), pg.form));
        f->addLayout(look);
        connect(family_, &QComboBox::currentIndexChanged, this, [this] { markDirty(Materials); });
        connect(colorButton_, &QPushButton::clicked, this, [this] {
            const QColor c = QColorDialog::getColor(QColor(color_), this, pt("Material colour"));
            if (!c.isValid()) return;
            color_ = c.name();
            swatch(colorButton_, color_);
            markDirty(Materials);
        });
        section(pt("Filament"));
        add("density", pt("Density"), number(0.3, 10, 3, "g/cm³", 0.01));
        add("filament", pt("Filament diameter"), number(1.0, 3.5, 2, "mm", 0.05));
        auto* price = number(0, 100000, 2, "");
        price->setFixedWidth(76);
        pg.numbers["cost"] = price;
        connect(price, &QDoubleSpinBox::valueChanged, this, [this] { markDirty(Materials); });
        currency_ = new QLineEdit(pg.form);
        currency_->setPlaceholderText("EUR");
        currency_->setToolTip(pt("Currency"));
        currency_->setMaxLength(8);
        currency_->setFixedWidth(ui::kNumberWidth - 76 - 4);
        connect(currency_, &QLineEdit::editingFinished, this, [this] { markDirty(Materials); });
        auto* both = new QWidget(pg.form);
        auto* bl = new QHBoxLayout(both);
        bl->setContentsMargins(0, 0, 0, 0);
        bl->setSpacing(4);
        bl->addWidget(price);
        bl->addWidget(currency_);
        field("cost", pt("Price per kg"), ui::number(both));
        section(pt("Fits and shrinkage"));
        add("clearance", pt("Fit clearance"), number(0, 2, 2, "mm", 0.05));
        add("shrinkXY", pt("Shrinkage across layers"), number(0, 10, 2, "%", 0.05));
        add("shrinkZ", pt("Shrinkage in height"), number(0, 10, 2, "%", 0.05));
    } else {
        section(pt("Layers"));
        add("layer", pt("Layer height"), number(0.01, 2.0, 2, "mm", 0.02));
        add("lineWidth", pt("Line width"), number(0, 3.0, 2, "mm", 0.05));
        pg.numbers["lineWidth"]->setSpecialValueText(pt("Automatic"));
        section(pt("Shell and infill"));
        addInt("walls", pt("Walls"), integer(0, 50));
        addInt("top", pt("Top layers"), integer(0, 100));
        addInt("bottom", pt("Bottom layers"), integer(0, 100));
        add("infill", pt("Infill"), number(0, 100, 0, "%", 5));
    }
    connect(pg.name, &QLineEdit::editingFinished, this, [this, kind] { markDirty(kind); });
    f->addStretch(1);
    right->addWidget(ui::scrolling(pg.form, page), 1);
    h->addLayout(right, 1);

    connect(pg.list, &QListWidget::currentRowChanged, this, [this, kind] { showProfile(kind); });
    connect(pg.duplicate, &QPushButton::clicked, this, [this, kind] { duplicateCurrent(kind); });
    connect(pg.remove, &QPushButton::clicked, this, [this, kind] { removeCurrent(kind); });
    connect(pg.use, &QPushButton::clicked, this, [this, kind] { useCurrent(kind); });
    return page;
}

// A round bed has one size.
void ProfilesDialog::showBedShape() {
    const bool round = bedShape_->current() == "round";
    pages_[Printers].fields["bedY"]->setVisible(!round);
    pages_[Printers].fields["bedX"]->setCaption(round ? pt("Bed diameter") : pt("Bed width (X)"));
}

void ProfilesDialog::updatePictures(Kind kind) {
    for (const auto& [key, field] : pages_[kind].fields) field->figure()->update();
    pages_[kind].picture->update();
}

void ProfilesDialog::reload() { lib_ = print::ProfileLibrary::load({}, userDir_.toStdWString()); }

void ProfilesDialog::fillList(Kind kind, const std::string& select) {
    Page& pg = pages_[kind];
    loading_ = true;
    pg.list->clear();
    auto addItem = [&](const std::string& id, const std::string& name, bool builtin, const QIcon& icon) {
        auto* it = new QListWidgetItem(icon, qs(name.empty() ? id : name));
        if (builtin) it->setToolTip(pt("built-in"));
        it->setData(kIdRole, qs(id));
        if (id == chosen_[kind]) {
            QFont f = it->font();
            f.setBold(true);
            it->setFont(f);
            it->setToolTip(pt("Used by this design"));
        }
        pg.list->addItem(it);
        if (id == select) pg.list->setCurrentItem(it);
    };
    if (kind == Printers)
        for (const auto& p : lib_.printers)
            addItem(p.id, p.name, p.builtin, smallPicture([&](QPainter& g, const QRectF& r) {
                        ui::figures::picture(p.bedShape == print::BedShape::Circular ? "bed-round" : "bed-rectangular")(g, r, false);
                    }));
    if (kind == Materials)
        for (const auto& p : lib_.materials)
            addItem(p.id, p.name, p.builtin, smallPicture([&](QPainter& g, const QRectF& r) { ui::figures::spool(g, r, QColor(qs(p.color))); }));
    if (kind == Processes)
        for (const auto& p : lib_.processes)
            addItem(p.id, p.name, p.builtin, smallPicture([&](QPainter& g, const QRectF& r) {
                        ui::figures::value("process", "layer", [&](const std::string&) { return std::optional<double>(p.layerHeight); })(g, r, false);
                    }));
    if (!pg.list->currentItem() && pg.list->count()) pg.list->setCurrentRow(0);
    loading_ = false;
    showProfile(kind);
}

std::string ProfilesDialog::currentId(Kind kind) const {
    const auto* it = pages_[kind].list->currentItem();
    return it ? it->data(kIdRole).toString().toStdString() : std::string();
}

bool ProfilesDialog::currentIsUser(Kind kind) const {
    const std::string id = currentId(kind);
    auto& lib = const_cast<print::ProfileLibrary&>(lib_);
    if (kind == Printers)
        if (auto* p = findIn(lib.printers, id)) return !p->builtin;
    if (kind == Materials)
        if (auto* p = findIn(lib.materials, id)) return !p->builtin;
    if (kind == Processes)
        if (auto* p = findIn(lib.processes, id)) return !p->builtin;
    return false;
}

void ProfilesDialog::showProfile(Kind kind) {
    if (loading_) return;
    Page& pg = pages_[kind];
    const std::string id = currentId(kind);
    loading_ = true;
    const bool user = currentIsUser(kind);
    pg.form->setEnabled(user && !id.empty());
    pg.name->setReadOnly(!user);
    pg.remove->setEnabled(user);
    pg.duplicate->setEnabled(!id.empty());
    pg.use->setEnabled(!id.empty() && id != chosen_[kind]);
    pg.note->setText(id.empty() ? QString()
                     : user     ? pt("Your profile. Changes are saved at once.")
                                : pt("Built-in profile. Duplicate it to make your own version."));
    auto setN = [&](const char* key, double v) {
        if (auto it = pg.numbers.find(key); it != pg.numbers.end()) it->second->setValue(v);
    };
    auto setI = [&](const char* key, int v) {
        if (auto it = pg.integers.find(key); it != pg.integers.end()) it->second->setValue(v);
    };
    if (kind == Printers) {
        if (auto* p = findIn(lib_.printers, id)) {
            pg.name->setText(qs(p->name));
            bedShape_->setCurrent(p->bedShape == print::BedShape::Circular ? "round" : "rectangular");
            setN("bedX", p->bedX);
            setN("bedY", p->bedY);
            setN("bedZ", p->bedZ);
            setN("nozzle", p->nozzleDiameter);
            setN("minLayer", p->minLayerHeight);
            setN("maxLayer", p->maxLayerHeight);
            setI("maxPlates", p->maxPlates);
            origin_->setCurrent(p->originAtCenter ? "centre" : "corner");
            showBedShape();
        }
    } else if (kind == Materials) {
        if (auto* m = findIn(lib_.materials, id)) {
            pg.name->setText(qs(m->name));
            family_->setCurrentIndex(std::max(0, family_->findData(print::toString(m->family))));
            setN("density", m->density);
            setN("filament", m->filamentDiameter);
            setN("cost", m->costPerKg);
            currency_->setText(qs(m->currency));
            setN("shrinkXY", m->shrinkageXY);
            setN("shrinkZ", m->shrinkageZ);
            setN("clearance", m->fitClearance);
            color_ = qs(m->color);
            swatch(colorButton_, color_);
        }
    } else {
        if (auto* p = findIn(lib_.processes, id)) {
            pg.name->setText(qs(p->name));
            setN("layer", p->layerHeight);
            setN("lineWidth", p->lineWidth);
            setI("walls", p->wallCount);
            setI("top", p->topLayers);
            setI("bottom", p->bottomLayers);
            setN("infill", p->infillPercent);
        }
    }
    loading_ = false;
    updatePictures(kind);
}

void ProfilesDialog::readForm(Kind kind) {
    Page& pg = pages_[kind];
    const std::string id = currentId(kind);
    auto n = [&](const char* key) { return pg.numbers.at(key)->value(); };
    auto i = [&](const char* key) { return pg.integers.at(key)->value(); };
    const std::string name = pg.name->text().trimmed().toStdString();
    if (kind == Printers) {
        if (auto* p = findIn(lib_.printers, id)) {
            if (!name.empty()) p->name = name;
            p->bedShape = bedShape_->current() == "round" ? print::BedShape::Circular : print::BedShape::Rectangular;
            p->bedX = n("bedX");
            p->bedY = p->bedShape == print::BedShape::Circular ? p->bedX : n("bedY");
            p->bedZ = n("bedZ");
            p->nozzleDiameter = n("nozzle");
            p->minLayerHeight = std::min(n("minLayer"), n("maxLayer"));
            p->maxLayerHeight = std::max(n("minLayer"), n("maxLayer"));
            p->maxPlates = i("maxPlates");
            p->originAtCenter = origin_->current() == "centre";
        }
    } else if (kind == Materials) {
        if (auto* m = findIn(lib_.materials, id)) {
            if (!name.empty()) m->name = name;
            m->family = print::materialFamilyFromString(family_->currentData().toString().toStdString());
            m->density = n("density");
            m->filamentDiameter = n("filament");
            m->costPerKg = n("cost");
            m->currency = currency_->text().trimmed().toStdString();
            m->shrinkageXY = n("shrinkXY");
            m->shrinkageZ = n("shrinkZ");
            m->fitClearance = n("clearance");
            m->color = color_.toStdString();
        }
    } else {
        if (auto* p = findIn(lib_.processes, id)) {
            if (!name.empty()) p->name = name;
            p->layerHeight = n("layer");
            p->lineWidth = n("lineWidth");
            p->wallCount = i("walls");
            p->topLayers = i("top");
            p->bottomLayers = i("bottom");
            p->infillPercent = n("infill");
        }
    }
}

void ProfilesDialog::markDirty(Kind kind) {
    if (loading_) return;
    updatePictures(kind);
    if (currentIsUser(kind)) save(kind);
}

QString ProfilesDialog::fileFor(Kind kind, const std::string& id) const {
    return userDir_ + "/" + folderOf(kind) + "/" + qs(id) + ".json";
}

bool ProfilesDialog::save(Kind kind) {
    if (!currentIsUser(kind)) return false;
    readForm(kind);
    const std::string id = currentId(kind);
    const QString file = fileFor(kind, id);
    QDir().mkpath(QFileInfo(file).absolutePath());
    try {
        const std::filesystem::path path(file.toStdWString());
        if (kind == Printers) print::saveProfile(path, *findIn(lib_.printers, id));
        if (kind == Materials) print::saveProfile(path, *findIn(lib_.materials, id));
        if (kind == Processes) print::saveProfile(path, *findIn(lib_.processes, id));
    } catch (const std::exception& e) {
        QMessageBox::warning(this, windowTitle(), pt("The profile could not be saved: %1").arg(QString::fromUtf8(e.what())));
        return false;
    }
    changed_ = true;
    // The list shows the name; keep the row and its selection.
    if (auto* it = pages_[kind].list->currentItem()) it->setText(pages_[kind].name->text().trimmed().isEmpty() ? qs(id) : pages_[kind].name->text().trimmed());
    emit profilesChanged();
    return true;
}

std::string ProfilesDialog::uniqueId(Kind kind, const std::string& base) const {
    auto exists = [&](const std::string& id) {
        auto& lib = const_cast<print::ProfileLibrary&>(lib_);
        return (kind == Printers && findIn(lib.printers, id)) || (kind == Materials && findIn(lib.materials, id)) ||
               (kind == Processes && findIn(lib.processes, id));
    };
    std::string stem = base;
    if (const auto pos = stem.find("-copy"); pos != std::string::npos) stem = stem.substr(0, pos);
    for (int n = 1;; ++n) {
        const std::string id = stem + "-copy" + (n > 1 ? std::to_string(n) : std::string());
        if (!exists(id)) return id;
    }
}

std::string ProfilesDialog::duplicateCurrent(Kind kind) {
    const std::string id = currentId(kind);
    if (id.empty()) return {};
    const std::string copyId = uniqueId(kind, id);
    const QString copyName = pt("%1 (copy)");
    try {
        const QString file = fileFor(kind, copyId);
        QDir().mkpath(QFileInfo(file).absolutePath());
        const std::filesystem::path path(file.toStdWString());
        if (kind == Printers) {
            print::PrinterProfile p = *findIn(lib_.printers, id);
            p.id = copyId;
            p.name = copyName.arg(qs(p.name)).toStdString();
            print::saveProfile(path, p);
        } else if (kind == Materials) {
            print::MaterialProfile p = *findIn(lib_.materials, id);
            p.id = copyId;
            p.name = copyName.arg(qs(p.name)).toStdString();
            print::saveProfile(path, p);
        } else {
            print::ProcessProfile p = *findIn(lib_.processes, id);
            p.id = copyId;
            p.name = copyName.arg(qs(p.name)).toStdString();
            print::saveProfile(path, p);
        }
    } catch (const std::exception& e) {
        QMessageBox::warning(this, windowTitle(), pt("The profile could not be saved: %1").arg(QString::fromUtf8(e.what())));
        return {};
    }
    reload();
    changed_ = true;
    fillList(kind, copyId);
    emit profilesChanged();
    return copyId;
}

void ProfilesDialog::removeCurrent(Kind kind) {
    if (!currentIsUser(kind)) return;
    const std::string id = currentId(kind);
    QFile::remove(fileFor(kind, id));
    reload();
    changed_ = true;
    // A profile that is gone cannot stay in use: fall back to the default.
    if (chosen_[kind] == id) {
        const bool stillThere = (kind == Printers && lib_.printer(id)) || (kind == Materials && lib_.material(id)) ||
                                (kind == Processes && lib_.process(id));
        if (!stillThere) chosen_[kind].clear();
    }
    fillList(kind, id);
    emit profilesChanged();
}

void ProfilesDialog::useCurrent(Kind kind) {
    const std::string id = currentId(kind);
    if (id.empty()) return;
    chosen_[kind] = id;
    fillList(kind, id);
    emit profilesChanged();
}

void ProfilesDialog::showKind(Kind kind) { tabs_->setCurrentIndex(kind); }

bool ProfilesDialog::selectProfile(Kind kind, const std::string& id) {
    auto* list = pages_[kind].list;
    for (int i = 0; i < list->count(); ++i)
        if (list->item(i)->data(kIdRole).toString().toStdString() == id) {
            list->setCurrentRow(i);
            return true;
        }
    return false;
}

bool ProfilesDialog::setField(Kind kind, const std::string& field, double value) {
    Page& pg = pages_[kind];
    if (auto it = pg.numbers.find(field); it != pg.numbers.end()) {
        it->second->setValue(value);
        return std::abs(it->second->value() - value) < 1e-6;
    }
    if (auto it = pg.integers.find(field); it != pg.integers.end()) {
        it->second->setValue(static_cast<int>(std::lround(value)));
        return true;
    }
    return false;
}

bool ProfilesDialog::setName(Kind kind, const QString& name) {
    pages_[kind].name->setText(name);
    markDirty(kind);
    return currentIsUser(kind);
}

}  // namespace modeler::app
