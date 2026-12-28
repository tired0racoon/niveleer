// SPDX-License-Identifier: MIT
#include "customize_dialog.h"

#include "icons.h"
#include "panel_figures.h"
#include "viewport.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace modeler::app {

namespace {

constexpr int kMaxTicks = 2000;

int decimalsFor(double step) {
    if (step <= 0) return 2;
    return std::clamp(static_cast<int>(std::ceil(-std::log10(step) - 1e-9)), 0, 4);
}

}  // namespace

CustomizeDialog::CustomizeDialog(std::vector<Item> items, Host host, bool simple, QWidget* parent)
    : QDialog(parent), items_(std::move(items)), host_(std::move(host)), simple_(simple) {
    setObjectName("customizeDialog");
    setWindowTitle(tr("Customize"));
    for (const auto& it : items_) values_[it.name] = it.value;
    build();
}

QString CustomizeDialog::unit(Kind kind) {
    switch (kind) {
        case Kind::Length: return tr(" mm");
        case Kind::Angle: return QStringLiteral("°");
        case Kind::Number: break;
    }
    return {};
}

int CustomizeDialog::toTicks(const Item& item, double value) const {
    const double span = item.max - item.min;
    if (span <= 0) return 0;
    const int ticks = std::clamp(static_cast<int>(std::lround(span / std::max(item.step, 1e-9))), 1, kMaxTicks);
    return std::clamp(static_cast<int>(std::lround((value - item.min) / span * ticks)), 0, ticks);
}

double CustomizeDialog::fromTicks(const Item& item, int ticks) const {
    const double span = item.max - item.min;
    const int count = std::clamp(static_cast<int>(std::lround(span / std::max(item.step, 1e-9))), 1, kMaxTicks);
    double v = item.min + span * ticks / count;
    if (item.step > 0) v = item.min + std::round((v - item.min) / item.step) * item.step;
    return std::clamp(v, item.min, item.max);
}

void CustomizeDialog::build() {
    auto* outer = new QHBoxLayout(this);
    if (simple_) {
        setWindowFlag(Qt::Window);
        resize(1100, 700);
        view_ = new Viewport(this);
        view_->setObjectName("customizeView");
        view_->setMinimumSize(480, 360);
        outer->addWidget(view_, 1);
    } else {
        resize(460, 170 + 66 * std::min(6, static_cast<int>(items_.size())));
    }
    auto* side = new QWidget(this);
    side->setMinimumWidth(simple_ ? 380 : 400);
    side->setMaximumWidth(simple_ ? 460 : 16777215);
    auto* lay = new QVBoxLayout(side);
    lay->setContentsMargins(simple_ ? 8 : 0, 0, 0, 0);
    outer->addWidget(side, simple_ ? 0 : 1);

    lay->addLayout(ui::panelHeader(icons::icon("parameters"), simple_ ? windowTitle() : tr("Customize the design"), side));
    lay->addWidget(ui::note(items_.empty() ? tr("Nothing to customize yet. Mark parameters as customizable in the Parameters "
                                                "window (the Customize column).")
                                           : tr("Drag the sliders: the model follows."),
                            side));

    auto* inner = new QWidget(side);
    auto* rows = new QVBoxLayout(inner);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(ui::kGap + 2);
    for (const auto& item : items_) {
        Row row;
        row.slider = new QSlider(Qt::Horizontal, inner);
        row.slider->setObjectName(QString::fromStdString("slider-" + item.name));
        row.slider->setRange(0, toTicks(item, item.max));
        row.slider->setValue(toTicks(item, item.value));
        row.slider->setMinimumWidth(110);
        row.spin = new QDoubleSpinBox(inner);
        row.spin->setDecimals(decimalsFor(item.step));
        row.spin->setRange(std::min(item.min, item.value), std::max(item.max, item.value));
        row.spin->setSingleStep(item.step);
        row.spin->setValue(item.value);
        row.spin->setSuffix(unit(item.kind));
        row.spin->setKeyboardTracking(false);
        row.spin->setFixedWidth(100);
        const std::string name = item.name;
        connect(row.slider, &QSlider::valueChanged, this, [this, name](int ticks) {
            if (syncing_) return;
            auto it = std::find_if(items_.begin(), items_.end(), [&](const Item& i) { return i.name == name; });
            if (it != items_.end()) changed(name, fromTicks(*it, ticks), true);
        });
        connect(row.spin, &QDoubleSpinBox::valueChanged, this, [this, name](double v) {
            if (!syncing_) changed(name, v, false);
        });
        // What kind of value it is, its name, and the slider with the number.
        auto* editor = new QWidget(inner);
        auto* line = new QHBoxLayout(editor);
        line->setContentsMargins(0, 0, 0, 0);
        line->addWidget(row.slider, 1);
        line->addWidget(row.spin);
        const char* kind = item.kind == Kind::Angle ? "angle" : item.kind == Kind::Length ? "length" : "count";
        row.field = new ui::FigureField(item.label.isEmpty() ? QString::fromStdString(item.name) : item.label,
                                        ui::figures::value("kind", kind), editor, inner);
        row.field->setToolTip(item.formula ? tr("%1 is a formula; moving the slider replaces it by a value")
                                                 .arg(QString::fromStdString(item.name))
                                           : QString::fromStdString(item.name));
        rows->addWidget(row.field);
        // Range and label, for the designer.
        if (!simple_) {
            auto* edit = new QWidget(inner);
            auto* h = new QHBoxLayout(edit);
            h->setContentsMargins(0, 0, 0, 0);
            row.labelEdit = new QLineEdit(item.label, edit);
            row.labelEdit->setPlaceholderText(tr("Label"));
            auto mk = [&](double v, const QString& tip) {
                auto* s = new QDoubleSpinBox(edit);
                s->setRange(-1e6, 1e6);
                s->setDecimals(decimalsFor(item.step) + 1);
                s->setValue(v);
                s->setToolTip(tip);
                s->setKeyboardTracking(false);
                return s;
            };
            row.min = mk(item.min, tr("Smallest value"));
            row.max = mk(item.max, tr("Largest value"));
            row.step = mk(item.step, tr("Step"));
            h->addWidget(row.labelEdit, 1);
            h->addWidget(new QLabel(tr("from"), edit));
            h->addWidget(row.min);
            h->addWidget(new QLabel(tr("to"), edit));
            h->addWidget(row.max);
            h->addWidget(new QLabel(tr("step"), edit));
            h->addWidget(row.step);
            edit->setVisible(false);
            edit->setObjectName("rangeEditor");
            rows->addWidget(edit);
            auto apply = [this, name] {
                auto it = std::find_if(items_.begin(), items_.end(), [&](const Item& i) { return i.name == name; });
                if (it == items_.end()) return;
                Row& rw = rows_[name];
                it->label = rw.labelEdit->text().trimmed();
                it->min = std::min(rw.min->value(), rw.max->value());
                it->max = std::max(rw.min->value(), rw.max->value());
                it->step = rw.step->value() > 0 ? rw.step->value() : it->step;
                syncing_ = true;
                rw.field->setCaption(it->label.isEmpty() ? QString::fromStdString(it->name) : it->label);
                rw.slider->setRange(0, toTicks(*it, it->max));
                rw.slider->setValue(toTicks(*it, values_[name]));
                rw.spin->setRange(it->min, it->max);
                rw.spin->setSingleStep(it->step);
                rw.spin->setDecimals(decimalsFor(it->step));
                syncing_ = false;
                if (host_.rangeChanged) host_.rangeChanged(*it);
            };
            connect(row.labelEdit, &QLineEdit::editingFinished, this, apply);
            connect(row.min, &QDoubleSpinBox::valueChanged, this, apply);
            connect(row.max, &QDoubleSpinBox::valueChanged, this, apply);
            connect(row.step, &QDoubleSpinBox::valueChanged, this, apply);
        }
        rows_[item.name] = row;
    }
    rows->addStretch(1);
    lay->addWidget(ui::scrolling(inner, side), 1);

    if (simple_) {
        auto* save = new QPushButton(tr("Save"), side);
        save->setToolTip(tr("Keep these values in the design file"));
        connect(save, &QPushButton::clicked, this, [this] {
            if (host_.save) host_.save();
        });
        auto* exportButton = new QPushButton(tr("Export for Printing…"), side);
        exportButton->setDefault(true);
        ui::makePrimary(exportButton);
        exportButton->setToolTip(tr("A 3MF file for your slicer, with the parts laid on the bed"));
        connect(exportButton, &QPushButton::clicked, this, [this] {
            if (host_.exportForPrinting) host_.exportForPrinting();
        });
        auto* full = new QPushButton(tr("Open in Niveleer"), side);
        full->setToolTip(tr("Edit the design itself in the full program"));
        connect(full, &QPushButton::clicked, this, [this] {
            if (host_.openFull) host_.openFull();
        });
        auto* close = new QPushButton(tr("Close"), side);
        connect(close, &QPushButton::clicked, this, &QDialog::reject);
        auto* row1 = new QHBoxLayout;
        row1->addWidget(save);
        row1->addWidget(exportButton, 1);
        lay->addLayout(row1);
        auto* row2 = new QHBoxLayout;
        row2->addWidget(full);
        row2->addStretch(1);
        row2->addWidget(close);
        lay->addLayout(row2);
    } else {
        auto* bottom = new QHBoxLayout;
        ranges_ = new QCheckBox(tr("Edit ranges and labels"), side);
        ranges_->setToolTip(tr("For the designer: the smallest and largest value, the step and the label of each slider"));
        connect(ranges_, &QCheckBox::toggled, this, [this](bool on) {
            for (auto* w : findChildren<QWidget*>("rangeEditor")) w->setVisible(on);
        });
        bottom->addWidget(ranges_);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, side);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        bottom->addWidget(buttons);
        lay->addLayout(bottom);
    }
}

void CustomizeDialog::changed(const std::string& name, double value, bool fromSlider) {
    values_[name] = value;
    auto it = rows_.find(name);
    if (it != rows_.end()) {
        syncing_ = true;
        auto item = std::find_if(items_.begin(), items_.end(), [&](const Item& i) { return i.name == name; });
        if (fromSlider) it->second.spin->setValue(value);
        else if (item != items_.end()) it->second.slider->setValue(toTicks(*item, value));
        syncing_ = false;
    }
    // Slider moves come faster than the model rebuilds: one preview for the latest values.
    if (!previewPending_) {
        previewPending_ = true;
        QTimer::singleShot(0, this, &CustomizeDialog::flushPreview);
    }
}

void CustomizeDialog::flushPreview() {
    previewPending_ = false;
    if (host_.preview) host_.preview(values_);
}

CustomizeDialog::Values CustomizeDialog::values() const { return values_; }

void CustomizeDialog::setValue(const std::string& name, double value) {
    auto it = rows_.find(name);
    if (it == rows_.end()) return;
    auto item = std::find_if(items_.begin(), items_.end(), [&](const Item& i) { return i.name == name; });
    it->second.slider->setValue(toTicks(*item, value));
}

QSlider* CustomizeDialog::slider(const std::string& name) const {
    auto it = rows_.find(name);
    return it == rows_.end() ? nullptr : it->second.slider;
}

void CustomizeDialog::done(int r) {
    if (!committed_) {
        committed_ = true;
        if (previewPending_) previewPending_ = false;
        if (r == QDialog::Accepted) {
            if (host_.commit) host_.commit(values_);
        } else if (host_.cancel) {
            host_.cancel();
        }
    }
    QDialog::done(r);
}

}  // namespace modeler::app
