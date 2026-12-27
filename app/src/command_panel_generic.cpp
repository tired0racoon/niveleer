// CommandPanel, generic mode: the form of a command described as data (a
// command descriptor), with the same editors, sliders, pick fields and live
// preview as the built-in commands.
// SPDX-License-Identifier: MIT
#include "command_panel.h"

#include "icons.h"
#include "theme.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace modeler::app {

using core::Json;
using Kind = CommandPanel::FieldSpec::Kind;

namespace {

QString displayValue(const Json& v) {
    if (v.is_string()) return QString::fromStdString(v.get<std::string>());
    if (v.is_null()) return {};
    return QString::fromStdString(v.dump());
}

double niceCeil(double v) {
    if (v <= 0) return 1.0;
    const double p = std::pow(10.0, std::floor(std::log10(v)));
    for (double m : {1.0, 2.0, 5.0, 10.0})
        if (m * p >= v - 1e-12) return m * p;
    return 10.0 * p;
}

QString iconNameFor(const CommandPanel::FieldSpec& s) {
    const std::string& k = s.key;
    auto has = [&](const char* part) {
        std::string lower = k;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
        return lower.find(part) != std::string::npos;
    };
    switch (s.kind) {
        case Kind::Length:
            if (has("diameter") || has("radius") || has("bore") || has("module")) return "dim-radius";
            if (has("depth") || has("height")) return "dim-height";
            if (has("width")) return "dim-width";
            if (has("thick")) return "dim-thickness";
            if (has("clearance") || has("gap") || has("offset")) return "dim-normal";
            return "dim-distance";
        case Kind::Angle: return "dim-angle";
        case Kind::Integer: return "dim-count";
        case Kind::Point: return "dim-position";
        case Kind::Plane: return "construction_plane";
        default: return {};
    }
}

QIcon pickIcon(CommandPanel::Pick kind) {
    switch (kind) {
        case CommandPanel::Pick::Edges: return icons::icon("select-edge");
        case CommandPanel::Pick::Faces: return icons::icon("select-face");
        case CommandPanel::Pick::Plane: return icons::icon("construction_plane");
        case CommandPanel::Pick::Point: return icons::icon("dim-position");
        default: return icons::icon("select-body");
    }
}

QString mm(double v) { return QString::number(v, 'g', 6) + " mm"; }

}  // namespace

const CommandPanel::FieldSpec* CommandPanel::fieldSpec(const std::string& key) const {
    for (const auto& s : specs_)
        if (s.key == key) return &s;
    return nullptr;
}

void CommandPanel::setHeader(const QString& title, const QIcon& icon, const QString& hint) {
    if (!title.isEmpty()) title_->setText(title);
    if (!icon.isNull()) iconLabel_->setPixmap(icon.pixmap(32, 32));
    hint_->setText(hint);
    hint_->setVisible(!hint.isEmpty());
}

QWidget* CommandPanel::specLabel(const FieldSpec& spec) {
    auto* host = new QWidget(formHost_);
    host->setProperty("paramKey", QString::fromStdString(spec.key));
    host->setToolTip(spec.tooltip);
    auto* row = new QHBoxLayout(host);
    row->setContentsMargins(0, 4, 0, 0);
    row->setSpacing(4);
    if (const QString iconName = iconNameFor(spec); !iconName.isEmpty()) {
        auto* ic = new QLabel(host);
        ic->setPixmap(icons::icon(iconName).pixmap(16, 16));
        row->addWidget(ic);
    }
    auto* text = new QLabel(spec.label, host);
    theme::style(text, "color: {strong}; font-weight: 600;");
    row->addWidget(text, 1);
    return host;
}

QWidget* CommandPanel::makePickButton(PickField& pf) {
    pf.button = new QToolButton(formHost_);
    pf.button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    pf.button->setIcon(pickIcon(pf.kind));
    pf.button->setIconSize(QSize(20, 20));
    pf.button->setCheckable(true);
    pf.button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    pf.button->setMinimumWidth(60);
    pf.button->installEventFilter(this);
    theme::style(pf.button,
                 "QToolButton { text-align: left; padding: 4px; border: 1px solid {border}; border-radius: 4px; "
                 "background: {base}; }"
                 "QToolButton:checked { border: 2px solid {accent}; background: {accentSoft}; }");
    const int index = static_cast<int>(picks_.size());
    connect(pf.button, &QToolButton::clicked, this, [this, index] { activatePickField(index); });
    QWidget* field = pf.button;
    if (pf.kind == Pick::Plane) {
        // Quick choices next to the pick button: the origin planes.
        auto* host = new QWidget(formHost_);
        auto* row = new QHBoxLayout(host);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(2);
        row->addWidget(pf.button, 1);
        for (const QString& q : {QString("XY"), QString("XZ"), QString("YZ")}) {
            auto* b = new QToolButton(host);
            b->setText(q);
            b->setToolTip(tr("Origin plane %1").arg(q));
            row->addWidget(b);
            connect(b, &QToolButton::clicked, this, [this, index, q] {
                setPickValue(index, q.toStdString());
                advanceToEmptyPickField();
            });
        }
        field = host;
    }
    // Optional picks can be emptied again (the feature then uses its default).
    if (const FieldSpec* spec = fieldSpec(pf.key); spec && spec->optional) {
        auto* host = new QWidget(formHost_);
        auto* row = new QHBoxLayout(host);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(2);
        row->addWidget(field, 1);
        auto* clear = new QToolButton(host);
        clear->setText(QString::fromUtf8("×"));
        clear->setToolTip(tr("Clear: use the default"));
        row->addWidget(clear);
        connect(clear, &QToolButton::clicked, this, [this, index] {
            const PickField& f = picks_[static_cast<std::size_t>(index)];
            setPickValue(index, (f.kind == Pick::Bodies || (!f.single && (f.kind == Pick::Faces || f.kind == Pick::Edges)))
                                    ? Json::array()
                                    : Json(std::string()));
        });
        field = host;
    }
    return field;
}

void CommandPanel::buildGenericForm(const Json& params) {
    for (const FieldSpec& spec : specs_) {
        const Json v = params.contains(spec.key) ? params[spec.key] : Json();
        QWidget* editor = nullptr;
        switch (spec.kind) {
            case Kind::Length:
            case Kind::Angle: {
                editor = makeLengthEditor(spec.key, displayValue(v));
                LengthField& lf = lengths_[spec.key];
                lf.angle = spec.kind == Kind::Angle;
                if (spec.optional) lf.edit->setPlaceholderText(tr("Automatic"));
                const double lo = spec.min.value_or(lf.angle ? -360.0 : 0.0);
                const double hi = spec.max.value_or(lf.angle ? 360.0 : 1e9);
                if (lf.angle || hi - lo <= 50.0) {
                    lf.fixedRange = true;
                    lf.lo = lo;
                    lf.max = hi;
                } else {
                    lf.lo = 0.0;
                    if (const auto cur = lengthValue(spec.key)) lf.max = niceCeil(std::max(*cur * 3.0, 20.0));
                    lf.max = std::min(lf.max, hi);
                }
                if (lf.angle)
                    for (auto* b : editor->findChildren<QToolButton*>())
                        b->setToolTip(tr("Step by 1 degree (Shift: 15, Ctrl: 0.1). The mouse wheel over the field works too."));
                lf.edit->setToolTip(spec.tooltip);
                syncSlider(spec.key);
                break;
            }
            case Kind::Integer: {
                auto* sb = new QSpinBox(formHost_);
                sb->setRange(spec.min ? static_cast<int>(std::ceil(*spec.min)) : -1000000,
                             spec.max ? static_cast<int>(std::floor(*spec.max)) : 1000000);
                sb->setValue(v.is_number() ? static_cast<int>(std::lround(v.get<double>()))
                                           : displayValue(v).toInt());
                sb->setToolTip(spec.tooltip);
                connect(sb, &QSpinBox::valueChanged, this, &CommandPanel::paramsChanged);
                editors_[spec.key] = sb;
                editor = sb;
                break;
            }
            case Kind::Number: {
                auto* sb = new QDoubleSpinBox(formHost_);
                const double lo = spec.min.value_or(-1e6), hi = spec.max.value_or(1e6);
                sb->setRange(lo, hi);
                sb->setDecimals(3);
                sb->setSingleStep(spec.min && spec.max ? niceCeil((hi - lo) / 50.0) : 0.1);
                sb->setValue(v.is_number() ? v.get<double>() : displayValue(v).toDouble());
                sb->setToolTip(spec.tooltip);
                connect(sb, &QDoubleSpinBox::valueChanged, this, &CommandPanel::paramsChanged);
                editors_[spec.key] = sb;
                editor = sb;
                break;
            }
            case Kind::Choice: {
                if (spec.choices.empty()) break;
                const std::string current = v.is_string() ? v.get<std::string>() : spec.choices.front().value;
                int letters = 0;
                for (const auto& c : spec.choices) letters += static_cast<int>(c.label.size());
                if (spec.choices.size() <= 4 && letters <= 30) {
                    // Segmented buttons: every option visible, one click.
                    auto* host = new QWidget(formHost_);
                    auto* grid = new QGridLayout(host);
                    grid->setContentsMargins(0, 0, 0, 0);
                    grid->setSpacing(2);
                    auto* group = new QButtonGroup(host);
                    int n = 0;
                    const int columns = static_cast<int>(spec.choices.size());
                    for (const auto& opt : spec.choices) {
                        auto* b = new QToolButton(host);
                        b->setText(opt.label);
                        if (!opt.icon.isEmpty()) b->setIcon(icons::icon(opt.icon));
                        b->setToolButtonStyle(opt.icon.isEmpty() ? Qt::ToolButtonTextOnly : Qt::ToolButtonTextBesideIcon);
                        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
                        b->setMinimumWidth(36);
                        b->setToolTip(spec.tooltip.isEmpty() ? opt.label : opt.label + "\n" + spec.tooltip);
                        b->setCheckable(true);
                        b->setChecked(current == opt.value);
                        b->setProperty("choice", QString::fromStdString(opt.value));
                        group->addButton(b);
                        grid->addWidget(b, 0, n++ % columns);
                        connect(b, &QToolButton::toggled, this, [this, host, b](bool on) {
                            if (!on) return;
                            host->setProperty("choice", b->property("choice"));
                            emit paramsChanged();
                        });
                    }
                    host->setProperty("choice", QString::fromStdString(current));
                    editor = host;
                } else {
                    auto* combo = new QComboBox(formHost_);
                    combo->setToolTip(spec.tooltip);
                    for (const auto& opt : spec.choices) {
                        combo->addItem(opt.icon.isEmpty() ? QIcon() : icons::icon(opt.icon), opt.label,
                                       QString::fromStdString(opt.value));
                        if (opt.value == current) combo->setCurrentIndex(combo->count() - 1);
                    }
                    combo->setProperty("choice", combo->currentData());
                    connect(combo, &QComboBox::currentIndexChanged, this, [this, combo] {
                        combo->setProperty("choice", combo->currentData());
                        emit paramsChanged();
                    });
                    editor = combo;
                }
                editors_[spec.key] = editor;
                break;
            }
            case Kind::Flag: {
                auto* cb = new QCheckBox(spec.label, formHost_);
                cb->setProperty("paramKey", QString::fromStdString(spec.key));
                cb->setToolTip(spec.tooltip);
                cb->setChecked(v.is_boolean() ? v.get<bool>() : (v.is_string() && v.get<std::string>() == "true"));
                connect(cb, &QCheckBox::toggled, this, &CommandPanel::paramsChanged);
                editors_[spec.key] = cb;
                form_->addRow(cb);
                continue;  // spans the row, no separate label
            }
            case Kind::Text: {
                auto* le = new QLineEdit(displayValue(v), formHost_);
                le->setToolTip(spec.tooltip);
                connect(le, &QLineEdit::textChanged, this, &CommandPanel::paramsChanged);
                editors_[spec.key] = le;
                editor = le;
                break;
            }
            case Kind::Face:
            case Kind::Edge:
            case Kind::Body:
            case Kind::Plane: {
                PickField pf;
                pf.key = spec.key;
                pf.single = !spec.multiple;
                pf.kind = spec.kind == Kind::Face   ? Pick::Faces
                          : spec.kind == Kind::Edge ? Pick::Edges
                          : spec.kind == Kind::Plane ? Pick::Plane
                          : spec.multiple            ? Pick::Bodies
                                                     : Pick::Body;
                if (spec.kind == Kind::Plane || spec.kind == Kind::Body) pf.single = !spec.multiple;
                // Values as the panel keeps them: a string for one item, a list for several.
                if (spec.multiple) {
                    pf.value = v.is_array() ? v : (v.is_string() && !v.get<std::string>().empty() ? Json::array({v}) : Json::array());
                } else {
                    pf.value = v.is_string() ? v : (v.is_array() && !v.empty() && v[0].is_string() ? v[0] : Json(std::string()));
                }
                editor = makePickButton(pf);
                picks_.push_back(pf);
                refreshPickButton(picks_.back());
                picks_.back().button->setToolTip(spec.tooltip);
                break;
            }
            case Kind::Point: {
                if (spec.multiple) {
                    // A list of points added by clicking on the face.
                    auto* host = new QWidget(formHost_);
                    auto* row = new QHBoxLayout(host);
                    row->setContentsMargins(0, 0, 0, 0);
                    row->setSpacing(2);
                    PointList pl;
                    pl.label = new QLabel(host);
                    pl.label->setToolTip(spec.tooltip);
                    pl.add = new QToolButton(host);
                    pl.add->setText(tr("Add"));
                    pl.add->setIcon(icons::icon("dim-position"));
                    pl.add->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
                    pl.add->setCheckable(true);
                    pl.add->setToolTip(tr("While pressed, every click on the face adds a point"));
                    auto* clear = new QToolButton(host);
                    clear->setText(tr("Clear"));
                    if (v.is_array())
                        for (const auto& p : v)
                            if (p.is_array() && p.size() == 3) pl.points.push_back(p);
                    row->addWidget(pl.label, 1);
                    row->addWidget(pl.add);
                    row->addWidget(clear);
                    const std::string key = spec.key;
                    connect(clear, &QToolButton::clicked, this, [this, key] {
                        pointLists_[key].points = Json::array();
                        refreshPointList(key);
                        emit paramsChanged();
                    });
                    pointLists_[key] = pl;
                    refreshPointList(key);
                    editor = host;
                    break;
                }
                auto* host = new QWidget(formHost_);
                auto* row = new QHBoxLayout(host);
                row->setContentsMargins(0, 0, 0, 0);
                row->setSpacing(4);
                std::vector<QLineEdit*> edits;
                const char* axes[] = {"X", "Y", "Z"};
                const char* colors[] = {"#c62828", "#2e7d32", "#1565c0"};
                for (int i = 0; i < 3; ++i) {
                    auto* l = new QLabel(QString("<b style='color:%1'>%2</b>").arg(colors[i], axes[i]), host);
                    auto* e = new QLineEdit(v.is_array() && v.size() == 3 ? displayValue(v[static_cast<std::size_t>(i)]) : QString(),
                                            host);
                    e->setMinimumWidth(36);
                    e->setToolTip(spec.tooltip);
                    if (spec.optional) e->setPlaceholderText(tr("auto"));
                    connect(e, &QLineEdit::textChanged, this, &CommandPanel::paramsChanged);
                    row->addWidget(l);
                    row->addWidget(e, 1);
                    edits.push_back(e);
                }
                if (spec.optional) {
                    auto* reset = new QToolButton(host);
                    reset->setText(QString::fromUtf8("×"));
                    reset->setToolTip(tr("Clear: back to the default (the face centre)"));
                    const std::string key = spec.key;
                    connect(reset, &QToolButton::clicked, this, [this, key] { clearPointValue(key); });
                    row->addWidget(reset);
                }
                vectors_[spec.key] = edits;
                editor = host;
                break;
            }
        }
        if (editor && (spec.kind == Kind::Length || spec.kind == Kind::Angle || spec.kind == Kind::Integer || spec.kind == Kind::Number))
            editor = withDiagram(spec.key, editor);
        if (editor) form_->addRow(specLabel(spec), editor);
    }
}

void CommandPanel::refreshPointList(const std::string& key) {
    auto it = pointLists_.find(key);
    if (it == pointLists_.end()) return;
    const int n = static_cast<int>(it->second.points.size());
    it->second.label->setText(n ? tr("Points: %1").arg(n) : tr("None: only the position"));
}

bool CommandPanel::currentGenericParams(Json& out, QString& error) const {
    out = Json::object();
    for (const FieldSpec& spec : specs_) {
        const std::string& key = spec.key;
        switch (spec.kind) {
            case Kind::Length:
            case Kind::Angle: {
                auto it = lengths_.find(key);
                if (it == lengths_.end()) break;
                const std::string s = it->second.edit->text().trimmed().toStdString();
                if (s.empty()) {
                    if (spec.optional || !isFieldVisible(key)) break;  // the feature's own default
                    error = tr("\"%1\" is empty").arg(spec.label);
                    return false;
                }
                out[key] = s;
                break;
            }
            case Kind::Integer:
                if (auto* sb = qobject_cast<QSpinBox*>(editors_.count(key) ? editors_.at(key) : nullptr)) out[key] = sb->value();
                break;
            case Kind::Number:
                if (auto* sb = qobject_cast<QDoubleSpinBox*>(editors_.count(key) ? editors_.at(key) : nullptr))
                    out[key] = sb->value();
                break;
            case Kind::Choice:
                if (editors_.count(key)) out[key] = editors_.at(key)->property("choice").toString().toStdString();
                break;
            case Kind::Flag:
                if (auto* cb = qobject_cast<QCheckBox*>(editors_.count(key) ? editors_.at(key) : nullptr))
                    out[key] = cb->isChecked();
                break;
            case Kind::Text:
                if (auto* le = qobject_cast<QLineEdit*>(editors_.count(key) ? editors_.at(key) : nullptr))
                    out[key] = le->text().toStdString();
                break;
            case Kind::Face:
            case Kind::Edge:
            case Kind::Body:
            case Kind::Plane:
                for (const auto& pf : picks_)
                    if (pf.key == key) {
                        const bool empty = pf.value.empty() || (pf.value.is_string() && pf.value.get<std::string>().empty());
                        if (empty && (spec.optional || !isFieldVisible(key))) break;
                        out[key] = pf.value;
                    }
                break;
            case Kind::Point:
                if (spec.multiple) {
                    auto it = pointLists_.find(key);
                    if (it != pointLists_.end() && !it->second.points.empty()) out[key] = it->second.points;
                } else if (auto it = vectors_.find(key); it != vectors_.end()) {
                    Json arr = Json::array();
                    int filled = 0;
                    for (auto* e : it->second) {
                        const std::string s = e->text().trimmed().toStdString();
                        filled += s.empty() ? 0 : 1;
                        arr.push_back(s);
                    }
                    if (filled == 0 && (spec.optional || !isFieldVisible(key))) break;
                    if (filled < 3) {
                        error = tr("\"%1\" needs all three coordinates").arg(spec.label);
                        return false;
                    }
                    out[key] = arr;
                }
                break;
        }
    }
    // Fixed params and anything else the fields do not cover stay as they were.
    for (auto it = original_.begin(); it != original_.end(); ++it)
        if (!out.contains(it.key()) && !fieldSpec(it.key())) out[it.key()] = it.value();
    return true;
}

std::string CommandPanel::fieldText(const std::string& key) const {
    if (auto it = editors_.find(key); it != editors_.end() && it->second) {
        QWidget* w = it->second;
        if (auto* cb = qobject_cast<QCheckBox*>(w)) return cb->isChecked() ? "true" : "false";
        if (auto* sb = qobject_cast<QSpinBox*>(w)) return std::to_string(sb->value());
        if (auto* sb = qobject_cast<QDoubleSpinBox*>(w)) return QString::number(sb->value(), 'g', 10).toStdString();
        if (auto* le = qobject_cast<QLineEdit*>(w)) return le->text().trimmed().toStdString();
        return w->property("choice").toString().toStdString();
    }
    for (const auto& pf : picks_)
        if (pf.key == key) return pf.value.is_string() ? pf.value.get<std::string>() : pf.value.dump();
    return {};
}

bool CommandPanel::isFieldVisible(const std::string& key) const {
    const FieldSpec* spec = fieldSpec(key);
    for (int depth = 0; spec && !spec->visibleKey.empty() && depth < 8; ++depth) {
        if (fieldText(spec->visibleKey) != spec->visibleValue) return false;
        spec = fieldSpec(spec->visibleKey);  // the field it depends on must show too
    }
    return true;
}

void CommandPanel::updateGenericVisibility() {
    for (int r = 0; r < form_->rowCount(); ++r) {
        QLayoutItem* label = form_->itemAt(r, QFormLayout::LabelRole);
        if (!label || !label->widget()) label = form_->itemAt(r, QFormLayout::SpanningRole);
        if (!label || !label->widget()) continue;
        form_->setRowVisible(r, isFieldVisible(label->widget()->property("paramKey").toString().toStdString()));
    }
}

std::optional<std::array<double, 3>> CommandPanel::pointValue(const std::string& key) const {
    auto it = vectors_.find(key);
    if (it == vectors_.end() || !evaluate_) return std::nullopt;
    std::array<double, 3> out{};
    for (int i = 0; i < 3; ++i) {
        const QString t = it->second[static_cast<std::size_t>(i)]->text().trimmed();
        if (t.isEmpty()) return std::nullopt;
        const auto v = evaluate_(t);
        if (!v) return std::nullopt;
        out[static_cast<std::size_t>(i)] = *v;
    }
    return out;
}

void CommandPanel::setPointValue(const std::string& key, const std::array<double, 3>& p) {
    auto it = vectors_.find(key);
    if (it == vectors_.end()) return;
    {
        // One change, one preview.
        const QSignalBlocker block(this);
        for (int i = 0; i < 3; ++i) it->second[static_cast<std::size_t>(i)]->setText(mm(p[static_cast<std::size_t>(i)]));
    }
    emit paramsChanged();
}

void CommandPanel::clearPointValue(const std::string& key) {
    auto it = vectors_.find(key);
    if (it == vectors_.end()) return;
    {
        const QSignalBlocker block(this);
        for (auto* e : it->second) e->clear();
    }
    emit paramsChanged();
}

bool CommandPanel::pointListAdding(const std::string& key) const {
    auto it = pointLists_.find(key);
    return it != pointLists_.end() && it->second.add && it->second.add->isChecked();
}

void CommandPanel::addPointToList(const std::string& key, const std::array<double, 3>& p) {
    auto it = pointLists_.find(key);
    if (it == pointLists_.end()) return;
    it->second.points.push_back(Json::array({mm(p[0]).toStdString(), mm(p[1]).toStdString(), mm(p[2]).toStdString()}));
    refreshPointList(key);
    emit paramsChanged();
}

int CommandPanel::pointListSize(const std::string& key) const {
    auto it = pointLists_.find(key);
    return it == pointLists_.end() ? 0 : static_cast<int>(it->second.points.size());
}

bool CommandPanel::hasAngle(const std::string& key) const {
    auto it = lengths_.find(key);
    return it != lengths_.end() && it->second.angle;
}

bool CommandPanel::setNumberValue(const std::string& key, double value) {
    auto it = editors_.find(key);
    if (it == editors_.end()) return false;
    if (auto* sb = qobject_cast<QSpinBox*>(it->second)) sb->setValue(static_cast<int>(std::lround(value)));
    else if (auto* ds = qobject_cast<QDoubleSpinBox*>(it->second)) ds->setValue(value);
    else return false;
    return true;
}

bool CommandPanel::setChoiceValue(const std::string& key, const std::string& value) {
    auto it = editors_.find(key);
    if (it == editors_.end()) return false;
    if (auto* combo = qobject_cast<QComboBox*>(it->second)) {
        const int i = combo->findData(QString::fromStdString(value));
        if (i < 0) return false;
        combo->setCurrentIndex(i);
        return true;
    }
    for (auto* b : it->second->findChildren<QToolButton*>())
        if (b->property("choice").toString().toStdString() == value) {
            b->setChecked(true);
            return true;
        }
    return false;
}

bool CommandPanel::setFlagValue(const std::string& key, bool on) {
    auto it = editors_.find(key);
    if (it == editors_.end()) return false;
    auto* cb = qobject_cast<QCheckBox*>(it->second);
    if (!cb) return false;
    cb->setChecked(on);
    return true;
}

QString CommandPanel::pickText(const std::string& key) const {
    for (const auto& pf : picks_)
        if (pf.key == key && pf.button) return pf.button->property("fullText").toString();
    return {};
}

}  // namespace modeler::app
