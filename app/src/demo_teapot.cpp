// `modeler --demo-teapot <dir>`: builds a teapot with a separate lid using only
// the commands a user has (primitives, combine, split, fillet), going through
// the same command panel, viewport handles and picking, and records the
// session to <dir>/teapot.mp4 with key frames, the design (.mdl) and STL files.
// SPDX-License-Identifier: MIT
#include "video_writer.h"
#include "command_panel.h"
#include "main_window.h"
#include "demo_text.h"
#include "viewport.h"
#include "window_shot.h"

#include "modeler/io/mdl.h"
#include "modeler/pluginhost/plugin_manager.h"

#include <QApplication>
#include <QDir>
#include <QMouseEvent>
#include <QTextStream>
#include <QThread>

#include <BRepAdaptor_Curve.hxx>
#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <TopoDS.hxx>

#include <cmath>
#include <functional>

namespace modeler::app {

int MainWindow::runTeapotDemo(const QString& outDir) {
    interactive_ = false;
    QTextStream out(stdout);
    QDir().mkpath(outDir);
    setGeometry(40, 40, 1440, 900);
    show();
    for (int i = 0; i < 10; ++i) QCoreApplication::processEvents();

    constexpr int fps = 20;
    VideoWriter avi;
    int failures = 0;
    int shotNo = 0;

    auto pump = [&] {
        for (int i = 0; i < 2; ++i) {
            QCoreApplication::processEvents();
            viewport_->repaint();
        }
    };
    auto frame = [&] {
        pump();
        const QImage img = grabWindowImage(this);
        if (img.isNull()) return;
        if (!avi.isOpen()) avi.open(outDir + "/teapot.mp4", img.width(), img.height(), fps);
        avi.addFrame(img);
    };
    auto hold = [&](double seconds) {
        frame();
        avi.repeatLastFrame(std::max(0, static_cast<int>(seconds * fps) - 1));
    };
    auto keyShot = [&](const QString& name) {
        pump();
        grabWindowImage(this).save(QString("%1/%2-%3.png").arg(outDir).arg(++shotNo, 2, 10, QChar('0')).arg(name));
    };
    auto caption = [&](const QString& text, double seconds = 1.6) {
        viewport_->setCaption(text);
        out << "== " << text << "\n";
        out.flush();
        hold(seconds);
    };
    auto waitAnimation = [&] {
        for (int i = 0; i < 100 && viewport_->isAnimating(); ++i) {
            frame();
            QThread::msleep(15);
        }
        frame();
    };
    auto view = [&](V3d_TypeOfOrientation o) {
        viewport_->setStandardView(o, true);
        waitAnimation();
    };
    auto mouse = [&](QEvent::Type t, QPointF p, Qt::MouseButton b, Qt::MouseButtons bs) {
        QMouseEvent e(t, p, viewport_->mapToGlobal(p), b, bs, Qt::NoModifier);
        QApplication::sendEvent(viewport_, &e);
    };
    // Typing: one character per frame, the preview follows.
    auto type = [&](const std::string& key, const QString& text) {
        for (int i = 1; i <= text.size(); ++i) {
            panel_->setFieldText(key, text.left(i));
            frame();
        }
        updatePreview();
        hold(0.4);
    };
    auto typeVec = [&](const std::string& key, const QStringList& xyz) {
        for (int c = 0; c < 3; ++c) {
            for (int i = 1; i <= xyz[c].size(); ++i) {
                panel_->setVectorText(key, c, xyz[c].left(i));
                frame();
            }
        }
        updatePreview();
        hold(0.4);
    };
    // Pull a viewport arrow towards `target` mm, then type the exact value.
    auto drag = [&](const std::string& key, double target) {
        QPointF grab, dir;
        if (!viewport_->handleScreenAxis(key, grab, dir)) return;
        const double start = panel_->lengthValue(key).value_or(target);
        const double sign = target >= start ? 1.0 : -1.0;
        mouse(QEvent::MouseButtonPress, grab, Qt::LeftButton, Qt::LeftButton);
        QPointF p = grab;
        for (int i = 0; i < 400; ++i) {
            p += dir * (3.0 * sign);
            mouse(QEvent::MouseMove, p, Qt::NoButton, Qt::LeftButton);
            if (i % 2 == 0) frame();
            const double v = panel_->lengthValue(key).value_or(target);
            if ((sign > 0 && v >= target) || (sign < 0 && v <= target)) break;
        }
        mouse(QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton);
        hold(0.4);
        const double v = panel_->lengthValue(key).value_or(target);
        if (std::abs(v - target) > 1e-6) type(key, QString::number(target, 'g', 6) + " mm");
    };
    // Picking: the same path as a click in the view (selection -> active field).
    auto pick = [&](const std::string& bodyId) {
        viewport_->setSelection({PickedItem{bodyId, {}, {}}});
        hold(0.7);
    };
    auto lastId = [&] { return doc_.features().back().id; };
    auto accept = [&](const QString& what) -> std::string {
        hold(0.6);
        acceptCommand();
        const std::string id = lastId();
        const auto st = model_.status(id);
        if (st.health == features::FeatureHealth::Error || commandActive()) {
            ++failures;
            out << "FAIL " << what << ": " << QString::fromStdString(st.message) << "\n";
            endCommand();
        }
        hold(0.5);
        return id;
    };
    auto bodyBox = [&](const std::string& id) {
        Bnd_Box b;
        if (const kernel::Body* body = model_.body(id)) BRepBndLib::Add(body->shape, b);
        return b;
    };
    // Circular edges of a body (to fillet), optionally filtered.
    auto circleEdges = [&](const std::string& bodyId, const std::function<bool(const gp_Circ&)>& keep) {
        std::vector<PickedItem> items;
        const kernel::Body* b = model_.body(bodyId);
        if (!b) return items;
        for (const std::string& name : kernel::edgeNames(*b)) {
            const TopoDS_Shape s = kernel::findByName(*b, name);
            if (s.IsNull() || s.ShapeType() != TopAbs_EDGE) continue;
            BRepAdaptor_Curve c(TopoDS::Edge(s));
            if (c.GetType() == GeomAbs_Circle && keep(c.Circle())) items.push_back({bodyId, name, s});
        }
        return items;
    };

    // ------------------------------------------------------------------
    newDocument();
    viewport_->setStandardView(V3d_XposYnegZpos);
    caption(demoText("Чайник из примитивов: только сфера, цилиндр, параллелепипед, булевы операции, "
                              "разделение и скругление"), 3.0);

    // 1. Body: a sphere, flattened at the bottom.
    caption(demoText("1. Корпус — сфера. Тянем стрелку радиуса, затем вводим точное значение"));
    createPrimitive("sphere");
    updatePreview();
    hold(0.6);
    drag("radius", 40);
    typeVec("center", {"0", "0", "35"});
    viewport_->fitAll();
    const std::string body = accept("body sphere");
    viewport_->fitAll();
    hold(0.4);

    caption(demoText("2. Плоское дно: параллелепипед под сферой и вычитание (Combine → Cut)"));
    createPrimitive("box");
    updatePreview();
    type("width", "100 mm");
    type("depth", "100 mm");
    type("height", "20 mm");
    typeVec("corner", {"-50", "-50", "-20"});
    const std::string floorCutter = accept("floor box");
    createCombine("cut");
    hold(0.4);
    pick(body);
    pick(floorCutter);
    accept("flat bottom");
    keyShot("flat-bottom");

    // 3. Spout: a tilted cylinder joined to the body.
    caption(demoText("3. Носик — цилиндр с наклонной осью (0.8, 0, 0.6). Конуса нет, поэтому носик прямой"));
    createPrimitive("cylinder");
    updatePreview();
    type("radius", "6 mm");
    drag("height", 50);
    typeVec("center", {"25", "0", "22"});
    typeVec("axis", {"0.8", "0", "0.6"});
    viewport_->fitAll();
    const std::string spout = accept("spout");
    createCombine("join");
    pick(body);
    pick(spout);
    accept("join spout");

    // 4. Handle: a ring = cylinder minus cylinder, with rounded edges.
    caption(demoText("4. Ручка — кольцо: цилиндр R22 минус цилиндр R15 (тора нет)"));
    createPrimitive("cylinder");
    updatePreview();
    type("radius", "22 mm");
    type("height", "8 mm");
    typeVec("center", {"-37", "-4", "38"});
    typeVec("axis", {"0", "1", "0"});
    const std::string ring = accept("handle outer");
    createPrimitive("cylinder");
    updatePreview();
    type("radius", "15 mm");
    type("height", "10 mm");
    typeVec("center", {"-37", "-5", "38"});
    typeVec("axis", {"0", "1", "0"});
    const std::string ringHole = accept("handle hole");
    createCombine("cut");
    pick(ring);
    pick(ringHole);
    accept("handle ring");
    view(V3d_Yneg);
    keyShot("handle-ring");

    caption(demoText("Скругляем рёбра кольца, чтобы ручку было приятно держать (Fillet R2)"));
    viewport_->setSelectionFilter(SelectionFilter::Edge);
    viewport_->setSelection(circleEdges(ring, [](const gp_Circ&) { return true; }));
    hold(0.8);
    createEdgeFeature("fillet");
    updatePreview();
    type("radius", "2 mm");
    accept("handle fillet");
    viewport_->setSelectionFilter(SelectionFilter::Body);
    view(V3d_XposYnegZpos);
    createCombine("join");
    pick(body);
    pick(ring);
    accept("join handle");
    keyShot("outside");

    // 5. Cavity: inner sphere limited by a box above the floor, cut out.
    caption(demoText("5. Полость: внутренняя сфера R36 ∩ параллелепипед выше дна (толщина дна 3 мм)"));
    createPrimitive("sphere");
    updatePreview();
    type("radius", "36 mm");
    typeVec("center", {"0", "0", "35"});
    const std::string inner = accept("inner sphere");
    createPrimitive("box");
    updatePreview();
    type("width", "100 mm");
    type("depth", "100 mm");
    type("height", "100 mm");
    typeVec("corner", {"-50", "-50", "3"});
    const std::string above = accept("cavity limit");
    createCombine("intersect");
    pick(inner);
    pick(above);
    accept("cavity");
    caption(demoText("Вычитаем полость из корпуса — стенки 4 мм, внутренняя часть носика и ручки исчезает"));
    createCombine("cut");
    pick(body);
    pick(inner);
    accept("hollow body");

    caption(demoText("6. Канал носика: цилиндр R4 по той же оси, от полости наружу — вычитание"));
    createPrimitive("cylinder");
    updatePreview();
    type("radius", "4 mm");
    type("height", "60 mm");
    typeVec("center", {"25", "0", "22"});
    typeVec("axis", {"0.8", "0", "0.6"});
    const std::string bore = accept("spout bore");
    createCombine("cut");
    pick(body);
    pick(bore);
    accept("spout channel");
    keyShot("hollow");

    // 7. Lid: split the shell by a plane; the top becomes a separate body.
    caption(demoText("7. Крышка: разделяем корпус плоскостью Z = 62 (Split Body) — верх становится отдельным телом"));
    viewport_->setSelection({PickedItem{body, {}, {}}});
    createSplit();
    updatePreview();
    typeVec("origin", {"0", "0", "62"});
    typeVec("normal", {"0", "0", "1"});
    accept("split lid");
    std::string pot = body, lid;
    double bestZ = -1e9;
    for (const auto& b : model_.bodies()) {
        Bnd_Box bb = bodyBox(b.id);
        if (bb.IsVoid()) continue;
        if (bb.CornerMin().Z() > bestZ) {
            bestZ = bb.CornerMin().Z();
            lid = b.id;
        }
    }
    if (lid == pot) {
        ++failures;
        out << "FAIL lid not found\n";
    }
    out << "pot=" << QString::fromStdString(pot) << " lid=" << QString::fromStdString(lid) << "\n";

    caption(demoText("Буртик крышки: кольцо R23.2/R21.5 входит в горловину (R23.8) с зазором 0.6 мм"));
    createPrimitive("cylinder");
    updatePreview();
    type("radius", "23.2 mm");
    type("height", "10 mm");
    typeVec("center", {"0", "0", "56"});
    const std::string rim = accept("lid rim");
    createPrimitive("cylinder");
    updatePreview();
    type("radius", "21.5 mm");
    type("height", "12 mm");
    typeVec("center", {"0", "0", "55"});
    const std::string rimHole = accept("lid rim hole");
    createCombine("cut");
    pick(rim);
    pick(rimHole);
    accept("rim ring");
    createCombine("join");
    pick(lid);
    pick(rim);
    accept("join rim");

    caption(demoText("Ручка крышки — маленькая сфера R7, объединяем с крышкой"));
    createPrimitive("sphere");
    updatePreview();
    type("radius", "7 mm");
    typeVec("center", {"0", "0", "79"});
    const std::string knob = accept("knob");
    createCombine("join");
    pick(lid);
    pick(knob);
    accept("join knob");
    viewport_->clearSelection();
    viewport_->fitAll();
    keyShot("teapot");
    caption(demoText("Готово: корпус и крышка — два отдельных тела"), 2.0);

    // Show the parts: there is no move command, so we hide one to see the other.
    caption(demoText("Инструмента «переместить» нет — чтобы посмотреть детали отдельно, скрываем их в браузере"));
    hidden_ = {pot};
    viewport_->setBodies(model_.bodies(), hidden_);
    rebuildBrowser();
    viewport_->fitAll();
    hold(2.0);
    keyShot("lid");
    hidden_ = {lid};
    viewport_->setBodies(model_.bodies(), hidden_);
    rebuildBrowser();
    viewport_->fitAll();
    hold(2.0);
    hidden_.clear();
    viewport_->setBodies(model_.bodies(), hidden_);
    rebuildBrowser();

    // Section: a temporary split along the spout shows the inside; then undo.
    caption(demoText("Разрез через носик (временный Split по плоскости Y = 0) — видно полость, канал и буртик"));
    viewport_->setSelection({PickedItem{pot, {}, {}}});
    createSplit();
    updatePreview();
    typeVec("origin", {"0", "0", "0"});
    typeVec("normal", {"0", "1", "0"});
    accept("section pot");
    const std::string potSection = lastId();
    viewport_->setSelection({PickedItem{lid, {}, {}}});
    createSplit();
    updatePreview();
    typeVec("origin", {"0", "0", "0"});
    typeVec("normal", {"0", "1", "0"});
    accept("section lid");
    // Hide the halves in front of the camera (y < 0).
    hidden_.clear();
    for (const auto& b : model_.bodies()) {
        Bnd_Box bb = bodyBox(b.id);
        if (!bb.IsVoid() && bb.CornerMax().Y() < 1.0) hidden_.insert(b.id);
    }
    viewport_->setBodies(model_.bodies(), hidden_);
    rebuildBrowser();
    view(V3d_Yneg);
    viewport_->fitAll();
    hold(3.0);
    keyShot("section");
    caption(demoText("Отменяем разрезы (Undo ×2) — в истории остаётся только чайник"));
    undo_.undo();
    undo_.undo();
    hidden_.clear();
    refresh();
    (void)potSection;
    view(V3d_XposYnegZpos);
    viewport_->fitAll();
    hold(0.8);

    // A slow turn around the model.
    caption(demoText("Итог: %1 операций в истории — любую можно открыть и изменить задним числом")
                .arg(doc_.features().size()),
            0.5);
    const QPointF c(viewport_->width() / 2.0, viewport_->height() / 2.0);
    mouse(QEvent::MouseButtonPress, c, Qt::RightButton, Qt::RightButton);
    for (int i = 1; i <= 120; ++i) {
        mouse(QEvent::MouseMove, c + QPointF(i * 6.0, 0), Qt::NoButton, Qt::RightButton);
        frame();
    }
    mouse(QEvent::MouseButtonRelease, c + QPointF(720, 0), Qt::RightButton, Qt::NoButton);
    hold(1.0);
    viewport_->setCaption({});
    hold(0.5);

    // Save the design and print-ready STL files (pot and lid separately).
    io::saveDocument(doc_, (outDir + "/teapot.mdl").toStdWString());
    for (auto* e : plugins_.exporters()) {
        if (!QString(e->fileExtensions()).contains("stl")) continue;
        for (const auto& [id, name] : {std::pair{pot, std::string("teapot-pot")}, std::pair{lid, std::string("teapot-lid")}}) {
            std::vector<kernel::Body> bodies = model_.bodies();
            for (auto& b : bodies) b.visible = b.id == id;
            std::vector<pluginhost::ExportMessage> messages;
            const QString path = outDir + "/" + QString::fromStdString(name) + ".stl";
            if (!pluginhost::exportBodies(*e, bodies, name, path.toStdWString(), "{}", messages)) {
                ++failures;
                out << "FAIL export " << path << "\n";
            }
        }
    }
    for (const auto& b : model_.bodies()) {
        const auto mp = kernel::massProperties(b);
        const auto tc = kernel::topology(b);
        out << "body " << QString::fromStdString(b.id) << " " << QString::fromStdString(b.name) << ": volume "
            << mp.volume / 1000.0 << " cm3, solids " << tc.solids << ", faces " << tc.faces << "\n";
    }
    out << "features: " << doc_.features().size() << ", frames: " << avi.frameCount() << " (" << fps << " fps)\n";
    avi.close();
    // Read a few frames back to check the recording.
    for (int i : {fps * 2, avi.frameCount() / 2, avi.frameCount() - 2}) {
        const QImage img = VideoWriter::readFrame(outDir + "/teapot.mp4", i);
        out << "check frame " << i << ": " << img.width() << "x" << img.height() << "\n";
        if (img.isNull()) ++failures;
    }
    out << (failures ? "DEMO FAILED" : "DEMO OK") << "\n";
    return failures;
}

}  // namespace modeler::app
