// SPDX-License-Identifier: MIT
#include "command_panel.h"
#include "theme.h"

#include "icons.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QCoreApplication>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QGridLayout>
#include <QToolButton>
#include <QVBoxLayout>

#include <QApplication>
#include <QDoubleSpinBox>
#include <QSlider>
#include <QSpinBox>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <set>

namespace modeler::app {

using core::Json;

QString CommandPanel::labelFor(const std::string& key) {
    // Translated through the "FeatureParams" context in the .ts files.
    static const std::map<std::string, const char*> labels = {
        {"width", QT_TRANSLATE_NOOP("FeatureParams", "Width (X)")},
        {"depth", QT_TRANSLATE_NOOP("FeatureParams", "Depth (Y)")},
        {"height", QT_TRANSLATE_NOOP("FeatureParams", "Height")},
        {"corner", QT_TRANSLATE_NOOP("FeatureParams", "Corner")},
        {"center", QT_TRANSLATE_NOOP("FeatureParams", "Center")},
        {"axis", QT_TRANSLATE_NOOP("FeatureParams", "Axis")},
        {"radius", QT_TRANSLATE_NOOP("FeatureParams", "Radius")},
        {"distance", QT_TRANSLATE_NOOP("FeatureParams", "Distance")},
        {"target", QT_TRANSLATE_NOOP("FeatureParams", "Target body")},
        {"tools", QT_TRANSLATE_NOOP("FeatureParams", "Tool bodies")},
        {"tool", QT_TRANSLATE_NOOP("FeatureParams", "Tool body")},
        {"body", QT_TRANSLATE_NOOP("FeatureParams", "Body")},
        {"edges", QT_TRANSLATE_NOOP("FeatureParams", "Edges")},
        {"operation", QT_TRANSLATE_NOOP("FeatureParams", "Operation")},
        {"keepTools", QT_TRANSLATE_NOOP("FeatureParams", "Keep tool bodies")},
        {"origin", QT_TRANSLATE_NOOP("FeatureParams", "Plane origin")},
        {"normal", QT_TRANSLATE_NOOP("FeatureParams", "Plane normal")},
        {"faces", QT_TRANSLATE_NOOP("FeatureParams", "Faces")},
        {"profiles", QT_TRANSLATE_NOOP("FeatureParams", "Profiles")},
        {"path", QT_TRANSLATE_NOOP("FeatureParams", "Path")},
        {"plane", QT_TRANSLATE_NOOP("FeatureParams", "Plane")},
        {"offset", QT_TRANSLATE_NOOP("FeatureParams", "Offset")},
        {"extent", QT_TRANSLATE_NOOP("FeatureParams", "Direction")},
        {"distance2", QT_TRANSLATE_NOOP("FeatureParams", "Other side")},
        {"taper", QT_TRANSLATE_NOOP("FeatureParams", "Taper angle")},
        {"angle", QT_TRANSLATE_NOOP("FeatureParams", "Angle")},
        {"targets", QT_TRANSLATE_NOOP("FeatureParams", "Bodies to change")},
        {"thickness", QT_TRANSLATE_NOOP("FeatureParams", "Wall thickness")},
        {"topRadius", QT_TRANSLATE_NOOP("FeatureParams", "Top radius")},
        {"tubeRadius", QT_TRANSLATE_NOOP("FeatureParams", "Tube radius")},
        {"ruled", QT_TRANSLATE_NOOP("FeatureParams", "Straight sides")},
        {"bodies", QT_TRANSLATE_NOOP("FeatureParams", "Bodies")},
        {"translate", QT_TRANSLATE_NOOP("FeatureParams", "Move by")},
        {"pivot", QT_TRANSLATE_NOOP("FeatureParams", "Rotation centre")},
        {"copy", QT_TRANSLATE_NOOP("FeatureParams", "Make a copy")},
        {"join", QT_TRANSLATE_NOOP("FeatureParams", "Join with the original")},
        {"direction", QT_TRANSLATE_NOOP("FeatureParams", "Direction")},
        {"direction2", QT_TRANSLATE_NOOP("FeatureParams", "Second direction")},
        {"count", QT_TRANSLATE_NOOP("FeatureParams", "Count")},
        {"count2", QT_TRANSLATE_NOOP("FeatureParams", "Second count")},
        {"spacing", QT_TRANSLATE_NOOP("FeatureParams", "Spacing")},
        {"spacing2", QT_TRANSLATE_NOOP("FeatureParams", "Second spacing")},
        {"pull", QT_TRANSLATE_NOOP("FeatureParams", "Pull direction")},
        {"neutral", QT_TRANSLATE_NOOP("FeatureParams", "Hinge point")},
        {"diameter", QT_TRANSLATE_NOOP("FeatureParams", "Diameter")},
        {"depth", QT_TRANSLATE_NOOP("FeatureParams", "Depth")},
        {"holeType", QT_TRANSLATE_NOOP("FeatureParams", "Type")},
        {"cbDiameter", QT_TRANSLATE_NOOP("FeatureParams", "Counterbore diameter")},
        {"cbDepth", QT_TRANSLATE_NOOP("FeatureParams", "Counterbore depth")},
        {"csDiameter", QT_TRANSLATE_NOOP("FeatureParams", "Countersink diameter")},
        {"csAngle", QT_TRANSLATE_NOOP("FeatureParams", "Countersink angle")},
        {"hinge", QT_TRANSLATE_NOOP("FeatureParams", "Tilt around")},
        {"toObject", QT_TRANSLATE_NOOP("FeatureParams", "Up to")},
        {"centerRef", QT_TRANSLATE_NOOP("FeatureParams", "At (optional)")},
        {"ref", QT_TRANSLATE_NOOP("FeatureParams", "Reference")},
        {"ref2", QT_TRANSLATE_NOOP("FeatureParams", "Second plane (optional)")},
        {"position", QT_TRANSLATE_NOOP("FeatureParams", "Position")},
        {"curves", QT_TRANSLATE_NOOP("FeatureParams", "Curves")},
        {"sections", QT_TRANSLATE_NOOP("FeatureParams", "Sections")},
        {"boundary", QT_TRANSLATE_NOOP("FeatureParams", "Boundary")},
        {"tolerance", QT_TRANSLATE_NOOP("FeatureParams", "Gap tolerance")},
        {"both", QT_TRANSLATE_NOOP("FeatureParams", "Both sides")},
        {"keep", QT_TRANSLATE_NOOP("FeatureParams", "Keep")},
        {"flip", QT_TRANSLATE_NOOP("FeatureParams", "Keep the other part")},
    };
    auto it = labels.find(key);
    return it == labels.end() ? QString::fromStdString(key) : QCoreApplication::translate("FeatureParams", it->second);
}

namespace {

QString displayValue(const Json& v) {
    if (v.is_string()) return QString::fromStdString(v.get<std::string>());
    if (v.is_number()) return QString::fromStdString(v.dump());
    return QString::fromStdString(v.dump());
}

bool isVector3(const Json& v) {
    return v.is_array() && v.size() == 3 &&
           std::all_of(v.begin(), v.end(), [](const Json& e) { return e.is_string() || e.is_number(); });
}

CommandPanel::Pick pickKindOf(const std::string& key, const Json& params) {
    const Json& v = params[key];
    if (key == "edges") return CommandPanel::Pick::Edges;
    if (key == "faces") return CommandPanel::Pick::Faces;
    if (key == "profiles") return CommandPanel::Pick::Profiles;
    if (key == "path" || key == "curves" || key == "sections" || key == "boundary") return CommandPanel::Pick::Curves;
    if (key == "axis" && v.is_string()) return CommandPanel::Pick::Axis;
    if (key == "toObject") return CommandPanel::Pick::Target;
    if (key == "centerRef") return CommandPanel::Pick::Point;
    if (key == "ref") return params.contains("ref2") ? CommandPanel::Pick::Target : CommandPanel::Pick::Point;
    if (key == "ref2") return CommandPanel::Pick::Plane;
    if (key == "plane" && v.is_string()) return CommandPanel::Pick::Plane;
    if (key == "tools" || key == "bodies" || key == "targets") return CommandPanel::Pick::Bodies;
    if (key == "target" || key == "tool") return CommandPanel::Pick::Body;
    if (key == "body" && !params.contains("edges") && !params.contains("faces")) return CommandPanel::Pick::Body;
    return CommandPanel::Pick::None;
}

// "<bodyId>|<name>": body ids never contain ":", while face names always do
// (edge names join two face names with "|").
bool hasBodyPrefix(const std::string& ref) {
    const auto bar = ref.find('|');
    return bar != std::string::npos && ref.substr(0, bar).find(':') == std::string::npos;
}

// Parameters the generic form does not show.
bool isHiddenKey(const std::string& key) { return key == "sketch" || key == "brep" || key == "name"; }

// Form order: geometry first, then the operation, then sizes and placement.
int orderOf(const std::string& key) {
    static const std::vector<std::string> order = {
        "profiles", "curves", "sections", "boundary", "ref", "ref2", "target",   "tool",      "tools",      "bodies",     "body",      "faces",     "edges",
        "path",     "axis",     "plane",     "operation",  "extent", "toObject", "holeType",  "width",     "depth",
        "height",   "radius",   "topRadius", "tubeRadius", "diameter",   "distance",  "distance2", "thickness",
        "offset",   "angle",    "taper",     "hinge",      "cbDiameter", "cbDepth",   "csDiameter", "csAngle",
        "count",    "spacing",  "direction", "count2",     "spacing2",   "direction2", "translate", "pivot",
        "position", "corner", "centerRef",  "center",   "origin",    "normal",     "pull",       "neutral",   "ruled",     "copy",
        "join",     "keepTools", "targets", "keep", "tolerance", "both", "flip"};
    auto it = std::find(order.begin(), order.end(), key);
    return it == order.end() ? static_cast<int>(order.size()) : static_cast<int>(it - order.begin());
}

QIcon pickIcon(CommandPanel::Pick kind) {
    switch (kind) {
        case CommandPanel::Pick::Edges: return icons::icon("select-edge");
        case CommandPanel::Pick::Faces: return icons::icon("select-face");
        case CommandPanel::Pick::Profiles: return icons::icon("sketch");
        case CommandPanel::Pick::Curves: return icons::icon("spline");
        case CommandPanel::Pick::Axis: return icons::icon("dim-axis");
        case CommandPanel::Pick::Plane: return icons::icon("construction_plane");
        case CommandPanel::Pick::Target: return icons::icon("select-face");
        case CommandPanel::Pick::Point: return icons::icon("dim-position");
        default: return icons::icon("select-body");
    }
}

bool isLengthKey(const std::string& key) {
    static const std::set<std::string> keys = {"width",      "depth",      "height",   "radius",     "distance",
                                               "distance2",  "thickness",  "diameter", "topRadius",  "tubeRadius",
                                               "cbDiameter", "cbDepth",    "csDiameter", "spacing",  "spacing2",
                                               "offset",     "tolerance"};
    return keys.count(key) != 0;
}

QString iconNameFor(const std::string& key) {
    static const std::map<std::string, QString> names = {
        {"width", "dim-width"},       {"depth", "dim-depth"},         {"height", "dim-height"},
        {"radius", "dim-radius"},     {"distance", "dim-distance"},   {"corner", "dim-position"},
        {"center", "dim-position"},   {"origin", "dim-position"},     {"axis", "dim-axis"},
        {"normal", "dim-normal"},     {"operation", "combine"},       {"distance2", "dim-distance"},
        {"thickness", "dim-thickness"}, {"diameter", "dim-radius"},   {"topRadius", "dim-radius"},
        {"tubeRadius", "dim-radius"}, {"cbDiameter", "dim-radius"},   {"cbDepth", "dim-height"},
        {"csDiameter", "dim-radius"}, {"spacing", "dim-distance"},    {"spacing2", "dim-distance"},
        {"offset", "dim-normal"},     {"angle", "dim-angle"},         {"taper", "dim-angle"},
        {"csAngle", "dim-angle"},     {"count", "dim-count"},         {"count2", "dim-count"},
        {"translate", "move"},        {"pivot", "dim-position"},      {"direction", "dim-axis"},
        {"direction2", "dim-axis"},   {"pull", "dim-normal"},         {"neutral", "dim-position"},
        {"extent", "extrude"},        {"holeType", "hole"},           {"hinge", "dim-axis"},
    };
    auto it = names.find(key);
    return it == names.end() ? QString() : it->second;
}

// Form label, shown above its field: the dimension icon and the text.
QWidget* labelWidget(const std::string& key, QWidget* parent, const std::string& featureType) {
    auto* host = new QWidget(parent);
    host->setProperty("paramKey", QString::fromStdString(key));
    auto* row = new QHBoxLayout(host);
    row->setContentsMargins(0, 4, 0, 0);
    row->setSpacing(4);
    const QString iconName = iconNameFor(key);
    if (!iconName.isEmpty()) {
        auto* ic = new QLabel(host);
        ic->setPixmap(icons::icon(iconName).pixmap(16, 16));
        row->addWidget(ic);
    }
    // "Depth" is the Y size of a box, and plain depth elsewhere (a hole, a pocket).
    const QString label = key == "depth" && featureType != "box" ? QCoreApplication::translate("FeatureParams", "Depth")
                                                                   : CommandPanel::labelFor(key);
    auto* text = new QLabel(label, host);
    theme::style(text, "color: {strong}; font-weight: 600;");
    row->addWidget(text, 1);
    return host;
}

// 1, 2 or 5 times a power of ten, at least `v`.
double niceCeil(double v) {
    if (v <= 0) return 1.0;
    const double p = std::pow(10.0, std::floor(std::log10(v)));
    for (double m : {1.0, 2.0, 5.0, 10.0})
        if (m * p >= v - 1e-12) return m * p;
    return 10.0 * p;
}

QString formatMm(double v) { return QString::number(v, 'g', 6) + " mm"; }

}  // namespace

CommandPanel::CommandPanel(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(8);

    auto* header = new QHBoxLayout();
    iconLabel_ = new QLabel(this);
    title_ = new QLabel(this);
    QFont f = title_->font();
    f.setPointSizeF(f.pointSizeF() * 1.25);
    f.setBold(true);
    title_->setFont(f);
    header->addWidget(iconLabel_);
    header->addWidget(title_, 1);
    layout->addLayout(header);

    hint_ = new QLabel(this);
    hint_->setWordWrap(true);
    theme::style(hint_, "color: {strong}; background: {hintBg}; border: 1px solid {hintBorder}; border-radius: 4px; "
                         "padding: 6px;");
    layout->addWidget(hint_);

    // The form scrolls instead of growing the panel.
    scroll_ = new QScrollArea(this);
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    formHost_ = new QWidget(scroll_);
    form_ = new QFormLayout(formHost_);
    scroll_->setWidget(formHost_);
    layout->addWidget(scroll_, 1);

    status_ = new QLabel(this);
    status_->setWordWrap(true);
    layout->addWidget(status_);

    auto* exprHint = new QLabel(tr("Fields take expressions: <i>width / 2 + 5 mm</i>"), this);
    exprHint->setWordWrap(true);
    theme::style(exprHint, "color: {subtle}; font-size: 8pt;");
    layout->addWidget(exprHint);

    auto* buttons = new QHBoxLayout();
    auto* ok = new QPushButton(tr("OK"), this);
    ok->setDefault(true);
    ok->setToolTip(tr("Apply (Enter)"));
    auto* cancel = new QPushButton(tr("Cancel"), this);
    cancel->setToolTip(tr("Discard (Esc)"));
    buttons->addStretch(1);
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    layout->addLayout(buttons);
    connect(ok, &QPushButton::clicked, this, &CommandPanel::acceptCommand);
    connect(cancel, &QPushButton::clicked, this, &CommandPanel::cancelCommand);

    setMinimumWidth(280);

    // What the drawings beside the fields read: the values as they are typed.
    diagramValues_.number = [this](const std::string& key) -> std::optional<double> {
        if (lengths_.count(key)) return lengthValue(key);
        auto it = editors_.find(key);
        if (it == editors_.end() || !it->second) return std::nullopt;
        if (auto* sb = qobject_cast<QSpinBox*>(it->second)) return sb->value();
        if (auto* sb = qobject_cast<QDoubleSpinBox*>(it->second)) return sb->value();
        if (auto* le = qobject_cast<QLineEdit*>(it->second)) {
            const QString t = le->text().trimmed();
            if (t.contains("deg") && evaluateAngle_) return evaluateAngle_(t);
            bool ok = false;
            const double v = t.section(' ', 0, 0).toDouble(&ok);
            if (ok) return v;
            if (evaluate_) return evaluate_(t);
        }
        return std::nullopt;
    };
    diagramValues_.text = [this](const std::string& key) { return fieldText(key); };
}

// The field with its drawing at the left, when the command has one for it.
QWidget* CommandPanel::withDiagram(const std::string& key, QWidget* editor) {
    if (!editor || !diagrams::has(commandType_, key)) return editor;
    auto* host = new QWidget(formHost_);
    auto* row = new QHBoxLayout(host);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);
    auto* d = new ParamDiagram(commandType_, key, &diagramValues_, editor, host);
    d->setToolTip(editor->toolTip());
    row->addWidget(d, 0, Qt::AlignTop);
    row->addWidget(editor, 1);
    connect(this, &CommandPanel::paramsChanged, d, qOverload<>(&QWidget::update));
    return host;
}

std::vector<std::string> CommandPanel::diagramKeys() const {
    std::vector<std::string> keys;
    for (const ParamDiagram* d : formHost_->findChildren<ParamDiagram*>()) keys.push_back(d->key());
    return keys;
}

void CommandPanel::clearForm() {
    // Labels above their fields: the panel stays narrow and every field gets
    // the full width.
    formHost_ = new QWidget(scroll_);
    form_ = new QFormLayout(formHost_);
    form_->setRowWrapPolicy(QFormLayout::WrapAllRows);
    form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form_->setContentsMargins(0, 0, 4, 0);
    form_->setVerticalSpacing(2);
    scroll_->setWidget(formHost_);  // deletes the previous form
    editors_.clear();
    lengths_.clear();
    vectors_.clear();
    picks_.clear();
    pointLists_.clear();
    activePick_ = -1;
    edgeBody_.clear();
}

void CommandPanel::start(const QString& title, const QIcon& icon, const QString& hint, const Json& params) {
    clearForm();
    specs_ = std::move(pendingSpecs_);
    pendingSpecs_.clear();
    original_ = params;
    title_->setText(title);
    iconLabel_->setPixmap(icon.pixmap(32, 32));
    hint_->setText(hint);
    hint_->setVisible(!hint.isEmpty());
    if (params.contains("body") && params["body"].is_string()) edgeBody_ = params["body"].get<std::string>();

    std::vector<std::string> keys;
    for (auto it = params.begin(); it != params.end(); ++it) keys.push_back(it.key());
    std::stable_sort(keys.begin(), keys.end(), [](const auto& a, const auto& b) { return orderOf(a) < orderOf(b); });

    if (genericMode()) {
        keys.clear();
        for (const auto& spec : specs_) keys.push_back(spec.key);
        buildGenericForm(params);
    }
    for (const std::string& key : genericMode() ? std::vector<std::string>{} : keys) {
        const Json& v = params[key];
        const Pick kind = pickKindOf(key, params);
        if (key == "body" && (params.contains("edges") || params.contains("faces"))) continue;  // follows the picks
        if (isHiddenKey(key)) continue;

        if (kind != Pick::None) {
            PickField pf;
            pf.key = key;
            pf.kind = kind;
            pf.value = v;
            if ((kind == Pick::Edges || kind == Pick::Faces) && pf.value.is_array()) {
                // Older documents name edges and faces without their body.
                Json refs = Json::array();
                for (const auto& e : pf.value) {
                    const std::string r = e.get<std::string>();
                    refs.push_back(hasBodyPrefix(r) || edgeBody_.empty() ? r : edgeBody_ + "|" + r);
                }
                pf.value = refs;
            }
            pf.button = new QToolButton(formHost_);
            pf.button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            pf.button->setIcon(pickIcon(kind));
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
            QWidget* fieldWidget = pf.button;
            if (kind == Pick::Axis || kind == Pick::Plane) {
                // Quick choices next to the pick button: world axes or origin planes.
                auto* host = new QWidget(formHost_);
                auto* row = new QHBoxLayout(host);
                row->setContentsMargins(0, 0, 0, 0);
                row->setSpacing(2);
                row->addWidget(pf.button, 1);
                const QStringList quick = kind == Pick::Axis ? QStringList{"X", "Y", "Z"} : QStringList{"XY", "XZ", "YZ"};
                for (const QString& q : quick) {
                    auto* b = new QToolButton(host);
                    b->setText(q);
                    b->setToolTip(kind == Pick::Axis ? tr("World %1 axis").arg(q) : tr("Origin plane %1").arg(q));
                    row->addWidget(b);
                    connect(b, &QToolButton::clicked, this, [this, index, q] {
                        setPickValue(index, q.toStdString());
                        advanceToEmptyPickField();
                    });
                }
                fieldWidget = host;
            }
            form_->addRow(labelWidget(key, formHost_, commandType_), fieldWidget);
            picks_.push_back(pf);
            refreshPickButton(picks_.back());
        } else if (choices_.count(key)) {
            auto* host = new QWidget(formHost_);
            auto* grid = new QGridLayout(host);
            grid->setContentsMargins(0, 0, 0, 0);
            grid->setSpacing(2);
            auto* group = new QButtonGroup(host);
            const auto& options = choices_.at(key);
            const int columns = options.size() > 3 ? 2 : static_cast<int>(options.size());
            int n = 0;
            const std::string current = v.is_string() ? v.get<std::string>() : options.front().value;
            for (const auto& opt : options) {
                auto* b = new QToolButton(host);
                b->setText(opt.label);
                if (!opt.icon.isEmpty()) b->setIcon(icons::icon(opt.icon));
                b->setIconSize(QSize(18, 18));
                b->setToolButtonStyle(opt.icon.isEmpty() ? Qt::ToolButtonTextOnly : Qt::ToolButtonTextBesideIcon);
                b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
                b->setMinimumWidth(40);
                b->setToolTip(opt.label);
                b->setCheckable(true);
                b->setChecked(current == opt.value);
                b->setProperty("choice", QString::fromStdString(opt.value));
                group->addButton(b);
                grid->addWidget(b, n / columns, n % columns);
                ++n;
                connect(b, &QToolButton::toggled, this, [this, host, b](bool on) {
                    if (!on) return;
                    host->setProperty("choice", b->property("choice"));
                    emit paramsChanged();
                });
            }
            host->setProperty("choice", QString::fromStdString(current));
            editors_[key] = host;
            form_->addRow(labelWidget(key, formHost_, commandType_), host);
        } else if (v.is_boolean()) {
            auto* cb = new QCheckBox(labelFor(key), formHost_);
            cb->setProperty("paramKey", QString::fromStdString(key));
            cb->setChecked(v.get<bool>());
            connect(cb, &QCheckBox::toggled, this, &CommandPanel::paramsChanged);
            editors_[key] = cb;
            form_->addRow(cb);
        } else if (isVector3(v)) {
            auto* host = new QWidget(formHost_);
            auto* row = new QHBoxLayout(host);
            row->setContentsMargins(0, 0, 0, 0);
            row->setSpacing(4);
            std::vector<QLineEdit*> edits;
            const char* axes[] = {"X", "Y", "Z"};
            const char* colors[] = {"#c62828", "#2e7d32", "#1565c0"};
            for (int i = 0; i < 3; ++i) {
                auto* l = new QLabel(QString("<b style='color:%1'>%2</b>").arg(colors[i], axes[i]), host);
                auto* e = new QLineEdit(displayValue(v[static_cast<std::size_t>(i)]), host);
                e->setMinimumWidth(36);
                connect(e, &QLineEdit::textChanged, this, &CommandPanel::paramsChanged);
                row->addWidget(l);
                row->addWidget(e, 1);
                edits.push_back(e);
            }
            vectors_[key] = edits;
            form_->addRow(labelWidget(key, formHost_, commandType_), host);
        } else if (isLengthKey(key)) {
            form_->addRow(labelWidget(key, formHost_, commandType_), withDiagram(key, makeLengthEditor(key, displayValue(v))));
        } else {
            auto* le = new QLineEdit(displayValue(v), formHost_);
            connect(le, &QLineEdit::textChanged, this, &CommandPanel::paramsChanged);
            editors_[key] = le;
            form_->addRow(labelWidget(key, formHost_, commandType_), withDiagram(key, le));
        }
    }

    updateRowVisibility();
    connect(this, &CommandPanel::paramsChanged, this, &CommandPanel::updateRowVisibility, Qt::UniqueConnection);
    active_ = true;
    status_->clear();
    // Start where the user has to act: the first geometry field still empty.
    int first = -1;
    for (int i = 0; i < static_cast<int>(picks_.size()) && first < 0; ++i)
        if (isOptionalPick(picks_[static_cast<std::size_t>(i)].key)) continue;
        else if (picks_[static_cast<std::size_t>(i)].value.empty() ||
            (picks_[static_cast<std::size_t>(i)].value.is_string() &&
             picks_[static_cast<std::size_t>(i)].value.get<std::string>().empty()))
            first = i;
    if (first < 0 && !picks_.empty()) first = 0;
    if (first >= 0) activatePickField(first);
    else if (!editors_.empty() || !vectors_.empty()) {
        // Focus the first text value so typing works right away.
        for (const std::string& k : keys) {  // in form order
            auto it = editors_.find(k);
            if (it == editors_.end()) continue;
            if (auto* le = qobject_cast<QLineEdit*>(it->second)) {
                le->setFocus();
                le->selectAll();
                break;
            }
        }
    }
    emit paramsChanged();
}

// A length value: [-] [expression] [+] with a slider below. The text stays the
// source of truth (it may be an expression); the buttons, the wheel and the
// slider write plain numbers.
QWidget* CommandPanel::makeLengthEditor(const std::string& key, const QString& text) {
    auto* host = new QWidget(formHost_);
    auto* col = new QVBoxLayout(host);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(2);
    auto* row = new QHBoxLayout();
    row->setSpacing(2);
    col->addLayout(row);

    auto makeStep = [&](const QString& sign, int direction) {
        auto* b = new QToolButton(host);
        b->setText(sign);
        b->setAutoRepeat(true);
        b->setFixedWidth(24);
        b->setToolTip(tr("Step by 1 mm (Shift: 10 mm, Ctrl: 0.1 mm). The mouse wheel over the field works too."));
        connect(b, &QToolButton::clicked, this, [this, key, direction] { stepLength(key, direction); });
        return b;
    };
    LengthField lf;
    lf.edit = new QLineEdit(text, host);
    lf.edit->setProperty("lengthKey", QString::fromStdString(key));
    lf.edit->installEventFilter(this);
    row->addWidget(makeStep(QString::fromUtf8("−"), -1));
    row->addWidget(lf.edit, 1);
    row->addWidget(makeStep("+", +1));

    lf.slider = new QSlider(Qt::Horizontal, host);
    lf.slider->setRange(0, 1000);
    lf.slider->setToolTip(tr("Drag to change the value"));
    col->addWidget(lf.slider);
    editors_[key] = lf.edit;
    lengths_[key] = lf;

    if (const auto v = lengthValue(key); v && !lengths_[key].fixedRange)
        lengths_[key].max = std::max(lengths_[key].max, niceCeil(std::max(*v * 3.0, 20.0)));
    syncSlider(key);

    connect(lf.edit, &QLineEdit::textChanged, this, [this, key] {
        if (!syncing_) syncSlider(key);
        emit paramsChanged();
    });
    connect(lf.slider, &QSlider::valueChanged, this, [this, key](int pos) {
        if (syncing_) return;
        LengthField& f = lengths_[key];
        const double step = niceCeil((f.max - f.lo) / 500.0);
        double v = std::round((f.lo + pos / 1000.0 * (f.max - f.lo)) / step) * step;
        if (!f.fixedRange) v = std::max(step, v);
        syncing_ = true;
        f.edit->setText(f.angle ? QString::number(v, 'g', 6) + " deg" : formatMm(v));
        syncing_ = false;
    });
    connect(lf.slider, &QSlider::sliderReleased, this, [this, key] {
        // Near the end of the range: give the next drag room to grow.
        LengthField& f = lengths_[key];
        if (!f.fixedRange && f.slider->value() > 900) {
            f.max = niceCeil(f.max * 2.0);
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
    f.slider->setEnabled(v.has_value());
    if (!v) return;
    if (*v > f.max && !f.fixedRange) f.max = niceCeil(*v * 1.5);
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
    // Syncs the slider and emits paramsChanged.
    it->second.edit->setText(it->second.angle ? QString::number(mm, 'g', 6) + " deg" : formatMm(mm));
}

void CommandPanel::stepLength(const std::string& key, int direction) {
    const auto v = lengthValue(key);
    if (!v) return;
    const auto mods = QApplication::keyboardModifiers();
    const LengthField& f = lengths_[key];
    const double big = f.angle ? 15.0 : 10.0;
    const double step = (mods & Qt::ShiftModifier) ? big : (mods & Qt::ControlModifier) ? 0.1 : 1.0;
    // Snap to the step grid, then move one step.
    double next = std::round(*v / step) * step + direction * step;
    if (std::abs(next - *v) < step * 0.5) next += direction * step;
    if (f.fixedRange) next = std::clamp(next, f.lo, f.max);
    else next = std::max(step >= 1.0 ? 0.1 : step, next);
    setLengthValue(key, next);
}

bool CommandPanel::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Resize && watched->property("fullText").isValid()) {
        elidePickText(static_cast<QToolButton*>(watched));
        return false;
    }
    if (event->type() == QEvent::Wheel) {
        const QVariant key = watched->property("lengthKey");
        if (key.isValid()) {
            const int delta = static_cast<QWheelEvent*>(event)->angleDelta().y();
            if (delta != 0) stepLength(key.toString().toStdString(), delta > 0 ? 1 : -1);
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void CommandPanel::stop() {
    const bool was = active_;
    active_ = false;
    clearForm();
    specs_.clear();
    status_->clear();
    if (was) emit stopped();
}

bool CommandPanel::currentParams(Json& out, QString& error) const {
    if (genericMode()) return currentGenericParams(out, error);
    out = Json::object();
    for (const auto& [key, editor] : editors_) {
        if (auto* cb = qobject_cast<QCheckBox*>(editor)) {
            out[key] = cb->isChecked();
        } else if (auto* le = qobject_cast<QLineEdit*>(editor)) {
            const std::string s = le->text().trimmed().toStdString();
            if (s.empty()) {
                error = tr("\"%1\" is empty").arg(labelFor(key));
                return false;
            }
            out[key] = s;
        } else {
            out[key] = editor->property("choice").toString().toStdString();
        }
    }
    for (const auto& [key, edits] : vectors_) {
        Json arr = Json::array();
        for (auto* e : edits) {
            const std::string s = e->text().trimmed().toStdString();
            if (s.empty()) {
                error = tr("\"%1\" is empty").arg(labelFor(key));
                return false;
            }
            arr.push_back(s);
        }
        out[key] = arr;
    }
    for (const auto& pf : picks_) out[pf.key] = pf.value;
    if (original_.contains("edges") || original_.contains("faces")) out["body"] = edgeBody_;
    // Keep parameters the form does not show (e.g. set by plugins).
    for (auto it = original_.begin(); it != original_.end(); ++it)
        if (!out.contains(it.key())) out[it.key()] = it.value();
    return true;
}

void CommandPanel::setStatus(const QString& error, bool isError) {
    if (!error.isEmpty() && !isError) {
        theme::style(status_, "color: {info};");
        status_->setText(QString::fromUtf8("➜ ") + error);
        return;
    }
    if (error.isEmpty()) {
        theme::style(status_, "color: {success};");
        status_->setText(QString::fromUtf8("✔ ") + tr("Preview is up to date"));
    } else {
        theme::style(status_, "color: {error};");
        status_->setText(QString::fromUtf8("⚠ ") + error);
    }
}

CommandPanel::Pick CommandPanel::activePick() const {
    return activePick_ >= 0 ? picks_[static_cast<std::size_t>(activePick_)].kind : Pick::None;
}

void CommandPanel::activatePickField(int index) {
    activePick_ = index;
    for (int i = 0; i < static_cast<int>(picks_.size()); ++i)
        picks_[static_cast<std::size_t>(i)].button->setChecked(i == index);
    emit pickFieldActivated(activePick());
}

namespace {

std::pair<std::string, std::string> splitRef(const std::string& ref) {
    const auto bar = ref.find('|');
    if (bar == std::string::npos) return {ref, {}};
    return {ref.substr(0, bar), ref.substr(bar + 1)};
}

std::string joinRef(const PickedItem& p) { return p.name.empty() ? p.bodyId : p.bodyId + "|" + p.name; }

}  // namespace

void CommandPanel::refreshPickButton(PickField& f) {
    auto name = [this](const std::string& id) { return bodyName_ ? bodyName_(id) : QString::fromStdString(id); };
    auto count = [&](const Json& v) { return v.is_array() ? static_cast<int>(v.size()) : 0; };
    QString text;
    switch (f.kind) {
        case Pick::Body:
            text = f.value.is_string() && !f.value.get<std::string>().empty() ? name(f.value.get<std::string>())
                                                                               : tr("Click a body in the view");
            break;
        case Pick::Bodies: {
            QStringList names;
            if (f.value.is_array())
                for (const auto& id : f.value) names << name(id.get<std::string>());
            text = names.isEmpty() ? (f.key == "targets" ? tr("Automatic (bodies it touches)") : tr("Click bodies (Ctrl+click to add)"))
                                   : names.join(", ");
            break;
        }
        case Pick::Edges:
        case Pick::Faces:
            if (f.single) {
                const std::string v = f.value.is_string() ? f.value.get<std::string>() : std::string();
                if (v.empty()) text = f.kind == Pick::Faces ? tr("Click a face in the view") : tr("Click an edge in the view");
                else text = (f.kind == Pick::Faces ? tr("Face of %1") : tr("Edge of %1")).arg(name(splitRef(v).first));
            } else if (f.kind == Pick::Edges) {
                text = count(f.value) ? tr("Edges selected: %1").arg(count(f.value)) : tr("Click edges (Ctrl+click to add)");
            } else {
                text = count(f.value) ? tr("Faces selected: %1").arg(count(f.value)) : tr("Click faces (Ctrl+click to add)");
            }
            break;
        case Pick::Profiles:
            text = count(f.value) ? tr("Profiles selected: %1").arg(count(f.value))
                                  : tr("Click closed regions of a sketch or flat faces");
            break;
        case Pick::Curves:
            text = count(f.value) ? tr("Curves selected: %1").arg(count(f.value)) : (f.key == "path" ? tr("Click the path curves (Ctrl+click to add)")
                                                    : tr("Click curves or edges (Ctrl+click to add)"));
            break;
        case Pick::Axis:
        case Pick::Plane:
        case Pick::Target:
        case Pick::Point: {
            const std::string v = f.value.is_string() ? f.value.get<std::string>() : std::string();
            if (v.empty()) {
                switch (f.kind) {
                    case Pick::Axis: text = tr("Click a line, an edge or a round face, or choose an axis"); break;
                    case Pick::Target: text = tr("Click a face or an edge"); break;
                    case Pick::Point: text = tr("Click an edge, a circle or a point"); break;
                    default: text = tr("Click a plane or a flat face"); break;
                }
            } else if (v == "X" || v == "Y" || v == "Z") {
                text = tr("%1 axis").arg(QString::fromStdString(v));
            } else if (v == "XY" || v == "XZ" || v == "YZ") {
                text = tr("Plane %1").arg(QString::fromStdString(v));
            } else {
                auto [owner, sub] = splitRef(v);
                text = name(owner) + (sub.empty() ? QString() : " · " + QString::fromStdString(sub));
            }
            break;
        }
        case Pick::None: break;
    }
    // Generic mode: an optional field left empty uses the feature's default.
    if (const FieldSpec* spec = fieldSpec(f.key);
        spec && spec->optional && (f.value.empty() || (f.value.is_string() && f.value.get<std::string>().empty())))
        text = tr("Default (click to choose)");
    // Long names are cut with "..." so the panel keeps its width.
    f.button->setToolTip(text);
    f.button->setProperty("fullText", text);
    elidePickText(f.button);
}

void CommandPanel::setPickValue(int index, const Json& value) {
    if (index < 0 || index >= static_cast<int>(picks_.size())) return;
    PickField& f = picks_[static_cast<std::size_t>(index)];
    f.value = value;
    refreshPickButton(f);
    emit paramsChanged();
}

QString CommandPanel::missingPick() const {
    for (const PickField& f : picks_) {
        if (isOptionalPick(f.key)) continue;  // may stay empty
        const Json& v = f.value;
        if (v.empty() || (v.is_string() && v.get<std::string>().empty())) {
            const FieldSpec* spec = fieldSpec(f.key);
            return spec ? spec->label : labelFor(f.key);
        }
    }
    // Edges and faces carry their body: nothing picked yet means no body either.
    if (!genericMode() && (original_.contains("edges") || original_.contains("faces")) && edgeBody_.empty())
        return labelFor(original_.contains("faces") ? "faces" : "edges");
    return {};
}

void CommandPanel::advanceToEmptyPickField() {
    for (int i = activePick_ + 1; i < static_cast<int>(picks_.size()); ++i) {
        const PickField& f = picks_[static_cast<std::size_t>(i)];
        if (isOptionalPick(f.key)) continue;  // may stay empty
        const Json& v = f.value;
        if (v.empty() || (v.is_string() && v.get<std::string>().empty())) {
            activatePickField(i);
            return;
        }
    }
}

void CommandPanel::applySelection(const std::vector<PickedItem>& selection) {
    if (!active_ || activePick_ < 0) return;
    PickField& f = picks_[static_cast<std::size_t>(activePick_)];
    bool advance = false;
    switch (f.kind) {
        case Pick::Body:
            f.value = selection.empty() ? std::string() : selection.front().bodyId;
            advance = !selection.empty();
            break;
        case Pick::Bodies: {
            // Bodies already used by single-body fields (e.g. the target) are skipped.
            std::vector<std::string> taken;
            for (const auto& other : picks_)
                if (other.kind == Pick::Body && other.value.is_string()) taken.push_back(other.value.get<std::string>());
            Json ids = Json::array();
            for (const auto& s : selection)
                if (s.name.empty() && std::find(taken.begin(), taken.end(), s.bodyId) == taken.end() &&
                    std::find(ids.begin(), ids.end(), s.bodyId) == ids.end())
                    ids.push_back(s.bodyId);
            f.value = ids;
            break;
        }
        case Pick::Edges:
        case Pick::Faces: {
            if (f.single) {
                // One face or edge, as "<bodyId>|<name>".
                for (const auto& s : selection) {
                    if (s.name.empty()) continue;
                    const bool isFace = !s.shape.IsNull() && s.shape.ShapeType() == TopAbs_FACE;
                    if (isFace != (f.kind == Pick::Faces)) continue;
                    f.value = s.bodyId + "|" + s.name;
                    advance = true;
                    break;
                }
                if (!advance) f.value = std::string();
                break;
            }
            // Items of several bodies: each is "<bodyId>|<name>".
            Json refs = Json::array();
            std::string body;
            for (const auto& s : selection) {
                if (s.name.empty()) continue;
                const bool isFace = !s.shape.IsNull() && s.shape.ShapeType() == TopAbs_FACE;
                if (isFace != (f.kind == Pick::Faces)) continue;
                if (body.empty()) body = s.bodyId;
                refs.push_back(s.bodyId + "|" + s.name);
            }
            f.value = refs;
            if (!body.empty()) edgeBody_ = body;
            break;
        }
        case Pick::Profiles:
        case Pick::Curves: {
            Json refs = Json::array();
            for (const auto& s : selection)
                if (!s.name.empty()) refs.push_back(joinRef(s));
            f.value = refs;
            break;
        }
        case Pick::Axis:
        case Pick::Plane:
        case Pick::Target:
        case Pick::Point:
            if (!selection.empty()) {
                f.value = joinRef(selection.front());
                advance = true;
            }
            break;
        case Pick::None: return;
    }
    refreshPickButton(f);
    emit paramsChanged();
    if (advance) advanceToEmptyPickField();
}

std::vector<PickedItem> CommandPanel::selectionForActiveField() const {
    std::vector<PickedItem> out;
    if (activePick_ < 0) return out;
    const PickField& f = picks_[static_cast<std::size_t>(activePick_)];
    switch (f.kind) {
        case Pick::Body:
            if (f.value.is_string() && !f.value.get<std::string>().empty()) out.push_back({f.value.get<std::string>(), {}, {}});
            break;
        case Pick::Bodies:
            if (f.value.is_array())
                for (const auto& id : f.value) out.push_back({id.get<std::string>(), {}, {}});
            break;
        case Pick::Edges:
        case Pick::Faces:
            if (f.value.is_string() && hasBodyPrefix(f.value.get<std::string>())) {
                const std::string r = f.value.get<std::string>();
                out.push_back({r.substr(0, r.find('|')), r.substr(r.find('|') + 1), {}});
            }
            if (f.value.is_array())
                for (const auto& n : f.value) {
                    const std::string r = n.get<std::string>();
                    if (hasBodyPrefix(r)) out.push_back({r.substr(0, r.find('|')), r.substr(r.find('|') + 1), {}});
                    else out.push_back({edgeBody_, r, {}});
                }
            break;
        case Pick::Profiles:
        case Pick::Curves:
            if (f.value.is_array())
                for (const auto& r : f.value) {
                    auto [owner, sub] = splitRef(r.get<std::string>());
                    out.push_back({owner, sub, {}});
                }
            break;
        case Pick::Axis:
        case Pick::Plane:
        case Pick::Target:
        case Pick::Point:
            if (f.value.is_string() && !f.value.get<std::string>().empty()) {
                auto [owner, sub] = splitRef(f.value.get<std::string>());
                out.push_back({owner, sub, {}});
            }
            break;
        case Pick::None: break;
    }
    return out;
}

void CommandPanel::acceptCommand() {
    if (active_) emit accepted();
}

void CommandPanel::cancelCommand() {
    if (active_) emit cancelled();
}

}  // namespace modeler::app

namespace modeler::app {

bool CommandPanel::setFieldText(const std::string& key, const QString& text, bool focus) {
    auto it = editors_.find(key);
    if (it == editors_.end()) return false;
    auto* le = qobject_cast<QLineEdit*>(it->second);
    if (!le) return false;
    if (focus) le->setFocus();
    le->setText(text);
    return true;
}

bool CommandPanel::setVectorText(const std::string& key, int component, const QString& text) {
    auto it = vectors_.find(key);
    if (it == vectors_.end() || component < 0 || component > 2) return false;
    QLineEdit* le = it->second[static_cast<std::size_t>(component)];
    le->setFocus();
    le->setText(text);
    return true;
}

}  // namespace modeler::app

namespace modeler::app {

// Fields that only matter for one choice of another field are hidden otherwise
// (the other side of a two-sided extrude, counterbore sizes, ...).
void CommandPanel::updateRowVisibility() {
    if (!form_) return;
    if (genericMode()) {
        updateGenericVisibility();
        return;
    }
    auto choice = [&](const std::string& key) -> std::string {
        auto it = editors_.find(key);
        if (it == editors_.end() || !it->second) return {};
        return it->second->property("choice").toString().toStdString();
    };
    const std::string extent = choice("extent"), hole = choice("holeType");
    for (int r = 0; r < form_->rowCount(); ++r) {
        QLayoutItem* label = form_->itemAt(r, QFormLayout::LabelRole);
        if (!label || !label->widget()) label = form_->itemAt(r, QFormLayout::SpanningRole);
        if (!label || !label->widget()) continue;
        const std::string key = label->widget()->property("paramKey").toString().toStdString();
        bool visible = true;
        if (key == "distance2") visible = extent == "two";
        else if (key == "distance" || key == "taper") visible = extent != "to";
        else if (key == "toObject") visible = extent == "to";
        else if (key == "cbDiameter" || key == "cbDepth") visible = hole == "counterbore";
        else if (key == "csDiameter" || key == "csAngle") visible = hole == "countersink";
        form_->setRowVisible(r, visible);
    }
}

}  // namespace modeler::app

QString modeler::app::CommandPanel::statusText() const { return status_ ? status_->text() : QString(); }

namespace modeler::app {

// Picks the command can do without.
bool CommandPanel::isOptionalPick(const std::string& key) const {
    if (const FieldSpec* spec = fieldSpec(key)) return spec->optional || !isFieldVisible(key);
    if (key == "targets" || key == "centerRef" || key == "ref2") return true;
    if (key == "tool" && original_.contains("keep")) return true;  // trim surface: by a plane
    if (key == "faces" && original_.contains("thickness")) return true;  // shell: closed hollow
    if (key == "ref" && !original_.contains("ref2")) return true;        // point: typed position
    if (key == "toObject") {
        auto it = editors_.find("extent");
        return it == editors_.end() || it->second->property("choice").toString() != "to";
    }
    return false;
}

bool CommandPanel::activePickIsMulti() const {
    if (activePick_ >= 0 && picks_[static_cast<std::size_t>(activePick_)].single) return false;
    switch (activePick()) {
        case Pick::Bodies:
        case Pick::Edges:
        case Pick::Faces:
        case Pick::Profiles:
        case Pick::Curves: return true;
        default: return false;
    }
}

void CommandPanel::elidePickText(QToolButton* b) {
    const QString text = b->property("fullText").toString();
    const int room = std::max(40, b->width() - b->iconSize().width() - 18);
    b->setText(b->fontMetrics().elidedText(text, Qt::ElideRight, room));
}

}  // namespace modeler::app
