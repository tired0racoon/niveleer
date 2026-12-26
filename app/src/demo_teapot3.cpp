// `modeler --demo-teapot3 <dir>`: a detailed teapot built as a design
// history: parameters, sketches with splines, revolve, loft, sweep, shell,
// patterns, booleans, holes, fillets and chamfers. Each operation is added to
// the history the way the command panel adds it, the model is recomputed and
// the step is filmed. Writes <dir>/teapot3.mp4, key frames, a log of every
// step (what worked, what had to be worked around), the design (.mdl), STL
// and STEP files.
// SPDX-License-Identifier: MIT
#include "main_window.h"
#include "demo_text.h"
#include "video_writer.h"
#include "viewport.h"
#include "window_shot.h"

#include "modeler/io/mdl.h"
#include "modeler/pluginhost/plugin_manager.h"
#include "modeler/sketch/sketch.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <QThread>

#include <BRepBndLib.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <Bnd_Box.hxx>
#include <TopoDS.hxx>

#include <cmath>
#include <functional>

namespace modeler::app {

using core::Json;

int MainWindow::runTeapot3Demo(const QString& outDir) {
    interactive_ = false;
    QTextStream out(stdout);
    QDir().mkpath(outDir);
    QFile logFile(outDir + "/teapot3-log.txt");
    logFile.open(QIODevice::WriteOnly | QIODevice::Text);
    QTextStream log(&logFile);
    log.setEncoding(QStringConverter::Utf8);
    setGeometry(40, 40, 1440, 900);
    show();
    for (int i = 0; i < 10; ++i) QCoreApplication::processEvents();

    constexpr int fps = 20;
    VideoWriter video;
    int failures = 0, shotNo = 0, stepNo = 0;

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
        if (!video.isOpen()) video.open(outDir + "/teapot3.mp4", img.width(), img.height(), fps);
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
    auto note = [&](const QString& text) {
        out << text << "\n";
        log << text << "\n";
        out.flush();
        log.flush();
    };
    auto caption = [&](const QString& text, double seconds = 1.6) {
        viewport_->setCaption(text);
        note("== " + text);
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
        viewport_->fitAll();
        frame();
    };
    // One operation in the history, as the command panel adds it.
    auto add = [&](const QString& what, const std::string& type, const Json& params) -> std::string {
        std::string id;
        runCommand(what, [&] { id = doc_.addFeature(type, params); });
        const auto st = model_.status(id);
        const bool bad = st.health == features::FeatureHealth::Error;
        note(QString("   [%1] %2 %3 (%4)%5")
                 .arg(bad ? "FAIL" : "ok")
                 .arg(++stepNo)
                 .arg(what, QString::fromStdString(type))
                 .arg(QString::fromStdString(id))
                 .arg(st.message.empty() ? QString() : ": " + QString::fromStdString(st.message)));
        if (bad) ++failures;
        hideConsumedSketches(params);
        QString bodies;
        for (const auto& b : model_.bodies()) bodies += QString::fromStdString(b.id) + " ";
        note("        bodies: " + bodies);
        hold(0.6);
        return id;
    };
    // A failed attempt that is part of the record: undone, logged as missing.
    auto attempt = [&](const QString& what, const std::string& type, const Json& params) -> std::string {
        std::string id;
        runCommand(what, [&] { id = doc_.addFeature(type, params); });
        const auto st = model_.status(id);
        if (st.health == features::FeatureHealth::Error) {
            note(QString("   [tried] %1 %2: %3 -> undone").arg(what, QString::fromStdString(type),
                                                            QString::fromStdString(st.message)));
            undo_.undo();
            refresh();
            return {};
        }
        note(QString("   [ok] %1 %2 (%3)").arg(++stepNo).arg(what, QString::fromStdString(id)));
        hold(0.6);
        return id;
    };
    auto sketchFeature = [&](const QString& what, const std::string& plane, double offset, const sketch::Sketch& s) {
        return add(what, "sketch",
                   {{"plane", plane}, {"offset", QString::number(offset).toStdString() + " mm"}, {"sketch", s.toJson()}});
    };
    // Profile of a sketch whose region contains the sketch point (x, y).
    auto profileAt = [&](const std::string& sketchId, double x, double y) -> std::string {
        const features::SketchObject* s = model_.sketch(sketchId);
        if (!s) return {};
        const kernel::Vec3 w = sketch::toWorld(s->frame, x, y);
        // The smallest region containing the point (rings: the ring, not the disk under it).
        std::string best;
        double bestArea = 1e300;
        for (const auto& p : s->shapes.profiles) {
            BRepClass_FaceClassifier inside(TopoDS::Face(p.face), gp_Pnt(w.x, w.y, w.z), 1e-6);
            if (inside.State() != TopAbs_IN) continue;
            Bnd_Box b;
            BRepBndLib::Add(p.face, b);
            const double area = b.SquareExtent();
            if (area < bestArea) bestArea = area, best = p.key;
        }
        if (best.empty()) {
            note(QString("   no profile at %1, %2 in %3").arg(x).arg(y).arg(QString::fromStdString(sketchId)));
            ++failures;
        }
        return sketchId + "|" + best;
    };
    auto bodyWhere = [&](const std::function<bool(const kernel::Body&)>& pred) -> std::string {
        for (const auto& b : model_.bodies())
            if (pred(b)) return b.id;
        return {};
    };
    auto boxOf = [&](const kernel::Body& b, const std::string& sub) {
        Bnd_Box box;
        BRepBndLib::Add(kernel::findByName(b, sub), box);
        return box;
    };
    auto edgesWhere = [&](const std::string& bodyId, const std::function<bool(const Bnd_Box&)>& pred) {
        Json list = Json::array();
        if (const kernel::Body* b = model_.body(bodyId))
            for (const auto& n : kernel::edgeNames(*b))
                if (pred(boxOf(*b, n))) list.push_back(bodyId + "|" + n);
        return list;
    };
    auto facesWhere = [&](const std::string& bodyId, const std::function<bool(const Bnd_Box&)>& pred) {
        Json list = Json::array();
        if (const kernel::Body* b = model_.body(bodyId))
            for (const auto& n : kernel::faceNames(*b))
                if (pred(boxOf(*b, n))) list.push_back(bodyId + "|" + n);
        return list;
    };
    auto vec3 = [](double x, double y, double z) {
        auto s = [](double v) { return QString::number(v, 'g', 8).toStdString(); };
        return Json::array({s(x), s(y), s(z)});
    };
    auto potId = [&] {
        // The biggest body standing on the ground.
        std::string best;
        double vol = -1;
        for (const auto& b : model_.bodies()) {
            auto [lo, hi] = kernel::boundingBox(b);
            if (lo.z > 5) continue;
            const double v = kernel::massProperties(b).volume;
            if (v > vol) vol = v, best = b.id;
        }
        return best;
    };

    // ------------------------------------------------------------------
    newDocument();
    viewport_->setStandardView(V3d_XposYnegZpos);
    caption(demoText("Подробный чайник: параметры, эскизы со сплайнами, вращение, лофт, сдвиг по пути, "
                              "оболочка, массивы, отверстия, скругления и фаски"),
            3.0);

    // 0. Parameters: the sizes that drive the design.
    caption(demoText("0. Параметры: толщина стенки корпуса — менять их можно потом, модель пересчитается"));
    runCommand(demoText("Параметры"), [&] {
        doc_.setParameter({"wall", "2.5 mm", core::ValueKind::Length, "pot wall"});
    });
    note("   [ok] parameter wall");

    // 1. Body profile: foot ring, belly spline, shoulder, flat top.
    caption(demoText("1. Профиль корпуса на плоскости XZ: ножка-кольцо, сплайн «пузо», плечо, горловина"));
    std::string sPot;
    {
        sketch::Sketch s;
        const auto p0 = s.addPoint(0, 1.5), p1 = s.addPoint(27, 1.5), p2 = s.addPoint(28.5, 0), p3 = s.addPoint(33, 0),
                   p4 = s.addPoint(33, 7);
        const auto w1 = s.addPoint(44, 14), w2 = s.addPoint(54, 30), w3 = s.addPoint(55, 40), w4 = s.addPoint(50, 60),
                   w5 = s.addPoint(40, 74), w6 = s.addPoint(36, 80);
        const auto top = s.addPoint(0, 80);
        s.addLine(p0, p1);
        s.addLine(p1, p2);
        s.addLine(p2, p3);
        s.addLine(p3, p4);
        s.addSpline({p4, w1, w2, w3, w4, w5, w6});
        s.addLine(w6, top);
        s.addLine(top, p0);
        sPot = sketchFeature(demoText("Профиль корпуса"), "XZ", 0, s);
    }
    view(V3d_Yneg);
    keyShot("pot-profile");

    caption(demoText("2. Вращение профиля вокруг Z — сплошной корпус"));
    add(demoText("Корпус"), "revolve",
        {{"profiles", Json::array({profileAt(sPot, 30, 40)})}, {"axis", "Z"}, {"angle", "360 deg"}, {"operation", "new"}});
    std::string pot = potId();
    view(V3d_XposYnegZpos);
    keyShot("revolved");

    // 3. Spout: four rings on planes across X, lofted into a separate body.
    caption(demoText("3. Носик: четыре кольца на плоскостях YZ со смещением, лофт через внешние окружности — отдельное тело"));
    struct Section {
        double x, z, r, ri;
    };
    const Section sec[] = {{40, 24, 11, 8.5}, {64, 38, 7.5, 5.5}, {80, 55, 5.6, 3.9}, {92, 70, 4.4, 2.9}};
    std::vector<std::string> spoutSketches;
    for (const Section& q : sec) {
        sketch::Sketch s;
        const auto c = s.addPoint(0, q.z);
        s.addCircle(c, q.r);
        s.addCircle(c, q.ri);
        spoutSketches.push_back(sketchFeature(demoText("Сечение носика x=%1").arg(q.x), "YZ", q.x, s));
    }
    std::string spout;
    {
        Json rings = Json::array();
        for (std::size_t i = 0; i < spoutSketches.size(); ++i)
            rings.push_back(profileAt(spoutSketches[i], 0, sec[i].z + (sec[i].r + sec[i].ri) / 2));
        const std::string f = add(demoText("Носик"), "loft", {{"profiles", rings}, {"ruled", false}, {"operation", "new"}});
        spout = bodyWhere([&](const kernel::Body& b) { return b.id.rfind(f, 0) == 0; });
    }
    keyShot("spout");

    // 4. Handle: an oval swept along a spline, also a separate body.
    caption(demoText("4. Ручка: путь — сплайн на XZ, сечение — замкнутый сплайн-овал, сдвиг по пути"));
    std::string handle;
    {
        sketch::Sketch path;
        std::vector<std::string> pts = {path.addPoint(-38, 66), path.addPoint(-60, 71), path.addPoint(-77, 56),
                                        path.addPoint(-75, 34), path.addPoint(-60, 19), path.addPoint(-40, 17)};
        const std::string curve = path.addSpline(pts);
        const std::string sPath = sketchFeature(demoText("Путь ручки"), "XZ", 0, path);
        sketch::Sketch prof;
        std::vector<std::string> ov;
        for (int i = 0; i < 8; ++i) {
            const double t = i * 2 * 3.14159265358979323846 / 8;
            ov.push_back(prof.addPoint(4.2 * std::cos(t), 66 + 6.0 * std::sin(t)));
        }
        prof.addSpline(ov, true);
        const std::string sProf = sketchFeature(demoText("Сечение ручки"), "YZ", -38, prof);
        const std::string f = add(demoText("Ручка"), "sweep",
                                  {{"profiles", Json::array({profileAt(sProf, 0, 66)})},
                                   {"path", Json::array({sPath + "|" + curve})},
                                   {"operation", "new"}});
        handle = bodyWhere([&](const kernel::Body& b) { return b.id.rfind(f, 0) == 0; });
    }
    view(V3d_XnegYnegZpos);
    keyShot("handle");

    // 5. Trim both by the solid pot (it stays), then shell the pot.
    caption(demoText("5. Носик и ручку обрезаем по корпусу: «Вычитание» с сохранением инструмента"));
    for (const auto& part : {spout, handle})
        if (!part.empty())
            add(demoText("Обрезать по корпусу"), "combine",
                {{"target", part}, {"tools", Json::array({pot})}, {"operation", "cut"}, {"keepTools", true}});
    caption(demoText("6. Оболочка корпуса: открываем горловину, стенка = параметр wall"));
    {
        const Json top = facesWhere(pot, [](const Bnd_Box& b) {
            return b.CornerMin().Z() > 79.9 && b.CornerMax().Z() < 80.1 && b.CornerMax().X() < 36.5;
        });
        add(demoText("Оболочка корпуса"), "shell", {{"body", pot}, {"faces", top}, {"thickness", "wall"}});
    }
    view(V3d_XposYnegZpos);
    keyShot("shelled");
    caption(demoText("7. Объединение: корпус + носик + ручка — одно тело"));
    {
        Json tools = Json::array();
        for (const auto& part : {spout, handle})
            if (!part.empty()) tools.push_back(part);
        add(demoText("Объединить"), "combine", {{"target", pot}, {"tools", tools}, {"operation", "join"}});
    }
    pot = potId();

    // 8. Spout bore from outside the wall to the tip, and a strainer through the wall.
    caption(demoText("8. Канал носика: лофт через внутренние круги в режиме «Вырезать»"));
    add(demoText("Канал носика"), "loft",
        {{"profiles", Json::array({profileAt(spoutSketches[1], 0, sec[1].z), profileAt(spoutSketches[2], 0, sec[2].z),
                                   profileAt(spoutSketches[3], 0, sec[3].z)})},
         {"ruled", false},
         {"operation", "cut"},
         {"targets", Json::array({pot})}});
    caption(demoText("9. Ситечко: стержень, прямоугольный массив 3×2, вычитание из корпуса"));
    {
        add(demoText("Стержень ситечка"), "cylinder",
            {{"radius", "1.1 mm"}, {"height", "30 mm"}, {"center", vec3(40, -3, 36)}, {"axis", vec3(1, 0, 0)}});
        const std::string rod = bodyWhere([&](const kernel::Body& b) {
            auto [lo, hi] = kernel::boundingBox(b);
            return b.id != pot && hi.y - lo.y < 3 && lo.x > 39;
        });
        add(demoText("Массив ситечка"), "pattern_rect",
            {{"bodies", Json::array({rod})},
             {"direction", vec3(0, 1, 0)}, {"count", "3"}, {"spacing", "3 mm"},
             {"direction2", vec3(0, 0, 1)}, {"count2", "2"}, {"spacing2", "3.5 mm"},
             {"join", false}});
        Json rods = Json::array();
        for (const auto& b : model_.bodies())
            if (b.id != pot) {
                auto [lo, hi] = kernel::boundingBox(b);
                if (hi.y - lo.y < 3 && lo.x > 39) rods.push_back(b.id);
            }
        note(QString("   strainer rods: %1").arg(rods.size()));
        add(demoText("Отверстия ситечка"), "combine", {{"target", pot}, {"tools", rods}, {"operation", "cut"}});
    }
    pot = potId();
    caption(demoText("10. Срез кончика носика: эскиз на XZ и вырез «в обе стороны»"));
    {
        sketch::Sketch s;
        const auto a = s.addPoint(82, 80), b = s.addPoint(100, 67), c = s.addPoint(110, 67), d = s.addPoint(110, 90),
                   e = s.addPoint(82, 90);
        s.addLine(a, b);
        s.addLine(b, c);
        s.addLine(c, d);
        s.addLine(d, e);
        s.addLine(e, a);
        const std::string sk = sketchFeature(demoText("Срез носика"), "XZ", 0, s);
        add(demoText("Срез носика"), "extrude",
            {{"profiles", Json::array({profileAt(sk, 100, 80)})}, {"distance", "40 mm"}, {"extent", "symmetric"},
             {"operation", "cut"}, {"targets", Json::array({pot})}});
    }
    pot = potId();
    keyShot("spout-cut");

    // 9. Details on the pot: rim bead, foot groove, belly bead.
    caption(demoText("11. Детали: валик по краю горловины и бортик на «пузе» (вращение круга с объединением)"));
    {
        sketch::Sketch s;
        s.addCircle(s.addPoint(35.0, 80), 1.6);
        const std::string sk = sketchFeature(demoText("Валик горловины"), "XZ", 0, s);
        add(demoText("Валик горловины"), "revolve",
            {{"profiles", Json::array({profileAt(sk, 35.0, 80)})}, {"axis", "Z"}, {"angle", "360 deg"},
             {"operation", "join"}, {"targets", Json::array({pot})}});
    }
    {
        sketch::Sketch s;
        s.addCircle(s.addPoint(55, 40), 1.2);
        const std::string sk = sketchFeature(demoText("Бортик"), "XZ", 0, s);
        add(demoText("Бортик"), "revolve",
            {{"profiles", Json::array({profileAt(sk, 55.6, 40)})}, {"axis", "Z"}, {"angle", "360 deg"},
             {"operation", "join"}, {"targets", Json::array({pot})}});
    }
    caption(demoText("12. Канавка на ножке: вращение круга в режиме «Вырезать»"));
    {
        sketch::Sketch s;
        s.addCircle(s.addPoint(33, 4), 0.8);
        const std::string sk = sketchFeature(demoText("Канавка ножки"), "XZ", 0, s);
        add(demoText("Канавка ножки"), "revolve",
            {{"profiles", Json::array({profileAt(sk, 32.6, 4)})}, {"axis", "Z"}, {"angle", "360 deg"},
             {"operation", "cut"}, {"targets", Json::array({pot})}});
    }
    pot = potId();
    view(V3d_XposYnegZpos);
    keyShot("details");

    caption(demoText("13. Скругления и фаски: кромка ножки, стык ручки с корпусом"));
    {
        const Json footEdges = edgesWhere(pot, [](const Bnd_Box& b) {
            return b.CornerMax().Z() < 0.5 && b.CornerMax().X() > 28;  // the bottom circles of the foot ring
        });
        note(QString("   foot edges: %1").arg(footEdges.size()));
        if (!footEdges.empty()) attempt(demoText("Фаска ножки"), "chamfer", {{"body", pot}, {"edges", footEdges}, {"distance", "0.6 mm"}});
        // Where the handle meets the wall: edges near the two ends of the path.
        const Json joints = edgesWhere(pot, [](const Bnd_Box& b) {
            const double cx = (b.CornerMin().X() + b.CornerMax().X()) / 2;
            const double dy = b.CornerMax().Y() - b.CornerMin().Y();
            return cx < -38 && cx > -56 && dy > 6 && dy < 12;
        });
        note(QString("   handle joint edges: %1").arg(joints.size()));
        if (!joints.empty()) {
            if (attempt(demoText("Скругление стыка ручки R2"), "fillet", {{"body", pot}, {"edges", joints}, {"radius", "2 mm"}}).empty())
                attempt(demoText("Скругление стыка ручки R1"), "fillet", {{"body", pot}, {"edges", joints}, {"radius", "1 mm"}});
        }
        const Json spoutJoint = edgesWhere(pot, [](const Bnd_Box& b) {
            const double cx = (b.CornerMin().X() + b.CornerMax().X()) / 2;
            const double dy = b.CornerMax().Y() - b.CornerMin().Y();
            const double cz = (b.CornerMin().Z() + b.CornerMax().Z()) / 2;
            return cx > 42 && cx < 61 && cz > 10 && cz < 45 && dy > 4 && b.CornerMax().X() < 63.5;
        });
        note(QString("   spout joint edges: %1").arg(spoutJoint.size()));
        if (!spoutJoint.empty())
            if (attempt(demoText("Скругление стыка носика R2"), "fillet", {{"body", pot}, {"edges", spoutJoint}, {"radius", "2 mm"}}).empty())
                attempt(demoText("Скругление стыка носика R1"), "fillet", {{"body", pot}, {"edges", spoutJoint}, {"radius", "1 mm"}});
    }
    pot = potId();
    keyShot("fillets");

    // 12. Lid: skirt into the neck, flange over the bead, dome, knob.
    caption(demoText("14. Крышка — отдельное тело: тонкостенный профиль — юбка в горловину с зазором, фланец, купол, кнопка"));
    std::string lid;
    {
        sketch::Sketch s;
        const double skirt = 32.5;  // the neck is about 33 mm inside at the top (its wall leans in): 0.5 mm play
        const auto top = s.addPoint(0, 102), k3 = s.addPoint(8, 100), k2 = s.addPoint(9, 96), k1 = s.addPoint(5, 92);
        const auto d3 = s.addPoint(7, 91.8), d2 = s.addPoint(18, 90.6), d1 = s.addPoint(30, 87.5), e = s.addPoint(38.2, 83.4);
        const auto d = s.addPoint(38.2, 81.8), c = s.addPoint(skirt, 81.8), b = s.addPoint(skirt, 74), b2 = s.addPoint(skirt - 2, 74),
                   c2 = s.addPoint(skirt - 2, 80.3);
        const auto i1 = s.addPoint(28, 84.6), i2 = s.addPoint(18, 88.4), i3 = s.addPoint(7, 89.6), axis = s.addPoint(0, 89.8);
        s.addSpline({top, k3, k2, k1});
        s.addLine(k1, d3);
        s.addSpline({d3, d2, d1, e});
        s.addLine(e, d);
        s.addLine(d, c);
        s.addLine(c, b);
        s.addLine(b, b2);
        s.addLine(b2, c2);
        s.addSpline({c2, i1, i2, i3, axis});
        s.addLine(axis, top);
        const std::string sk = sketchFeature(demoText("Профиль крышки"), "XZ", 0, s);
        view(V3d_Yneg);
        keyShot("lid-profile");
        add(demoText("Крышка"), "revolve",
            {{"profiles", Json::array({profileAt(sk, skirt - 1, 77)})}, {"axis", "Z"}, {"angle", "360 deg"}, {"operation", "new"}});
        lid = bodyWhere([&](const kernel::Body& b) { return kernel::boundingBox(b).first.z > 70; });
    }
    caption(demoText("15. Паровое отверстие в куполе и скругление фланца крышки"));
    if (!lid.empty()) {
        add(demoText("Паровое отверстие"), "hole",
            {{"center", vec3(0, 22, 96)}, {"direction", vec3(0, 0, -1)}, {"diameter", "2.4 mm"}, {"depth", "12 mm"},
             {"holeType", "simple"}, {"operation", "cut"}, {"targets", Json::array({lid})}});
        lid = bodyWhere([&](const kernel::Body& b) { return kernel::boundingBox(b).first.z > 70; });
        const Json flange = edgesWhere(lid, [](const Bnd_Box& b) {
            return b.CornerMax().X() > 38 && b.CornerMin().Z() > 81.5 && b.CornerMax().Z() < 83.6;
        });
        note(QString("   lid flange edges: %1").arg(flange.size()));
        if (!flange.empty()) attempt(demoText("Скругление фланца"), "fillet", {{"body", lid}, {"edges", flange}, {"radius", "0.6 mm"}});
    }
    lid = bodyWhere([&](const kernel::Body& b) { return kernel::boundingBox(b).first.z > 70; });
    pot = potId();
    runCommand(demoText("Имена тел"), [&] {
        if (!pot.empty()) doc_.setBodyName(pot, "Teapot");
        if (!lid.empty()) doc_.setBodyName(lid, "Lid");
    });
    view(V3d_XposYnegZpos);
    keyShot("assembled");

    // Looks: a section, the lid lifted, a turn around.
    caption(demoText("Разрез: стенка wall, полая крышка с юбкой, ситечко перед каналом носика, полая ножка"), 0.5);
    view(V3d_Yneg);
    sectionFlip_ = true;
    setSection(1);
    viewport_->fitAll();
    hold(3.0);
    keyShot("section");
    setSection(-1);
    view(V3d_XposYnegZpos);

    caption(demoText("Крышка снята (перемещение, потом отменим)"));
    if (!lid.empty()) {
        add(demoText("Поднять крышку"), "move", {{"bodies", Json::array({lid})}, {"translate", vec3(0, 0, 35)},
                                                           {"pivot", vec3(0, 0, 0)}, {"axis", vec3(0, 0, 1)}, {"angle", "0 deg"}, {"copy", false}});
        viewport_->fitAll();
        hold(2.0);
        keyShot("lid-lifted");
        undo_.undo();
        refresh();
        --stepNo;
    }
    caption(demoText("Итог: %1 операций в истории; параметры и эскизы можно менять — модель пересчитается")
                .arg(doc_.features().size()),
            0.5);
    for (V3d_TypeOfOrientation o : {V3d_XposYnegZpos, V3d_XnegYnegZpos, V3d_XnegYposZpos, V3d_XposYposZpos, V3d_XposYnegZpos}) {
        viewport_->setStandardView(o, true);
        waitAnimation();
        hold(0.6);
    }
    keyShot("final");
    // The parameter changes the design: a thicker wall, then back.
    caption(demoText("Параметр wall = 4 мм: оболочка пересчитывается вместе со всем, что после неё"), 0.4);
    runCommand(demoText("wall = 4 mm"), [&] { doc_.setParameter({"wall", "4 mm", core::ValueKind::Length, "pot wall"}); });
    {
        bool ok = true;
        for (const auto& f : doc_.features())
            if (model_.status(f.id).health == features::FeatureHealth::Error) ok = false;
        note(QString("   wall = 4 mm recompute: %1").arg(ok ? "ok" : "errors"));
        if (model_.bodies().size() == 2)
            note(QString("   wall = 4 mm: gap pot-lid %1 mm, interfere: %2")
                     .arg(kernel::distance(model_.bodies()[0], model_.bodies()[1]))
                     .arg(kernel::interferes(model_.bodies()[0], model_.bodies()[1]) ? "yes" : "no"));
    }
    hold(1.5);
    undo_.undo();
    refresh();
    viewport_->setCaption({});
    hold(0.5);

    // Files.
    io::saveDocument(doc_, (outDir + "/teapot3.mdl").toStdWString());
    for (const auto& b : model_.bodies()) {
        const std::string name = b.id == lid ? "teapot3-lid" : "teapot3-pot";
        for (const char* ext : {"stl", "step"}) {
            sdk::IExporter* e = plugins_.findExporter(ext);
            if (!e) continue;
            std::vector<kernel::Body> bodies = model_.bodies();
            for (auto& x : bodies) x.visible = x.id == b.id;
            std::vector<pluginhost::ExportMessage> messages;
            const QString path = outDir + "/" + QString::fromStdString(name) + "." + ext;
            if (!pluginhost::exportBodies(*e, bodies, name, path.toStdWString(), "{}", messages)) {
                note("FAIL export " + path);
                ++failures;
            }
        }
    }
    for (const auto& b : model_.bodies()) {
        const auto mp = kernel::massProperties(b);
        const auto tc = kernel::topology(b);
        note(QString("body %1 %2: volume %3 cm3, solids %4, faces %5, valid %6")
                 .arg(QString::fromStdString(b.id), QString::fromStdString(b.name))
                 .arg(mp.volume / 1000.0)
                 .arg(tc.solids)
                 .arg(tc.faces)
                 .arg(kernel::isValid(b) ? "yes" : "NO"));
    }
    if (model_.bodies().size() == 2) note(QString("gap pot-lid: %1 mm").arg(kernel::distance(model_.bodies()[0], model_.bodies()[1])));
    note(QString("features: %1, frames: %2").arg(doc_.features().size()).arg(video.frameCount()));
    video.close();
    note(failures ? QString("DEMO FAILED: %1").arg(failures) : QString("DEMO OK"));
    return failures;
}

}  // namespace modeler::app
