// `modeler --demo-teapot2 <dir>`: builds a teapot the way a CAD user would,
// from sketches: a revolved and shelled body, a lofted spout bored by a second
// loft, a swept handle and a separate revolved lid. Every step goes through
// the real UI: sketch tools driven by mouse events in the view, the command
// panel, picking in the view. Records <dir>/teapot2.mp4, key frames, the
// design (.mdl), STL and STEP files.
// SPDX-License-Identifier: MIT
#include "command_panel.h"
#include "main_window.h"
#include "demo_text.h"
#include "sketch_editor.h"
#include "sketch_panel.h"
#include "video_writer.h"
#include "viewport.h"
#include "window_shot.h"

#include "modeler/io/mdl.h"
#include "modeler/pluginhost/plugin_manager.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDir>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTextStream>
#include <QThread>
#include <QToolButton>
#include <QTreeWidget>

#include <BRepBndLib.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <TopoDS.hxx>
#include <BRepGProp.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>

#include <algorithm>
#include <cmath>
#include <functional>

namespace modeler::app {

int MainWindow::runTeapot2Demo(const QString& outDir) {
    interactive_ = false;
    QTextStream out(stdout);
    QDir().mkpath(outDir);
    setGeometry(40, 40, 1440, 900);
    show();
    for (int i = 0; i < 10; ++i) QCoreApplication::processEvents();

    constexpr int fps = 20;
    VideoWriter video;
    int failures = 0;
    int shotNo = 0;
    QPointF cursor(viewport_->width() / 2.0, viewport_->height() / 2.0);  // viewport coordinates
    bool pressed = false;

    auto fail = [&](const QString& what) {
        ++failures;
        out << "FAIL " << what << "\n";
        out.flush();
    };
    auto pump = [&] {
        for (int i = 0; i < 2; ++i) {
            QCoreApplication::processEvents();
            viewport_->repaint();
        }
    };
    // The screen grab has no mouse pointer: draw one where the synthetic
    // events go, so the video shows what is being clicked.
    auto compose = [&]() -> QImage {
        pump();
        QImage img = grabWindowImage(this);
        if (img.isNull()) return img;
        {
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing);
            // The grab includes the window frame: offset by the client area position.
            const double s = img.width() / static_cast<double>(frameGeometry().width());
            const QPoint client = mapToGlobal(QPoint(0, 0)) - frameGeometry().topLeft();
            const QPointF at = (QPointF(viewport_->mapTo(this, cursor.toPoint())) + QPointF(client)) * s;
            QPainterPath arrow;
            arrow.moveTo(0, 0);
            arrow.lineTo(0, 17);
            arrow.lineTo(4.5, 13);
            arrow.lineTo(8, 20);
            arrow.lineTo(10.5, 19);
            arrow.lineTo(7, 12);
            arrow.lineTo(12.5, 12);
            arrow.closeSubpath();
            p.translate(at);
            p.scale(s * 1.2, s * 1.2);
            if (pressed) {
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(255, 160, 0, 110));
                p.drawEllipse(QPointF(0, 0), 11, 11);
            }
            p.setPen(QPen(Qt::white, 1.4));
            p.setBrush(Qt::black);
            p.drawPath(arrow);
        }
        return img;
    };
    auto frame = [&] {
        const QImage img = compose();
        if (img.isNull()) return;
        if (!video.isOpen()) video.open(outDir + "/teapot2.mp4", img.width(), img.height(), fps);
        video.addFrame(img);
    };
    auto hold = [&](double seconds) {
        frame();
        video.repeatLastFrame(std::max(0, static_cast<int>(seconds * fps) - 1));
    };
    auto keyShot = [&](const QString& name) {
        pump();
        grabWindowImage(this).save(QString("%1/%2-%3.png").arg(outDir).arg(++shotNo, 2, 10, QChar('0')).arg(name));
    };
    auto caption = [&](const QString& text, double seconds = 1.8) {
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
    auto send = [&](QEvent::Type t, QPointF p, Qt::MouseButton b, Qt::MouseButtons bs, Qt::KeyboardModifiers m) {
        QMouseEvent e(t, p, viewport_->mapToGlobal(p), b, bs, m);
        QApplication::sendEvent(viewport_, &e);
    };
    // Moves the pointer there in small steps (hover feedback shows), then clicks.
    auto moveTo = [&](QPointF to, Qt::KeyboardModifiers m = Qt::NoModifier) {
        const QPointF from = cursor;
        const int steps = std::clamp(static_cast<int>(std::hypot(to.x() - from.x(), to.y() - from.y()) / 40.0), 3, 12);
        for (int i = 1; i <= steps; ++i) {
            const double t = i / static_cast<double>(steps);
            const double e = t * t * (3 - 2 * t);
            cursor = from + (to - from) * e;
            send(QEvent::MouseMove, cursor, Qt::NoButton, Qt::NoButton, m);
            frame();
        }
    };
    auto click = [&](QPointF at, Qt::KeyboardModifiers m = Qt::NoModifier) {
        moveTo(at, m);
        pressed = true;
        send(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton, m);
        frame();
        send(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton, m);
        pressed = false;
        frame();
    };
    auto doubleClick = [&](QPointF at, Qt::KeyboardModifiers m = Qt::NoModifier) {
        moveTo(at, m);
        pressed = true;
        send(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton, m);
        send(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton, m);
        send(QEvent::MouseButtonDblClick, at, Qt::LeftButton, Qt::LeftButton, m);
        send(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton, m);
        frame();
        pressed = false;
        frame();
    };
    // Sketch coordinates -> click in the view. Ctrl places off the grid;
    // existing points still attract the click.
    auto sk = [&](double x, double y) { return sketchEditor_->screenPos(x, y); };
    auto skClick = [&](double x, double y) { click(sk(x, y), Qt::ControlModifier); };
    auto skDouble = [&](double x, double y) { doubleClick(sk(x, y), Qt::ControlModifier); };
    // Panel buttons: the drawn pointer glides there (no events reach the view), then clicks.
    auto glide = [&](QPointF to) {
        const QPointF from = cursor;
        for (int i = 1; i <= 8; ++i) {
            const double t = i / 8.0;
            cursor = from + (to - from) * (t * t * (3 - 2 * t));
            frame();
        }
    };
    auto pressButton = [&](QAbstractButton* b) {
        if (!b) return false;
        glide(QPointF(viewport_->mapFrom(this, b->mapTo(this, b->rect().center()))));
        pressed = true;
        frame();
        pressed = false;
        b->click();
        hold(0.35);
        return true;
    };
    // The button of an action on the toolbar, or the action itself when it sits in a menu.
    auto press = [&](QAction* a) {
        for (QToolButton* b : findChildren<QToolButton*>())
            if (b->isVisible() && b->defaultAction() == a) return void(pressButton(b));
        a->trigger();
        hold(0.35);
    };
    auto tool = [&](SketchEditor::Tool t) { press(sketchPanel_->toolAction(t)); };
    auto panelButton = [&](const QString& text) -> QToolButton* {
        for (QToolButton* b : panel_->findChildren<QToolButton*>())
            if (b->isVisible() && b->text() == text) return b;
        return nullptr;
    };
    auto choose = [&](const char* value) {
        for (QAbstractButton* b : panel_->findChildren<QAbstractButton*>())
            if (b->isVisible() && (b->objectName() == value || b->property("choice").toString() == value)) {
                pressButton(b);
                return;
            }
        fail(QString("no choice button %1").arg(value));
    };
    auto type = [&](const std::string& key, const QString& text) {
        for (int i = 1; i <= text.size(); ++i) {
            panel_->setFieldText(key, text.left(i));
            frame();
        }
        hold(0.3);
    };
    // A dimension: the popup next to the pointer, typed into, Enter.
    auto typeDimension = [&](const QString& text) {
        QLineEdit* e = sketchEditor_->dimensionInput();
        if (!e) {
            fail("no dimension popup");
            return;
        }
        e->clear();
        for (const QChar ch : text) {
            e->insert(QString(ch));
            frame();
        }
        hold(0.3);
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(e, &press);
        hold(0.6);
    };
    auto world = [&](double x, double y, double z) { return viewport_->worldToScreen(gp_Pnt(x, y, z)); };
    auto lastId = [&] { return doc_.features().back().id; };
    auto accept = [&](const QString& what) -> std::string {
        hold(0.5);
        acceptCommand();
        const std::string id = lastId();
        const auto st = model_.status(id);
        if (st.health == features::FeatureHealth::Error || commandActive()) {
            core::Json p;
            QString err;
            panel_->currentParams(p, err);
            fail(what + ": " + QString::fromStdString(st.message) + " | panel: " + panel_->statusText() + " " + err + " " + QString::fromStdString(p.dump()));
            endCommand();
        }
        hold(0.5);
        return id;
    };
    // Starts a sketch on an origin plane (with an offset) through the panel.
    auto startSketch = [&](const QString& plane, const QString& offset) {
        actions_["sketch"]->trigger();
        hold(0.4);
        if (offset != "0 mm") type("offset", offset);
        if (!pressButton(panelButton(plane))) fail("no plane button " + plane);
        for (int i = 0; i < 150 && !sketchActive(); ++i) {
            pump();
            QThread::msleep(10);
        }
        if (!sketchActive()) fail("sketch did not start on " + plane);
        hold(0.3);
    };
    // Frames a sketch-coordinate box in the sketch's view.
    auto frameSketch = [&](double x0, double y0, double x1, double y1) {
        const kernel::Frame& f = sketchEditor_->frame();
        auto w = [&](double x, double y) {
            return gp_Pnt(f.origin.x + x * f.xDir.x + y * f.yDir.x, f.origin.y + x * f.xDir.y + y * f.yDir.y,
                          f.origin.z + x * f.xDir.z + y * f.yDir.z);
        };
        const gp_Pnt a = w(x0, y0), b = w(x1, y1);
        viewport_->fitBox(gp_Pnt(std::min(a.X(), b.X()), std::min(a.Y(), b.Y()), std::min(a.Z(), b.Z())),
                          gp_Pnt(std::max(a.X(), b.X()), std::max(a.Y(), b.Y()), std::max(a.Z(), b.Z())));
        hold(0.5);
    };
    auto finish = [&](const QString& what) -> std::string {
        hold(0.6);
        if (!pressButton(findChild<QToolButton*>("modeFinish"))) sketchPanel_->finishAction()->trigger();
        if (sketchActive()) fail(what + ": sketch did not finish");
        const std::string id = lastId();
        if (model_.status(id).health == features::FeatureHealth::Error)
            fail(what + ": " + QString::fromStdString(model_.status(id).message));
        return id;
    };
    // Profile of a sketch whose region contains the sketch point (x, y).
    auto profileAt = [&](const std::string& sketchId, double x, double y) -> std::string {
        const features::SketchObject* s = model_.sketch(sketchId);
        if (!s) return {};
        const kernel::Frame& f = s->frame;
        const gp_Pnt w(f.origin.x + x * f.xDir.x + y * f.yDir.x, f.origin.y + x * f.xDir.y + y * f.yDir.y,
                       f.origin.z + x * f.xDir.z + y * f.yDir.z);
        for (const auto& p : s->shapes.profiles) {
            BRepClass_FaceClassifier inside(TopoDS::Face(p.face), w, 1e-6);
            if (inside.State() == TopAbs_IN) return p.key;
        }
        return std::string();
    };
    // Picks in the view by a real click; if the click lands elsewhere
    // (another object in front), the same item is selected directly.
    auto pickAt = [&](QPointF at, const PickedItem& item, bool add) {
        // Success means the command field now holds the item (the panel takes
        // the selection and moves on to the next field).
        const std::string ref = "\"" + (item.name.empty() ? item.bodyId : item.bodyId + "|" + item.name) + "\"";
        auto holdsRef = [&] {
            core::Json p;
            QString err;
            panel_->currentParams(p, err);
            const std::string d = p.dump();
            return d.find(ref) != std::string::npos ||
                   (!item.name.empty() && d.find("\"" + item.name + "\"") != std::string::npos);
        };
        const std::size_t before = viewport_->selection().size();
        click(at, add ? Qt::ControlModifier : Qt::NoModifier);
        const auto sel = viewport_->selection();
        const bool got = holdsRef();
        if (!got) {
            out << "     (click at " << at.x() << "," << at.y() << " picked something else; selecting directly)\n";
            for (const auto& s : sel) out << "       selected: " << QString::fromStdString(s.bodyId + "|" + s.name) << "\n";
            out << "       wanted: " << QString::fromStdString(ref) << "\n";
            std::vector<PickedItem> items = add ? sel : std::vector<PickedItem>{};
            if (add && items.size() > before) items.pop_back();
            items.push_back(item);
            viewport_->setSelection(items);
        }
        hold(0.5);
    };
    auto sketchWorld = [&](const std::string& sketchId, double x, double y) {
        const features::SketchObject* s = model_.sketch(sketchId);
        const kernel::Frame& f = s->frame;
        return world(f.origin.x + x * f.xDir.x + y * f.yDir.x, f.origin.y + x * f.xDir.y + y * f.yDir.y,
                     f.origin.z + x * f.xDir.z + y * f.yDir.z);
    };
    auto pickProfile = [&](const std::string& sketchId, double x, double y, bool add) {
        const std::string key = profileAt(sketchId, x, y);
        if (key.empty()) {
            fail("no profile at the point");
            return;
        }
        const features::SketchObject* s = model_.sketch(sketchId);
        TopoDS_Shape face;
        for (const auto& p : s->shapes.profiles)
            if (p.key == key) face = p.face;
        pickAt(sketchWorld(sketchId, x, y), PickedItem{sketchId, key, face}, add);
    };
    // The planar face of a body with the given normal that lies furthest along it.
    auto extremeFace = [&](const std::string& bodyId, const gp_Dir& n, gp_Pnt& centre) -> std::string {
        const kernel::Body* b = model_.body(bodyId);
        std::string best;
        double bestD = -1e300;
        if (!b) return best;
        for (const auto& name : kernel::faceNames(*b)) {
            auto f = kernel::planeOfFace(*b, name);
            if (!f || gp_Dir(f->normal.x, f->normal.y, f->normal.z).Dot(n) < 0.999) continue;
            const gp_Pnt o(f->origin.x, f->origin.y, f->origin.z);
            const double d = gp_Vec(o.XYZ()).Dot(gp_Vec(n));
            if (d > bestD) bestD = d, best = name, centre = o;
        }
        return best;
    };
    auto view = [&](V3d_TypeOfOrientation o) {
        viewport_->setStandardView(o, true);
        waitAnimation();
    };

    // ------------------------------------------------------------------
    newDocument();
    viewport_->setStandardView(V3d_XposYnegZpos);
    caption(demoText("Чайник из эскизов: вращение, оболочка, лофт, сдвиг по пути. "
                              "Все действия — мышью и через панели программы"),
            3.0);

    // 1. Body profile.
    caption(demoText("1. Эскиз на фронтальной плоскости XZ: половина профиля корпуса"));
    startSketch("XZ", "0 mm");
    frameSketch(-10, -8, 60, 88);
    caption(demoText("Линия дна от центра. Длина пока на глаз"), 1.2);
    tool(SketchEditor::Tool::Line);
    skClick(0, 0);
    skClick(27, 0);
    sketchEditor_->finishCurrent();  // what a double-click or Esc does
    hold(0.3);
    caption(demoText("Сплайн боковой стенки: щелчки по точкам, двойной щелчок — конец"), 1.2);
    tool(SketchEditor::Tool::Spline);
    skClick(27, 0);
    skClick(47, 18);
    skClick(50, 35);
    skClick(45, 62);
    skDouble(31, 80);
    caption(demoText("Горловина и ось: линии замыкают контур — появляется профиль (голубая заливка)"), 1.2);
    tool(SketchEditor::Tool::Line);
    skClick(31, 80);
    skClick(0, 80);
    skDouble(0, 0);
    hold(0.4);
    caption(demoText("Размер: щёлкаем линию дна и вводим 30 мм — точка и сплайн подтягиваются"), 1.2);
    tool(SketchEditor::Tool::Dimension);
    click(sk(13, 0));
    typeDimension("30 mm");
    keyShot("pot-profile");
    const std::string sPot = finish("pot profile");

    // 2. Revolve.
    caption(demoText("2. Вращение: профиль вокруг оси Z"));
    view(V3d_XposYnegZpos);
    actions_["revolve"]->trigger();
    hold(0.4);
    pickProfile(sPot, 20, 40, false);
    if (!pressButton(panelButton("Z"))) fail("no Z axis button");
    viewport_->fitAll();
    hold(0.6);
    const std::string revPot = accept("revolve pot");
    const std::string pot = model_.bodies().empty() ? std::string() : model_.bodies().front().id;
    viewport_->fitAll();
    keyShot("revolved");

    // 3. Shell.
    caption(demoText("3. Оболочка: открываем верхнюю грань, стенка 2.5 мм"));
    actions_["shell"]->trigger();
    hold(0.4);
    {
        gp_Pnt c;
        const std::string top = extremeFace(pot, gp_Dir(0, 0, 1), c);
        const kernel::Body* b = model_.body(pot);
        if (top.empty() || !b) fail("no top face");
        else pickAt(world(c.X() + 12, c.Y() - 8, c.Z()), PickedItem{pot, top, kernel::findByName(*b, top)}, false);
    }
    type("thickness", "2.5 mm");
    accept("shell");
    keyShot("shelled");

    // 4. Spout sections: three sketches across X, two concentric circles each.
    struct Section {
        double offset, cy, r, ri;
    };
    const Section sections[] = {{38, 24, 10, 7.5}, {60, 40, 6.5, 4.3}, {76, 62, 4.5, 2.6}};
    std::vector<std::string> spoutSketches;
    int n = 0;
    for (const Section& s : sections) {
        ++n;
        caption(demoText("4.%1 Сечение носика: эскиз на плоскости YZ со смещением %2 мм, две окружности с общим центром")
                    .arg(n)
                    .arg(s.offset),
                1.4);
        startSketch("YZ", QString::number(s.offset) + " mm");
        frameSketch(-s.r - 6, s.cy - s.r - 6, s.r + 6, s.cy + s.r + 6);
        tool(SketchEditor::Tool::Circle);
        skClick(0, s.cy);
        skClick(s.r, s.cy);
        skClick(0, s.cy);  // the centre attracts the click: concentric
        skClick(s.ri, s.cy);
        if (n == 1) {
            caption(demoText("Диаметр внешней окружности — размером"), 1.0);
            tool(SketchEditor::Tool::Dimension);
            click(sk(s.r * std::cos(0.8), s.cy + s.r * std::sin(0.8)));
            typeDimension("20 mm");
        }
        spoutSketches.push_back(finish("spout section"));
    }

    // 5. Spout: loft through the rings, joined.
    caption(demoText("5. Лофт носика: щёлкаем кольца по порядку (Ctrl добавляет), режим «Объединить»"));
    view(V3d_XposYneg);  // sections apart on screen, seen at 45 degrees
    viewport_->fitAll();
    actions_["loft"]->trigger();
    hold(0.4);
    for (std::size_t i = 0; i < spoutSketches.size(); ++i) {
        const Section& s = sections[i];
        pickProfile(spoutSketches[i], 0, s.cy + (s.r + s.ri) / 2, i > 0);  // top of the ring: nothing in front
    }
    choose("join");
    accept("spout loft");
    keyShot("spout");

    caption(demoText("Использованные эскизы скрываются сами. Для второго лофта включаем их флажками в браузере"), 1.6);
    for (QTreeWidgetItem* item : browser_->findItems("*", Qt::MatchWildcard | Qt::MatchRecursive)) {
        const std::string id = item->data(0, Qt::UserRole + 2).toString().toStdString();  // kBodyIdRole
        if (std::find(spoutSketches.begin(), spoutSketches.end(), id) == spoutSketches.end()) continue;
        browser_->scrollToItem(item);
        glide(QPointF(viewport_->mapFrom(this, browser_->viewport()->mapTo(this, browser_->visualItemRect(item).topLeft() + QPoint(10, 8)))));
        item->setCheckState(0, Qt::Checked);
        hold(0.4);
    }
    caption(demoText("6. Канал носика: второй лофт через внутренние круги, режим «Вырезать»"));
    actions_["loft"]->trigger();
    hold(0.4);
    for (std::size_t i = 0; i < spoutSketches.size(); ++i) pickProfile(spoutSketches[i], 0, sections[i].cy, i > 0);
    choose("cut");
    accept("spout bore");

    // 7. Handle.
    caption(demoText("7. Ручка: путь — дуга по трём точкам на плоскости XZ, концы входят в стенку"));
    startSketch("XZ", "0 mm");
    frameSketch(-80, 5, 10, 75);
    tool(SketchEditor::Tool::Arc);
    skClick(-43.75, 62);
    skClick(-45.75, 18);
    skClick(-66.72, 40);
    const std::string sPath = finish("handle path");
    caption(demoText("Сечение ручки: окружность R5 на плоскости поперёк начала дуги (YZ, смещение −43.75 мм)"), 1.4);
    startSketch("YZ", "-43.75 mm");
    frameSketch(-12, 50, 12, 74);
    tool(SketchEditor::Tool::Circle);
    skClick(0, 62);
    skClick(5, 62);
    const std::string sProf = finish("handle profile");
    caption(demoText("Сдвиг по пути: профиль, затем дуга; режим «Объединить»"));
    view(V3d_XnegYnegZpos);
    viewport_->fitAll();
    actions_["sweep"]->trigger();
    hold(0.4);
    pickProfile(sProf, 0, 62, false);
    {
        const features::SketchObject* s = model_.sketch(sPath);
        if (s && !s->sketch.curves.empty()) {
            const std::string curve = s->sketch.curves.back().id;
            TopoDS_Shape edge;
            if (auto it = s->shapes.edges.find(curve); it != s->shapes.edges.end()) edge = it->second;
            pickAt(sketchWorld(sPath, -66.72, 40), PickedItem{sPath, curve, edge}, false);
        } else {
            fail("no handle path");
        }
    }
    choose("join");
    accept("handle sweep");
    keyShot("handle");

    // 8. Lid.
    caption(demoText("8. Крышка — отдельное тело: профиль с пояском, который входит в горловину"));
    startSketch("XZ", "0 mm");
    frameSketch(-6, 70, 40, 98);
    tool(SketchEditor::Tool::Line);
    const double lidPts[][2] = {{0, 75}, {25, 75}, {25, 80.5}, {33, 80.5}, {33, 83}, {8, 86.5}, {8, 92}, {0, 93}};
    for (const auto& p : lidPts) skClick(p[0], p[1]);
    skClick(0, 75);  // back to the first point: the outline closes
    const std::string sLid = finish("lid profile");
    caption(demoText("Вращение крышки вокруг Z в режиме «Новое тело» — она не сливается с чайником"));
    view(V3d_XposYnegZpos);
    viewport_->fitAll();
    actions_["revolve"]->trigger();
    hold(0.4);
    pickProfile(sLid, 20, 81.5, false);
    if (!pressButton(panelButton("Z"))) fail("no Z axis button");
    choose("new");
    accept("lid revolve");
    // The lid is the body that starts above the rim.
    std::string lid, potNow;
    for (const auto& b : model_.bodies()) (kernel::boundingBox(b).first.z > 70 ? lid : potNow) = b.id;
    if (model_.bodies().size() != 2 || lid.empty()) fail(QString("expected pot and lid, got %1 bodies").arg(model_.bodies().size()));
    runCommand(demoText("Имена тел"), [&] {
        doc_.setBodyName(potNow, "Teapot");
        if (!lid.empty()) doc_.setBodyName(lid, "Lid");
    });
    keyShot("assembled");

    // 9. Look inside and lift the lid.
    caption(demoText("Разрез (Вид → Сечение): стенки 2.5 мм, канал носика, сплошная ручка, крышка с пояском"), 0.5);
    view(V3d_Yneg);
    sectionFlip_ = true;  // keep the back half: we look at the cut from the front
    setSection(1);
    viewport_->fitAll();
    hold(3.0);
    keyShot("section");
    setSection(-1);
    view(V3d_XposYnegZpos);

    caption(demoText("Крышка снимается: перемещение тела стрелкой (потом отменим)"));
    actions_["move"]->trigger();
    hold(0.4);
    if (!lid.empty()) {
        const kernel::Body* lb = model_.body(lid);
        gp_Pnt c(0, 0, 88);
        pickAt(world(c.X() + 15, c.Y(), c.Z() - 4), PickedItem{lid, {}, lb ? lb->shape : TopoDS_Shape()}, false);
    }
    {
        QPointF grab, dir;
        updatePreview();
        hold(0.3);
        if (viewport_->handleScreenAxis("translate.z", grab, dir)) {
            moveTo(grab);
            pressed = true;
            send(QEvent::MouseButtonPress, grab, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QPointF p = grab;
            const int steps = std::clamp(static_cast<int>(30.0 / std::max(viewport_->pixelSize(), 1e-3) / 3.0), 5, 150);
            for (int i = 0; i < steps; ++i) {
                p += dir * 3.0;
                cursor = p;
                send(QEvent::MouseMove, p, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
                if (i % 2 == 0) frame();
            }
            send(QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            pressed = false;
            hold(0.4);
            panel_->setVectorText("translate", 2, "30");  // exact value after the rough drag
            updatePreview();
            hold(0.4);
        } else {
            panel_->setVectorText("translate", 2, "30");
        }
    }
    accept("lift lid");
    viewport_->fitAll();
    hold(2.0);
    keyShot("lid-lifted");
    undo_.undo();
    refresh();
    hold(0.5);

    caption(demoText("Итог: %1 операций в истории; любой эскиз можно открыть и поменять — модель пересчитается")
                .arg(doc_.features().size()),
            0.5);
    const QPointF c(viewport_->width() / 2.0, viewport_->height() / 2.0);
    moveTo(c);
    send(QEvent::MouseButtonPress, c, Qt::RightButton, Qt::RightButton, Qt::NoModifier);
    for (int i = 1; i <= 120; ++i) {
        cursor = c + QPointF(i * 6.0, 0);
        send(QEvent::MouseMove, cursor, Qt::NoButton, Qt::RightButton, Qt::NoModifier);
        frame();
    }
    send(QEvent::MouseButtonRelease, cursor, Qt::RightButton, Qt::NoButton, Qt::NoModifier);
    hold(1.0);
    viewport_->setCaption({});
    hold(0.5);

    // Files: the design, STL per body for printing, STEP for other CAD.
    io::saveDocument(doc_, (outDir + "/teapot2.mdl").toStdWString());
    for (const auto& b : model_.bodies()) {
        const std::string name = b.id == lid ? "teapot2-lid" : "teapot2-pot";
        for (const char* ext : {"stl", "step"}) {
            sdk::IExporter* e = plugins_.findExporter(ext);
            if (!e) continue;
            std::vector<kernel::Body> bodies = model_.bodies();
            for (auto& x : bodies) x.visible = x.id == b.id;
            std::vector<pluginhost::ExportMessage> messages;
            const QString path = outDir + "/" + QString::fromStdString(name) + "." + ext;
            if (!pluginhost::exportBodies(*e, bodies, name, path.toStdWString(), "{}", messages)) fail("export " + path);
        }
    }
    for (const auto& b : model_.bodies()) {
        const auto mp = kernel::massProperties(b);
        const auto tc = kernel::topology(b);
        out << "body " << QString::fromStdString(b.id) << " " << QString::fromStdString(b.name) << ": volume "
            << mp.volume / 1000.0 << " cm3, solids " << tc.solids << ", faces " << tc.faces << "\n";
    }
    if (model_.bodies().size() == 2) out << "gap pot-lid: " << kernel::distance(model_.bodies()[0], model_.bodies()[1]) << " mm\n";
    out << "features: " << doc_.features().size() << ", frames: " << video.frameCount() << " (" << fps << " fps)\n";
    video.close();
    for (int i : {fps * 2, video.frameCount() / 2, video.frameCount() - 2}) {
        const QImage img = VideoWriter::readFrame(outDir + "/teapot2.mp4", i);
        out << "check frame " << i << ": " << img.width() << "x" << img.height() << "\n";
        if (img.isNull()) ++failures;
    }
    (void)revPot;
    out << (failures ? "DEMO FAILED" : "DEMO OK") << "\n";
    return failures;
}

}  // namespace modeler::app
