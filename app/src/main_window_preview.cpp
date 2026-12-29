// MainWindow: what a running command shows in the view besides its arrows: how
// the result is drawn (see Viewport::setPreview), the plane that cuts or mirrors,
// the axis something turns about, and what to click next.
// Also the self-test that starts every command and looks at its preview.
// SPDX-License-Identifier: MIT
#include "main_window.h"

#include "command_panel.h"
#include "smoke_kit.h"
#include "viewport.h"
#include "window_shot.h"

#include <AIS_Shape.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <Prs3d_LineAspect.hxx>
#include <TopoDS_Edge.hxx>
#include <gp_Ax1.hxx>
#include <gp_Dir.hxx>
#include <gp_Trsf.hxx>
#include <gp_XYZ.hxx>

#include <QElapsedTimer>
#include <QPainter>
#include <QTextStream>
#include <QToolButton>

#include <cmath>
#include <numbers>
#include <stdexcept>

namespace modeler::app {

using core::Json;

namespace {

gp_XYZ xyz(const kernel::Vec3& v) { return {v.x, v.y, v.z}; }
kernel::Vec3 vec3(const gp_XYZ& v) { return {v.X(), v.Y(), v.Z()}; }

}  // namespace

std::string MainWindow::onlyBody() const {
    std::string id;
    for (const auto& b : model_.bodies()) {
        if (hidden_.count(b.id)) continue;
        if (!id.empty()) return {};
        id = b.id;
    }
    return id;
}

PreviewLook MainWindow::previewLook(const Json& params, const std::string& featureId) const {
    PreviewLook look;
    look.featureId = featureId;
    look.parts = cmd_.type == "split_body" || cmd_.type == "split_face";
    const bool open = params.contains("faces") && params["faces"].is_array() && !params["faces"].empty();
    look.seeThrough = cmd_.type == "shell" && !open;
    const auto flag = [&](const char* key) { return params.contains(key) && params[key].is_boolean() && params[key].get<bool>(); };
    const bool joins = params.contains("operation") && params["operation"] == "join";
    look.merges = joins || flag("join") || cmd_.type == "stitch" || cmd_.type == "mesh_to_brep" || cmd_.type == "thicken";
    const std::string body = params.value("body", std::string());
    if (open)
        for (const auto& f : params["faces"])
            if (f.is_string()) {
                const std::string r = f.get<std::string>();
                look.faces.insert(r.find('|') == std::string::npos ? body + "|" + r : r);
            }
    return look;
}

// True when the plane of Split leaves the body on one side.
bool MainWindow::planeMissesTarget(const Json& params) const {
    const kernel::Body* body = model_.body(params.value("target", std::string()));
    if (!body || !params.contains("origin") || !params.contains("normal")) return false;
    double o[3], n[3];
    for (std::size_t i = 0; i < 3; ++i) {
        auto text = [&](const char* k) { return params[k][i].is_string() ? params[k][i].get<std::string>() : params[k][i].dump(); };
        const auto a = evalLength(text("origin"));
        const auto b = evalNumber(text("normal"));
        if (!a || !b) return false;
        o[i] = *a, n[i] = *b;
    }
    const gp_XYZ origin(o[0], o[1], o[2]), normal(n[0], n[1], n[2]);
    if (normal.Modulus() < 1e-9) return false;
    const auto [lo, hi] = kernel::boundingBox(*body);
    double least = 1e300, most = -1e300;
    for (int i = 0; i < 8; ++i) {
        const gp_XYZ p(i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z);
        const double d = (p - origin).Dot(normal);
        least = std::min(least, d), most = std::max(most, d);
    }
    const double tol = 1e-3 * (most - least);
    return least > -tol || most < tol;
}

void MainWindow::centreCutOnTarget() {
    Json params;
    QString err;
    if (cmd_.type != "split_body" || !panel_->currentParams(params, err)) return;
    const std::string target = params.value("target", std::string());
    if (target == cmd_.cutTarget) return;
    cmd_.cutTarget = target;
    // A body picked after the command started, away from the plane: the plane
    // comes to the middle of the body.
    if (!cmd_.featureId.empty() || !planeMissesTarget(params)) return;
    const gp_XYZ middle = xyz(kernel::massProperties(*model_.body(target)).centroid);
    for (int i = 0; i < 3; ++i)
        panel_->setVectorText("origin", i, QString::number(std::round(middle.Coord(i + 1) * 1e4) / 1e4, 'g', 8) + " mm");
}

void MainWindow::showCommandGuides(const Json& params) {
    const std::string& type = cmd_.type;
    const features::ModelState& state = model_.current();
    auto text = [&](const char* key) { return params.contains(key) && params[key].is_string() ? params[key].get<std::string>() : std::string(); };
    auto vec = [&](const char* key, bool unitless) -> std::optional<gp_XYZ> {
        if (!params.contains(key) || !params[key].is_array() || params[key].size() != 3) return std::nullopt;
        double c[3];
        for (std::size_t i = 0; i < 3; ++i) {
            const Json& e = params[key][i];
            const std::string s = e.is_string() ? e.get<std::string>() : e.dump();
            const auto v = unitless ? evalNumber(s) : evalLength(s);
            if (!v) return std::nullopt;
            c[i] = *v;
        }
        return gp_XYZ(c[0], c[1], c[2]);
    };
    // The bodies the command works on, or all of them while none is picked.
    std::vector<std::string> ids;
    for (const char* key : {"target", "body"})
        if (const std::string id = text(key); !id.empty()) ids.push_back(id);
    if (params.contains("bodies") && params["bodies"].is_array())
        for (const auto& b : params["bodies"])
            if (b.is_string()) ids.push_back(b.get<std::string>());
    auto box = bodiesCentre(ids);
    if (!box) {
        ids.clear();
        for (const auto& b : model_.bodies())
            if (!hidden_.count(b.id)) ids.push_back(b.id);
        box = bodiesCentre(ids);
    }
    const gp_XYZ centre = box ? box->first : gp_XYZ(0, 0, 0);
    const double reach = box ? std::max(box->second, 5.0) : 30.0;

    std::optional<kernel::Frame> plane;
    std::optional<std::pair<gp_XYZ, gp_XYZ>> axis;
    try {
        if (type == "split_body" && text("tool").empty()) {
            const auto o = vec("origin", false), n = vec("normal", true);
            if (o && n && n->Modulus() > 1e-9) {
                const gp_XYZ z = n->Normalized();
                gp_XYZ x = gp_XYZ(1, 0, 0) - z * z.X();
                if (x.Modulus() < 1e-3) x = gp_XYZ(0, 1, 0) - z * z.Y();
                x.Normalize();
                plane = kernel::Frame{};
                plane->origin = vec3(*o), plane->normal = vec3(z), plane->xDir = vec3(x), plane->yDir = vec3(z.Crossed(x));
            }
        } else if (type == "split_face" || type == "mirror" || (type == "trim_surface" && text("tool").empty())) {
            plane = features::resolvePlane(text("plane"), state);
            if (type == "split_face")
                if (const auto off = panel_->lengthValue("offset")) plane->origin = vec3(xyz(plane->origin) + xyz(plane->normal) * *off);
        } else if (type == "revolve" || type == "surface_revolve" || type == "pattern_circ") {
            const auto [o, d] = features::resolveAxis(text("axis"), state);
            axis = std::pair{xyz(o), xyz(d).Normalized()};
        }
    } catch (const std::exception&) {
        // Not picked yet, or no longer there: nothing to show.
    }
    if (type != "construction_plane") {
        if (plane) {
            // Around the body, not around the world origin.
            const gp_XYZ n = xyz(plane->normal);
            plane->origin = vec3(centre - n * (centre - xyz(plane->origin)).Dot(n));
        }
        showPlanePreview(plane, 2.5 * reach);
    }
    std::vector<occ::handle<AIS_InteractiveObject>> objs;
    if (axis) {
        const auto& [o, d] = *axis;
        const gp_XYZ mid = o + d * (centre - o).Dot(d);
        const double half = 1.6 * reach;
        const Quantity_Color c(0.95, 0.55, 0.10, Quantity_TOC_sRGB);
        occ::handle<AIS_Shape> a =
            new AIS_Shape(TopoDS_Shape(BRepBuilderAPI_MakeEdge(gp_Pnt(mid - d * half), gp_Pnt(mid + d * half)).Edge()));
        a->SetColor(c);
        a->Attributes()->SetWireAspect(new Prs3d_LineAspect(c, Aspect_TOL_DOTDASH, 2.5));
        a->SetZLayer(Graphic3d_ZLayerId_Topmost);
        objs.push_back(a);
    }
    viewport_->setOverlay("cmd-axis", objs);
}

// Every command from its button with a selection, and what the view shows of it.
void MainWindow::smokePreviews(SmokeKit& kit) {
    const QString dir = qEnvironmentVariable("MODELER_SMOKE_SHOTS");
    std::vector<std::pair<QString, QImage>> pictures;
    QTextStream& out = *kit.out;
    auto fail = [](const std::string& m) { throw std::runtime_error(m); };
    auto fresh = [&] {
        endCommand();
        modified_ = false;
        newDocument();
    };
    auto add = [&](const char* type, const Json& p) {
        std::string id;
        runCommand(type, [&] { id = doc_.addFeature(type, p); });
        if (model_.status(id).health == features::FeatureHealth::Error) fail(std::string(type) + ": " + model_.status(id).message);
        return id;
    };
    auto vecj = [](const char* x, const char* y, const char* z) { return Json::array({x, y, z}); };
    auto box = [&](const char* x = "0", const char* w = "40") {
        add("box", {{"width", w}, {"depth", "30"}, {"height", "20"}, {"corner", vecj(x, "0", "0")}});
        return model_.bodies().back().id;
    };
    auto look = [&] {
        viewport_->setStandardView(V3d_XposYnegZpos);
        viewport_->fitAll();
        kit.pump();
    };
    auto item = [&](const std::string& body, const kernel::Vec3& direction) {
        const kernel::Body* b = model_.body(body);
        for (const auto& n : b->faceNames)
            if (const auto f = kernel::planeOfFace(*b, n); f && xyz(f->normal).Dot(xyz(direction)) > 0.99)
                return PickedItem{body, n, kernel::findByName(*b, n)};
        return PickedItem{};
    };
    auto picture = [&](const QString& name) {
        kit.pump();
        if (dir.isEmpty()) return;
        const QImage all = grabWindowImage(this);
        if (all.isNull()) return;
        const double r = double(all.width()) / frameGeometry().width();
        const QPoint at = viewport_->mapToGlobal(QPoint(0, 0)) - frameGeometry().topLeft();
        pictures.emplace_back(name, all.copy(int(at.x() * r), int(at.y() * r), int(viewport_->width() * r), int(viewport_->height() * r)));
    };
    // Sets values of the running command, waits for the preview, checks it.
    auto check = [&](const QString& name, bool newFaces, bool gone) {
        updatePreview();
        picture(name);
        const std::string n = name.toStdString();
        if (!commandActive()) fail(n + ": the command did not start");
        if (panel_->statusText().contains(QString::fromUtf8("⚠"))) fail(n + ": " + panel_->statusText().toStdString());
        if (const QString m = panel_->missingPick(); !m.isEmpty()) fail(n + ": still asks for " + m.toStdString());
        if (!viewport_->hasPreview()) fail(n + ": no preview");
        if (newFaces && viewport_->previewNewFaces() == 0) fail(n + ": the new faces are not marked");
        if (gone != viewport_->previewShowsRemoved()) fail(n + (gone ? ": the removed material is not shown" : ": red without removed material"));
        if (!viewport_->prompt().isEmpty()) fail(n + ": the view still says " + viewport_->prompt().toStdString());
        endCommand();
        if (viewport_->hasPreview() || viewport_->overlaySize("cmd-plane") || viewport_->overlaySize("cmd-axis")) fail(n + ": something stayed in the view");
    };

    kit.step("a ball picked with a click, then Split: the plane and both halves show, also after dragging the arrow", [&] {
        fresh();
        add("sphere", {{"radius", "20"}});
        look();
        const std::string ball = model_.bodies().front().id;
        kit.click(kit.center(), Qt::NoModifier);
        if (viewport_->selection().empty()) fail("the click did not pick the ball");
        actions_["split"]->trigger();
        kit.pump();
        Json p;
        QString err;
        auto target = [&] { panel_->currentParams(p, err); return p.value("target", std::string()); };
        if (target() != ball) fail("the picked ball is not the body to split");
        if (viewport_->previewBodies() != 2) fail("no two halves before the drag: " + panel_->statusText().toStdString());
        picture("split_body: picked ball");
        QPointF grab, pull;
        if (!viewport_->handleScreenAxis("origin.along", grab, pull)) fail("no arrow for the plane");
        kit.drag(Qt::LeftButton, grab, grab + pull * 60.0, Qt::NoModifier);
        updatePreview();
        picture("split_body: after the drag");
        out << "     ball after the drag: " << (target() == ball ? "kept" : "lost") << "\n";
        if (target() != ball) fail("dragging the arrow lost the ball");
        if (viewport_->previewBodies() != 2) fail("no two halves after the drag: " + panel_->statusText().toStdString());
        if (!viewport_->overlaySize("cmd-plane")) fail("the cutting plane is not shown");
        kit.shot("preview-split-window");
        // One click turns the plane upright, another flips its direction.
        auto* along = panel_->findChild<QToolButton*>("along-normal-X");
        if (!along) fail("no X button beside the direction");
        along->click();
        panel_->setVectorText("origin", 2, "0 mm");
        updatePreview();
        picture("split_body: plane across X");
        if (viewport_->previewBodies() != 2 || p["normal"] == Json::array({"1", "0", "0"})) fail("X did not turn the plane");
        target();
        if (p["normal"] != Json::array({"1", "0", "0"})) fail("the normal is not along X");
        along->click();
        target();
        if (p["normal"] != Json::array({"-1", "0", "0"})) fail("the second click did not flip the plane");
        updatePreview();
        // A click on the ball itself, or beside it, keeps the only body there is.
        kit.click(kit.center() + QPointF(20, 20), Qt::NoModifier);
        if (target() != ball) fail("a click on the ball lost it");
        kit.click(QPointF(30, viewport_->height() - 30.0), Qt::NoModifier);
        updatePreview();
        if (target() != ball) fail("a click beside the ball lost it");
        acceptCommand();
        if (commandActive()) fail("OK did not finish: " + panel_->statusText().toStdString());
        if (model_.bodies().size() != 2) fail("the ball was not split");
    });

    kit.step("Split without a selection: the only body is taken; with two bodies the view says what to click", [&] {
        fresh();
        add("sphere", {{"radius", "10"}, {"center", vecj("50", "0", "30")}});
        look();
        viewport_->clearSelection();
        createSplit();
        check("split_body: only body", true, false);
        add("box", {{"width", "20"}, {"depth", "20"}, {"height", "20"}});
        look();
        viewport_->clearSelection();
        createSplit();
        kit.pump();
        if (viewport_->prompt().isEmpty()) fail("nothing in the view says to pick a body");
        if (!viewport_->overlaySize("cmd-plane")) fail("the plane does not show while a body is picked");
        picture("split_body: waiting for a body");
        // The ball is picked: the plane moves into it.
        viewport_->setSelection({{model_.bodies().front().id, {}, {}}});
        updatePreview();
        kit.pump();
        if (viewport_->previewBodies() != 2) fail("the plane did not move into the picked ball: " + panel_->statusText().toStdString());
        endCommand();
        // A plane that misses says so in the view.
        viewport_->setSelection({{model_.bodies().back().id, {}, {}}});
        createSplit();
        panel_->setVectorText("origin", 2, "90 mm");
        updatePreview();
        picture("split_body: plane misses");
        if (viewport_->prompt().isEmpty()) fail("the view does not say that the plane misses the body");
        endCommand();
        if (!viewport_->prompt().isEmpty()) fail("the message stayed after the command");
    });

    kit.step("every command shows its result: new faces, removed material, planes and axes", [&] {
        using V = kernel::Vec3;
        const V up{0, 0, 1}, front{0, -1, 0};
        for (const char* t : {"box", "cylinder", "sphere"}) {
            fresh();
            createPrimitive(t);
            look();
            check(t, true, false);
        }
        for (const char* t : {"cone", "torus"}) {
            fresh();
            createFeature(t);
            look();
            check(t, true, false);
        }
        auto withBox = [&](const std::function<void(const std::string&)>& run) {
            fresh();
            const std::string b = box();
            look();
            run(b);
        };
        withBox([&](const std::string& b) {
            viewport_->setSelection({item(b, up)});
            createEdgeFeature("fillet");
            panel_->setLengthValue("radius", 5);
            check("fillet", true, true);
        });
        withBox([&](const std::string& b) {
            viewport_->setSelection({item(b, up)});
            createEdgeFeature("chamfer");
            panel_->setLengthValue("distance", 5);
            check("chamfer", true, true);
        });
        withBox([&](const std::string& b) {
            viewport_->setSelection({item(b, up)});
            createFeature("shell");
            check("shell", true, true);
            viewport_->clearSelection();
            createFeature("shell");
            check("shell: closed", true, true);
            viewport_->setSelection({item(b, front)});
            createFeature("draft");
            panel_->setFieldText("angle", "15 deg", false);
            check("draft", true, true);
            viewport_->setSelection({item(b, up)});
            createFeature("hole");
            panel_->setLengthValue("diameter", 12);
            check("hole", true, true);
            viewport_->setSelection({item(b, up)});
            createFeature("extrude");
            check("extrude: join", true, false);
            startCommand("extrude", {{"profiles", Json::array({b + "|" + item(b, up).name})}, {"extent", "one"}, {"distance", "-8 mm"},
                                     {"distance2", "10 mm"}, {"taper", "20 deg"}, {"toObject", ""}, {"operation", "cut"}, {"targets", Json::array()}}, {});
            check("extrude: cut", true, true);
            viewport_->setSelection({item(b, front)});
            createFeature("split_face");
            panel_->setLengthValue("offset", 10);
            check("split_face", true, false);
            viewport_->clearSelection();
            createFeature("move");
            panel_->setVectorText("translate", 0, "30 mm");
            look();
            check("move", true, false);
            createFeature("mirror");
            look();
            check("mirror", true, false);
            createFeature("pattern_rect");
            panel_->setLengthValue("spacing", 50);
            look();
            check("pattern_rect", true, false);
        });
        fresh();
        add("cylinder", {{"radius", "6"}, {"height", "20"}, {"center", vecj("30", "0", "0")}});
        look();
        createFeature("pattern_circ");
        if (!viewport_->overlaySize("cmd-axis")) fail("the pattern axis is not shown");
        look();
        check("pattern_circ", true, false);
        for (const char* op : {"join", "cut", "intersect"}) {
            fresh();
            const std::string a = box(), c = box("25", "30");
            add("move", {{"bodies", Json::array({c})}, {"translate", vecj("0", "10 mm", "8 mm")}});
            look();
            viewport_->setSelectionFilter(SelectionFilter::Body);
            viewport_->setSelection({{a, {}, {}}, {c, {}, {}}});
            createCombine(op);
            check(QString("combine: ") + op, true, QString(op) != "join");
        }
        // Sketch commands: a rectangle beside the Z axis.
        fresh();
        const Json rect = {{"points", Json::array({{{"id", "p1"}, {"x", 10}, {"y", 0}}, {{"id", "p2"}, {"x", 25}, {"y", 0}},
                                                   {{"id", "p3"}, {"x", 25}, {"y", 12}}, {{"id", "p4"}, {"x", 10}, {"y", 12}}})},
                           {"curves", Json::array({{{"id", "c1"}, {"type", "line"}, {"a", "p1"}, {"b", "p2"}},
                                                   {{"id", "c2"}, {"type", "line"}, {"a", "p2"}, {"b", "p3"}},
                                                   {{"id", "c3"}, {"type", "line"}, {"a", "p3"}, {"b", "p4"}},
                                                   {{"id", "c4"}, {"type", "line"}, {"a", "p4"}, {"b", "p1"}}})},
                           {"constraints", Json::array()}};
        const std::string s = add("sketch", {{"plane", "XZ"}, {"offset", "0 mm"}, {"sketch", rect}});
        look();
        createFeature("extrude");
        look();
        check("extrude: new", true, false);
        createFeature("revolve");
        panel_->setFieldText("angle", "270 deg", false);
        for (int i = 0; i < 2; ++i) kit.pump();
        startCommand("revolve", {{"profiles", Json::array({s + "|" + model_.sketch(s)->shapes.profiles.front().key})}, {"axis", "Z"},
                                 {"angle", "270 deg"}, {"operation", "new"}, {"targets", Json::array()}}, {});
        if (!viewport_->overlaySize("cmd-axis")) fail("the axis of the revolve is not shown");
        look();
        check("revolve", true, false);
        startCommand("surface_extrude", {{"curves", Json::array({s + "|c1", s + "|c2"})}, {"distance", "15 mm"}}, {});
        look();
        check("surface_extrude", true, false);
        // Sheets.
        add("surface_extrude", {{"curves", Json::array({s + "|c1", s + "|c2"})}, {"distance", "15 mm"}});
        createFeature("thicken");
        look();
        check("thicken", true, false);
        createFeature("offset_surface");
        look();
        check("offset_surface", true, false);
        const auto sheetBox = bodiesCentre({model_.bodies().front().id});
        startCommand("trim_surface", {{"body", model_.bodies().front().id}, {"tool", ""}, {"keep", "outside"},
                                      {"plane", add("construction_plane", {{"plane", "XZ"}, {"offset", QString::number(-sheetBox->first.Y()).toStdString() + " mm"}, {"angle", "0 deg"}})},
                                      {"flip", false}}, {});
        look();
        check("trim_surface", false, true);
    });

    // ----- Moving with the mouse -----
    auto shiftOf = [&] {
        gp_XYZ v;
        Json p;
        QString err;
        if (!panel_->currentParams(p, err)) fail(err.toStdString());
        for (int i = 0; i < 3; ++i) v.SetCoord(i + 1, evalLength(p["translate"][static_cast<std::size_t>(i)].get<std::string>()).value_or(1e9));
        return v;
    };
    auto say = [&](const char* what, const gp_XYZ& v) {
        out << "     " << what << ": " << v.X() << " " << v.Y() << " " << v.Z() << "\n";
        if (v.Modulus() > 500) fail(std::string(what) + ": the body flew away");
    };
    auto startMove = [&](const std::string& body) {
        viewport_->setSelection({{body, {}, {}}});
        actions_["move"]->trigger();
        kit.pump();
    };
    auto onScreen = [&](const gp_XYZ& p) { return viewport_->worldToScreen(gp_Pnt(p)); };

    kit.step("a body pulled by itself slides over the table, stays under the mouse, and goes up in a side view", [&] {
        fresh();
        const std::string b = box();
        look();
        startMove(b);
        picture("move: arrows, squares, arcs");
        kit.shot("move-gizmo");
        // On the top face, away from the arrows.
        const gp_XYZ from(4, 4, 20), to(34, -16, 20);
        kit.drag(Qt::LeftButton, onScreen(from), onScreen(to), Qt::NoModifier);
        const gp_XYZ v = shiftOf();
        say("pulled over the table", v);
        if (std::abs(v.Z()) > 1e-9) fail("the body left the table");
        if ((v - (to - from)).Modulus() > 2.5) fail("the grabbed point did not stay under the mouse");
        if (viewport_->overlaySize("cmd-plane")) fail("the plane stayed after the drag");
        updatePreview();
        picture("move: after the drag");
        // Shift: only along the axis the mouse goes along most.
        const gp_XYZ at = from + v;
        kit.drag(Qt::LeftButton, onScreen(at), onScreen(at + gp_XYZ(3, 25, 0)), Qt::ShiftModifier);
        const gp_XYZ w = shiftOf();
        say("with Shift", w);
        if (std::abs(w.X() - v.X()) > 1e-6 || std::abs(w.Y() - v.Y() - 25) > 2.5) fail("Shift did not keep the body on one axis");
        endCommand();

        viewport_->setStandardView(V3d_Yneg);
        viewport_->fitAll();
        startMove(b);
        picture("move: from the front");
        kit.drag(Qt::LeftButton, onScreen(gp_XYZ(6, 0, 4)), onScreen(gp_XYZ(16, 0, 14)), Qt::NoModifier);
        const gp_XYZ s = shiftOf();
        say("from the front", s);
        if (std::abs(s.Y()) > 1e-9 || std::abs(s.X() - 10) > 2 || std::abs(s.Z() - 10) > 2) fail("the side view does not move up and across");
        QPointF g, d;
        if (viewport_->handleShown("translate.y")) fail("the arrow that points at the viewer shows");
        if (!viewport_->handleShown("translate.x") || !viewport_->handleShown("turn.y") || viewport_->handleShown("turn.z"))
            fail("the wrong handles show from the front");
        endCommand();
    });

    kit.step("squares move in their plane, arcs turn, one turn on top of another", [&] {
        fresh();
        const std::string b = box();
        look();
        startMove(b);
        QPointF g, d;
        if (!viewport_->handleScreenAxis("translate.xz", g, d)) fail("no square");
        kit.drag(Qt::LeftButton, g, g + QPointF(40, -40), Qt::NoModifier);
        const gp_XYZ v = shiftOf();
        say("square XZ", v);
        if (std::abs(v.Y()) > 1e-9 || std::abs(v.X()) < 1 || std::abs(v.Z()) < 1) fail("the square did not move in XZ");
        for (int i = 0; i < 3; ++i) panel_->setVectorText("translate", i, "0 mm");
        updatePreview();
        Json p;
        QString err;
        auto angleNow = [&] { panel_->currentParams(p, err); return evalAngleDeg(p["angle"].get<std::string>()).value_or(1e9); };
        if (!viewport_->handleScreenAxis("turn.z", g, d)) fail("no arc");
        kit.drag(Qt::LeftButton, g, g + d * 45.0, Qt::ShiftModifier);
        const double a = angleNow();
        out << "     arc Z: " << a << " deg\n";
        if (std::abs(a) < 14 || std::abs(std::remainder(a, 15.0)) > 1e-6) fail("Shift does not turn in steps of 15 degrees");
        if (p["axis"] != Json::array({"0", "0", "1"})) fail("the arc Z turned about " + p["axis"].dump());
        picture("move: turned about Z");
        // The same as turning about Z, then about X, computed apart.
        const gp_XYZ corner(0, 0, 0), middle(20, 15, 10);
        if (!viewport_->handleScreenAxis("turn.x", g, d)) fail("no arc X");
        kit.drag(Qt::LeftButton, g, g + d * 45.0, Qt::ShiftModifier);
        const double ax = move_.turnNow;
        angleNow();
        gp_Trsf z, x;
        z.SetRotation(gp_Ax1(gp_Pnt(middle), gp_Dir(0, 0, 1)), a * std::numbers::pi / 180);
        x.SetRotation(gp_Ax1(gp_Pnt(middle), gp_Dir(1, 0, 0)), ax * std::numbers::pi / 180);
        gp_XYZ expected = corner, got = corner;
        (x * z).Transforms(expected);
        moveTransform(p)->Transforms(got);
        out << "     then arc X: " << ax << " deg, off by " << (got - expected).Modulus() << " mm\n";
        if (std::abs(ax) < 14) fail("the arc X did not turn");
        if ((got - expected).Modulus() > 1e-4) fail("the second turn is not on top of the first");
        picture("move: then about X");
        kit.shot("move-turned");
        acceptCommand();
        if (commandActive()) fail("OK did not finish: " + panel_->statusText().toStdString());
        // Editing it: the arrows stand on the body, not somewhere else.
        const auto c = bodiesCentre({b});
        editFeature(doc_.features().back().id);
        kit.pump();
        if (!viewport_->handleScreenAxis("translate.xy", g, d)) fail("no square while editing");
        const QPointF mid = onScreen(c->first);
        if (std::hypot(g.x() - mid.x(), g.y() - mid.y()) > 60) fail("editing a move: the handles are not on the body");
        endCommand();
    });

    kit.step("an arrow that points at the viewer does not throw anything away", [&] {
        fresh();
        add("box", {{"width", "40"}, {"depth", "30"}, {"height", "20"}});
        viewport_->setStandardView(V3d_Zpos);
        viewport_->fitAll();
        editFeature(doc_.features().front().id);
        kit.pump();
        const QPointF at = onScreen(gp_XYZ(20, 15, 20));
        kit.drag(Qt::LeftButton, at, at + QPointF(3, -30), Qt::NoModifier);
        const double h = panel_->lengthValue("height").value_or(0);
        out << "     height pulled from above: " << h << " mm\n";
        if (h <= 20 || h > 120) fail("the height went to " + std::to_string(h));
        endCommand();
    });

    kit.step("sketches go along with their body, on OK and back with undo", [&] {
        fresh();
        const Json rect = {{"points", Json::array({{{"id", "p1"}, {"x", 0}, {"y", 0}}, {{"id", "p2"}, {"x", 30}, {"y", 0}},
                                                   {{"id", "p3"}, {"x", 30}, {"y", 20}}, {{"id", "p4"}, {"x", 0}, {"y", 20}}})},
                           {"curves", Json::array({{{"id", "c1"}, {"type", "line"}, {"a", "p1"}, {"b", "p2"}}, {{"id", "c2"}, {"type", "line"}, {"a", "p2"}, {"b", "p3"}},
                                                   {{"id", "c3"}, {"type", "line"}, {"a", "p3"}, {"b", "p4"}}, {{"id", "c4"}, {"type", "line"}, {"a", "p4"}, {"b", "p1"}}})},
                           {"constraints", Json::array()}};
        const std::string s = add("sketch", {{"plane", "XY"}, {"offset", "0 mm"}, {"sketch", rect}});
        const std::string other = add("sketch", {{"plane", "XY"}, {"offset", "0 mm"}, {"sketch", rect}});
        const std::string f = add("extrude", {{"profiles", Json::array({s + "|" + model_.sketch(s)->shapes.profiles.front().key})}, {"extent", "one"},
                                              {"distance", "10 mm"}, {"operation", "new"}, {"targets", Json::array()}});
        const std::string body = model_.bodies().front().id;
        const std::string onTop = add("sketch", {{"plane", body + "|" + f + ":end"}, {"offset", "0 mm"}, {"aligned", true}, {"sketch", rect}});
        look();
        startMove(body);
        kit.drag(Qt::LeftButton, onScreen(gp_XYZ(3, 3, 10)), onScreen(gp_XYZ(33, 13, 10)), Qt::NoModifier);
        const gp_XYZ v = shiftOf();
        say("with sketches", v);
        picture("move: sketches go along");
        const kernel::Vec3 topBefore = model_.sketch(onTop)->frame.origin;
        acceptCommand();
        kit.pump();
        const auto o = xyz(model_.sketch(s)->frame.origin), t = xyz(model_.sketch(onTop)->frame.origin), stay = xyz(model_.sketch(other)->frame.origin);
        if ((o - v).Modulus() > 1e-6) fail("the sketch of the body stayed behind");
        if ((t - xyz(topBefore) - v).Modulus() > 1e-6) fail("the sketch on the face stayed behind");
        if (stay.Modulus() > 1e-9) fail("a sketch of nothing moved too");
        // The moved sketch still makes bodies, where it is now.
        const std::string again = add("extrude", {{"profiles", Json::array({s + "|" + model_.sketch(s)->shapes.profiles.front().key})}, {"extent", "one"},
                                                  {"distance", "-5 mm"}, {"operation", "new"}, {"targets", Json::array()}});
        const auto box2 = bodiesCentre({model_.bodies().back().id});
        if (std::abs(box2->first.X() - 15 - v.X()) > 1e-3) fail("a body from the moved sketch is at the old place");
        undoAct_->trigger();
        undoAct_->trigger();
        kit.pump();
        if (xyz(model_.sketch(s)->frame.origin).Modulus() > 1e-9) fail("undo left the sketch moved");
    });

    kit.step("a heavy model follows the mouse", [&] {
        fresh();
        const std::string b = box("0", "60");
        add("box", {{"width", "2"}, {"depth", "2"}, {"height", "30"}, {"corner", vecj("2", "2", "-5")}});
        const std::string row = add("pattern_rect", {{"bodies", Json::array({model_.bodies().back().id})}, {"count", "14"}, {"spacing", "4"}, {"direction", vecj("1", "0", "0")},
                                                     {"count2", "6"}, {"spacing2", "4"}, {"direction2", vecj("0", "1", "0")}, {"join", false}});
        Json tools = Json::array();
        for (const auto& k : model_.bodies())
            if (k.id != b) tools.push_back(k.id);
        add("combine", {{"target", b}, {"tools", tools}, {"operation", "cut"}, {"keepTools", false}});
        look();
        startMove(b);
        updatePreview();
        const auto n = kernel::topology(*model_.body(b)).faces;
        QElapsedTimer clock;
        applyHandleValue("translate.x", 1);
        updatePreview();
        kit.pump();
        clock.start();
        const int steps = 40;
        for (int i = 0; i < steps; ++i) {
            applyHandleValue("translate.x", 2 + i);
            dragMove();
            viewport_->repaint();
        }
        const double each = double(clock.elapsed()) / steps;
        clock.restart();
        updatePreview();
        const auto whole = clock.elapsed();
        clock.restart();
        acceptCommand();
        out << "     " << n << " faces: " << each << " ms a step, " << whole << " ms for the full preview, " << clock.elapsed() << " ms for OK\n";
        if (each > 100) fail("a step of the mouse takes too long");
    });

    kit.step("previews on one sheet", [&] {
        fresh();
        if (dir.isEmpty() || pictures.empty()) return;
        const int w = 380, h = 300, columns = 5;
        const int rows = (int(pictures.size()) + columns - 1) / columns;
        QImage sheet(w * columns, (h + 22) * rows, QImage::Format_RGB32);
        sheet.fill(Qt::white);
        QPainter g(&sheet);
        g.setRenderHint(QPainter::SmoothPixmapTransform);
        for (std::size_t i = 0; i < pictures.size(); ++i) {
            const QRect cell(int(i) % columns * w, int(i) / columns * (h + 22), w, h);
            const QImage p = pictures[i].second.scaled(w - 4, h - 2, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            g.drawImage(cell.topLeft(), p);
            g.setPen(Qt::black);
            g.drawText(cell.x() + 4, cell.bottom() + 16, pictures[i].first);
        }
        g.end();
        sheet.save(dir + "/previews.png");
    });
}

}  // namespace modeler::app
