// The print panel on the right while the print view is on: profiles, plates,
// the parts with their estimate and warnings, the filament estimate per plate
// and in total, and the main actions.
// SPDX-License-Identifier: MIT
#include "main_window.h"
#include "icons.h"
#include "panel_figures.h"
#include "print_text.h"
#include "print_workspace.h"
#include "theme.h"
#include "viewport.h"

#include <QAction>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cmath>

namespace modeler::app {

namespace {

constexpr int kBodyRole = Qt::UserRole + 1;

QIcon swatchIcon(const QString& color, bool warn) {
    QPixmap pm(14, 14);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(theme::color(theme::Role::Border), 1));
    p.setBrush(QColor(color));
    p.drawRoundedRect(QRectF(1.5, 1.5, 11, 11), 3, 3);
    if (warn) {
        p.setPen(Qt::NoPen);
        p.setBrush(theme::color(theme::Role::Error));
        p.drawEllipse(QPointF(10.5, 10.5), 3.5, 3.5);
    }
    return QIcon(pm);
}

QString restText(print::RestMode m) {
    switch (m) {
        case print::RestMode::AutoFlat: return pt("lies on its largest flat face");
        case print::RestMode::AutoOverhang: return pt("turned for the least support");
        case print::RestMode::Face: return pt("lies on a picked face");
        case print::RestMode::AsDesigned: return pt("as designed");
    }
    return {};
}

QString number(double v, int decimals) { return QLocale().toString(v, 'f', decimals); }

}  // namespace

QString PrintWorkspace::formatEstimate(const print::Estimate& e, bool withVolume) const {
    const QString currency = planValid_ ? QString::fromStdString(plan_.material.currency) : QString();
    QString s = pt("%1 g").arg(number(e.mass, e.mass < 10 ? 1 : 0)) + "  ·  " +
                pt("%1 m").arg(number(e.filamentLength / 1000.0, 2)) + "  ·  " +
                (currency.isEmpty() ? number(e.cost, 2) : pt("%1 %2").arg(number(e.cost, 2), currency));
    if (withVolume) s += "  ·  " + pt("%1 cm³").arg(number(e.printedVolume / 1000.0, 1));
    return s;
}

QWidget* PrintWorkspace::createPanel() {
    auto* page = new QWidget;
    auto* v = ui::column(page);
    v->addLayout(ui::panelHeader(w_->actions_["print:view"] ? w_->actions_["print:view"]->icon() : icons::icon("export"), pt("Print"), page));

    // The printer with its bed, the material and the settings, each with its picture.
    auto read = [this](const std::string& key) -> std::optional<double> {
        const auto& p = plan();
        if (key == "round") return p.printer.bedShape == print::BedShape::Circular ? 1 : 0;
        if (key == "bedX") return p.printer.bedX;
        if (key == "bedY") return p.printer.bedY;
        if (key == "bedZ") return p.printer.bedZ;
        if (key == "layer") return p.process.layerHeight;
        if (key == "walls") return p.process.wallCount;
        if (key == "top") return p.process.topLayers;
        if (key == "bottom") return p.process.bottomLayers;
        if (key == "infill") return p.process.infillPercent;
        return std::nullopt;
    };
    printerBox_ = new QComboBox(page);
    materialBox_ = new QComboBox(page);
    processBox_ = new QComboBox(page);
    for (auto* b : {printerBox_, materialBox_, processBox_}) {
        b->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        b->setMinimumContentsLength(12);
    }
    for (auto [text, figure, box] : {std::tuple{pt("Printer"), ui::figures::value("printer", "", read), printerBox_},
                                     std::tuple{pt("Material"), ui::Figure([this](QPainter& p, const QRectF& r, bool) {
                                                    const auto& m = plan().material;
                                                    ui::figures::spool(p, r, QColor(QString::fromStdString(m.color)));
                                                }), materialBox_},
                                     std::tuple{pt("Settings"), ui::figures::value("process", "", read), processBox_}}) {
        auto* field = new ui::FigureField(text, figure, box, page);
        profilePictures_.push_back(field->figure());
        v->addWidget(field);
    }
    auto* profiles = new QPushButton(icons::icon("edit"), pt("Edit Profiles..."), page);
    profiles->setToolTip(w_->actions_["print:profiles"]->toolTip());
    connect(profiles, &QPushButton::clicked, this, [this] { showProfilesDialog(); });
    v->addWidget(profiles, 0, Qt::AlignLeft);
    auto changed = [this] {
        if (updatingPanel_) return;
        setProfiles(printerBox_->currentData().toString().toStdString(),
                    materialBox_->currentData().toString().toStdString(),
                    processBox_->currentData().toString().toStdString());
    };
    for (auto* b : {printerBox_, materialBox_, processBox_}) connect(b, &QComboBox::activated, this, changed);

    v->addWidget(ui::sectionTitle(pt("Plates"), page));
    auto* plates = new QHBoxLayout;
    platePrev_ = new QToolButton(page);
    platePrev_->setArrowType(Qt::LeftArrow);
    platePrev_->setToolTip(pt("Previous plate"));
    plateNext_ = new QToolButton(page);
    plateNext_->setArrowType(Qt::RightArrow);
    plateNext_->setToolTip(pt("Next plate"));
    plateLabel_ = new QLabel(page);
    plateLabel_->setAlignment(Qt::AlignCenter);
    plates->addWidget(platePrev_);
    plates->addWidget(plateLabel_, 1);
    plates->addWidget(plateNext_);
    v->addLayout(plates);
    // One plate at a time, or all beside each other.
    plateView_ = new ui::ChoiceCards(page);
    plateView_->add("one", pt("One plate"), ui::figures::picture("plate-one"));
    plateView_->add("all", pt("Side by side"), ui::figures::picture("plate-all"));
    plateView_->setCompact(true);
    v->addWidget(plateView_);
    connect(platePrev_, &QToolButton::clicked, this, [this] { setCurrentPlate(plate_ - 1); });
    connect(plateNext_, &QToolButton::clicked, this, [this] { setCurrentPlate(plate_ + 1); });
    connect(plateView_, &ui::ChoiceCards::chosen, this, [this](const QString& id) { setSideBySide(id == "all"); });

    v->addWidget(ui::sectionTitle(pt("Parts"), page));
    parts_ = new QTreeWidget(page);
    parts_->setObjectName("printParts");
    parts_->setColumnCount(3);
    parts_->setHeaderLabels({pt("Part"), pt("Plate"), pt("Mass")});
    parts_->setRootIsDecorated(false);
    parts_->setUniformRowHeights(true);
    parts_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    parts_->setContextMenuPolicy(Qt::CustomContextMenu);
    parts_->header()->setStretchLastSection(false);
    parts_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    parts_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    parts_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    parts_->setMinimumHeight(140);
    v->addWidget(parts_, 1);
    connect(parts_, &QTreeWidget::itemSelectionChanged, this, [this] {
        if (updatingPanel_) return;
        std::vector<PickedItem> items;
        for (auto* it : parts_->selectedItems()) {
            const std::string id = it->data(0, kBodyRole).toString().toStdString();
            if (const auto* b = plan().find(id); b && b->placed && !b->excluded && plateShown(b->plate))
                items.push_back(PickedItem{id, {}, {}});
        }
        if (layFlat_) setLayFlatMode(false);
        w_->viewport_->setSelection(items);
    });
    connect(parts_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* it, int column) {
        if (updatingPanel_ || column != 0) return;
        const std::string id = it->data(0, kBodyRole).toString().toStdString();
        const bool excluded = it->checkState(0) != Qt::Checked;
        const auto* pl = plan().layout.find(id);
        if (pl && pl->excluded != excluded) {
            const std::vector<std::string> ids{id};
            QMetaObject::invokeMethod(this, [this, ids, excluded] { setExcluded(ids, excluded); }, Qt::QueuedConnection);
        }
    });
    connect(parts_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        if (auto* it = parts_->itemAt(pos); it && !it->isSelected()) {
            parts_->clearSelection();
            it->setSelected(true);
        }
        showContextMenu(parts_->viewport()->mapToGlobal(pos));
    });

    v->addWidget(ui::sectionTitle(pt("Filament"), page));
    auto* totals = new QHBoxLayout;
    const std::pair<const char*, QString> amounts[] = {{"mass", pt("Mass")}, {"filament", pt("Length")}, {"cost", pt("Price")}};
    for (int i = 0; i < 3; ++i) {
        auto* column = new QVBoxLayout;
        column->setSpacing(2);
        auto* picture = new ui::FigureView(i == 0 ? ui::figures::picture("mass") : ui::figures::value("material", amounts[i].first), nullptr, page, QSize(76, 48));
        picture->setToolTip(amounts[i].second);
        column->addWidget(picture, 0, Qt::AlignHCenter);
        totals_[i] = new QLabel(page);
        totals_[i]->setAlignment(Qt::AlignHCenter);
        totals_[i]->setToolTip(amounts[i].second);
        theme::style(totals_[i], "color: {text}; font-weight: bold;");
        column->addWidget(totals_[i]);
        totals->addLayout(column, 1);
    }
    v->addLayout(totals);
    estimate_ = new QLabel(page);
    estimate_->setObjectName("printEstimate");
    estimate_->setWordWrap(true);
    estimate_->setTextFormat(Qt::RichText);
    estimate_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(estimate_);
    warnings_ = new QLabel(page);
    warnings_->setWordWrap(true);
    warnings_->setTextFormat(Qt::RichText);
    theme::style(warnings_, "color: {error};");
    v->addWidget(warnings_);
    hint_ = new QLabel(page);
    hint_->setWordWrap(true);
    theme::style(hint_, "color: {muted};");
    v->addWidget(hint_);

    v->addWidget(ui::sectionTitle(pt("On the bed"), page));
    auto* row = new QHBoxLayout;
    auto button = [&](const char* key) {
        auto* b = new QToolButton(page);
        b->setDefaultAction(w_->actions_[key]);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setIconSize(QSize(20, 20));
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        if (w_->actions_[key]->menu()) b->setPopupMode(QToolButton::MenuButtonPopup);
        return b;
    };
    row->addWidget(button("print:arrange"));
    row->addWidget(button("print:lay-flat"));
    v->addLayout(row);
    v->addWidget(ui::sectionTitle(pt("To the printer"), page));
    auto* row2 = new QHBoxLayout;
    row2->addWidget(button("print:export-3mf"));
    row2->addWidget(button("print:export-zip"));
    v->addLayout(row2);
    auto* slicer = button("print:open-slicer");
    slicer->setObjectName("printSlicerButton");
    v->addWidget(slicer);
    v->addSpacing(ui::kGap);
    auto* back = new QPushButton(pt("Back to the Design"), page);
    connect(back, &QPushButton::clicked, this, [this] { setActive(false); });
    v->addWidget(back);
    auto* scroll = ui::scrolling(page);
    scroll->setObjectName("printPanel");
    return scroll;
}

void PrintWorkspace::syncPartsSelection() {
    if (!parts_ || updatingPanel_) return;
    std::set<std::string> selected;
    for (const auto& id : selectedBodies()) selected.insert(id);
    updatingPanel_ = true;
    for (int i = 0; i < parts_->topLevelItemCount(); ++i) {
        auto* it = parts_->topLevelItem(i);
        it->setSelected(selected.count(it->data(0, kBodyRole).toString().toStdString()) > 0);
    }
    updatingPanel_ = false;
}

void PrintWorkspace::updatePanel() {
    if (!panel_ || !active_) return;
    const auto& p = plan();
    updatingPanel_ = true;
    auto fill = [&](QComboBox* box, const auto& list, const std::string& current, bool colors) {
        box->clear();
        for (const auto& prof : list) {
            const QString name = QString::fromStdString(prof.name.empty() ? prof.id : prof.name);
            if constexpr (requires { prof.color; }) {
                if (colors) {
                    box->addItem(swatchIcon(QString::fromStdString(prof.color), false), name, QString::fromStdString(prof.id));
                    if (prof.id == current) box->setCurrentIndex(box->count() - 1);
                    continue;
                }
            }
            box->addItem(name, QString::fromStdString(prof.id));
            if (prof.id == current) box->setCurrentIndex(box->count() - 1);
        }
    };
    fill(printerBox_, profiles_.printers, p.printer.id, false);
    fill(materialBox_, profiles_.materials, p.material.id, true);
    fill(processBox_, profiles_.processes, p.process.id, false);

    plateLabel_->setText(pt("Plate %1 of %2").arg(plate_ + 1).arg(p.plateCount));
    platePrev_->setEnabled(plate_ > 0);
    plateNext_->setEnabled(plate_ + 1 < p.plateCount);
    plateView_->setCurrent(sideBySide_ ? "all" : "one");
    plateView_->setVisible(p.plateCount > 1);
    platePrev_->setVisible(p.plateCount > 1);
    plateNext_->setVisible(p.plateCount > 1);
    for (auto* f : profilePictures_) f->update();

    // Parts: the selection of the view is selected in the list.
    std::set<std::string> selected;
    for (const auto& id : selectedBodies()) selected.insert(id);
    parts_->clear();
    for (const auto& b : p.bodies) {
        const auto* pl = p.layout.find(b.id);
        auto* it = new QTreeWidgetItem(parts_);
        it->setData(0, kBodyRole, QString::fromStdString(b.id));
        it->setText(0, QString::fromStdString(b.name));
        const QStringList warn = bodyWarnings(b);
        it->setIcon(0, swatchIcon(QString::fromStdString(b.color), !warn.isEmpty()));
        if (b.solid) {
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            it->setCheckState(0, b.excluded ? Qt::Unchecked : Qt::Checked);
        } else {
            it->setFlags(it->flags() & ~Qt::ItemIsSelectable);
        }
        it->setText(1, b.placed && !b.excluded ? QString::number(b.plate + 1) : QStringLiteral("–"));
        it->setText(2, b.solid && !b.excluded ? pt("%1 g").arg(number(b.estimate.mass, b.estimate.mass < 10 ? 1 : 0))
                                              : QString());
        it->setTextAlignment(1, Qt::AlignCenter);
        it->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        QString tip = "<b>" + QString::fromStdString(b.name).toHtmlEscaped() + "</b>";
        if (b.solid) {
            tip += "<br>" + restText(pl ? pl->rest : b.rest);
            if (pl && pl->pinned) tip += "<br>" + pt("pinned: Arrange leaves it where it is");
            if (b.excluded) tip += "<br>" + pt("excluded from the print");
            else tip += "<br>" + formatEstimate(b.estimate, true);
        }
        for (const auto& w : warn) tip += "<br><span style='color:" + theme::hex(theme::Role::Error) + "'>" + w.toHtmlEscaped() + "</span>";
        for (int c = 0; c < 3; ++c) it->setToolTip(c, tip);
        if (b.excluded || !b.solid)
            for (int c = 0; c < 3; ++c) it->setForeground(c, theme::color(theme::Role::Subtle));
        if (selected.count(b.id)) it->setSelected(true);
    }

    // Estimate: per plate and in total.
    QString est;
    if (p.plateCount > 1)
        for (int k = 0; k < p.plateCount && k < static_cast<int>(p.plateEstimates.size()); ++k)
            est += (k == plate_ ? "<b>" : "") + pt("Plate %1").arg(k + 1) + (k == plate_ ? "</b>" : "") + ": " +
                   formatEstimate(p.plateEstimates[static_cast<std::size_t>(k)], false) + "<br>";
    const QString currency = QString::fromStdString(p.material.currency);
    totals_[0]->setText(pt("%1 g").arg(number(p.total.mass, p.total.mass < 10 ? 1 : 0)));
    totals_[1]->setText(pt("%1 m").arg(number(p.total.filamentLength / 1000.0, 2)));
    totals_[2]->setText(currency.isEmpty() ? number(p.total.cost, 2) : pt("%1 %2").arg(number(p.total.cost, 2), currency));
    est += "<span style='color:" + theme::hex(theme::Role::Muted) + "'>" +
           pt("%1, %2 mm layers, %3 % infill, %4 walls")
               .arg(QString::fromStdString(p.material.name), number(p.process.layerHeight, 2),
                    number(p.process.infillPercent, 0))
               .arg(p.process.wallCount) +
           "</span>";
    estimate_->setText(est);

    QStringList warn;
    for (const auto& b : p.bodies)
        for (const auto& w : bodyWarnings(b))
            warn << "• " + (QString::fromStdString(b.name) + ": " + w).toHtmlEscaped();
    warnings_->setText(warn.join("<br>"));
    warnings_->setVisible(!warn.isEmpty());

    hint_->setText(layFlat_ ? pt("Click the face the part should lie on. Esc ends.")
                            : pt("Drag a part to move it; pull the ring arrow of a selected part to turn it. "
                                 "Right click for more."));
    updatingPanel_ = false;
}

}  // namespace modeler::app
