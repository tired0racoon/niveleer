// CommandPanel: the rows of the form and their editors, shared by the built-in
// commands and the ones described as data. A row is a drawing of what the value
// measures, its caption and the editor; a choice is a row of picture cards.
// SPDX-License-Identifier: MIT
#include "command_panel.h"

#include "icons.h"
#include "panel_kit.h"
#include "theme.h"

#include <QSignalBlocker>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QScrollArea>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <set>

namespace modeler::app {

using core::Json;

namespace {

constexpr int kStep = 24;  // of the - and + buttons
constexpr int kValueWidth = kStep * 2 + ui::kNumberWidth - 16;  // [-] value [+], and the slider below

// 1, 2 or 5 times a power of ten, at least `v`.
double niceCeil(double v) {
    if (v <= 0) return 1.0;
    const double p = std::pow(10.0, std::floor(std::log10(v)));
    for (double m : {1.0, 2.0, 5.0, 10.0})
        if (m * p >= v - 1e-12) return m * p;
    return 10.0 * p;
}

// Fields a beginner can leave alone: they have good defaults, or a click in
// the view sets them. They fold away under "More".
bool rarelyUsed(const std::string& type, const std::string& key, bool optional) {
    static const std::set<std::string> always = {
        "targets",   "tolerance", "deflection", "clearance",    "interference",     "points",       "seed",       "keepTools",
        "centerRef", "pivot",     "flip",       "hand",         "layerSide",        "nutHeight",    "sacrificialLayer",
        "reverse",   "valign",    "weight",     "spacing",      "pressureAngle",    "partialCells", "resolution", "catchBody",
        "reliefDiameter", "tipThickness", "screws", "pry", "pryWidth"};
    if (key == "spacing" || key == "flip") return type == "text" || type.rfind("part_", 0) == 0 || type == "trim_surface";
    if (always.count(key)) return true;
    if (key == "axis") return type == "cylinder" || type == "cone" || type == "torus";
    if (key == "position" && type == "construction_plane") return true;
    return optional && (key == "position" || key == "body" || key == "pitch" || key == "face2");
}

QString shortCaption(const QString& label) {
    // "Socket head cap (ISO 4762)": the standard goes to the tooltip.
    const int bracket = label.indexOf(" (");
    return bracket > 0 && label.size() > 12 ? label.left(bracket) : label;
}

}  // namespace

// ----- Rows -----

void CommandPanel::clearForm() {
    // The form is made anew; it is at most ui::kColumnWidth wide.
    formHost_ = new QWidget(scroll_);
    auto* outer = new QHBoxLayout(formHost_);
    outer->setContentsMargins(0, 0, 4, 0);
    auto* inner = new QWidget(formHost_);
    inner->setMaximumWidth(ui::kColumnWidth);
    outer->addWidget(inner, 100);
    outer->addStretch(1);
    form_ = new QVBoxLayout(inner);
    form_->setContentsMargins(0, 0, 0, 0);
    form_->setSpacing(10);
    more_ = new ui::FoldSection(tr("More"), "panel/more", inner);
    more_->body()->setSpacing(10);
    form_->addWidget(more_);
    form_->addStretch(1);
    scroll_->setWidget(formHost_);  // deletes the previous form
    rows_.clear();
    editors_.clear();
    lengths_.clear();
    vectors_.clear();
    picks_.clear();
    pointLists_.clear();
    activePick_ = -1;
    edgeBody_.clear();
}

void CommandPanel::addRow(const std::string& key, const QString& caption, const QString& tooltip, QWidget* editor, RowKind kind) {
    auto* row = new QWidget(form_->parentWidget());
    auto* text = new QVBoxLayout;
    text->setSpacing(3);
    if (!caption.isEmpty()) {
        auto* l = new QLabel(caption, row);
        l->setWordWrap(true);
        l->setToolTip(tooltip);
        theme::style(l, "color: {strong}; font-weight: 600;");
        text->addWidget(l);
    }
    const bool measured = kind != RowKind::Plain;
    if (measured) {
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(8);
        // A plugin's own field without a drawing gets the one of its kind.
        const bool own = diagrams::has(commandType_, key);
        const char* general = kind == RowKind::Angle ? "angle" : kind == RowKind::Count ? "count" : kind == RowKind::Point ? "point" : "length";
        auto* d = new ParamDiagram(own ? commandType_ : diagrams::kGeneral, own ? key : general, &diagramValues_, editor, row);
        d->setToolTip(tooltip.isEmpty() ? caption : tooltip);
        if (own) d->setProperty("ownKey", QString::fromStdString(key));
        connect(this, &CommandPanel::paramsChanged, d, qOverload<>(&QWidget::update));
        h->addWidget(d, 0, Qt::AlignTop);
        text->addWidget(editor, 0, Qt::AlignLeft);
        text->addStretch(1);
        h->addLayout(text, 1);
    } else {
        text->setContentsMargins(0, 0, 0, 0);
        text->addWidget(editor);
        row->setLayout(text);
    }
    const FieldSpec* spec = fieldSpec(key);
    const bool more = rarelyUsed(commandType_, key, spec ? spec->optional : false);
    if (more) more_->body()->addWidget(row);
    else form_->insertWidget(form_->indexOf(more_), row);
    rows_.push_back({key, row, more, measured});
}

void CommandPanel::showRows(const std::function<bool(const std::string&)>& visible) {
    bool any = false;
    for (const Row& r : rows_) {
        const bool on = visible(r.key);
        r.widget->setVisible(on);
        any = any || (on && r.more);
    }
    more_->setVisible(any);
}

std::vector<std::string> CommandPanel::diagramKeys() const {
    std::vector<std::string> keys;
    for (const ParamDiagram* d : formHost_->findChildren<ParamDiagram*>())
        if (const QVariant k = d->property("ownKey"); k.isValid()) keys.push_back(k.toString().toStdString());
    return keys;
}

std::vector<std::string> CommandPanel::keysWithoutDrawing() const {
    std::vector<std::string> out;
    const auto drawn = diagramKeys();
    for (const Row& r : rows_)
        if (r.measured && std::find(drawn.begin(), drawn.end(), r.key) == drawn.end()) out.push_back(r.key);
    // A few options that differ in shape are cards; long lists stay lists.
    for (const auto& [key, w] : editors_)
        if (w->property("choices").isValid() && w->property("choices").toInt() <= kMaxCards && !qobject_cast<ui::ChoiceCards*>(w))
            out.push_back(key);
    return out;
}

int CommandPanel::formMinimumWidth() const { return formHost_->minimumSizeHint().width(); }

// ----- Choices -----

QWidget* CommandPanel::makeChoiceEditor(const std::string& key, const std::vector<Choice>& options, const std::string& current,
                                        const QString& tooltip) {
    QWidget* editor = nullptr;
    const bool few = options.size() <= static_cast<std::size_t>(kMaxCards);
    int letters = 0;
    for (const Choice& o : options) letters += static_cast<int>(o.label.size());
    if (few && std::all_of(options.begin(), options.end(),
                           [&](const Choice& o) { return diagrams::hasChoice(commandType_, key, o.value); })) {
        auto* cards = new ui::ChoiceCards(formHost_);
        for (const Choice& o : options)
            cards->add(QString::fromStdString(o.value), shortCaption(o.label),
                       [type = commandType_, key, value = o.value](QPainter& p, const QRectF& r, bool) {
                           diagrams::paintChoice(p, r, type, key, value);
                       },
                       tooltip.isEmpty() ? o.label : o.label + "\n" + tooltip);
        cards->setCompact(true);
        cards->setCurrent(QString::fromStdString(current));
        connect(cards, &ui::ChoiceCards::chosen, this, [this, cards](const QString& id) {
            cards->setProperty("choice", id);
            emit paramsChanged();
        });
        editor = cards;
    } else if (options.size() <= 4 && letters <= 30) {
        // Words are enough: every option visible, one click.
        auto* host = new QWidget(formHost_);
        auto* row = new QHBoxLayout(host);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(2);
        auto* group = new QButtonGroup(host);
        for (const Choice& o : options) {
            auto* b = new QToolButton(host);
            b->setText(o.label);
            b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            b->setToolTip(tooltip.isEmpty() ? o.label : o.label + "\n" + tooltip);
            b->setCheckable(true);
            b->setChecked(current == o.value);
            b->setProperty("choice", QString::fromStdString(o.value));
            group->addButton(b);
            row->addWidget(b);
            connect(b, &QToolButton::toggled, this, [this, host, b](bool on) {
                if (!on) return;
                host->setProperty("choice", b->property("choice"));
                emit paramsChanged();
            });
        }
        editor = host;
    } else {
        auto* combo = new QComboBox(formHost_);
        combo->setMaximumWidth(260);
        combo->setMinimumContentsLength(12);
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setToolTip(tooltip);
        for (const Choice& o : options) {
            combo->addItem(o.icon.isEmpty() ? QIcon() : icons::icon(o.icon), o.label, QString::fromStdString(o.value));
            if (o.value == current) combo->setCurrentIndex(combo->count() - 1);
        }
        connect(combo, &QComboBox::currentIndexChanged, this, [this, combo] {
            combo->setProperty("choice", combo->currentData());
            emit paramsChanged();
        });
        editor = combo;
    }
    editor->setProperty("choice", QString::fromStdString(current));
    editor->setProperty("choices", static_cast<int>(options.size()));
    editors_[key] = editor;
    return editor;
}

bool CommandPanel::setChoiceValue(const std::string& key, const std::string& value) {
    auto it = editors_.find(key);
    if (it == editors_.end()) return false;
    const QString id = QString::fromStdString(value);
    if (auto* cards = qobject_cast<ui::ChoiceCards*>(it->second)) {
        cards->setCurrent(id);
        if (cards->current() != id) return false;
        cards->setProperty("choice", id);
        emit paramsChanged();
        return true;
    }
    if (auto* combo = qobject_cast<QComboBox*>(it->second)) {
        const int i = combo->findData(id);
        if (i < 0) return false;
        combo->setCurrentIndex(i);
        return true;
    }
    for (auto* b : it->second->findChildren<QToolButton*>())
        if (b->property("choice").toString() == id) {
            b->setChecked(true);
            return true;
        }
    return false;
}

// ----- Points and directions -----

QWidget* CommandPanel::makeVectorEditor(const std::string& key, const std::array<QString, 3>& values, const QString& tooltip,
                                        bool optional) {
    // One below the other: whole values stay readable in a narrow panel.
    auto* host = new QWidget(formHost_);
    auto* grid = new QGridLayout(host);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(6);
    grid->setVerticalSpacing(2);
    std::vector<QLineEdit*> edits;
    const char* axes[] = {"X", "Y", "Z"};
    const char* colours[] = {"{error}", "{success}", "{info}"};  // as the arrows in the view
    for (int i = 0; i < 3; ++i) {
        auto* l = new QLabel(axes[i], host);
        theme::style(l, QString("color: %1; font-weight: bold;").arg(colours[i]));
        auto* e = ui::number(new QLineEdit(values[static_cast<std::size_t>(i)], host));
        e->setProperty("axisIndex", i);
        e->setToolTip(tooltip);
        if (optional) e->setPlaceholderText(tr("auto"));
        connect(e, &QLineEdit::textChanged, this, &CommandPanel::paramsChanged);
        grid->addWidget(l, i, 0);
        grid->addWidget(e, i, 1);
        edits.push_back(e);
    }
    static const std::set<std::string> directions = {"normal", "direction", "direction2", "pull", "axis"};
    if (!optional && !genericMode() && directions.count(key))
        // A direction along a world axis is one click; a second click turns it round.
        for (int i = 0; i < 3; ++i) {
            auto* b = new QToolButton(host);
            b->setText(axes[i]);
            b->setObjectName(QString("along-%1-%2").arg(QString::fromStdString(key), axes[i]));
            b->setToolTip(tr("Along the %1 axis; click again for the opposite direction").arg(axes[i]));
            connect(b, &QToolButton::clicked, this, [this, edits, i] {
                bool already = true;
                for (int k = 0; k < 3; ++k) already = already && edits[static_cast<std::size_t>(k)]->text().trimmed() == (k == i ? "1" : "0");
                for (int k = 0; k < 3; ++k) {
                    const QSignalBlocker quiet(edits[static_cast<std::size_t>(k)]);
                    edits[static_cast<std::size_t>(k)]->setText(k != i ? "0" : already ? "-1" : "1");
                }
                emit paramsChanged();
            });
            grid->addWidget(b, i, 2);
        }
    if (optional) {
        auto* reset = new QToolButton(host);
        reset->setText(QString::fromUtf8("×"));
        reset->setAutoRaise(true);
        reset->setToolTip(tr("Clear: back to the default (the face centre)"));
        connect(reset, &QToolButton::clicked, this, [this, key] { clearPointValue(key); });
        grid->addWidget(reset, 0, 2);
    }
    vectors_[key] = edits;
    return host;
}

// ----- Numbers -----

QToolButton* CommandPanel::stepButton(QWidget* host, bool up) {
    auto* b = new QToolButton(host);
    b->setText(up ? "+" : QString::fromUtf8("−"));
    b->setAutoRepeat(true);
    b->setFixedSize(kStep, kStep);
    return b;
}

QWidget* CommandPanel::makeSpinEditor(QAbstractSpinBox* box) {
    auto* host = new QWidget(formHost_);
    auto* row = new QHBoxLayout(host);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(2);
    auto* less = stepButton(host, false);
    auto* more = stepButton(host, true);
    box->setParent(host);
    box->setButtonSymbols(QAbstractSpinBox::NoButtons);
    box->setFixedSize(kValueWidth - 2 * kStep, kStep);
    row->addWidget(less);
    row->addWidget(box);
    row->addWidget(more);
    connect(less, &QToolButton::clicked, box, &QAbstractSpinBox::stepDown);
    connect(more, &QToolButton::clicked, box, &QAbstractSpinBox::stepUp);
    return host;
}

QString CommandPanel::formatValue(const LengthField& f, double v) {
    if (f.whole) return QString::number(std::lround(v));
    const QString n = QString::number(v, 'g', 6);
    return f.angle ? n + " deg" : f.plain ? n : n + " mm";
}

// A value: [-] [expression] [+] with a slider below. The text stays the source
// of truth (it may be an expression); the buttons, the wheel and the slider
// write plain numbers.
QWidget* CommandPanel::makeLengthEditor(const std::string& key, const QString& text, const LengthField& kind) {
    auto* host = new QWidget(formHost_);
    host->setFixedWidth(kValueWidth + 4);
    auto* col = new QVBoxLayout(host);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(1);
    auto* row = new QHBoxLayout();
    row->setSpacing(2);
    col->addLayout(row);

    LengthField lf = kind;
    const QString tip = lf.angle   ? tr("Step by 1 degree (Shift: 15, Ctrl: 0.1). The mouse wheel over the field works too.")
                        : lf.whole ? tr("One more or one less. The mouse wheel over the field works too.")
                                   : tr("Step by 1 mm (Shift: 10 mm, Ctrl: 0.1 mm). The mouse wheel over the field works too.");
    lf.edit = new QLineEdit(text, host);
    lf.edit->setFixedHeight(kStep);
    lf.edit->setProperty("lengthKey", QString::fromStdString(key));
    lf.edit->installEventFilter(this);
    for (bool up : {false, true}) {
        auto* b = stepButton(host, up);
        b->setToolTip(tip);
        connect(b, &QToolButton::clicked, this, [this, key, up] { stepLength(key, up ? 1 : -1); });
        if (up) row->addWidget(lf.edit, 1);
        row->addWidget(b);
    }

    lf.slider = new QSlider(Qt::Horizontal, host);
    lf.slider->setRange(0, 1000);
    lf.slider->setToolTip(tr("Drag to change the value"));
    col->addWidget(lf.slider);
    editors_[key] = lf.edit;
    lengths_[key] = lf;

    if (const auto v = lengthValue(key); v && !lengths_[key].fixedRange) {
        LengthField& f = lengths_[key];
        f.max = std::max(f.whole ? 10.0 : 20.0, niceCeil(std::max(std::abs(*v) * 3.0, f.whole ? 10.0 : 20.0)));
        if (f.ceiling) f.max = std::min(f.max, *f.ceiling);
        if (f.bothWays) f.lo = -f.max;
    }
    syncSlider(key);

    connect(lf.edit, &QLineEdit::textChanged, this, [this, key] {
        if (!syncing_) syncSlider(key);
        emit paramsChanged();
    });
    connect(lf.slider, &QSlider::valueChanged, this, [this, key](int pos) {
        if (syncing_) return;
        LengthField& f = lengths_[key];
        const double step = f.whole ? 1.0 : niceCeil((f.max - f.lo) / 500.0);
        double v = std::round((f.lo + pos / 1000.0 * (f.max - f.lo)) / step) * step;
        if (!f.fixedRange && !f.bothWays) v = std::max(step, v);
        syncing_ = true;
        f.edit->setText(formatValue(f, v));
        syncing_ = false;
    });
    connect(lf.slider, &QSlider::sliderReleased, this, [this, key] {
        // Near the end of the range: give the next drag room to grow.
        LengthField& f = lengths_[key];
        if (!f.fixedRange && !f.ceiling && (f.slider->value() > 900 || (f.bothWays && f.slider->value() < 100))) {
            f.max = niceCeil(f.max * 2.0);
            if (f.bothWays) f.lo = -f.max;
            syncSlider(key);
        }
    });
    return host;
}

void CommandPanel::syncSlider(const std::string& key) {
    auto it = lengths_.find(key);
    if (it == lengths_.end()) return;
    LengthField& f = it->second;
    const auto v = lengthValue(key);
    // An empty field uses its default: nothing to drag yet.
    f.slider->setVisible(v.has_value() || !f.edit->text().trimmed().isEmpty());
    f.slider->setEnabled(v.has_value());
    if (!v) return;
    if (std::abs(*v) > f.max && !f.fixedRange) {
        f.max = niceCeil(std::abs(*v) * 1.5);
        if (f.bothWays) f.lo = -f.max;
    }
    const QSignalBlocker block(f.slider);
    const double span = std::max(1e-9, f.max - f.lo);
    f.slider->setValue(static_cast<int>(std::lround(std::clamp((*v - f.lo) / span, 0.0, 1.0) * 1000.0)));
}

std::optional<double> CommandPanel::lengthValue(const std::string& key) const {
    auto it = lengths_.find(key);
    if (it == lengths_.end()) return std::nullopt;
    const auto& eval = it->second.angle ? evaluateAngle_ : evaluate_;
    if (!eval || it->second.edit->text().trimmed().isEmpty()) return std::nullopt;
    return eval(it->second.edit->text());
}

void CommandPanel::setLengthValue(const std::string& key, double mm) {
    auto it = lengths_.find(key);
    if (it == lengths_.end()) return;
    it->second.edit->setText(formatValue(it->second, mm));  // syncs the slider and emits paramsChanged
}

void CommandPanel::stepLength(const std::string& key, int direction) {
    auto it = lengths_.find(key);
    if (it == lengths_.end()) return;
    const LengthField& f = it->second;
    // From an empty field the first step starts at zero.
    const double v = lengthValue(key).value_or(0.0);
    if (!lengthValue(key) && !f.edit->text().trimmed().isEmpty()) return;
    const auto mods = QApplication::keyboardModifiers();
    const double big = f.angle ? 15.0 : 10.0;
    const double step = f.whole ? 1.0 : f.plain ? 0.1 : (mods & Qt::ShiftModifier) ? big : (mods & Qt::ControlModifier) ? 0.1 : 1.0;
    // Snap to the step grid, then move one step.
    double next = std::round(v / step) * step + direction * step;
    if (std::abs(next - v) < step * 0.5) next += direction * step;
    if (f.fixedRange) next = std::clamp(next, f.lo, f.max);
    else if (!f.bothWays) next = std::max(f.whole ? 1.0 : step >= 1.0 ? 0.1 : step, next);
    setLengthValue(key, next);
}

}  // namespace modeler::app
