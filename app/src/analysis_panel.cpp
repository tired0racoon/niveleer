// SPDX-License-Identifier: MIT
#include "analysis_panel.h"

#include "icons.h"
#include "mesh_overlay.h"
#include "panel_figures.h"
#include "theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLinearGradient>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <set>

namespace modeler::app {

namespace {

constexpr int kIssueRole = Qt::UserRole + 1;  // index into the report's issues; -1 on check rows
constexpr int kCheckRole = Qt::UserRole + 2;  // check id on check rows

QString qs(const std::string& s) { return QString::fromStdString(s); }

QString num(double v, int decimals = 2) {
    QString s = QString::number(v, 'f', decimals);
    if (s.contains('.')) {
        while (s.endsWith('0')) s.chop(1);
        if (s.endsWith('.')) s.chop(1);
    }
    return s;
}

QString paramText(const nlohmann::json& params, const char* key) {
    if (!params.is_object() || !params.contains(key)) return {};
    const auto& v = params[key];
    if (v.is_string()) return qs(v.get<std::string>());
    if (v.is_number()) return num(v.get<double>());
    return {};
}

QIcon dotIcon(const QColor& color, bool check = false) {
    QPixmap pm(32, 32);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawEllipse(QRectF(5, 5, 22, 22));
    p.setPen(QPen(Qt::white, 3.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (check) {
        p.drawPolyline(QPolygonF({QPointF(10.5, 16.5), QPointF(14.5, 20.5), QPointF(21.5, 11.5)}));
    } else {
        p.drawLine(QPointF(16, 10), QPointF(16, 17.5));
        p.drawPoint(QPointF(16, 22));
    }
    return QIcon(pm);
}

}  // namespace

// The colour ramp of the heat map with what its ends mean.
class HeatLegend : public QWidget {
public:
    explicit HeatLegend(QWidget* parent) : QWidget(parent) {
        setMinimumHeight(34);
        connect(theme::Notifier::instance(), &theme::Notifier::changed, this, qOverload<>(&QWidget::update));
    }
    void setTexts(const QString& fine, const QString& hot) {
        fine_ = fine;
        hot_ = hot;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF bar(4, 4, width() - 8, 10);
        QLinearGradient g(bar.topLeft(), bar.topRight());
        for (int i = 0; i <= 10; ++i) g.setColorAt(i / 10.0, heatColor(i / 10.0));
        QPainterPath path;
        path.addRoundedRect(bar, 3, 3);
        p.fillPath(path, g);
        p.setPen(theme::color(theme::Role::Border));
        p.drawPath(path);
        QFont f = font();
        f.setPointSizeF(f.pointSizeF() * 0.85);
        p.setFont(f);
        p.setPen(theme::color(theme::Role::Muted));
        const QRectF text(4, 16, width() - 8, height() - 16);
        p.drawText(text, Qt::AlignLeft | Qt::AlignTop, fine_);
        p.drawText(text, Qt::AlignRight | Qt::AlignTop, hot_);
    }

private:
    QString fine_, hot_;
};

AnalysisPanel::AnalysisPanel(QWidget* parent) : QWidget(parent) {
    setObjectName("analysisPanel");
    auto* lay = ui::column(this);
    run_ = new QPushButton(tr("Check Now"), this);
    run_->setObjectName("analysisRun");
    run_->setToolTip(tr("Check the design again (it is checked by itself after every change)"));
    connect(run_, &QPushButton::clicked, this, &AnalysisPanel::runRequested);
    auto* top = ui::panelHeader(okIcon(), tr("Print Check"), this);
    top->addWidget(run_);
    lay->addLayout(top);

    status_ = new QLabel(this);
    status_->setWordWrap(true);
    theme::style(status_, "color: {muted};");
    progress_ = new QProgressBar(this);
    progress_->setTextVisible(false);
    progress_->setMaximumHeight(5);
    progress_->setRange(0, 0);
    progress_->hide();
    lay->addWidget(status_);
    lay->addWidget(progress_);

    tree_ = new QTreeWidget(this);
    tree_->setObjectName("analysisIssues");
    tree_->setColumnCount(2);
    tree_->setHeaderHidden(true);
    tree_->setRootIsDecorated(true);
    tree_->setUniformRowHeights(false);
    tree_->setMouseTracking(true);
    tree_->setIconSize(QSize(16, 16));
    tree_->setWordWrap(true);
    tree_->setMinimumHeight(170);
    theme::style(tree_, "QTreeView { border: 1px solid {border}; border-radius: 6px; background: {base}; } QTreeView::item { padding: 3px 0; }");
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tree_->setToolTip(tr("Point at an issue to see where it is; click it to go there and pick its faces"));
    connect(tree_, &QTreeWidget::itemEntered, this, [this](QTreeWidgetItem* item, int) {
        const int index = item ? item->data(0, kIssueRole).toInt() : -1;
        if (index == hovered_) return;
        hovered_ = index;
        emit issueHovered(index);
    });
    tree_->viewport()->installEventFilter(this);
    connect(tree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
        const int index = item->data(0, kIssueRole).toInt();
        if (index >= 0) emit issueActivated(index);
    });
    connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        if (syncing_ || column != 0) return;
        const std::string id = item->data(0, kCheckRole).toString().toStdString();
        if (id.empty()) return;
        const bool on = item->checkState(0) == Qt::Checked;
        for (auto& c : checks_)
            if (c.id == id) c.enabled = on;
        emit checkToggled(id, on);
    });
    // Checks with issues open by themselves, unless the user folded them.
    connect(tree_, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem* item) {
        if (!syncing_) collapsed_.insert(item->data(0, kCheckRole).toString().toStdString());
    });
    connect(tree_, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* item) {
        if (!syncing_) collapsed_.erase(item->data(0, kCheckRole).toString().toStdString());
    });
    lay->addWidget(tree_, 1);

    // Heat map.
    lay->addWidget(ui::sectionTitle(tr("Heat map on the model"), this));
    auto* heatRow = new QHBoxLayout;
    heatOn_ = new QCheckBox(tr("Show"), this);
    heatOn_->setObjectName("analysisHeatOn");
    heatOn_->setToolTip(tr("Colours the model where the check finds problems: hot colours are worse"));
    heatCheck_ = new QComboBox(this);
    heatCheck_->setObjectName("analysisHeatCheck");
    heatRow->addWidget(heatOn_);
    heatRow->addWidget(heatCheck_, 1);
    lay->addLayout(heatRow);
    legend_ = new HeatLegend(this);
    lay->addWidget(legend_);
    auto heatChanged = [this] {
        if (syncing_) return;
        emit heatMapChanged(heatOn_->isChecked(), heatCheck());
    };
    connect(heatOn_, &QCheckBox::toggled, this, heatChanged);
    connect(heatCheck_, &QComboBox::currentIndexChanged, this, heatChanged);

    // Thresholds.
    lay->addWidget(ui::sectionTitle(tr("What the printer can do"), this));
    printer_ = new QLabel(this);
    printer_->setWordWrap(true);
    theme::style(printer_, "color: {muted};");
    lay->addWidget(printer_);
    auto* values = new QWidget(this);
    auto* fields = ui::wrapping(values, 226);
    lay->addWidget(values);
    auto read = [this](const std::string& key) -> std::optional<double> {
        const QDoubleSpinBox* s = key == "nozzle" ? nozzle_ : key == "overhang" ? overhang_ : key == "minWall" ? minWall_ : nullptr;
        return s ? std::optional<double>(s->value()) : std::nullopt;
    };
    auto spin = [this](double lo, double hi, double step, int decimals, const QString& suffix, QToolButton*& reset) {
        auto* s = new QDoubleSpinBox(this);
        s->setRange(lo, hi);
        s->setSingleStep(step);
        s->setDecimals(decimals);
        s->setSuffix(suffix);
        s->setKeyboardTracking(false);
        s->setAccelerated(true);
        reset = new QToolButton(this);
        reset->setText(QStringLiteral("↺"));
        reset->setAutoRaise(true);
        reset->setToolTip(tr("Back to the printer profile's value"));
        auto* timer = new QTimer(s);
        timer->setSingleShot(true);
        timer->setInterval(350);
        connect(timer, &QTimer::timeout, this, &AnalysisPanel::emitThresholds);
        connect(s, &QDoubleSpinBox::valueChanged, this, [this, timer] {
            if (!syncing_) timer->start();
        });
        return s;
    };
    auto field = [&](const QString& caption, const char* key, QDoubleSpinBox* s, QToolButton* reset) {
        auto* w = new QWidget(values);
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(2);
        s->setFixedWidth(ui::kNumberWidth - 26);
        h->addWidget(s);
        h->addWidget(reset);
        h->addStretch(1);
        auto* f = new ui::FigureField(caption, ui::figures::value("check", key, read), w, values);
        f->setMinimumWidth(222);
        connect(s, &QDoubleSpinBox::valueChanged, f->figure(), qOverload<>(&QWidget::update));
        fields->addWidget(f);
    };
    nozzle_ = spin(0.1, 2.0, 0.05, 2, tr(" mm"), resetNozzle_);
    nozzle_->setObjectName("analysisNozzle");
    nozzle_->setToolTip(tr("Nozzle diameter: the smallest walls and details follow from it"));
    overhang_ = spin(10, 80, 1, 0, QStringLiteral("°"), resetOverhang_);
    overhang_->setObjectName("analysisOverhang");
    overhang_->setToolTip(tr("Steepest overhang that prints without support, from vertical"));
    minWall_ = spin(0.1, 10, 0.05, 2, tr(" mm"), resetMinWall_);
    minWall_->setObjectName("analysisMinWall");
    minWall_->setToolTip(tr("Thinner walls are reported (usually twice the nozzle)"));
    field(tr("Nozzle"), "nozzle", nozzle_, resetNozzle_);
    field(tr("Overhang angle"), "overhang", overhang_, resetOverhang_);
    field(tr("Thinnest wall"), "minWall", minWall_, resetMinWall_);
    connect(resetNozzle_, &QToolButton::clicked, this, [this] {
        thresholds_.nozzleSet = false;
        emitThresholds();
    });
    connect(resetOverhang_, &QToolButton::clicked, this, [this] {
        thresholds_.overhangSet = false;
        emitThresholds();
    });
    connect(resetMinWall_, &QToolButton::clicked, this, [this] {
        thresholds_.minWallSet = false;
        emitThresholds();
    });

    auto* close = new QPushButton(tr("Close"), this);
    connect(close, &QPushButton::clicked, this, &AnalysisPanel::closeRequested);
    auto* bottom = new QHBoxLayout;
    bottom->addStretch(1);
    bottom->addWidget(close);
    lay->addLayout(bottom);

    connect(theme::Notifier::instance(), &theme::Notifier::changed, this, &AnalysisPanel::rebuild);
    setLegend({}, {});
    rebuild();
}

void AnalysisPanel::emitThresholds() {
    // A value differing from the profile becomes an override.
    auto pick = [](QDoubleSpinBox* s, double profile, bool& set) -> std::optional<double> {
        if (std::abs(s->value() - profile) > 1e-6) set = true;
        if (!set) return std::nullopt;
        return s->value();
    };
    const auto n = pick(nozzle_, thresholds_.profileNozzle, thresholds_.nozzleSet);
    const auto o = pick(overhang_, thresholds_.profileOverhang, thresholds_.overhangSet);
    const auto w = pick(minWall_, thresholds_.profileMinWall, thresholds_.minWallSet);
    emit thresholdsEdited(n, o, w);
}

void AnalysisPanel::setChecks(const std::vector<CheckInfo>& checks) {
    checks_ = checks;
    rebuild();
}

void AnalysisPanel::setThresholds(const Thresholds& t) {
    thresholds_ = t;
    syncing_ = true;
    nozzle_->setValue(t.nozzle);
    overhang_->setValue(t.overhang);
    minWall_->setValue(t.minWall);
    syncing_ = false;
    resetNozzle_->setVisible(t.nozzleSet);
    resetOverhang_->setVisible(t.overhangSet);
    resetMinWall_->setVisible(t.minWallSet);
    auto mark = [](QDoubleSpinBox* s, bool set) {
        QFont f = s->font();
        f.setBold(set);
        s->setFont(f);
    };
    mark(nozzle_, t.nozzleSet);
    mark(overhang_, t.overhangSet);
    mark(minWall_, t.minWallSet);
    printer_->setText(tr("Printer: %1 (nozzle %2 mm). Values in bold are set for this design.")
                          .arg(t.printer, num(t.profileNozzle)));
}

void AnalysisPanel::setBusy(bool busy, qint64 elapsedMs) {
    progress_->setVisible(busy);
    run_->setEnabled(true);
    if (busy) status_->setText(tr("Checking… %1 s").arg(num(elapsedMs / 1000.0, 1)));
}

void AnalysisPanel::setStale() {
    if (!progress_->isVisible()) status_->setText(tr("The design changed; checking again…"));
}

void AnalysisPanel::setError(const QString& text) {
    progress_->hide();
    theme::style(status_, "color: {error};");
    status_->setText(text);
}

void AnalysisPanel::setReport(const analysis::Report& report,
                              const std::function<QString(const std::string&)>& bodyName) {
    rows_.clear();
    for (const auto& issue : report.issues) rows_.push_back({issue, bodyName(issue.bodyId)});
    ran_ = report.checks;
    failures_ = report.failures;
    haveReport_ = true;
    hovered_ = -1;
    progress_->hide();
    theme::style(status_, "color: {muted};");
    const std::size_t errors = report.count(analysis::Severity::Error);
    const std::size_t warnings = report.count(analysis::Severity::Warning);
    const std::size_t infos = report.count(analysis::Severity::Info);
    if (report.bodies.empty())
        status_->setText(tr("Nothing to check: the design has no solid bodies."));
    else if (rows_.empty())
        status_->setText(tr("No problems found: the design should print well."));
    else
        status_->setText(tr("Problems: %1, warnings: %2, notes: %3. Point at one to see it; Fix repairs it.")
                             .arg(errors)
                             .arg(warnings)
                             .arg(infos));
    rebuild();
}

void AnalysisPanel::setHeatChecks(const std::vector<std::string>& ids) {
    syncing_ = true;
    const QString current = heatCheck_->currentData().toString();
    heatCheck_->clear();
    for (const auto& id : ids) heatCheck_->addItem(checkName(id), qs(id));
    const int i = heatCheck_->findData(current);
    if (i >= 0) heatCheck_->setCurrentIndex(i);
    heatCheck_->setEnabled(!ids.empty());
    syncing_ = false;
}

void AnalysisPanel::setHeatMap(bool on, const std::string& checkId) {
    syncing_ = true;
    heatOn_->setChecked(on);
    if (const int i = heatCheck_->findData(qs(checkId)); i >= 0) heatCheck_->setCurrentIndex(i);
    syncing_ = false;
}

void AnalysisPanel::setLegend(const QString& hot, const QString& fine) {
    legend_->setTexts(fine.isEmpty() ? tr("fine") : fine, hot.isEmpty() ? tr("worst") : hot);
}

std::string AnalysisPanel::heatCheck() const { return heatCheck_->currentData().toString().toStdString(); }
bool AnalysisPanel::heatMapOn() const { return heatOn_->isChecked(); }

QTreeWidgetItem* AnalysisPanel::issueItem(int index) const {
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* top = tree_->topLevelItem(i);
        for (int j = 0; j < top->childCount(); ++j)
            if (top->child(j)->data(0, kIssueRole).toInt() == index) return top->child(j);
    }
    return nullptr;
}

void AnalysisPanel::rebuild() {
    syncing_ = true;
    tree_->clear();
    for (const auto& check : checks_) {
        auto* top = new QTreeWidgetItem(tree_);
        top->setData(0, kCheckRole, qs(check.id));
        top->setData(0, kIssueRole, -1);
        top->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        top->setCheckState(0, check.enabled ? Qt::Checked : Qt::Unchecked);
        top->setToolTip(0, checkDescription(check.id) + "\n" + tr("Untick to skip this check."));
        int count = 0;
        analysis::Severity worst = analysis::Severity::Info;
        for (std::size_t i = 0; i < rows_.size(); ++i) {
            const auto& row = rows_[i];
            if (row.issue.checkId != check.id) continue;
            ++count;
            worst = std::max(worst, row.issue.severity);
            auto* item = new QTreeWidgetItem(top);
            item->setData(0, kIssueRole, static_cast<int>(i));
            QString text = issueText(row.issue);
            if (!row.body.isEmpty()) text += QStringLiteral(" · ") + row.body;
            if (row.issue.fix && (row.issue.fix->kind == analysis::FixKind::Advice ||
                                  row.issue.fix->kind == analysis::FixKind::Slicer))
                text += "\n" + fixText(*row.issue.fix);
            item->setText(0, text);
            item->setIcon(0, severityIcon(row.issue.severity));
            QString tip = qs(row.issue.message);
            if (row.issue.fix) tip += "\n" + tr("Suggested: %1").arg(fixText(*row.issue.fix));
            for (const auto& alt : row.issue.alternatives) tip += "\n" + tr("Or: %1").arg(fixText(alt));
            item->setToolTip(0, tip);
            // The Fix button, with the other fixes in its menu.
            const bool applicable = row.issue.fix && row.issue.fix->kind != analysis::FixKind::Advice;
            std::vector<int> altIndex;
            for (std::size_t a = 0; a < row.issue.alternatives.size(); ++a)
                if (row.issue.alternatives[a].kind != analysis::FixKind::Advice) altIndex.push_back(static_cast<int>(a));
            if (applicable || !altIndex.empty()) {
                auto* b = new QToolButton(tree_);
                b->setObjectName("analysisFix");
                b->setAutoRaise(false);
                const int index = static_cast<int>(i);
                if (applicable) {
                    b->setText(row.issue.fix->kind == analysis::FixKind::Slicer ? tr("Slicer") : tr("Fix"));
                    b->setToolTip(fixText(*row.issue.fix));
                    connect(b, &QToolButton::clicked, this, [this, index] { emit fixRequested(index, -1); });
                } else {
                    b->setText(tr("Fix"));
                    b->setPopupMode(QToolButton::InstantPopup);
                }
                const bool adjust = applicable && adjustable_ && adjustable_(*row.issue.fix);
                if (!altIndex.empty() || adjust) {
                    auto* menu = new QMenu(b);
                    if (adjust) {
                        QAction* a = menu->addAction(tr("Adjust First..."), this, [this, index] { emit fixRequested(index, -2); });
                        a->setToolTip(tr("Opens the fix in the command panel with its values filled in"));
                        a->setObjectName("analysisAdjust");
                        if (!altIndex.empty()) menu->addSeparator();
                    }
                    for (int a : altIndex) {
                        menu->addAction(fixText(row.issue.alternatives[static_cast<std::size_t>(a)]), this,
                                        [this, index, a] { emit fixRequested(index, a); });
                    }
                    b->setMenu(menu);
                    if (applicable) b->setPopupMode(QToolButton::MenuButtonPopup);
                }
                tree_->setItemWidget(item, 1, b);
            }
        }
        QString title = checkName(check.id);
        if (count) title += QString(" (%1)").arg(count);
        if (auto f = failures_.find(check.id); f != failures_.end()) {
            title += " — " + tr("failed");
            top->setToolTip(0, qs(f->second));
            top->setIcon(0, severityIcon(analysis::Severity::Error));
        } else if (!check.enabled) {
            top->setIcon(0, QIcon());
        } else if (count) {
            top->setIcon(0, severityIcon(worst));
        } else if (haveReport_ && std::find(ran_.begin(), ran_.end(), check.id) != ran_.end()) {
            top->setIcon(0, okIcon());
        }
        top->setText(0, title);
        QFont f = top->font(0);
        f.setBold(count > 0);
        top->setFont(0, f);
        if (!check.enabled) top->setForeground(0, theme::color(theme::Role::Subtle));
        top->setExpanded(count > 0 && !collapsed_.count(check.id));
    }
    syncing_ = false;
}

bool AnalysisPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == tree_->viewport() && event->type() == QEvent::Leave && hovered_ != -1) {
        hovered_ = -1;
        emit issueHovered(-1);
    }
    return QWidget::eventFilter(watched, event);
}

QString AnalysisPanel::checkName(const std::string& id) {
    if (id == "thin_walls") return tr("Thin walls");
    if (id == "small_details") return tr("Small details");
    if (id == "overhangs") return tr("Overhangs");
    if (id == "horizontal_holes") return tr("Horizontal holes");
    if (id == "elephant_foot") return tr("Sharp bottom edges");
    if (id == "oversize") return tr("Larger than the bed");
    if (id == "clearance") return tr("Clearance between parts");
    if (id == "stability") return tr("Bed contact and stability");
    if (id == "load_direction") return tr("Load across layers");
    return qs(id);
}

QString AnalysisPanel::checkDescription(const std::string& id) {
    if (id == "thin_walls") return tr("Walls thinner than two lines of the nozzle print weak or not at all.");
    if (id == "small_details") return tr("Pins, ribs and letters smaller than the nozzle get lost.");
    if (id == "overhangs") return tr("Faces that hang out further than the overhang angle need support.");
    if (id == "horizontal_holes") return tr("Round holes lying flat sag at the top; a pointed roof prints cleanly.");
    if (id == "elephant_foot") return tr("Sharp edges on the bed bulge out in the first layers; a small chamfer hides it.");
    if (id == "oversize") return tr("Parts that do not fit the printer's build volume.");
    if (id == "clearance") return tr("Parts printed together that are too close fuse into one.");
    if (id == "stability") return tr("Parts with a small footprint that are tall can tip over or come loose.");
    if (id == "load_direction") return tr("Parts are weakest across the layers; a load in that direction can split them.");
    return {};
}

QString AnalysisPanel::issueText(const analysis::Issue& issue) {
    const QString v = num(issue.value);
    const std::string& c = issue.checkId;
    if (c == "thin_walls") return tr("Wall %1 mm thick").arg(v);
    if (c == "small_details") return tr("Detail %1 mm across").arg(v);
    if (c == "overhangs") return tr("Overhang at %1°").arg(num(issue.value, 0));
    if (c == "horizontal_holes") return tr("Hole Ø %1 mm lying flat").arg(v);
    if (c == "elephant_foot") return tr("Sharp edge on the bed");
    if (c == "oversize") return issue.unit == "mm" ? tr("Too large by %1 mm").arg(v) : tr("Does not fit the printer");
    if (c == "clearance") return tr("Gap of %1 mm between parts").arg(v);
    if (c == "stability") return issue.unit == "mm2" ? tr("Bed contact %1 mm²").arg(num(issue.value, 0)) : tr("May tip over");
    if (c == "load_direction") return tr("Load %1° across the layers").arg(num(issue.value, 0));
    return qs(issue.message);
}

QString AnalysisPanel::fixText(const analysis::Fix& fix) {
    using analysis::FixKind;
    switch (fix.kind) {
        case FixKind::Feature:
            if (fix.featureType == "teardrop_hole") return tr("Give the hole a pointed roof");
            if (fix.featureType == "thicken_faces") {
                const QString d = paramText(fix.params, "distance");
                if (d.startsWith('-')) return tr("Move the faces in by %1").arg(d.mid(1));
                return tr("Thicken the wall by %1").arg(d);
            }
            if (fix.featureType == "bed_chamfer") return tr("Chamfer the bottom edges by %1").arg(paramText(fix.params, "size"));
            break;
        case FixKind::EditFeature:
            if (fix.params.is_object() && fix.params.value("type", std::string()) == "chamfer")
                return tr("Turn the rounded edge into a chamfer");
            break;
        case FixKind::Layout:
            if (fix.params.is_object() && fix.params.contains("up")) return tr("Lay the part another way on the bed");
            if (fix.params.is_object() && fix.params.contains("rotateZ"))
                return tr("Turn the part by %1° on the bed").arg(paramText(fix.params, "rotateZ"));
            break;
        case FixKind::Slicer:
            if (fix.params.is_object() && fix.params.contains("brimWidth"))
                return tr("Print with a %1 mm brim (a slicer setting)").arg(paramText(fix.params, "brimWidth"));
            break;
        case FixKind::Advice:
            if (fix.commandId == "print.split")
                return tr("Split the part into %1 pieces with connectors").arg(paramText(fix.params, "pieces"));
            break;
    }
    return qs(fix.description);
}

QIcon AnalysisPanel::severityIcon(analysis::Severity s) {
    switch (s) {
        case analysis::Severity::Error: return dotIcon(theme::color(theme::Role::Error));
        case analysis::Severity::Warning: return dotIcon(theme::color(theme::Role::Warning));
        case analysis::Severity::Info: break;
    }
    return dotIcon(theme::color(theme::Role::Info));
}

QIcon AnalysisPanel::okIcon() { return dotIcon(theme::color(theme::Role::Success), true); }

}  // namespace modeler::app
