// U3a commands built from descriptors. Every command described as data (the
// generator plugins, the mesh tools, the analyzer repairs and SDK v4 plugin
// commands) gets a toolbar button in its group, and runs in the command panel
// in its generic mode: the same fields, sliders, pick fields, live preview and
// drag arrows as the built-in commands. A generator placed on a face is moved
// by clicking and dragging on that face.
// SPDX-License-Identifier: MIT
#include "main_window.h"

#include "command_panel.h"
#include "descriptor_ui.h"
#include "smoke_kit.h"
#include "theme.h"
#include "viewport.h"

#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDockWidget>
#include <QFrame>
#include <QLayout>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextStream>
#include <QToolButton>

#if __has_include("modeler/generators/parts.h")
#  include "modeler/generators/parts.h"
#  define MODELER_HAS_PARTS 1
#endif

#include <BRepAdaptor_Curve.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Ax1.hxx>
#include <gp_Trsf.hxx>

#include <cmath>
#include <numbers>
#include <stdexcept>

namespace modeler::app {

using core::Json;
using features::CommandDescriptor;
using features::InputKind;

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

// The descriptor's commands that run in the command panel. Commands without a
// feature type are actions the texture tools run themselves (fixedParams.action).
bool runsInPanel(const CommandDescriptor& d) { return !d.featureType.empty(); }

bool isPick(InputKind k) {
    return k == InputKind::Face || k == InputKind::Edge || k == InputKind::Body || k == InputKind::Plane;
}

std::vector<CommandPanel::FieldSpec> fieldSpecs(const CommandDescriptor& d) {
    using Kind = CommandPanel::FieldSpec::Kind;
    std::vector<CommandPanel::FieldSpec> out;
    for (const auto& in : d.inputs) {
        if (d.fixedParams.is_object() && d.fixedParams.contains(in.key)) continue;  // not the user's to change
        CommandPanel::FieldSpec s;
        s.key = in.key;
        switch (in.kind) {
            case InputKind::Length: s.kind = Kind::Length; break;
            case InputKind::Angle: s.kind = Kind::Angle; break;
            case InputKind::Integer: s.kind = Kind::Integer; break;
            case InputKind::Number: s.kind = Kind::Number; break;
            case InputKind::Choice: s.kind = Kind::Choice; break;
            case InputKind::Flag: s.kind = Kind::Flag; break;
            case InputKind::Text: s.kind = Kind::Text; break;
            case InputKind::Face: s.kind = Kind::Face; break;
            case InputKind::Edge: s.kind = Kind::Edge; break;
            case InputKind::Body: s.kind = Kind::Body; break;
            case InputKind::Point: s.kind = Kind::Point; break;
            case InputKind::Plane: s.kind = Kind::Plane; break;
        }
        s.label = descriptors::text(in.label.empty() ? in.key : in.label);
        s.tooltip = descriptors::text(in.tooltip);
        s.min = in.min;
        s.max = in.max;
        for (const auto& c : in.choices) s.choices.push_back({c.value, descriptors::text(c.label), {}});
        s.multiple = in.multiple;
        s.optional = in.optional;
        s.visibleKey = in.visibleWhenKey;
        s.visibleValue = in.visibleWhenValue;
        out.push_back(std::move(s));
    }
    return out;
}

// A new command's params: the defaults, empty picks, the fixed params.
Json defaultParams(const CommandDescriptor& d) {
    Json p = Json::object();
    for (const auto& in : d.inputs) {
        if (!in.defaultValue.is_null()) p[in.key] = in.defaultValue;
        else if (isPick(in.kind)) p[in.key] = in.multiple ? Json::array() : Json(std::string());
    }
    if (d.fixedParams.is_object())
        for (auto it = d.fixedParams.begin(); it != d.fixedParams.end(); ++it) p[it.key()] = it.value();
    return p;
}

const features::CommandInput* inputOf(const CommandDescriptor& d, const std::string& key) {
    for (const auto& in : d.inputs)
        if (in.key == key) return &in;
    return nullptr;
}

gp_XYZ xyz(const kernel::Vec3& v) { return {v.x, v.y, v.z}; }

}  // namespace

// ----- Toolbar -----

void MainWindow::initGeneratedCommands() {
    panel_->setAngleEvaluator([this](const QString& t) { return evalAngleDeg(t.toStdString()); });
    // The command ended (OK, Cancel, another command): its clicks on the face end too.
    connect(panel_, &CommandPanel::stopped, this, [this] {
        genHandleKeys_.clear();
        if (genTool_ && viewport_->tool() == genTool_.get()) viewport_->setTool(nullptr);
    });
    // Theme switches redraw the icons by themselves (theme-aware engines); the
    // translated names are set once, as the language only changes on restart.
    genReady_ = true;
    generatedCommandsChanged();
}

void MainWindow::generatedCommandsChanged() {
    if (!genReady_) return;  // the window is still being built (pluginsChanged in the constructor)
    // A running command whose plugin went away ends; one that stays keeps going.
    if (genActive_ && commandActive() && !commands_.find(genActive_->id)) endCommand();

    // Groups and actions of the previous set.
    for (const QPointer<QWidget>& group : genGroups_) {
        QWidget* box = group.data();
        if (!box) continue;
        if (QWidget* page = box->parentWidget(); page && page->layout()) {
            // The thin separator that addToolbarGroup put before the group (or
            // after it, for the first group of a tab).
            QLayout* row = page->layout();
            const int i = row->indexOf(box);
            for (int j : {i - 1, i + 1}) {
                QLayoutItem* item = j >= 0 && j < row->count() ? row->itemAt(j) : nullptr;
                auto* sep = item ? qobject_cast<QFrame*>(item->widget()) : nullptr;
                if (sep && sep->objectName() != "toolbarGroup" && sep->frameShape() == QFrame::VLine) {
                    delete sep;
                    break;
                }
            }
        }
        delete box;
    }
    genGroups_.clear();
    for (const QString& key : genActionKeys_) {
        auto it = actions_.find(key);
        if (it == actions_.end()) continue;
        it->second->deleteLater();
        actions_.erase(it);
    }
    genActionKeys_.clear();

    // One action per command, grouped by tab and group in registration order.
    std::vector<std::pair<std::string, std::string>> order;
    std::map<std::pair<std::string, std::string>, QList<QAction*>> groups;
    for (const CommandDescriptor& d : commands_.all()) {
        if (!runsInPanel(d)) continue;
        descriptors::remember(d);
        const QString name = descriptors::text(d.name);
        auto* a = new QAction(descriptors::svgIcon(d.icon), name, this);
        a->setObjectName(qs("cmd:" + d.id));
        a->setProperty("englishText", qs(d.name));
        a->setProperty("commandId", qs(d.id));
        const QString description = descriptors::text(d.description);
        a->setToolTip(description.isEmpty() ? name : QString("<b>%1</b><br>%2").arg(name.toHtmlEscaped(), description.toHtmlEscaped()));
        a->setStatusTip(description);
        const std::string id = d.id;
        connect(a, &QAction::triggered, this, [this, id] { runGeneratedCommand(id); });
        const QString key = qs("cmd:" + d.id);
        actions_[key] = a;
        genActionKeys_.push_back(key);
        // Plugin commands meant for the Model tab get a tab of their own: the
        // Model tab is already full, and a wider ribbon would widen the window.
        std::string tab = d.tab.empty() || d.tab == "Model" ? std::string("Insert") : d.tab;
        const auto g = std::pair{tab, d.group.empty() ? std::string("Commands") : d.group};
        if (!groups.count(g)) order.push_back(g);
        groups[g] << a;
    }
    // Groups keep their place when a plugin goes off and on again.
    static std::vector<std::pair<std::string, std::string>> seen;
    for (const auto& g : order)
        if (std::find(seen.begin(), seen.end(), g) == seen.end()) seen.push_back(g);
    order.clear();
    for (const auto& g : seen)
        if (groups.count(g)) order.push_back(g);
    for (const auto& g : order) {
        const QList<QAction*>& list = groups[g];
        const QString tab = g.first == "Insert" ? tr("Insert") : qs(g.first);
        genGroups_.push_back(addToolbarGroup(tab, descriptors::text(g.second), list, list.size() > 3));
    }
}

const CommandDescriptor* MainWindow::descriptorForType(const std::string& featureType) const {
    if (featureType.empty()) return nullptr;
    for (const auto& d : commands_.all())
        if (d.featureType == featureType) return &d;
    return nullptr;
}

const CommandDescriptor* MainWindow::activeDescriptor() const {
    if (!genActive_ || !commandActive() || cmd_.type != genActive_->featureType) return nullptr;
    return &*genActive_;
}

std::string MainWindow::generatedFeatureName(const std::string& type) const {
    const CommandDescriptor* d = descriptorForType(type);
    if (!d) return {};
    // "Heat-Set Insert Hole 1", in the language of the interface.
    const std::string base = descriptors::text(d->name).toStdString();
    for (int n = 1;; ++n) {
        const std::string name = base + " " + std::to_string(n);
        bool used = false;
        for (const auto& f : doc_.features()) used = used || f.name == name;
        if (!used) return name;
    }
}

// ----- Starting and editing -----

void MainWindow::runGeneratedCommand(const std::string& id) {
    const CommandDescriptor* found = commands_.find(id);
    if (!found || !runsInPanel(*found)) return;
    const CommandDescriptor d = *found;  // the registry may change while the command runs
    Json p = defaultParams(d);

    // Every command uses the current selection: picked faces, edges, bodies
    // and planes fill the inputs that take them, in the order of the inputs.
    const SelectionContext c = selectionContext();
    std::vector<std::string> faces, bodies, explicitBodies;
    for (const auto& f : c.faces) faces.push_back(SelectionContext::ref(f));
    for (const auto& b : c.bodies) explicitBodies.push_back(b.bodyId);
    bodies = c.bodyIds;
    std::vector<std::string> edges;
    for (const auto& e : c.edges) edges.push_back(SelectionContext::ref(e));
    const bool hasFaceInput = std::any_of(d.inputs.begin(), d.inputs.end(), [](const auto& in) { return in.kind == InputKind::Face; });
    std::size_t nextFace = 0, nextBody = 0;
    std::vector<std::string> takenBodies;
    // With a face input the bodies come from the bodies picked as a whole
    // (the body of the face is the default); otherwise from everything picked.
    const std::vector<std::string>& bodyPool = hasFaceInput ? explicitBodies : bodies;
    for (const auto& in : d.inputs) {
        if (d.fixedParams.is_object() && d.fixedParams.contains(in.key)) continue;
        if (!in.visibleWhenKey.empty()) {
            // Only inputs shown with the defaults take the selection.
            const Json& other = p.contains(in.visibleWhenKey) ? p[in.visibleWhenKey] : Json();
            const std::string v = other.is_string() ? other.get<std::string>() : other.is_boolean() ? (other.get<bool>() ? "true" : "false") : other.dump();
            if (v != in.visibleWhenValue) continue;
        }
        switch (in.kind) {
            case InputKind::Face:
                if (in.multiple) {
                    if (nextFace < faces.size()) {
                        Json list = Json::array();
                        for (; nextFace < faces.size(); ++nextFace) list.push_back(faces[nextFace]);
                        p[in.key] = list;
                    }
                } else if (nextFace < faces.size()) {
                    p[in.key] = faces[nextFace++];
                }
                break;
            case InputKind::Edge:
                if (!edges.empty()) {
                    if (in.multiple) p[in.key] = edges;
                    else p[in.key] = edges.front();
                    edges.clear();
                }
                break;
            case InputKind::Body:
                if (in.multiple) {
                    Json list = Json::array();
                    for (; nextBody < bodyPool.size(); ++nextBody) list.push_back(bodyPool[nextBody]);
                    if (!list.empty()) p[in.key] = list;
                } else if (nextBody < bodyPool.size()) {
                    p[in.key] = bodyPool[nextBody++];
                }
                break;
            case InputKind::Plane:
                if (const std::string plane = contextPlane(c); !plane.empty()) {
                    // A face used as the plane is not also the face of another input.
                    p[in.key] = plane;
                }
                break;
            default: break;
        }
    }
#ifdef MODELER_HAS_PARTS
    // A purchased part dropped into a picked hole takes the size that fits it.
    if (generators::parts::isPartType(d.featureType)) p = generators::parts::prefill(d.featureType, p, model_.current());
#endif
    startGeneratedCommand(d, p, {});
}

void MainWindow::startGeneratedCommand(const CommandDescriptor& d, const Json& params, const std::string& featureId) {
    genActive_ = d;
    panel_->setFieldSpecs(fieldSpecs(d));
    startCommand(d.featureType, params, featureId);  // the generic form, the preview and the arrows
    genActive_ = d;  // startCommand ended the previous command, which clears it

    // The hint: what the command does and how to use the mouse with it.
    QString hint = descriptors::text(d.description);
    const bool placed = std::any_of(d.inputs.begin(), d.inputs.end(), [](const auto& in) { return in.kind == InputKind::Face && !in.multiple; }) &&
                        std::any_of(d.inputs.begin(), d.inputs.end(), [](const auto& in) { return in.kind == InputKind::Point; });
    if (placed) hint += (hint.isEmpty() ? "" : " ") + tr("Click on the face to place it there; drag on the face to move it.");
    if (!d.arrows.empty()) hint += (hint.isEmpty() ? "" : " ") + tr("Pull the arrows in the view to change the sizes.");
    panel_->setHeader({}, descriptors::svgIcon(d.icon), hint);

    // Clicks and drags on the picked face move the position.
    if (placed && !sketchActive()) {
        class FaceTool final : public ViewportTool {
        public:
            std::function<bool(const QPointF&, Qt::KeyboardModifiers)> press;
            std::function<bool(const QPointF&, Qt::KeyboardModifiers)> move;
            std::function<bool()> release;
            bool dragging = false;
            bool mousePress(const QPointF& pos, Qt::MouseButton b, Qt::KeyboardModifiers m) override {
                if (b != Qt::LeftButton) return false;
                dragging = press(pos, m);
                return dragging;
            }
            bool mouseMove(const QPointF& pos, Qt::MouseButtons buttons, Qt::KeyboardModifiers m) override {
                if (!dragging || !(buttons & Qt::LeftButton)) return false;
                return move(pos, m);
            }
            bool mouseRelease(const QPointF&, Qt::MouseButton b, Qt::KeyboardModifiers) override {
                if (!dragging || b != Qt::LeftButton) return false;
                dragging = false;
                return release();
            }
        };
        auto tool = std::make_shared<FaceTool>();
        // The point on the picked face under the cursor, or nothing when the
        // cursor is elsewhere (another face in front, an arrow, empty space).
        auto pointOnFace = [this](const QPointF& pos, bool mustBeInside) -> std::optional<gp_XYZ> {
            Json params;
            QString err;
            if (!panel_->currentParams(params, err)) return std::nullopt;
            const auto pl = generatedPlacement(params);
            if (!pl) return std::nullopt;
            double x = 0, y = 0;
            if (!viewport_->screenToPlane(pos, pl->frame, x, y)) return std::nullopt;
            const gp_XYZ o = xyz(pl->frame.origin), xd = xyz(pl->frame.xDir), yd = xyz(pl->frame.yDir);
            const gp_XYZ p = o + xd * x + yd * y;
            if (!mustBeInside) return p;
            // The arrows keep their own drags.
            for (const auto& key : genHandleKeys_) {
                QPointF grab, dir;
                if (!viewport_->handleScreenAxis(key, grab, dir)) continue;
                const QPointF a = grab - dir * 28.0, b = grab + dir * 40.0, ab = b - a, ap = pos - a;
                const double t = std::clamp((ap.x() * ab.x() + ap.y() * ab.y()) / std::max(1e-9, ab.x() * ab.x() + ab.y() * ab.y()), 0.0, 1.0);
                const QPointF q = a + ab * t;
                if (std::hypot(pos.x() - q.x(), pos.y() - q.y()) < 12.0) return std::nullopt;
            }
            // Something else in front of the face takes the click.
            PickedItem item;
            if (viewport_->itemAt(pos, item) && !item.name.empty() && !item.shape.IsNull() &&
                item.shape.ShapeType() == TopAbs_FACE && (item.bodyId != pl->bodyId || item.name != pl->faceName))
                return std::nullopt;
            BRepClass_FaceClassifier inside(TopoDS::Face(pl->face), gp_Pnt(p), 1e-4);
            if (inside.State() != TopAbs_IN && inside.State() != TopAbs_ON) return std::nullopt;
            return p;
        };
        tool->press = [this, pointOnFace](const QPointF& pos, Qt::KeyboardModifiers m) {
            if (!activeDescriptor()) return false;
            const auto p = pointOnFace(pos, true);
            if (!p) return false;
            // A list of points being added: each click adds one.
            for (const auto& in : genActive_->inputs)
                if (in.kind == InputKind::Point && in.multiple && panel_->pointListAdding(in.key)) {
                    panel_->addPointToList(in.key, {p->X(), p->Y(), p->Z()});
                    return true;
                }
            setGeneratedPosition(*p, !(m & Qt::ControlModifier));
            return true;
        };
        tool->move = [this, pointOnFace](const QPointF& pos, Qt::KeyboardModifiers m) {
            if (!activeDescriptor()) return false;
            for (const auto& in : genActive_->inputs)
                if (in.kind == InputKind::Point && in.multiple && panel_->pointListAdding(in.key)) return true;
            if (const auto p = pointOnFace(pos, false)) setGeneratedPosition(*p, !(m & Qt::ControlModifier));
            return true;
        };
        tool->release = [this] {
            updatePreview();
            return true;
        };
        genTool_ = tool;
        viewport_->setTool(tool.get());
    }
}

bool MainWindow::editGeneratedFeature(const std::string& featureId) {
    const core::FeatureRecord* f = doc_.feature(featureId);
    if (!f) return false;
    if (!model_.isEditable(featureId)) {
        // Its plugin is missing or switched off: the saved geometry stays, the
        // feature cannot change until the plugin is back.
        const auto st = model_.status(featureId);
        const std::string id = st.missingPlugin.empty() ? f->plugin : st.missingPlugin;
        const pluginhost::PluginRecord* rec = plugins_.plugin(id);
        const QString plugin = rec ? QCoreApplication::translate("Plugins", rec->name.c_str()) : qs(id);
        statusBar()->showMessage(tr("\"%1\" needs the plugin \"%2\". Switch it on in Settings > Plugins to edit it.")
                                     .arg(qs(f->name), plugin),
                                 10000);
        return true;
    }
    const CommandDescriptor* found = descriptorForType(f->type);
    if (!found) return false;
    const CommandDescriptor d = *found;
    // Inputs the feature does not have yet (made by an older version) start
    // at their defaults; optional inputs stay empty, as they were saved.
    Json p = f->params;
    for (const auto& in : d.inputs)
        if (!p.contains(in.key) && !in.optional) {
            if (!in.defaultValue.is_null()) p[in.key] = in.defaultValue;
            else if (isPick(in.kind)) p[in.key] = in.multiple ? Json::array() : Json(std::string());
        }
    startGeneratedCommand(d, p, featureId);
    return true;
}

void MainWindow::generatedPreviewResult(const Trial& t) {
    if (!t.error.isEmpty()) return;  // keep what the last good preview said
    // Does the command take material away from the body of its face (a hole,
    // an engraving)? Then the arrows on the face point into the body.
    Json params;
    QString err;
    if (!panel_->currentParams(params, err)) return;
    const auto pl = generatedPlacement(params);
    genCuts_ = false;
    if (!pl) return;
    const kernel::Body* before = model_.body(pl->bodyId);
    const auto after = std::find_if(t.bodies.begin(), t.bodies.end(), [&](const kernel::Body& b) { return b.id == pl->bodyId; });
    if (!before || after == t.bodies.end()) return;
    try {
        genCuts_ = kernel::massProperties(*after).volume < kernel::massProperties(*before).volume - 1e-6;
    } catch (const std::exception&) {
    }
}

// ----- Placement on a face -----

std::optional<MainWindow::GenPlacement> MainWindow::generatedPlacement(const Json& params) const {
    const CommandDescriptor* d = activeDescriptor();
    if (!d) return std::nullopt;
    GenPlacement out;
    for (const auto& in : d->inputs) {
        if (in.kind == InputKind::Face && !in.multiple && out.faceKey.empty()) out.faceKey = in.key;
        if (in.kind == InputKind::Point && !in.multiple && out.pointKey.empty()) out.pointKey = in.key;
    }
    if (out.faceKey.empty() || !params.contains(out.faceKey) || !params[out.faceKey].is_string()) return std::nullopt;
    const std::string ref = params[out.faceKey].get<std::string>();
    const auto bar = ref.find('|');
    if (bar == std::string::npos) return std::nullopt;
    out.bodyId = ref.substr(0, bar);
    out.faceName = ref.substr(bar + 1);
    const kernel::Body* b = model_.current().find(out.bodyId);
    if (!b) return std::nullopt;
    const auto plane = kernel::planeOfFace(*b, out.faceName);
    if (!plane) return std::nullopt;
    out.face = kernel::findByName(*b, out.faceName);
    if (out.face.IsNull() || out.face.ShapeType() != TopAbs_FACE) return std::nullopt;
    out.frame = kernel::alignedFrame(*plane);  // as the generators lay their parts out
    out.centre = xyz(plane->origin);
    // The position, projected onto the face plane.
    if (!out.pointKey.empty() && params.contains(out.pointKey) && params[out.pointKey].is_array() &&
        params[out.pointKey].size() == 3) {
        double c[3];
        bool ok = true;
        for (int i = 0; i < 3 && ok; ++i) {
            const Json& e = params[out.pointKey][static_cast<std::size_t>(i)];
            const auto v = evalLength(e.is_string() ? e.get<std::string>() : e.dump());
            ok = v.has_value();
            c[i] = v.value_or(0);
        }
        if (ok) {
            const gp_XYZ q(c[0], c[1], c[2]), n = xyz(out.frame.normal), o = xyz(out.frame.origin);
            const gp_XYZ onPlane = q - n * (q - o).Dot(n);
            out.frame.origin = {onPlane.X(), onPlane.Y(), onPlane.Z()};
        }
    }
    // Turned about the normal like the feature.
    if (params.contains("rotation") && inputOf(*d, "rotation")) {
        const Json& r = params["rotation"];
        if (const auto deg = evalAngleDeg(r.is_string() ? r.get<std::string>() : r.dump()); deg && std::abs(*deg) > 1e-9) {
            const gp_Trsf t = [&] {
                gp_Trsf tr;
                tr.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(xyz(out.frame.normal))), *deg * std::numbers::pi / 180.0);
                return tr;
            }();
            gp_XYZ x = xyz(out.frame.xDir), y = xyz(out.frame.yDir);
            t.Transforms(x);
            t.Transforms(y);
            out.frame.xDir = {x.X(), x.Y(), x.Z()};
            out.frame.yDir = {y.X(), y.Y(), y.Z()};
        }
    }
    return out;
}

void MainWindow::setGeneratedPosition(const gp_XYZ& p, bool snap) {
    Json params;
    QString err;
    if (!panel_->currentParams(params, err)) return;
    const auto pl = generatedPlacement(params);
    if (!pl || pl->pointKey.empty()) return;
    gp_XYZ at = p;
    if (snap) {
        // The face centre and the middles of its edges catch the point when
        // the cursor comes within a few pixels.
        std::vector<gp_XYZ> targets{pl->centre};
        for (TopExp_Explorer ex(pl->face, TopAbs_EDGE); ex.More(); ex.Next()) {
            try {
                BRepAdaptor_Curve c(TopoDS::Edge(ex.Current()));
                targets.push_back(c.Value((c.FirstParameter() + c.LastParameter()) / 2).XYZ());
            } catch (const Standard_Failure&) {
            }
        }
        const QPointF here = viewport_->worldToScreen(gp_Pnt(p));
        double best = 10.0;  // pixels
        for (const gp_XYZ& t : targets) {
            const QPointF s = viewport_->worldToScreen(gp_Pnt(t));
            const double d = std::hypot(s.x() - here.x(), s.y() - here.y());
            if (d < best) best = d, at = t;
        }
    }
    auto round = [](double v) { return std::round(v * 100.0) / 100.0; };
    panel_->setPointValue(pl->pointKey, {round(at.X()), round(at.Y()), round(at.Z())});
    updatePreview();  // follow the mouse without waiting for the preview timer
}

// ----- Self-test -----

void MainWindow::smokeCommands(SmokeKit& kit) {
    QTextStream& out = *kit.out;
    auto fail = [](const std::string& why) { throw std::runtime_error(why); };
    auto volumeOf = [&](const std::string& id) {
        const kernel::Body* b = model_.body(id);
        if (!b) fail("no body " + id);
        return kernel::massProperties(*b).volume;
    };
    // A box and the reference of its top face, picked as the user would.
    auto boxWithTop = [&](double w, double d, double h, const Json& corner = Json::array({"0", "0", "0"})) {
        modified_ = false;
        newDocument();
        runCommand("Box", [&] {
            doc_.addFeature("box", {{"width", std::to_string(w)}, {"depth", std::to_string(d)}, {"height", std::to_string(h)}, {"corner", corner}});
        });
        const kernel::Body& body = model_.bodies().back();
        std::string top;
        for (const auto& n : kernel::faceNames(body))
            if (auto fr = kernel::planeOfFace(body, n); fr && fr->normal.z > 0.99) top = n;
        if (top.empty()) fail("no top face");
        viewport_->fitAll();
        viewport_->setSelectionFilter(SelectionFilter::Face);
        viewport_->setSelection({{body.id, top, {}}});
        kit.pump();
        if (selectionContext().faces.size() != 1) fail("the top face is not selected");
        return std::pair{body.id, top};
    };
    auto requireGroup = [&](const QString& english, bool present) {
        const QString title = descriptors::text(english.toStdString());
        bool found = false;
        for (QWidget* w : ribbon_->findChildren<QWidget*>())
            if (w->objectName() == "toolbarGroup" && w->property("groupTitle").toString() == title) found = true;
        if (found != present) fail(english.toStdString() + (present ? " group missing" : " group still shown"));
    };
    auto run = [&](const char* id) {
        auto it = actions_.find(QString("cmd:") + id);
        if (it == actions_.end()) fail(std::string("no action for ") + id);
        it->second->trigger();
        if (!commandActive() || !activeDescriptor() || !panel_->genericMode()) fail(std::string(id) + " did not open the generic panel");
        updatePreview();
    };
    auto previewOk = [&] {
        const QString status = panel_->statusText();
        out << "     status: " << status << "\n";
        if (!status.contains(QString::fromUtf8("✔"))) fail("the preview failed: " + status.toStdString());
    };

    kit.step("commands built from descriptors fill their toolbar groups", [&] {
        for (const char* g : {"Fasteners", "Joints", "Shapes", "Mesh"}) requireGroup(g, true);
        requireGroup("Repair", true);
        for (const char* id : {"fasteners.insert_hole", "fasteners.thread", "joints.snap_fit", "shapes.gear", "shapes.text",
                               "mesh.split_connectors", "analysis.teardrop_hole"}) {
            auto it = actions_.find(QString("cmd:") + id);
            if (it == actions_.end()) fail(std::string("no toolbar action for ") + id);
            if (it->second->property("englishText").toString().isEmpty()) fail("no English name on " + std::string(id));
            if (it->second->icon().pixmap(24, 24).isNull()) fail("no icon on " + std::string(id));
        }
        if (actions_.count("cmd:textures.apply")) fail("texture actions belong to the texture tools, not the generic panel");
        out << "     generated actions: " << genActionKeys_.size() << ", groups: " << genGroups_.size() << "\n";
        const int previous = ribbon_->currentIndex();
        for (int i = 0; i < ribbon_->count(); ++i)
            if (ribbon_->widget(i)->property("tabId").toString() == tr("Insert")) ribbon_->setCurrentIndex(i);
        kit.pump();
        kit.shot("commands-toolbar");
        ribbon_->setCurrentIndex(previous);
    });

    std::string holeFeature, holeBody;
    double fullVolume = 0;
    kit.step("an insert hole goes on the picked face, its depth arrow drags, OK adds it", [&] {
        const auto [bodyId, top] = boxWithTop(30, 30, 20);
        holeBody = bodyId;
        fullVolume = volumeOf(bodyId);
        run("fasteners.insert_hole");
        if (!panel_->pickText("face").contains(objectName(bodyId))) fail("the face field was not filled from the selection");
        previewOk();
        if (std::find(genHandleKeys_.begin(), genHandleKeys_.end(), "depth") == genHandleKeys_.end()) fail("no depth arrow");
        if (!genCuts_) fail("the hole is not seen as cutting into the body");
        kit.shot("cmd-insert-hole");
        kit.shotWidget(panel_, "cmd-insert-hole-panel");
        QPointF grab, dir;
        if (!viewport_->handleScreenAxis("depth", grab, dir)) fail("the depth arrow is not on screen");
        kit.drag(Qt::LeftButton, grab, grab + dir * 40.0, Qt::NoModifier);
        const auto depth = panel_->lengthValue("depth");
        out << "     depth after a 40 px drag: " << (depth ? *depth : -1) << " mm\n";
        if (!depth || *depth <= 5.0) fail("dragging the depth arrow did not deepen the hole");
        // Click on the face: the hole moves under the cursor; near the centre it snaps there.
        const QPointF corner = viewport_->worldToScreen(gp_Pnt(6, 6, 20));
        kit.click(corner, Qt::NoModifier);
        auto pos = panel_->pointValue("position");
        if (!pos || std::abs((*pos)[0] - 6) > 1.5 || std::abs((*pos)[1] - 6) > 1.5 || std::abs((*pos)[2] - 20) > 1e-6)
            fail("a click on the face did not place the hole there");
        const QPointF nearCentre = viewport_->worldToScreen(gp_Pnt(15.3, 14.8, 20));
        kit.click(nearCentre, Qt::NoModifier);
        pos = panel_->pointValue("position");
        if (!pos || std::abs((*pos)[0] - 15) > 1e-6 || std::abs((*pos)[1] - 15) > 1e-6) fail("the position did not snap to the face centre");
        // Drag the position on the face.
        kit.drag(Qt::LeftButton, nearCentre, viewport_->worldToScreen(gp_Pnt(20, 10, 20)), Qt::NoModifier);
        pos = panel_->pointValue("position");
        out << "     position after a drag: " << (pos ? (*pos)[0] : -1) << ", " << (pos ? (*pos)[1] : -1) << "\n";
        if (!pos || std::abs((*pos)[0] - 20) > 1.5 || std::abs((*pos)[1] - 10) > 1.5) fail("dragging on the face did not move the hole");
        previewOk();
        const std::size_t undoBefore = doc_.features().size();
        acceptCommand();
        if (commandActive()) fail("OK did not finish the command: " + panel_->statusText().toStdString());
        if (doc_.features().size() != undoBefore + 1) fail("no feature in the history");
        const core::FeatureRecord& f = doc_.features().back();
        holeFeature = f.id;
        out << "     feature " << qs(f.name) << " (" << qs(f.type) << ", plugin " << qs(f.plugin) << ")\n";
        if (f.type != "insert_hole" || f.plugin != "org.modeler.fasteners") fail("the feature does not remember its plugin");
        if (model_.status(f.id).health != features::FeatureHealth::Ok) fail("the hole does not compute");
        const double v = volumeOf(bodyId);
        out << "     volume " << fullVolume << " -> " << v << " mm3\n";
        if (!(v < fullVolume - 10)) fail("the body volume did not decrease");
        if (qs(undo_.undoLabel()).isEmpty()) fail("no undo step");
    });

    kit.step("editing a generated feature reopens its panel with its params", [&] {
        if (holeFeature.empty()) fail("no hole from the previous step");
        const double before = volumeOf(holeBody);
        editFeature(holeFeature);
        if (!activeDescriptor() || cmd_.featureId != holeFeature) fail("the edit panel did not open");
        const auto depth = panel_->lengthValue("depth");
        if (!depth || *depth <= 5.0) fail("the panel lost the dragged depth");
        if (!panel_->setChoiceValue("size", "M5")) fail("no size choice");
        updatePreview();
        previewOk();
        const std::size_t count = doc_.features().size();
        acceptCommand();
        if (doc_.features().size() != count) fail("editing added a feature");
        if (doc_.feature(holeFeature)->params.value("size", "") != "M5") fail("the edit was not saved");
        if (!(volumeOf(holeBody) < before - 1)) fail("a larger insert did not remove more material");
        undo_.undo();
        refresh();
        if (doc_.feature(holeFeature)->params.value("size", "") != "M3") fail("one undo did not bring the M3 hole back");
    });

    kit.step("switching the fasteners plugin off removes its commands; the design keeps the hole", [&] {
        if (holeFeature.empty()) fail("no hole from the previous steps");
        const double withHole = volumeOf(holeBody);
        std::string error;
        if (!plugins_.setEnabled("org.modeler.fasteners", false, &error)) fail("switching off: " + error);
        pluginsChanged();
        refresh();
        kit.pump();
        requireGroup("Fasteners", false);
        if (actions_.count("cmd:fasteners.insert_hole")) fail("the insert hole command is still there");
        const auto st = model_.status(holeFeature);
        out << "     status: " << qs(st.message) << "\n";
        if (st.missingPlugin != "org.modeler.fasteners" || model_.isEditable(holeFeature))
            fail("the feature is not marked as needing its plugin");
        if (std::abs(volumeOf(holeBody) - withHole) > 1e-3) fail("the saved geometry of the hole was not used");
        editFeature(holeFeature);
        if (commandActive()) fail("a feature of a missing plugin opened for editing");
        kit.shot("plugin-off-needs-plugin");
        if (!plugins_.setEnabled("org.modeler.fasteners", true, &error)) fail("switching on: " + error);
        pluginsChanged();
        refresh();
        kit.pump();
        requireGroup("Fasteners", true);
        if (!actions_.count("cmd:fasteners.insert_hole")) fail("the insert hole command did not come back");
        if (model_.status(holeFeature).health != features::FeatureHealth::Ok || !model_.isEditable(holeFeature))
            fail("the hole did not compute again with its plugin");
    });

    kit.step("text with Cyrillic letters raised on a face", [&] {
        const auto [bodyId, top] = boxWithTop(80, 30, 10);
        const double before = volumeOf(bodyId);
        run("shapes.text");
        if (!panel_->setFieldText("text", QString::fromUtf8("Привет, мир"))) fail("no text field");
        updatePreview();
        previewOk();
        kit.shot("cmd-text");
        kit.shotWidget(panel_, "cmd-text-panel");
        acceptCommand();
        if (commandActive()) fail("the text did not build: " + panel_->statusText().toStdString());
        const double after = volumeOf(bodyId);
        out << "     volume " << before << " -> " << after << " mm3\n";
        if (!(after > before + 1)) fail("the letters were not raised");
    });

    kit.step("a gear without a face stands at the origin", [&] {
        modified_ = false;
        newDocument();
        viewport_->clearSelection();
        run("shapes.gear");
        if (!panel_->setNumberValue("teeth", 24)) fail("no teeth field");
        updatePreview();
        previewOk();
        if (std::find(genHandleKeys_.begin(), genHandleKeys_.end(), "width") == genHandleKeys_.end()) fail("no width arrow");
        kit.shot("cmd-gear");
        acceptCommand();
        if (model_.bodies().size() != 1) fail("no gear body");
        const auto [lo, hi] = kernel::boundingBox(model_.bodies().front());
        out << "     gear " << hi.x - lo.x << " mm across\n";
        if (std::abs((hi.x - lo.x) - 26.0) > 0.6) fail("24 teeth of module 1 should be about 26 mm across");
    });

    kit.step("split with connectors cuts a box along a picked plane", [&] {
        const auto [bodyId, top] = boxWithTop(60, 20, 20, Json::array({"-30", "-10", "0"}));
        viewport_->setSelectionFilter(SelectionFilter::Body);
        viewport_->setSelection({{bodyId, {}, {}}});
        kit.pump();
        run("mesh.split_connectors");
        core::Json p;
        QString err;
        panel_->currentParams(p, err);
        if (p.value("target", "") != bodyId) fail("the body was not taken from the selection");
        // The YZ plane through the middle of the box.
        for (QToolButton* b : panel_->findChildren<QToolButton*>())
            if (b->text() == "YZ") b->click();
        updatePreview();
        previewOk();
        kit.shot("cmd-split-connectors");
        kit.shotWidget(panel_, "cmd-split-connectors-panel");
        acceptCommand();
        if (commandActive()) fail("the split did not build: " + panel_->statusText().toStdString());
        // Two halves, one on each side of the plane (and the separate pins).
        int left = 0, right = 0;
        for (const auto& b : model_.bodies()) {
            const auto [lo, hi] = kernel::boundingBox(b);
            if (hi.x < 1e-3 && lo.x < -29) ++left;
            if (lo.x > -1e-3 && hi.x > 29) ++right;
        }
        out << "     bodies: " << model_.bodies().size() << ", halves " << left << " + " << right << "\n";
        if (left != 1 || right != 1) fail("the box was not split in two halves");
    });

    kit.step("an analyzer repair runs in the same panel", [&] {
        const auto [bodyId, top] = boxWithTop(20, 20, 10);
        const double before = volumeOf(bodyId);
        run("analysis.thicken_faces");
        core::Json p;
        QString err;
        panel_->currentParams(p, err);
        if (!p.contains("faces") || p["faces"].empty()) fail("the faces were not taken from the selection");
        panel_->setLengthValue("distance", 2.0);
        updatePreview();
        previewOk();
        acceptCommand();
        const double after = volumeOf(bodyId);
        out << "     volume " << before << " -> " << after << " mm3\n";
        if (std::abs(after - (before + 20 * 20 * 2)) > 1) fail("the face did not move out by 2 mm");
        viewport_->setSelectionFilter(SelectionFilter::Auto);
        modified_ = false;
        newDocument();
    });
}

}  // namespace modeler::app
