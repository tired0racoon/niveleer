// MainWindow: sketch editing sessions, the solid feature commands (extrude,
// revolve, sweep, loft, shell, ...), body names, section view and the display
// of sketches and construction planes.
// SPDX-License-Identifier: MIT
#include "main_window.h"

#include "command_panel.h"
#include "icons.h"
#include "sketch_editor.h"
#include "sketch_panel.h"
#include "viewport.h"

#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>

#include <QApplication>
#include "dock_layout.h"
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QMessageBox>
#include <QStackedWidget>
#include <QStatusBar>

#include <algorithm>
#include <cmath>

namespace modeler::app {

using core::Json;

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

Json vec3(const char* x, const char* y, const char* z) { return Json::array({x, y, z}); }

std::string num(double v) { return QString::number(std::round(v * 1e6) / 1e6 + 0.0, 'g', 8).toStdString(); }

}  // namespace

bool MainWindow::sketchActive() const { return sketchSession_.active; }

QString MainWindow::objectName(const std::string& id) const {
    if (const kernel::Body* b = model_.body(id)) return qs(b->name);
    for (const auto& s : model_.sketches())
        if (s.id == id) return qs(s.name);
    for (const auto& p : model_.planes())
        if (p.id == id) return qs(p.name);
    for (const auto& a : model_.axes())
        if (a.id == id) return qs(a.name);
    for (const auto& p : model_.points())
        if (p.id == id) return qs(p.name);
    return qs(id);
}

void MainWindow::refreshSceneExtras() {
    if (viewport_->renderMode() || viewport_->printView()) {  // only the bodies are part of the picture or the plate
        viewport_->setSketches({}, {});
        viewport_->setPlanes({}, {});
        viewport_->setConstruction({}, {}, {});
        return;
    }
    std::vector<SketchDisplay> sketches;
    for (const auto& s : model_.sketches()) {
        SketchDisplay d;
        d.id = s.id;
        d.curves = s.shapes.curves;
        d.construction = s.shapes.construction;
        d.curveEdges = s.shapes.edges;
        if (!s.shapes.profiles.empty()) {
            BRep_Builder bb;
            TopoDS_Compound c;
            bb.MakeCompound(c);
            for (const auto& p : s.shapes.profiles) {
                bb.Add(c, p.face);
                d.profiles.faceNames.push_back(p.key);
            }
            d.profiles.id = s.id;
            d.profiles.name = s.name;
            d.profiles.shape = c;
        }
        sketches.push_back(std::move(d));
    }
    std::set<std::string> hidden = hidden_;
    // While a field takes profiles or curves, the sketches that earlier
    // features used (and hid) are shown again so they can be picked.
    if (commandActive() && (panel_->activePick() == CommandPanel::Pick::Profiles ||
                            panel_->activePick() == CommandPanel::Pick::Curves))
        std::erase_if(hidden, [&](const std::string& id) { return model_.sketch(id) != nullptr; });
    if (sketchSession_.active && !sketchSession_.featureId.empty()) hidden.insert(sketchSession_.featureId);
    viewport_->setSketches(sketches, hidden);

    // Planes are drawn about the size of the model.
    double size = 60;
    for (const auto& b : model_.bodies()) {
        auto [lo, hi] = kernel::boundingBox(b);
        size = std::max(size, std::hypot(hi.x - lo.x, hi.y - lo.y, hi.z - lo.z));
    }
    std::vector<PlaneDisplay> planes;
    for (const auto& p : model_.planes()) planes.push_back({p.id, p.frame, size});
    viewport_->setPlanes(planes, hidden_);
    std::vector<AxisDisplay> axes;
    for (const auto& a : model_.axes())
        axes.push_back({a.id, gp_Pnt(a.origin.x, a.origin.y, a.origin.z), gp_Dir(a.direction.x, a.direction.y, a.direction.z),
                        size});
    std::vector<PointDisplay> points;
    for (const auto& p : model_.points()) points.push_back({p.id, gp_Pnt(p.position.x, p.position.y, p.position.z)});
    viewport_->setConstruction(axes, points, hidden_);
}

void MainWindow::hideConsumedSketches(const Json& params) {
    // Sketches whose profiles or curves a feature used are hidden, like the
    // inputs of a finished operation.
    std::function<void(const Json&)> scan = [&](const Json& v) {
        if (v.is_string()) {
            const std::string s = v.get<std::string>();
            const std::string owner = s.substr(0, s.find('|'));
            if (model_.sketch(owner) && s.find('|') != std::string::npos) hidden_.insert(owner);
        } else if (v.is_array() || v.is_object()) {
            for (const auto& e : v) scan(e);
        }
    };
    for (const char* key : {"profiles", "path", "curves", "sections", "boundary"})
        if (params.contains(key)) scan(params[key]);
}

// ----- New feature commands -----

void MainWindow::createFeature(const std::string& type) {
    // Everything picked beforehand is used: each command takes from the
    // selection what it can work with (see SelectionContext).
    const SelectionContext c = selectionContext();
    using Ref = SelectionContext;
    Json bodies = Json::array();
    for (const auto& id : c.bodyIds) bodies.push_back(id);
    // Faces picked before the command (shell, draft, split face), on any
    // number of bodies: "<body>|<face>".
    std::string faceBody, firstFace;
    Json faces = Json::array();
    for (const auto& s : c.faces) {
        if (faceBody.empty()) faceBody = s.bodyId, firstFace = s.name;
        faces.push_back(Ref::ref(s));
    }
    // A single item picked beforehand: the reference of axes, points and planes.
    std::string firstRef;
    if (c.count == 1)
        for (const auto* list : {&c.faces, &c.edges, &c.curves, &c.axes, &c.points, &c.planes})
            if (!list->empty()) firstRef = Ref::ref(list->front());
    // Profiles: sketch regions and flat faces, or the only profile of the newest visible sketch.
    Json profiles = Json::array();
    for (const auto& s : c.profiles) profiles.push_back(Ref::ref(s));
    if (type == "extrude" || type == "revolve" || type == "loft" || type == "sweep")
        for (const auto& f : c.faces)
            if (const kernel::Body* b = model_.body(f.bodyId); b && kernel::planeOfFace(*b, f.name)) profiles.push_back(Ref::ref(f));
    if (profiles.empty() && (type == "extrude" || type == "revolve" || type == "sweep")) {
        for (auto it = model_.sketches().rbegin(); it != model_.sketches().rend(); ++it) {
            if (hidden_.count(it->id)) continue;
            if (it->shapes.profiles.size() == 1) profiles.push_back(it->id + "|" + it->shapes.profiles.front().key);
            break;
        }
    }
    // Curves or edges picked beforehand: the input of surface commands and sweep paths.
    Json curves = Json::array();
    for (const auto* list : {&c.curves, &c.edges})
        for (const auto& s : *list) curves.push_back(Ref::ref(s));
    // Nothing picked and one body in the design: that body.
    if (const std::string only = onlyBody(); bodies.empty() && c.count == 0 && !only.empty()) bodies.push_back(only);
    const std::string firstBody = bodies.empty() ? std::string() : bodies.front().get<std::string>();
    // An axis or a plane picked next to bodies (or on its own): mirror, patterns, revolve.
    const bool withBodies = !c.bodies.empty();
    const std::string axisRef = (!c.axes.empty() || !c.edges.empty() || !c.curves.empty() || (withBodies && !c.faces.empty()))
                                    ? contextAxis(c)
                                    : std::string();
    const std::string planeRef = (!c.planes.empty() || (withBodies && !c.faces.empty())) ? contextPlane(c) : std::string();
    // Profiles lying on a body (a face, or a sketch drawn on a face) add to it.
    auto onBody = [&](const std::string& ref) {
        const std::string owner = ref.substr(0, ref.find('|'));
        if (model_.body(owner)) return true;
        if (const core::FeatureRecord* rec = doc_.feature(owner); rec && rec->type == "sketch")
            return rec->params.value("plane", std::string()).find('|') != std::string::npos;
        return false;
    };
    const bool joinByDefault = !profiles.empty() && std::all_of(profiles.begin(), profiles.end(), [&](const Json& p) {
        return onBody(p.get<std::string>());
    });
    const char* solidOperation = joinByDefault ? "join" : "new";

    Json p;
    if (type == "extrude") {
        p = {{"profiles", profiles}, {"extent", "one"}, {"distance", "10 mm"}, {"distance2", "10 mm"},
             {"taper", "0 deg"},     {"toObject", ""},     {"operation", solidOperation}, {"targets", Json::array()}};
    } else if (type == "revolve") {
        p = {{"profiles", profiles}, {"axis", axisRef}, {"angle", "360 deg"}, {"operation", solidOperation}, {"targets", Json::array()}};
    } else if (type == "sweep") {
        p = {{"profiles", profiles}, {"path", curves}, {"operation", solidOperation}, {"targets", Json::array()}};
    } else if (type == "loft") {
        p = {{"profiles", profiles}, {"ruled", false}, {"operation", solidOperation}, {"targets", Json::array()}};
    } else if (type == "shell") {
        p = {{"body", faceBody.empty() ? firstBody : faceBody}, {"faces", faces}, {"thickness", "2 mm"}};
    } else if (type == "draft") {
        p = {{"body", faceBody}, {"faces", faces}, {"pull", vec3("0", "0", "1")}, {"neutral", vec3("0", "0", "0")},
             {"angle", "5 deg"}};
    } else if (type == "split_face") {
        p = {{"body", faceBody}, {"faces", faces}, {"plane", c.planes.empty() ? std::string("XY") : Ref::ref(c.planes.front())}, {"offset", "0 mm"}};
    } else if (type == "hole") {
        // On a picked flat face: at its centre, drilling into the body.
        Json center = vec3("0", "0", "0"), dir = vec3("0", "0", "-1");
        if (!faceBody.empty() && !faces.empty())
            if (const kernel::Body* b = model_.body(faceBody))
                if (auto fr = kernel::planeOfFace(*b, firstFace)) {
                    center = Json::array({num(fr->origin.x), num(fr->origin.y), num(fr->origin.z)});
                    dir = Json::array({num(-fr->normal.x), num(-fr->normal.y), num(-fr->normal.z)});
                }
        p = {{"center", center},           {"direction", dir},         {"diameter", "5 mm"},
             {"depth", "10 mm"},           {"holeType", "simple"},     {"cbDiameter", "9 mm"},
             {"cbDepth", "3 mm"},          {"csDiameter", "10 mm"},    {"csAngle", "90 deg"},
             {"operation", "cut"},         {"centerRef", ""},          {"targets", Json::array()}};
    } else if (type == "move") {
        // Rotation centre: the middle of the selected bodies.
        Json pivot = vec3("0", "0", "0");
        std::vector<std::string> ids;
        for (const auto& b : bodies) ids.push_back(b.get<std::string>());
        if (auto c = bodiesCentre(ids)) pivot = Json::array({num(c->first.X()), num(c->first.Y()), num(c->first.Z())});
        p = {{"bodies", bodies}, {"translate", vec3("0", "0", "0")}, {"angle", "0 deg"},
             {"axis", vec3("0", "0", "1")}, {"pivot", pivot}, {"copy", false}};
    } else if (type == "mirror") {
        p = {{"bodies", bodies}, {"plane", planeRef.empty() ? std::string("YZ") : planeRef}, {"join", false}};
    } else if (type == "pattern_rect") {
        // Along a picked straight edge or axis.
        Json direction = vec3("1", "0", "0");
        if (!axisRef.empty()) {
            try {
                const auto [o, d] = features::resolveAxis(axisRef, model_.current());
                const double len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
                if (len > 1e-9) direction = Json::array({num(d.x / len), num(d.y / len), num(d.z / len)});
            } catch (const std::exception&) {
            }
        }
        p = {{"bodies", bodies},   {"count", "3"},     {"spacing", "20 mm"},  {"direction", direction},
             {"count2", "1"},      {"spacing2", "20 mm"}, {"direction2", vec3("0", "1", "0")}, {"join", false}};
    } else if (type == "pattern_circ") {
        p = {{"bodies", bodies}, {"axis", axisRef.empty() ? std::string("Z") : axisRef}, {"count", "6"}, {"angle", "360 deg"}, {"join", false}};
    } else if (type == "cone") {
        p = {{"radius", "10 mm"}, {"topRadius", "0 mm"}, {"height", "20 mm"}, {"center", vec3("0", "0", "0")},
             {"axis", vec3("0", "0", "1")}};
    } else if (type == "torus") {
        p = {{"radius", "20 mm"}, {"tubeRadius", "5 mm"}, {"center", vec3("0", "0", "0")}, {"axis", vec3("0", "0", "1")}};
    } else if (type == "surface_extrude") {
        p = {{"curves", curves}, {"distance", "10 mm"}};
    } else if (type == "surface_revolve") {
        p = {{"curves", curves}, {"axis", axisRef}, {"angle", "360 deg"}};
    } else if (type == "surface_loft") {
        p = {{"sections", curves}};
    } else if (type == "patch") {
        p = {{"boundary", curves}};
    } else if (type == "stitch") {
        p = {{"bodies", bodies}, {"tolerance", "0.01 mm"}};
    } else if (type == "thicken") {
        p = {{"body", firstBody}, {"thickness", "2 mm"}, {"both", false}};
    } else if (type == "offset_surface") {
        p = {{"bodies", bodies}, {"distance", "5 mm"}};
    } else if (type == "extend_surface") {
        p = {{"body", firstBody}, {"distance", "5 mm"}};
    } else if (type == "trim_surface") {
        p = {{"body", firstBody}, {"tool", ""}, {"keep", "outside"}, {"plane", "XY"}, {"flip", false}};
    } else if (type == "mesh_to_brep") {
        p = {{"bodies", bodies}};
    } else if (type == "construction_plane") {
        // On a picked face, or across a picked edge or sketch curve.
        std::string plane = "XY";
        if (!firstRef.empty()) plane = firstRef;
        const bool across = c.count == 1 && (!c.edges.empty() || !c.curves.empty() || !c.axes.empty());
        p = {{"plane", plane}, {"offset", across ? "0 mm" : "10 mm"}, {"angle", "0 deg"}, {"hinge", "x"}, {"position", "0"}};
    } else if (type == "construction_axis") {
        p = {{"ref", firstRef}, {"ref2", ""}};
    } else if (type == "construction_point") {
        p = {{"ref", firstRef}, {"position", vec3("0", "0", "0")}, {"translate", vec3("0", "0", "0")}};
    } else {
        return;
    }
    startCommand(type, p, {});
}

// ----- Sketch sessions -----

void MainWindow::createSketch() {
    if (sketchActive()) finishSketch();
    // A flat face or a plane picked beforehand is used right away; a sketch
    // region or curve: a new sketch on the same plane as its sketch.
    const SelectionContext c = selectionContext();
    std::string plane;
    Json offset = "0 mm";
    if (!c.planes.empty()) {
        plane = SelectionContext::ref(c.planes.front());
    } else if (!c.faces.empty()) {
        plane = contextPlane(c);
    } else {
        for (const auto* list : {&c.profiles, &c.curves})
            if (plane.empty() && !list->empty())
                if (const core::FeatureRecord* rec = doc_.feature(list->front().bodyId); rec && rec->type == "sketch") {
                    plane = rec->params.value("plane", std::string("XY"));
                    offset = rec->params.value("offset", Json("0 mm"));
                }
    }
    if (!plane.empty()) {
        try {
            features::resolvePlane(plane, model_.current());
            startSketchEditing({}, plane, offset);
            return;
        } catch (const std::exception&) {
            // Not flat: ask for a plane below.
        }
    }
    startCommand("sketch", {{"plane", ""}, {"offset", "0 mm"}}, {});
}

void MainWindow::startSketchEditing(const std::string& featureId, const std::string& plane, const Json& offset) {
    endCommand();
    sketch::Sketch sk;
    kernel::Frame frame;
    QString name;
    try {
        if (!featureId.empty()) {
            const core::FeatureRecord* rec = doc_.feature(featureId);
            if (!rec) return;
            sk = sketch::Sketch::fromJson(rec->params.value("sketch", Json::object()));
            const features::SketchObject* so = model_.sketch(featureId);
            if (so) {
                frame = so->frame;
            } else {
                // Rolled back or failed: resolve the plane against the state before it.
                const features::ModelState* before = model_.stateBefore(featureId);
                frame = features::resolvePlane(rec->params.value("plane", "XY"), before ? *before : model_.current());
                if (rec->params.value("aligned", false)) frame = kernel::alignedFrame(frame);
            }
            name = qs(rec->name);
        } else {
            frame = features::resolvePlane(plane, model_.current());
            frame = kernel::alignedFrame(frame);
            const std::string off = offset.is_string() ? offset.get<std::string>() : offset.dump();
            if (auto v = evalLength(off)) {
                frame.origin.x += frame.normal.x * *v;
                frame.origin.y += frame.normal.y * *v;
                frame.origin.z += frame.normal.z * *v;
            }
            name = qs(doc_.uniqueFeatureName("Sketch"));
        }
    } catch (const std::exception& e) {
        if (interactive_) QMessageBox::warning(this, tr("Sketch"), qs(e.what()));
        return;
    }
    sketchSession_.active = true;
    sketchSession_.featureId = featureId;
    if (featureId.empty()) {
        sketchSession_.plane = plane;
        sketchSession_.offset = offset;
    } else {
        const core::FeatureRecord* rec = doc_.feature(featureId);
        sketchSession_.plane = rec->params.value("plane", "XY");
        sketchSession_.offset = rec->params.value("offset", Json("0 mm"));
        sketchSession_.aligned = rec->params.value("aligned", false);
    }
    sketchSession_.label = featureId.empty() ? tr("Create %1").arg(name) : tr("Edit %1").arg(name);

    viewport_->clearSelection();
    viewport_->setSelectionFilter(SelectionFilter::None);
    sketchEditor_->setEvaluator([this](const QString& text, bool angle) -> std::optional<double> {
        try {
            return core::evaluateExpression(text.toStdString(), angle ? core::ValueKind::Angle : core::ValueKind::Length,
                                            core::makeResolver(doc_.parameters().evaluate()));
        } catch (const std::exception&) {
            return std::nullopt;
        }
    });
    sketchEditor_->begin(frame, sk);
    dockStack_->setCurrentIndex(1);
    panelDock_->setWindowTitle(tr("Sketch"));
    DockLayout::open(panelDock_);
    sketchPanel_->start(name);
    updateActions();  // undo and redo now work on the sketch
    refreshSceneExtras();
    viewport_->lookAlong(frame, interactive_);
    statusBar()->showMessage(tr("Sketching on a plane: draw with the tools on the toolbar, then press Finish Sketch"), 8000);
}

void MainWindow::finishSketch() {
    if (!sketchActive()) return;
    sketchEditor_->finishCurrent();
    Json sk = sketchEditor_->sketch().toJson();
    const SketchSession session = sketchSession_;
    sketchEditor_->end();
    sketchSession_ = {};
    showIdlePanel();
    viewport_->setSelectionFilter(SelectionFilter::Auto);
    Json params = {{"plane", session.plane}, {"offset", session.offset}, {"sketch", sk}};
    if (session.aligned) params["aligned"] = true;
    runCommand(session.label, [&] {
        if (session.featureId.empty()) doc_.addFeature("sketch", params);
        else doc_.setFeatureParams(session.featureId, params);
    });
}

void MainWindow::cancelSketch() {
    if (!sketchActive()) return;
    sketchEditor_->end();
    sketchSession_ = {};
    showIdlePanel();
    viewport_->setSelectionFilter(SelectionFilter::Auto);
    refresh();
}

// ----- Body names, section view -----

void MainWindow::renameBody(const std::string& bodyId) {
    const kernel::Body* b = model_.body(bodyId);
    if (!b) return;
    bool ok = interactive_;
    QString n = qs(b->name);
    if (interactive_) n = QInputDialog::getText(this, tr("Rename Body"), tr("Name:"), QLineEdit::Normal, qs(b->name), &ok);
    if (!ok || n.trimmed().isEmpty()) return;
    runCommand(tr("Rename body"), [&] { doc_.setBodyName(bodyId, n.trimmed().toStdString()); });
}

void MainWindow::setSection(int axis) {
    double offset = 0;
    if (axis >= 0) {
        // Through the middle of the visible bodies.
        double lo = 1e300, hi = -1e300;
        for (const auto& b : model_.bodies()) {
            if (hidden_.count(b.id)) continue;
            auto [a, c] = kernel::boundingBox(b);
            const double v0 = axis == 0 ? a.x : axis == 1 ? a.y : a.z;
            const double v1 = axis == 0 ? c.x : axis == 1 ? c.y : c.z;
            lo = std::min(lo, v0);
            hi = std::max(hi, v1);
        }
        if (lo <= hi) offset = (lo + hi) / 2;
    }
    viewport_->setSection(axis, offset, sectionFlip_);
}

void MainWindow::importDocument() {
    auto importers = plugins_.importers();
    if (importers.empty()) {
        QMessageBox::information(this, tr("Import"), tr("No import plugins are installed."));
        return;
    }
    QStringList filters, all;
    for (auto* e : importers) {
        QStringList exts;
        for (const QString& x : QString(e->fileExtensions()).split(';', Qt::SkipEmptyParts)) exts << "*." + x;
        all << exts;
        filters << QString("%1 (%2)").arg(QString::fromUtf8(e->displayName()), exts.join(' '));
    }
    filters.prepend(tr("All supported files (%1)").arg(all.join(' ')));
    const QString path = QFileDialog::getOpenFileName(this, tr("Import"), QString(), filters.join(";;"));
    if (path.isEmpty()) return;
    importFromFile(path);
}

bool MainWindow::importFromFile(const QString& path) {
    sdk::IImporter* importer = plugins_.findImporter(QFileInfo(path).suffix().toStdString());
    if (!importer) {
        QMessageBox::warning(this, tr("Import failed"), tr("No plugin can read *.%1 files.").arg(QFileInfo(path).suffix()));
        return false;
    }
    std::vector<pluginhost::ImportedBody> bodies;
    std::vector<pluginhost::ExportMessage> messages;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = pluginhost::importFile(*importer, path.toStdWString(), "{}", bodies, messages);
    QApplication::restoreOverrideCursor();
    QStringList text;
    for (const auto& m : messages) text << qs(m.text);
    if (!ok || bodies.empty()) {
        if (interactive_) QMessageBox::warning(this, tr("Import failed"), text.join("\n"));
        return false;
    }
    // Each body becomes an "import" feature: it stays in the history, and
    // later features can cut, shell or fillet it like any other body.
    std::vector<std::string> featureIds, names;
    runCommand(tr("Import %1").arg(QFileInfo(path).fileName()), [&] {
        for (const auto& b : bodies) {
            featureIds.push_back(doc_.addFeature("import", {{"name", b.name}, {"brep", b.brep}}, b.name));
            names.push_back(b.name);
        }
    });
    viewport_->fitAll();
    statusBar()->showMessage(tr("Imported %n bodies from %1", nullptr, static_cast<int>(bodies.size())).arg(path), 6000);
    askProvenance(path, featureIds, names);  // main_window_publish.cpp; only when interactive
    return true;
}

}  // namespace modeler::app
