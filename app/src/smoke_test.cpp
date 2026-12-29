// `modeler --smoke-test`: drives the real main window through common user
// actions with synthetic input events and reports exceptions raised anywhere
// (including inside paint and mouse handlers). Exit code = number of failures.
// SPDX-License-Identifier: MIT
#include "app_errors.h"
#include "brand.h"
#include "command_panel.h"
#include "main_window.h"
#include "panel_kit.h"
#include "param_diagram.h"
#include "theme.h"
#include "smoke_kit.h"

#include "modeler/mesh/color.h"

#include <QApplication>
#include <QComboBox>
#include "plugin_dialog.h"
#include "settings_dialog.h"
#include "project_panel.h"
#include "render_panel.h"
#include "render_scenes.h"
#include "render_set.h"
#include "sketch_editor.h"
#include "sketch_panel.h"
#include "viewport.h"
#include "window_shot.h"

#include <BRepAdaptor_Surface.hxx>
#include <TopoDS.hxx>
#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>

#include <QListWidget>
#include <QSlider>
#include <QCoreApplication>
#include <QDir>
#include <QStackedWidget>
#include <QElapsedTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QGridLayout>
#include <QStatusBar>
#include <QTextStream>
#include <QThread>
#include <QWheelEvent>
#include <QToolButton>
#include <QAbstractButton>

#include <algorithm>
#include <cmath>
#include <functional>
#include <stdexcept>


namespace modeler::app {



int MainWindow::runSmokeTest() {
    interactive_ = false;
    // The test drives the window with events of its own (never spontaneous). The
    // real mouse and keyboard, of someone working on the same desktop, are kept
    // out: a cursor passing over the window made clicks and drags miss now and then.
    struct RealInputBlocker : QObject {
        bool eventFilter(QObject*, QEvent* e) override {
            if (!e->spontaneous()) return false;
            switch (e->type()) {
            case QEvent::MouseButtonPress: case QEvent::MouseButtonRelease: case QEvent::MouseButtonDblClick:
            case QEvent::MouseMove: case QEvent::Wheel: case QEvent::KeyPress: case QEvent::KeyRelease:
            case QEvent::HoverEnter: case QEvent::HoverLeave: case QEvent::HoverMove: case QEvent::Enter:
            case QEvent::Leave: case QEvent::ContextMenu: case QEvent::TabletPress: case QEvent::TabletMove:
            case QEvent::TabletRelease: case QEvent::TouchBegin: case QEvent::TouchUpdate: case QEvent::TouchEnd:
            case QEvent::NativeGesture:
                return true;
            default:
                return false;
            }
        }
    } realInputBlocker;
    qApp->installEventFilter(&realInputBlocker);
    int failures = 0;
    QTextStream out(stdout);

    auto pump = [&] {
        for (int i = 0; i < 3; ++i) {
            QCoreApplication::processEvents();
            viewport_->repaint();
        }
    };
    const QString shotDir = qEnvironmentVariable("MODELER_SMOKE_SHOTS");
    auto shot = [&](const char* name) {
        if (shotDir.isEmpty()) return;
        pump();
        QDir().mkpath(shotDir);
        saveWindowShot(this, shotDir + "/" + name + ".png");
    };
    auto shotWidget = [&](QWidget* w, const char* name) {
        if (shotDir.isEmpty()) return;
        for (int i = 0; i < 3; ++i) QCoreApplication::processEvents();
        QDir().mkpath(shotDir);
        w->grab().save(shotDir + "/" + name + ".png");
    };
    // NIVELEER_SMOKE_PARTS=interface,print runs only those parts; each part starts
    // on its own, so several copies can run side by side (scripts/smoke.sh).
    const QStringList parts = qEnvironmentVariable("NIVELEER_SMOKE_PARTS").split(',', Qt::SkipEmptyParts);
    QString part = "core";
    auto wanted = [&](const char* name) { return parts.isEmpty() || parts.contains(QLatin1String(name)); };
    int ran = 0;
    auto step = [&](const QString& name, const std::function<void()>& fn) {
        if (!parts.isEmpty() && !parts.contains(part)) return;
        ++ran;
        const int before = unhandledErrorCount();
        try {
            fn();
            pump();
        } catch (const std::exception& e) {
            ++failures;
            out << "FAIL " << name << ": " << e.what() << "\n";
            out.flush();
            return;
        }
        if (unhandledErrorCount() != before) {
            ++failures;
            out << "FAIL " << name << ": " << (unhandledErrorCount() - before) << " exception(s) in event handlers\n";
        } else {
            out << "ok   " << name << "\n";
        }
        out.flush();
    };

    auto mouse = [&](QEvent::Type t, QPointF p, Qt::MouseButton b, Qt::MouseButtons bs,
                     Qt::KeyboardModifiers m = Qt::NoModifier) {
        QMouseEvent ev(t, p, viewport_->mapToGlobal(p), b, bs, m);
        QCoreApplication::sendEvent(viewport_, &ev);
    };
    auto hover = [&](QPointF p) {
        mouse(QEvent::MouseMove, p, Qt::NoButton, Qt::NoButton);
        pump();
    };
    auto click = [&](QPointF p, Qt::KeyboardModifiers m = Qt::NoModifier) {
        hover(p);
        mouse(QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton, m);
        mouse(QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton, m);
        pump();
    };
    auto drag = [&](Qt::MouseButton b, QPointF from, QPointF to, Qt::KeyboardModifiers m = Qt::NoModifier) {
        mouse(QEvent::MouseButtonPress, from, b, b, m);
        for (int i = 1; i <= 10; ++i) {
            mouse(QEvent::MouseMove, from + (to - from) * (i / 10.0), Qt::NoButton, b, m);
            pump();
        }
        mouse(QEvent::MouseButtonRelease, to, b, Qt::NoButton, m);
        pump();
    };
    auto wheel = [&](QPointF p, int clicks) {
        for (int i = 0; i < std::abs(clicks); ++i) {
            QWheelEvent ev(p, viewport_->mapToGlobal(p), QPoint(), QPoint(0, clicks > 0 ? 120 : -120), Qt::NoButton,
                           Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(viewport_, &ev);
            pump();
        }
    };
    auto grid = [&](const std::function<void(QPointF)>& fn) {
        for (int y = 1; y < 6; ++y)
            for (int x = 1; x < 8; ++x) fn(QPointF(viewport_->width() * x / 8.0, viewport_->height() * y / 6.0));
    };
    auto center = [&] { return QPointF(viewport_->width() / 2.0, viewport_->height() / 2.0); };
    auto navigate = [&] {
        const QPointF c = center();
        wheel(c, 5);
        wheel(c, -12);
        drag(Qt::MiddleButton, c, c + QPointF(80, 40));
        drag(Qt::RightButton, c, c + QPointF(-120, 60));
        drag(Qt::MiddleButton, c, c + QPointF(60, -90), Qt::ShiftModifier);
    };
    auto views = [&] {
        for (auto o : {V3d_Zpos, V3d_Yneg, V3d_Xpos, V3d_XposYnegZpos}) viewport_->setStandardView(o);
        viewport_->fitAll();
    };
    auto requireOk = [&](const std::string& featureId) {
        auto st = model_.status(featureId);
        if (st.health == features::FeatureHealth::Error) throw std::runtime_error("feature error: " + st.message);
    };

    pump();
    step("empty scene: views", views);
    step("empty scene: navigation", navigate);
    step("empty scene: click", [&] { click(center()); });
    step("empty scene: extreme zoom", [&] {
        wheel(center(), 60);
        wheel(center(), -150);
        viewport_->fitAll();
    });

    std::string box;
    step("create box", [&] {
        runCommand("Box", [&] { box = doc_.addFeature("box", {{"width", "20"}, {"depth", "20"}, {"height", "20"}}); });
        requireOk(box);
        if (model_.bodies().size() != 1) throw std::runtime_error("expected one body");
    });
    step("views with a body", views);
    step("navigation with a body", navigate);
    step("hover over the scene", [&] { grid(hover); });

    for (auto [filter, name] : {std::pair{SelectionFilter::Body, "bodies"}, std::pair{SelectionFilter::Face, "faces"},
                                std::pair{SelectionFilter::Edge, "edges"}}) {
        step(QString("select %1").arg(name), [&, filter = filter] {
            viewport_->setSelectionFilter(filter);
            pump();
            grid([&](QPointF p) { click(p); });
            grid([&](QPointF p) { click(p, Qt::ControlModifier); });
            viewport_->clearSelection();
        });
    }

    step("pick a body and a face", [&] {
        viewport_->setStandardView(V3d_XposYnegZpos);
        for (auto f : {SelectionFilter::Body, SelectionFilter::Face}) {
            viewport_->setSelectionFilter(f);
            pump();
            click(center());
            const auto sel = viewport_->selection();
            if (sel.size() != 1) throw std::runtime_error("click at the center selected " + std::to_string(sel.size()));
            if (f == SelectionFilter::Face && sel[0].name.empty()) throw std::runtime_error("picked face has no name");
        }
        viewport_->clearSelection();
    });

    step("pick an edge and fillet it", [&] {
        viewport_->setSelectionFilter(SelectionFilter::Edge);
        viewport_->setStandardView(V3d_XposYnegZpos);
        pump();
        std::string edge, body;
        // Scan a fine grid until a click lands on an edge.
        for (int y = 1; y < 30 && edge.empty(); ++y)
            for (int x = 1; x < 30 && edge.empty(); ++x) {
                click(QPointF(viewport_->width() * x / 30.0, viewport_->height() * y / 30.0));
                for (const auto& s : viewport_->selection())
                    if (!s.name.empty()) {
                        edge = s.name;
                        body = s.bodyId;
                    }
            }
        if (edge.empty()) throw std::runtime_error("no edge could be picked in the viewport");
        // Through the command panel, as a user would: the picked edge fills the form.
        const std::size_t before = doc_.features().size();
        createEdgeFeature("fillet");
        if (!commandActive()) throw std::runtime_error("fillet panel did not open");
        core::Json p;
        QString err;
        if (!panel_->currentParams(p, err)) throw std::runtime_error(err.toStdString());
        if (p["edges"] != core::Json::array({body + "|" + edge}) || p["body"] != body)
            throw std::runtime_error("panel did not take the picked edge: " + p.dump());
        updatePreview();
        if (!viewport_->hasPreview()) throw std::runtime_error("no preview for the fillet");
        shot("fillet-preview");
        acceptCommand();
        if (commandActive() || doc_.features().size() != before + 1) throw std::runtime_error("fillet was not applied");
        requireOk(doc_.features().back().id);
        if (viewport_->hasPreview()) throw std::runtime_error("preview left behind");
    });

    step("command panel: cancel leaves the design unchanged", [&] {
        const std::size_t before = doc_.features().size();
        createPrimitive("sphere");
        updatePreview();
        if (!viewport_->hasPreview()) throw std::runtime_error("no preview for the sphere");
        endCommand();
        if (doc_.features().size() != before || viewport_->hasPreview()) throw std::runtime_error("cancel failed");
    });

    step("extreme zoom in and out", [&] {
        const QPointF c = center();
        wheel(c, 60);
        wheel(QPointF(5, 5), 60);
        wheel(c, -150);
        drag(Qt::RightButton, c, c + QPointF(200, 150));
        viewport_->fitAll();
    });

    step("minimize, restore, tiny window", [&] {
        const QRect geo = geometry();
        showMinimized();
        pump();
        navigate();
        showNormal();
        pump();
        resize(minimumSizeHint());
        pump();
        viewport_->resize(0, 0);
        pump();
        views();
        navigate();
        setGeometry(geo);
        pump();
        views();
    });

    step("orbiting in several drags accumulates", [&] {
        viewport_->setStandardView(V3d_XposYnegZpos);
        pump();
        const QPointF c = center();
        const gp_Dir d0 = viewport_->viewDirection();
        drag(Qt::RightButton, c, c + QPointF(150, 0));
        const gp_Dir d1 = viewport_->viewDirection();
        if (d1.Angle(d0) < 0.2) throw std::runtime_error("first drag did not rotate");
        // The second drag starts with a tiny move: the view must stay near d1.
        mouse(QEvent::MouseButtonPress, c, Qt::RightButton, Qt::RightButton);
        mouse(QEvent::MouseMove, c + QPointF(8, 0), Qt::NoButton, Qt::RightButton);
        pump();
        const gp_Dir d2 = viewport_->viewDirection();
        mouse(QEvent::MouseButtonRelease, c + QPointF(8, 0), Qt::RightButton, Qt::NoButton);
        pump();
        if (d2.Angle(d1) > 0.15)
            throw std::runtime_error("second drag jumped back: " + std::to_string(d2.Angle(d1)) + " rad from the "
                                     "end of the first, " + std::to_string(d2.Angle(d0)) + " rad from the start");

        // Real mice deliver bursts of events between frames: no repaint between
        // the moves, and the next drag begins right after the release.
        auto burstDrag = [&](QPointF from, QPointF to) {
            mouse(QEvent::MouseButtonPress, from, Qt::RightButton, Qt::RightButton);
            for (int i = 1; i <= 20; ++i)
                mouse(QEvent::MouseMove, from + (to - from) * (i / 20.0), Qt::NoButton, Qt::RightButton);
            mouse(QEvent::MouseButtonRelease, to, Qt::RightButton, Qt::NoButton);
        };
        const gp_Dir e0 = viewport_->viewDirection();
        burstDrag(c, c + QPointF(120, 0));
        burstDrag(c, c + QPointF(120, 0));  // no frame in between
        pump();
        const gp_Dir e2 = viewport_->viewDirection();
        burstDrag(c, c + QPointF(120, 0));
        pump();
        const gp_Dir e3 = viewport_->viewDirection();
        out << "     orbit burst: " << e2.Angle(e0) << " rad after two drags, " << e3.Angle(e2) << " rad step\n";
        if (e3.Angle(e2) < 0.2) throw std::runtime_error("third drag did not rotate further");
        if (e2.Angle(e0) < 1.6 * e3.Angle(e2))
            throw std::runtime_error("two quick drags rotated like one: the first was lost");
    });

    auto waitAnimation = [&] {
        for (int i = 0; i < 200 && viewport_->isAnimating(); ++i) {
            pump();
            QThread::msleep(10);
        }
    };
    auto navClick = [&](QPointF p) {
        mouse(QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton);
        mouse(QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton);
        pump();
        waitAnimation();
    };
    auto expectDir = [&](const gp_Dir& want, const char* what) {
        const gp_Dir d = viewport_->viewDirection();
        if (d.Angle(want) > 0.05)
            throw std::runtime_error(std::string(what) + ": view direction (" + std::to_string(d.X()) + ", " +
                                     std::to_string(d.Y()) + ", " + std::to_string(d.Z()) + ")");
    };

    step("axis navigator aligns, flips and orbits", [&] {
        viewport_->setStandardView(V3d_XposYnegZpos);
        pump();
        navClick(viewport_->navigatorBallPos(gp_Dir(1, 0, 0)));
        expectDir(gp_Dir(-1, 0, 0), "click on +X");
        navClick(viewport_->navigatorBallPos(gp_Dir(1, 0, 0)));
        expectDir(gp_Dir(1, 0, 0), "second click on +X");
        navClick(viewport_->navigatorBallPos(gp_Dir(0, 0, 1)));
        expectDir(gp_Dir(0, 0, -1), "click on +Z");
        viewport_->setStandardView(V3d_XposYnegZpos);
        pump();
        navClick(viewport_->navigatorBallPos(gp_Dir(0, -1, 0)));
        expectDir(gp_Dir(0, 1, 0), "click on -Y");

        // Dragging from a ball orbits instead of aligning.
        viewport_->setStandardView(V3d_XposYnegZpos);
        pump();
        const gp_Dir d0 = viewport_->viewDirection();
        viewport_->clearSelection();
        const QPointF from = viewport_->navigatorBallPos(gp_Dir(0, 0, 1));
        drag(Qt::LeftButton, from, from + QPointF(-80, 30));
        const gp_Dir d1 = viewport_->viewDirection();
        if (d1.Angle(d0) < 0.2) throw std::runtime_error("navigator drag did not orbit");
        if (viewport_->viewUp().Z() < 0.0) throw std::runtime_error("turntable orbit turned the model upside down");
        if (!viewport_->selection().empty()) throw std::runtime_error("navigator drag selected something");
    });

    step("turntable orbit keeps the floor level", [&] {
        viewport_->setStandardView(V3d_XposYnegZpos);
        pump();
        const QPointF c = center();
        for (int i = 0; i < 4; ++i) drag(Qt::RightButton, c, c + QPointF(140, 0));
        const gp_Dir up = viewport_->viewUp(), dir = viewport_->viewDirection();
        const gp_Dir right = dir.Crossed(up);
        if (std::abs(right.Z()) > 0.02)
            throw std::runtime_error("horizon tilted: right.z = " + std::to_string(right.Z()));
    });

    step("wireframe on/off", [&] {
        viewport_->setWireframe(true);
        pump();
        navigate();
        viewport_->setWireframe(false);
    });

    step("boolean cut and split", [&] {
        std::string cyl, cut, split;
        runCommand("Cylinder", [&] {
            cyl = doc_.addFeature("cylinder", {{"center", core::Json::array({"10", "10", "-5"})}, {"radius", "4"},
                                               {"height", "30"}});
            cut = doc_.addFeature("combine",
                                  {{"target", box}, {"tools", core::Json::array({cyl})}, {"operation", "cut"}});
            split = doc_.addFeature("split_body", {{"target", box},
                                                   {"origin", core::Json::array({"0", "0", "10"})},
                                                   {"normal", core::Json::array({"0", "0", "1"})}});
        });
        requireOk(cut);
        requireOk(split);
        if (model_.bodies().size() != 2) throw std::runtime_error("expected two bodies after split");
        views();
        navigate();
    });

    step("timeline: roll back, suppress, undo, redo", [&] {
        runCommand("Marker", [&] { doc_.setMarker(1); });
        runCommand("Marker", [&] { doc_.setMarker(doc_.features().size()); });
        runCommand("Suppress", [&] { doc_.setSuppressed(box, true); });
        navigate();
        while (undo_.canUndo()) {
            undo_.undo();
            refresh();
        }
        while (undo_.canRedo()) {
            undo_.redo();
            refresh();
        }
    });

    step("command panel: create bodies and cut by clicking them", [&] {
        auto create = [&](const std::string& type) {
            createPrimitive(type);
            updatePreview();
            acceptCommand();
            return doc_.features().back().id;
        };
        const std::string sphere = create("sphere");
        const std::string cyl = create("cylinder");
        requireOk(sphere);
        requireOk(cyl);
        const std::size_t bodiesBefore = model_.bodies().size();

        viewport_->clearSelection();
        createCombine("cut");
        if (panel_->activePick() != CommandPanel::Pick::Body) throw std::runtime_error("target field not active");
        viewport_->setSelection({PickedItem{sphere, {}, {}}});  // as if the sphere was clicked
        if (panel_->activePick() != CommandPanel::Pick::Bodies) throw std::runtime_error("did not advance to tools");
        viewport_->setSelection({PickedItem{cyl, {}, {}}});
        core::Json p;
        QString err;
        if (!panel_->currentParams(p, err)) throw std::runtime_error(err.toStdString());
        if (p["target"] != sphere || p["tools"] != core::Json::array({cyl}) || p["operation"] != "cut")
            throw std::runtime_error("unexpected combine params: " + p.dump());
        updatePreview();
        if (!viewport_->hasPreview()) throw std::runtime_error("no preview for the cut");
        shot("cut-preview");
        acceptCommand();
        requireOk(doc_.features().back().id);
        if (model_.bodies().size() != bodiesBefore - 1) throw std::runtime_error("tool body was not consumed");
    });

    step("primitive: drag handles and sliders change sizes", [&] {
        viewport_->setStandardView(V3d_XposYnegZpos);
        createPrimitive("box");
        updatePreview();
        pump();
        viewport_->fitAll();
        pump();
        shot("box-handles");
        QPointF grab, dir;
        if (!viewport_->handleScreenAxis("width", grab, dir)) throw std::runtime_error("no width handle");
        if (!viewport_->handleScreenAxis("height", grab, dir)) throw std::runtime_error("no height handle");
        viewport_->handleScreenAxis("width", grab, dir);
        const double w0 = panel_->lengthValue("width").value_or(-1);
        mouse(QEvent::MouseButtonPress, grab, Qt::LeftButton, Qt::LeftButton);
        if (!viewport_->isDraggingHandle()) throw std::runtime_error("press on the width arrow did not grab it");
        for (int i = 1; i <= 10; ++i)
            mouse(QEvent::MouseMove, grab + dir * (6.0 * i), Qt::NoButton, Qt::LeftButton);
        mouse(QEvent::MouseButtonRelease, grab + dir * 60.0, Qt::LeftButton, Qt::NoButton);
        pump();
        const double w1 = panel_->lengthValue("width").value_or(-1);
        out << "     width " << w0 << " -> " << w1 << " mm after a 60 px drag\n";
        if (!(w1 > w0 + 1.0)) throw std::runtime_error("dragging the width arrow did not grow the box");
        if (!viewport_->selection().empty()) throw std::runtime_error("handle drag selected something");
        shot("box-dragged");

        // Pulling inwards past zero stops at a small positive size.
        viewport_->handleScreenAxis("height", grab, dir);
        mouse(QEvent::MouseButtonPress, grab, Qt::LeftButton, Qt::LeftButton);
        mouse(QEvent::MouseMove, grab - dir * 2000.0, Qt::NoButton, Qt::LeftButton);
        mouse(QEvent::MouseButtonRelease, grab - dir * 2000.0, Qt::LeftButton, Qt::NoButton);
        const double h = panel_->lengthValue("height").value_or(-1);
        if (!(h > 0.0)) throw std::runtime_error("height went to " + std::to_string(h));

        panel_->setLengthValue("depth", 35.0);
        updatePreview();
        core::Json p;
        QString err;
        if (!panel_->currentParams(p, err) || p["depth"] != "35 mm")
            throw std::runtime_error("depth field: " + p.dump());
        acceptCommand();
        requireOk(doc_.features().back().id);
        const auto* f = doc_.feature(doc_.features().back().id);
        if (!f || f->params["depth"] != "35 mm") throw std::runtime_error("accepted params lost the new depth");

        createPrimitive("cylinder");
        updatePreview();
        if (!viewport_->handleScreenAxis("radius", grab, dir)) throw std::runtime_error("no cylinder radius handle");
        endCommand();
        QPointF unused;
        if (viewport_->handleScreenAxis("radius", grab, unused)) throw std::runtime_error("handles left after cancel");
    });

    step("command panel: edit a feature", [&] {
        const std::string id = doc_.features().front().id;
        editFeature(id);
        if (!commandActive()) throw std::runtime_error("edit panel did not open");
        updatePreview();
        acceptCommand();
        requireOk(id);
    });

    step("right click opens no menu during tests, selection info works", [&] {
        viewport_->setSelectionFilter(SelectionFilter::Edge);
        grid([&](QPointF p) { click(p); });
        showSelectionInfo();
        viewport_->setSelectionFilter(SelectionFilter::Face);
        grid([&](QPointF p) { click(p, Qt::ControlModifier); });
        showSelectionInfo();
        viewport_->setSelectionFilter(SelectionFilter::Body);
    });

    step("sketch: draw a rectangle with the mouse, dimension it, finish", [&] {
        modified_ = false;
        newDocument();
        viewport_->setStandardView(V3d_Zpos);
        startSketchEditing({}, "XY", "0 mm");
        pump();
        if (!sketchActive()) throw std::runtime_error("sketch mode did not start");
        sketchPanel_->toolAction(SketchEditor::Tool::Rectangle)->trigger();
        if (sketchEditor_->tool() != SketchEditor::Tool::Rectangle) throw std::runtime_error("rectangle tool not active");
        click(sketchEditor_->screenPos(0, 0));
        hover(sketchEditor_->screenPos(30, 20));
        shot("sketch-rectangle-sizes");
        click(sketchEditor_->screenPos(30, 20));
        const auto& sk = sketchEditor_->sketch();
        {
            int lengths = 0;
            for (const auto& k : sk.constraints)
                if (k.type == "length") ++lengths;
            if (lengths != 2) throw std::runtime_error("a rectangle drawn with the mouse got no width and height dimensions");
        }
        if (sk.curves.size() != 4) throw std::runtime_error("rectangle has " + std::to_string(sk.curves.size()) + " curves");
        shot("sketch-rectangle");
        // Width dimension on the bottom line: pick it by clicking its middle.
        sketchPanel_->toolAction(SketchEditor::Tool::Select)->trigger();
        std::string bottom;
        for (const auto& c : sk.curves) {
            const auto* a = sk.point(c.a);
            const auto* b = sk.point(c.b);
            if (a && b && std::abs(a->y) < 1e-6 && std::abs(b->y) < 1e-6) bottom = c.id;
        }
        if (bottom.empty()) throw std::runtime_error("no bottom line at y = 0");
        sketchEditor_->setSelection({bottom});
        const QString err = sketchEditor_->dimensionSelection("40 mm");
        if (!err.isEmpty()) throw std::runtime_error(err.toStdString());
        out << "     degrees of freedom left: " << sketchEditor_->solveResult().degreesOfFreedom << "\n";
        shot("sketch-dimensioned");
        sketchPanel_->finishAction()->trigger();
        pump();
        if (sketchActive()) throw std::runtime_error("finish did not leave the sketch");
        const std::string sid = doc_.features().back().id;
        requireOk(sid);
        const features::SketchObject* so = model_.sketch(sid);
        if (!so || so->shapes.profiles.size() != 1) throw std::runtime_error("expected one profile");
    });

    step("extrude the profile, then cut a hole and shell", [&] {
        const std::string sid = doc_.features().back().id;
        const features::SketchObject* so = model_.sketch(sid);
        if (!so) throw std::runtime_error("no sketch");
        const std::string key = so->shapes.profiles.front().key;
        actions_["extrude"]->trigger();
        if (!commandActive()) throw std::runtime_error("extrude did not start");
        viewport_->setSelection({PickedItem{sid, key, so->shapes.profiles.front().face}});
        panel_->setLengthValue("distance", 15.0);
        updatePreview();
        viewport_->setStandardView(V3d_XposYnegZpos);
        viewport_->fitAll();
        QPointF grab, dir;
        if (!viewport_->handleScreenAxis("distance", grab, dir)) throw std::runtime_error("no distance arrow");
        shot("extrude-preview");
        acceptCommand();
        requireOk(doc_.features().back().id);
        if (model_.bodies().size() != 1) throw std::runtime_error("extrude made no body");
        const double v = kernel::massProperties(model_.bodies().front()).volume;
        out << "     extruded volume " << v << " mm3\n";
        if (std::abs(v - 40 * 20 * 15) > 1.0) throw std::runtime_error("unexpected volume");

        // Shell: open the top face.
        const kernel::Body& body = model_.bodies().front();
        std::string top;
        for (const auto& n : kernel::faceNames(body))
            if (n.find(":end") != std::string::npos) top = n;
        if (top.empty()) throw std::runtime_error("no top face name");
        runCommand(tr("Shell"), [&] {
            doc_.addFeature("shell", {{"body", body.id}, {"faces", core::Json::array({top})}, {"thickness", "2 mm"}});
        });
        requireOk(doc_.features().back().id);
        shot("shelled");
        undoAct_->trigger();
        pump();
        if (model_.bodies().empty()) throw std::runtime_error("undo lost the body");
    });

    step("STEP export and import through the plugin", [&] {
        sdk::IExporter* exporter = plugins_.findExporter("step");
        if (!exporter) throw std::runtime_error("STEP plugin not loaded");
        const QString path = QDir::temp().filePath("modeler-smoke.step");
        std::vector<pluginhost::ExportMessage> msgs;
        if (!pluginhost::exportBodies(*exporter, model_.bodies(), "smoke", path.toStdWString(), "{}", msgs))
            throw std::runtime_error("STEP export failed");
        const std::size_t before = model_.bodies().size();
        if (!importFromFile(path)) throw std::runtime_error("STEP import failed");
        requireOk(doc_.features().back().id);
        if (model_.bodies().size() != before * 2) throw std::runtime_error("imported body count is wrong");
        QFile::remove(path);
    });

    step("sketch: a 3-point arc passes through its third point", [&] {
        modified_ = false;
        newDocument();
        viewport_->setStandardView(V3d_Zpos);
        for (const double side : {1.0, -1.0}) {
            startSketchEditing({}, "XY", "0 mm");
            pump();
            sketchPanel_->toolAction(SketchEditor::Tool::Arc)->trigger();
            click(sketchEditor_->screenPos(0, 10));
            click(sketchEditor_->screenPos(0, -10));
            click(sketchEditor_->screenPos(10 * side, 0));  // right, then left of the chord
            const auto& sk = sketchEditor_->sketch();
            const sketch::Curve* arc = nullptr;
            for (const auto& c : sk.curves)
                if (c.type == sketch::CurveType::Arc) arc = &c;
            if (!arc) throw std::runtime_error("no arc");
            // The midpoint of the arc (CCW from a to b) must be on the clicked side.
            const auto* c = sk.point(arc->c);
            const auto* a = sk.point(arc->a);
            const auto* b = sk.point(arc->b);
            double a0 = std::atan2(a->y - c->y, a->x - c->x), a1 = std::atan2(b->y - c->y, b->x - c->x);
            if (a1 <= a0) a1 += 2 * M_PI;
            const double mid = (a0 + a1) / 2;
            const double r = std::hypot(a->x - c->x, a->y - c->y);
            const double mx = c->x + r * std::cos(mid);
            if (mx * side < 5) throw std::runtime_error("arc bulges to the wrong side: " + std::to_string(mx));
            cancelSketch();
            pump();
        }
    });

    // Several items at once: clicks add profiles, dragging a profile extrudes,
    // a box selects bodies, the move arrows sit on the bodies, a filleted edge
    // can be dragged, and the side panel never resizes the view.
    step("group selection, grips and handles", [&] {
        modified_ = false;
        newDocument();
        sketch::Sketch sk;
        for (const double x0 : {-30.0, 10.0}) {
            auto a = sk.addPoint(x0, -10), b = sk.addPoint(x0 + 20, -10), c = sk.addPoint(x0 + 20, 10),
                 d = sk.addPoint(x0, 10);
            sk.addLine(a, b), sk.addLine(b, c), sk.addLine(c, d), sk.addLine(d, a);
        }
        std::string sid;
        runCommand("Sketch", [&] { sid = doc_.addFeature("sketch", {{"plane", "XY"}, {"sketch", sk.toJson()}}); });
        requireOk(sid);
        viewport_->setStandardView(V3d_Zpos);
        viewport_->fitAll();
        pump();
        const int width = viewport_->width();
        auto screen = [&](double x, double y, double z) { return viewport_->worldToScreen(gp_Pnt(x, y, z)); };

        actions_["extrude"]->trigger();
        pump();
        if (!commandActive()) throw std::runtime_error("extrude did not start");
        if (viewport_->width() != width) throw std::runtime_error("the view changed width when the panel opened");
        click(screen(-20, 0, 0));
        click(screen(20, 0, 0));  // no Ctrl: adds the second profile
        core::Json p;
        QString err;
        if (!panel_->currentParams(p, err)) throw std::runtime_error(err.toStdString());
        if (p["profiles"].size() != 2) throw std::runtime_error("clicks did not collect two profiles: " + p.dump());
        updatePreview();

        // Drag the profile itself upwards (seen from the side).
        viewport_->setStandardView(V3d_Yneg);
        viewport_->fitAll();
        pump();
        const double before = *panel_->lengthValue("distance");
        drag(Qt::LeftButton, screen(25, 0, 0), screen(25, 0, 0) + QPointF(0, -80));
        const double after = *panel_->lengthValue("distance");
        out << "     distance " << before << " -> " << after << " mm after dragging the profile\n";
        if (!(after > before + 2)) throw std::runtime_error("dragging the profile did not extrude it");
        if (panel_->lengthValue("distance") && !panel_->currentParams(p, err)) throw std::runtime_error("bad params");
        if (p["profiles"].size() != 2) throw std::runtime_error("dragging lost a profile");
        shot("extrude-grip");
        acceptCommand();
        pump();
        if (model_.bodies().size() != 2) throw std::runtime_error("expected two extruded bodies");
        if (viewport_->width() != width) throw std::runtime_error("the view changed width when the panel closed");
        // The used sketch hides, and comes back while a command asks for profiles.
        if (viewport_->showsSketch(sid)) throw std::runtime_error("the used sketch is still shown");
        actions_["extrude"]->trigger();
        pump();
        if (!viewport_->showsSketch(sid)) throw std::runtime_error("the used sketch is not shown for picking profiles");
        endCommand();
        pump();
        if (viewport_->showsSketch(sid)) throw std::runtime_error("the used sketch did not hide again");

        // Box selection of both bodies, starting on empty space.
        viewport_->setStandardView(V3d_Zpos);
        viewport_->fitAll();
        actions_["select-body"]->trigger();
        pump();
        drag(Qt::LeftButton, screen(-45, 25, 0), screen(45, -25, 0));
        if (viewport_->selection().size() != 2)
            throw std::runtime_error("box selection picked " + std::to_string(viewport_->selection().size()) + " bodies");

        // Move: the arrows start at the middle of the bodies, not at the origin.
        viewport_->setStandardView(V3d_XposYnegZpos);
        viewport_->fitAll();
        pump();
        actions_["move"]->trigger();
        pump();
        QPointF grab, dir;
        if (!viewport_->handleScreenAxis("translate.x", grab, dir)) throw std::runtime_error("no move arrow");
        const double h = after;
        const QPointF mid = screen(0, 0, h / 2);
        const double off = std::hypot(grab.x() - mid.x(), grab.y() - mid.y());
        out << "     move arrow " << off << " px from the middle of the bodies\n";
        if (off > 60) throw std::runtime_error("the move arrows are far from the bodies");
        endCommand();
        pump();

        // Fillet edges of both bodies, then drag the second edge.
        std::vector<PickedItem> edges;
        for (const auto& b : model_.bodies()) {
            std::string best;
            double bestZ = -1e9, bestX = -1e9;
            for (const auto& e : kernel::edgeNames(b)) {
                auto c = kernel::edgeCorner(b, e);
                if (!c || c->inward.z > -0.5 || c->point.z < bestZ - 1e-6) continue;
                if (c->point.z > bestZ + 1e-6 || c->point.x > bestX) bestZ = c->point.z, bestX = c->point.x, best = e;
            }
            edges.push_back({b.id, best, kernel::findByName(b, best)});
        }
        actions_["select-edge"]->trigger();
        viewport_->setSelection(edges);
        createEdgeFeature("fillet");
        pump();
        if (!panel_->currentParams(p, err)) throw std::runtime_error(err.toStdString());
        if (p["edges"].size() != 2) throw std::runtime_error("fillet did not take edges of both bodies: " + p.dump());
        updatePreview();
        if (panel_->statusText().contains(QChar(0x26A0))) throw std::runtime_error(panel_->statusText().toStdString());
        const kernel::Body& second = model_.bodies()[1];
        auto corner = kernel::edgeCorner(second, edges[1].name);
        if (!corner) throw std::runtime_error("no corner");
        const gp_Pnt e0(corner->point.x, corner->point.y, corner->point.z);
        const gp_Pnt e1 = e0.Translated(gp_Vec(corner->inward.x, corner->inward.y, corner->inward.z) * 6.0);
        const double r0 = *panel_->lengthValue("radius");
        drag(Qt::LeftButton, viewport_->worldToScreen(e0), viewport_->worldToScreen(e1));
        const double r1 = *panel_->lengthValue("radius");
        out << "     fillet radius " << r0 << " -> " << r1 << " mm after dragging an edge\n";
        if (!(r1 > r0 + 0.5)) throw std::runtime_error("dragging the edge did not change the radius");
        shot("fillet-grip");
        acceptCommand();
        pump();
        requireOk(doc_.features().back().id);

        // Delete removes the selected bodies (a feature in the history).
        actions_["select-body"]->trigger();
        viewport_->setSelection({PickedItem{model_.bodies()[0].id, {}, {}}, PickedItem{model_.bodies()[1].id, {}, {}}});
        actions_["remove"]->trigger();
        pump();
        if (!model_.bodies().empty()) throw std::runtime_error("remove left bodies");
        undoAct_->trigger();
        pump();
        if (model_.bodies().size() != 2) throw std::runtime_error("undo did not bring the bodies back");
    });

    // Project body edges, then trim, extend and offset with the mouse.
    step("sketch: project, trim, extend, offset", [&] {
        modified_ = false;
        newDocument();
        std::string b;
        runCommand("Box", [&] { b = doc_.addFeature("box", {{"width", "20"}, {"depth", "20"}, {"height", "5"}}); });
        pump();
        requireOk(b);
        viewport_->setStandardView(V3d_Zpos);
        startSketchEditing({}, "XY", "10 mm");
        pump();
        viewport_->fitAll();
        pump();
        auto count = [&] { return sketchEditor_->sketch().curves.size(); };
        auto pt = [&](const std::string& id) { return sketchEditor_->sketch().point(id); };

        sketchPanel_->toolAction(SketchEditor::Tool::Project)->trigger();
        pump();
        const size_t c0 = count();
        click(viewport_->worldToScreen(gp_Pnt(10, 10, 5)));
        if (count() != c0 + 4) throw std::runtime_error("projecting the top face gave " + std::to_string(count() - c0) + " curves");

        // A line across the square, trimmed right of it.
        sketchPanel_->toolAction(SketchEditor::Tool::Line)->trigger();
        click(sketchEditor_->screenPos(-10, 10));
        click(sketchEditor_->screenPos(30, 10));
        sketchEditor_->finishCurrent();
        const std::string across = sketchEditor_->sketch().curves.back().id;
        sketchPanel_->toolAction(SketchEditor::Tool::Trim)->trigger();
        click(sketchEditor_->screenPos(25, 10));
        const auto* l = sketchEditor_->sketch().curve(across);
        if (!l) throw std::runtime_error("trim removed the whole line");
        const double xEnd = std::max(pt(l->a)->x, pt(l->b)->x);
        out << "     trimmed line ends at x = " << xEnd << "\n";
        if (std::abs(xEnd - 20) > 1e-6) throw std::runtime_error("trim did not stop at the square");

        // A short line below the square, extended up to it.
        sketchPanel_->toolAction(SketchEditor::Tool::Line)->trigger();
        click(sketchEditor_->screenPos(5, -20));
        click(sketchEditor_->screenPos(5, -10));
        sketchEditor_->finishCurrent();
        const std::string shortLine = sketchEditor_->sketch().curves.back().id;
        sketchPanel_->toolAction(SketchEditor::Tool::Extend)->trigger();
        click(sketchEditor_->screenPos(5, -13));
        const auto* e = sketchEditor_->sketch().curve(shortLine);
        const double yEnd = std::max(pt(e->a)->y, pt(e->b)->y);
        out << "     extended line ends at y = " << yEnd << "\n";
        if (std::abs(yEnd) > 1e-6) throw std::runtime_error("extend did not reach the square");

        // Offset the projected square outwards by dragging the mouse.
        sketchPanel_->toolAction(SketchEditor::Tool::Offset)->trigger();
        const size_t c1 = count();
        click(sketchEditor_->screenPos(10, 20));
        hover(sketchEditor_->screenPos(10, 23));
        shot("sketch-offset");
        click(sketchEditor_->screenPos(10, 23));
        if (count() != c1 + 4) throw std::runtime_error("offset made " + std::to_string(count() - c1) + " curves");
        double minY = 1e9, maxY = -1e9;
        for (const auto& id : sketchEditor_->selection())
            if (const auto* c = sketchEditor_->sketch().curve(id))
                for (const auto& p : {c->a, c->b}) minY = std::min(minY, pt(p)->y), maxY = std::max(maxY, pt(p)->y);
        out << "     offset square spans y " << minY << " .. " << maxY << "\n";
        if (!(maxY > 20.5) || std::abs((maxY - 20) + minY) > 1e-6)
            throw std::runtime_error("offset square is not around the original");
        shot("sketch-modify");
        cancelSketch();
        pump();
    });

    step("surfaces: extrude an edge into a sheet and thicken it", [&] {
        modified_ = false;
        newDocument();
        std::string b;
        runCommand("Box", [&] { b = doc_.addFeature("box", {{"width", "20"}, {"depth", "20"}, {"height", "5"}}); });
        pump();
        requireOk(b);
        // An edge of the top face, selected as a click would.
        const kernel::Body* box = model_.body(b);
        if (!box) throw std::runtime_error("no box");
        std::string edgeName;
        for (const auto& n : kernel::edgeNames(*box))
            if (edgeName.empty() && n.find(":zmax") != std::string::npos) edgeName = n;
        if (edgeName.empty()) throw std::runtime_error("no top edge name");
        viewport_->setSelectionFilter(SelectionFilter::Edge);
        viewport_->setSelection({PickedItem{b, edgeName, kernel::findByName(*box, edgeName)}});
        const std::string edge = b + "|" + edgeName;
        actions_["surface_extrude"]->trigger();
        if (!commandActive()) throw std::runtime_error("surface extrude did not start");
        core::Json p;
        QString err;
        if (!panel_->currentParams(p, err)) throw std::runtime_error(err.toStdString());
        if (p["curves"] != core::Json::array({edge})) throw std::runtime_error("panel did not take the edge: " + p.dump());
        panel_->setLengthValue("distance", 12.0);
        updatePreview();
        shot("surface-extrude-preview");
        acceptCommand();
        const std::string sid = doc_.features().back().id;
        requireOk(sid);
        const kernel::Body* sheet = model_.body(sid);
        if (!sheet || !kernel::isSurface(*sheet)) throw std::runtime_error("surface extrude made no sheet");

        viewport_->setSelectionFilter(SelectionFilter::Body);
        viewport_->setSelection({PickedItem{sid, "", sheet->shape}});
        const auto keys = actionsForSelection();
        if (std::find(keys.begin(), keys.end(), QString("thicken")) == keys.end())
            throw std::runtime_error("selection panel offers no thicken for a sheet");
        actions_["thicken"]->trigger();
        if (!commandActive()) throw std::runtime_error("thicken did not start");
        acceptCommand();
        requireOk(doc_.features().back().id);
        const kernel::Body* solid = model_.body(sid);
        const double v = solid ? kernel::massProperties(*solid).volume : 0;
        out << "     thickened volume " << v << " mm3\n";
        if (std::abs(v - 20 * 12 * 2) > 1.0) throw std::runtime_error("unexpected thickened volume");
        shot("thickened");
    });

    step("sketch: typed sizes, snapping to the middle, editing a dimension value", [&] {
        modified_ = false;
        newDocument();
        viewport_->setStandardView(V3d_Zpos, false);
        startSketchEditing({}, "XY", "0 mm");
        pump();
        {
            // A click a few pixels off a crossing of the drawn grid lands on it.
            sketchPanel_->toolAction(SketchEditor::Tool::Point)->trigger();
            const double g = sketchEditor_->gridSpacing();
            click(sketchEditor_->screenPos(3 * g, 2 * g) + QPointF(5, -4));
            const auto& pts = sketchEditor_->sketch().points;
            const bool onCrossing = !pts.empty() && std::abs(pts.back().x - 3 * g) < 1e-9 && std::abs(pts.back().y - 2 * g) < 1e-9;
            out << "     grid " << g << " mm, point at " << (pts.empty() ? 0.0 : pts.back().x) << ", "
                << (pts.empty() ? 0.0 : pts.back().y) << "\n";
            if (!onCrossing) throw std::runtime_error("a point near a grid crossing did not land on it");
            sketchEditor_->undo();
        }
        sketchPanel_->toolAction(SketchEditor::Tool::Rectangle)->trigger();
        click(sketchEditor_->screenPos(0, 0));
        click(sketchEditor_->screenPos(30, 20));
        const auto& sk = sketchEditor_->sketch();
        std::string bottom;
        for (const auto& c : sk.curves) {
            const auto* a = sk.point(c.a);
            const auto* b = sk.point(c.b);
            if (a && b && std::abs(a->y) < 1e-6 && std::abs(b->y) < 1e-6) bottom = c.id;
        }
        sketchEditor_->setSelection({bottom});
        const QString err = sketchEditor_->dimensionSelection("40 mm");
        if (!err.isEmpty()) throw std::runtime_error(err.toStdString());
        // Double-click the width value (above the bottom line) and change it.
        sketchPanel_->toolAction(SketchEditor::Tool::Select)->trigger();
        {
            const QPointF at = sketchEditor_->screenPos(20, 0) - QPointF(0, 16);
            click(at);
            mouse(QEvent::MouseButtonDblClick, at, Qt::LeftButton, Qt::LeftButton);
            mouse(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
            pump();
            QLineEdit* e = sketchEditor_->dimensionInput();
            if (!e) throw std::runtime_error("double-clicking the dimension value opened no field");
            e->setText("45 mm");
            emit e->returnPressed();
            pump();
            bool changed = false;
            for (const auto& k : sk.constraints)
                if (k.type == "length" && k.value == "45 mm") changed = true;
            if (!changed) throw std::runtime_error("the dimension value did not change");
        }
        // Typed sizes: a rectangle right of the first one, 35 x 15.
        sketchPanel_->toolAction(SketchEditor::Tool::Rectangle)->trigger();
        const std::size_t n0 = sk.curves.size();
        click(sketchEditor_->screenPos(60, 0));
        hover(sketchEditor_->screenPos(70, 10));
        {
            QKeyEvent ev(QEvent::KeyPress, Qt::Key_3, Qt::NoModifier, "3");
            QCoreApplication::sendEvent(viewport_, &ev);
        }
        auto inputs = sketchEditor_->sizeInputs();
        if (inputs.size() != 2) throw std::runtime_error("typing a number opened no size fields");
        if (inputs[0]->text() != "3") throw std::runtime_error("the typed digit did not go into the width field");
        out << "     size fields popup " << inputs[0]->window()->width() << " px wide\n";
        if (inputs[0]->window()->width() > 220) throw std::runtime_error("the size fields popup is too wide");
        inputs[0]->setText("35");
        inputs[1]->setText("15");
        shot("sketch-typed-size");
        emit inputs[1]->returnPressed();
        pump();
        if (sk.curves.size() != n0 + 4) throw std::runtime_error("typed size made no rectangle");
        double maxX = -1e9, maxY = -1e9;
        for (std::size_t i = n0; i < sk.curves.size(); ++i)
            for (const auto& id : {sk.curves[i].a, sk.curves[i].b})
                if (const auto* p = sk.point(id)) maxX = std::max(maxX, p->x), maxY = std::max(maxY, p->y);
        out << "     typed rectangle reaches " << maxX << ", " << maxY << "\n";
        if (std::abs(maxX - 95) > 1e-6 || std::abs(maxY - 15) > 1e-6) throw std::runtime_error("typed rectangle has the wrong size");
        // A line from the middle of its bottom edge: the point snaps there and stays.
        sketchPanel_->toolAction(SketchEditor::Tool::Line)->trigger();
        click(sketchEditor_->screenPos(77.5, 0) + QPointF(3, 3));
        click(sketchEditor_->screenPos(77.5, -10));
        sketchEditor_->finishCurrent();
        bool mid = false;
        for (const auto& k : sk.constraints)
            if (k.type == "midpoint") mid = true;
        if (!mid) throw std::runtime_error("the line start did not snap to the middle of the edge");
        // Lining up: a free point off the grid, then a point placed a few
        // pixels off its level takes exactly its y (and a guide shows it).
        sketchPanel_->toolAction(SketchEditor::Tool::Point)->trigger();
        click(sketchEditor_->screenPos(-12.37, 11.13), Qt::ControlModifier);
        const sketch::Point ref = sk.points.back();
        hover(sketchEditor_->screenPos(-30, ref.y) + QPointF(0, 3));
        shot("sketch-align-guide");
        click(sketchEditor_->screenPos(-30, ref.y) + QPointF(0, 3));
        const sketch::Point lined = sk.points.back();
        out << "     reference y " << ref.y << ", lined-up point y " << lined.y << "\n";
        if (lined.id == ref.id || std::abs(lined.y - ref.y) > 1e-9)
            throw std::runtime_error("the point did not line up with the other point");
        // A circle sized from the number pad: the digits go into the field and
        // Enter adds the circle rather than finishing the sketch (the main
        // window's Enter shortcut must not take the key).
        {
            sketchPanel_->toolAction(SketchEditor::Tool::Circle)->trigger();
            const std::size_t c0 = sk.curves.size();
            click(sketchEditor_->screenPos(-25, -20));
            hover(sketchEditor_->screenPos(-20, -20));
            QKeyEvent two(QEvent::KeyPress, Qt::Key_2, Qt::KeypadModifier, "2");
            QCoreApplication::sendEvent(viewport_, &two);
            auto fields = sketchEditor_->sizeInputs();
            if (fields.size() != 1) throw std::runtime_error("typing on the number pad opened no diameter field");
            QKeyEvent zero(QEvent::KeyPress, Qt::Key_0, Qt::KeypadModifier, "0");
            QCoreApplication::sendEvent(fields[0], &zero);
            if (fields[0]->text() != "20") throw std::runtime_error("number pad digits did not reach the field");
            QKeyEvent over(QEvent::ShortcutOverride, Qt::Key_Enter, Qt::KeypadModifier);
            over.ignore();
            QCoreApplication::sendEvent(fields[0], &over);
            if (!over.isAccepted()) throw std::runtime_error("Enter in the size field would go to a window shortcut");
            QKeyEvent enter(QEvent::KeyPress, Qt::Key_Enter, Qt::KeypadModifier);
            QCoreApplication::sendEvent(fields[0], &enter);
            pump();
            if (!sketchActive()) throw std::runtime_error("Enter in the size field finished the sketch");
            if (sk.curves.size() != c0 + 1 || sk.curves.back().type != sketch::CurveType::Circle)
                throw std::runtime_error("Enter in the size field added no circle");
            bool d20 = false;
            for (const auto& k : sk.constraints)
                if (k.type == "diameter" && k.value == "20") d20 = true;
            if (!d20) throw std::runtime_error("the circle did not keep the typed diameter");
        }
        // Fillet: round the top corners of the first rectangle, the second by
        // clicking it while the radius field of the first is open.
        {
            sketchPanel_->toolAction(SketchEditor::Tool::Fillet)->trigger();
            const std::size_t a0 = sk.curves.size();
            hover(sketchEditor_->screenPos(45, 20));
            click(sketchEditor_->screenPos(45, 20));
            QLineEdit* r = sketchEditor_->popupWidget() ? sketchEditor_->popupWidget()->findChild<QLineEdit*>("sketchFilletInput") : nullptr;
            if (!r) throw std::runtime_error("clicking a corner opened no radius field");
            {
                // The field is compact and stays inside the view.
                const QWidget* pw = sketchEditor_->popupWidget();
                const QRect area(viewport_->mapToGlobal(QPoint(0, 0)), viewport_->size());
                out << "     radius field " << pw->width() << " px wide, inside the view: " << area.contains(pw->geometry()) << "\n";
                if (pw->width() > 200 || !area.contains(pw->geometry()))
                    throw std::runtime_error("the radius field is too wide or outside the view");
            }
            r->setText("4");
            emit r->textEdited("4");  // as when typed: the mouse no longer drives it
            shot("sketch-fillet-preview");
            click(sketchEditor_->screenPos(0, 20));
            r = sketchEditor_->popupWidget() ? sketchEditor_->popupWidget()->findChild<QLineEdit*>("sketchFilletInput") : nullptr;
            if (!r) throw std::runtime_error("the next corner opened no radius field");
            if (r->text() != "4") throw std::runtime_error("the next corner did not keep the radius: " + r->text().toStdString());
            QKeyEvent over(QEvent::ShortcutOverride, Qt::Key_Return, Qt::NoModifier);
            over.ignore();
            QCoreApplication::sendEvent(r, &over);
            if (!over.isAccepted()) throw std::runtime_error("Enter in the radius field would go to a window shortcut");
            QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            QCoreApplication::sendEvent(r, &enter);
            pump();
            int arcs = 0, radii = 0;
            for (std::size_t i = a0; i < sk.curves.size(); ++i)
                if (sk.curves[i].type == sketch::CurveType::Arc) ++arcs;
            for (const auto& k : sk.constraints)
                if (k.type == "radius" && k.value == "4") ++radii;
            out << "     fillet arcs " << arcs << ", radius dimensions " << radii << "\n";
            if (arcs != 2 || radii != 2) throw std::runtime_error("the corners were not rounded");
            // The rectangle keeps its 45 mm width (now measured to the old corner).
            bool width = false, corner = false;
            for (const auto& k : sk.constraints)
                if ((k.type == "length" || k.type == "distance") && k.value == "45 mm") width = true;
            for (const auto& p : sk.points)
                if (std::abs(p.x - 45) < 1e-6 && std::abs(p.y - 20) < 1e-6) corner = true;
            if (!width || !corner) throw std::runtime_error("rounding changed the size of the rectangle");
            shot("sketch-fillet");
        }
        // Fillet by dragging: press the bottom-right corner of the second
        // rectangle and pull into it. Letting go keeps it open; moving the
        // mouse without the button changes nothing; grabbing again adjusts;
        // Enter rounds it.
        {
            const std::size_t c0 = sk.curves.size();
            const QPointF from = sketchEditor_->screenPos(95, 0);
            hover(from);
            mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
            pump();
            mouse(QEvent::MouseMove, sketchEditor_->screenPos(93, 2), Qt::NoButton, Qt::LeftButton);
            mouse(QEvent::MouseMove, sketchEditor_->screenPos(92, 3), Qt::NoButton, Qt::LeftButton);
            pump();
            shot("sketch-fillet-drag");
            mouse(QEvent::MouseButtonRelease, sketchEditor_->screenPos(92, 3), Qt::LeftButton, Qt::NoButton);
            pump();
            QLineEdit* field = sketchEditor_->popupWidget() ? sketchEditor_->popupWidget()->findChild<QLineEdit*>("sketchFilletInput") : nullptr;
            if (sk.curves.size() != c0 || !field) throw std::runtime_error("letting go of the arrow ended the rounding");
            const QString first = field->text();
            hover(sketchEditor_->screenPos(97, -3));  // towards the field, no button
            if (field->text() != first) throw std::runtime_error("the radius followed the mouse without the button held");
            mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);  // grab again
            pump();
            mouse(QEvent::MouseMove, sketchEditor_->screenPos(95.5, -0.5), Qt::NoButton, Qt::LeftButton);  // outwards: smaller
            mouse(QEvent::MouseMove, sketchEditor_->screenPos(96, -1), Qt::NoButton, Qt::LeftButton);
            mouse(QEvent::MouseButtonRelease, sketchEditor_->screenPos(96, -1), Qt::LeftButton, Qt::NoButton);
            pump();
            out << "     fillet radius after the first drag " << first << ", after grabbing again " << field->text() << "\n";
            if (field->text() == first) throw std::runtime_error("grabbing the arrow again did not change the radius");
            emit field->returnPressed();
            pump();
            std::string dragged;
            for (const auto& k : sk.constraints)
                if (k.type == "radius" && k.value != "4") dragged = k.value;
            out << "     dragged fillet radius " << QString::fromStdString(dragged) << "\n";
            if (sk.curves.size() != c0 + 1 || dragged.empty()) throw std::runtime_error("dragging a corner did not round it");
        }
        // Undo and redo in the sketch (the document itself has nothing to undo yet).
        {
            const std::size_t n = sk.curves.size();
            if (!actions_["undo"]->isEnabled()) throw std::runtime_error("Undo is disabled while sketching");
            actions_["undo"]->trigger();
            pump();
            if (sk.curves.size() != n - 1) throw std::runtime_error("Undo did not take the fillet back");
            if (!actions_["redo"]->isEnabled()) throw std::runtime_error("Redo is disabled after an undo in the sketch");
            actions_["redo"]->trigger();
            pump();
            if (sk.curves.size() != n) throw std::runtime_error("Redo did not bring the fillet back");
        }
        // Fillet of two lines that do not touch: they are lengthened to meet.
        {
            const double g = sketchEditor_->gridSpacing();  // on the grid, so the points land where clicked
            sketchPanel_->toolAction(SketchEditor::Tool::Line)->trigger();
            click(sketchEditor_->screenPos(2 * g, -5 * g));
            click(sketchEditor_->screenPos(5 * g, -5 * g));
            sketchEditor_->finishCurrent();
            const std::string la = sk.curves.back().id;
            click(sketchEditor_->screenPos(6 * g, -4 * g));
            click(sketchEditor_->screenPos(6 * g, -2 * g));
            sketchEditor_->finishCurrent();
            const std::string lb = sk.curves.back().id;
            sketchPanel_->toolAction(SketchEditor::Tool::Fillet)->trigger();
            click(sketchEditor_->screenPos(3 * g, -5 * g));
            click(sketchEditor_->screenPos(6 * g, -3 * g));
            QLineEdit* r = sketchEditor_->popupWidget() ? sketchEditor_->popupWidget()->findChild<QLineEdit*>("sketchFilletInput") : nullptr;
            if (!r) throw std::runtime_error("two lines opened no radius field");
            {
                // The field is compact and stays inside the view.
                const QWidget* pw = sketchEditor_->popupWidget();
                const QRect area(viewport_->mapToGlobal(QPoint(0, 0)), viewport_->size());
                out << "     radius field " << pw->width() << " px wide, inside the view: " << area.contains(pw->geometry()) << "\n";
                if (pw->width() > 200 || !area.contains(pw->geometry()))
                    throw std::runtime_error("the radius field is too wide or outside the view");
            }
            r->setText("3");
            emit r->textEdited("3");
            shot("sketch-fillet-arrow");
            emit r->returnPressed();
            pump();
            bool corner = false, tangentA = false, tangentB = false;
            for (const auto& p : sk.points)
                if (std::abs(p.x - 6 * g) < 1e-6 && std::abs(p.y + 5 * g) < 1e-6) corner = true;
            for (const auto& k : sk.constraints)
                if (k.type == "tangent") {
                    if (k.refs[0] == la) tangentA = true;
                    if (k.refs[0] == lb) tangentB = true;
                }
            if (!corner || !tangentA || !tangentB) throw std::runtime_error("two lines were not rounded where they meet");
            shot("sketch-fillet-lines");
        }
        cancelSketch();
        pump();
    });

    step("new document, empty scene again", [&] {
        modified_ = false;
        newDocument();
        views();
        navigate();
        click(center());
    });

    step("a circle drawn on a face: extrude the face around it by clicking", [&] {
        std::string b;
        runCommand("Box", [&] { b = doc_.addFeature("box", {{"width", "20"}, {"depth", "20"}, {"height", "10"}}); });
        requireOk(b);
        const kernel::Body& body = model_.bodies().front();
        auto [lo, hi] = kernel::boundingBox(body);
        std::string top;
        for (const auto& n : kernel::faceNames(body)) {
            auto fr = kernel::planeOfFace(body, n);
            if (fr && fr->normal.z > 0.99 && std::abs(fr->origin.z - hi.z) < 1e-6) top = n;
        }
        if (top.empty()) throw std::runtime_error("no top face");
        const std::string plane = body.id + "|" + top;
        const kernel::Frame f = kernel::alignedFrame(features::resolvePlane(plane, model_.current()));
        auto [cx, cy] = sketch::toSketch(f, {(lo.x + hi.x) / 2, (lo.y + hi.y) / 2, hi.z});
        sketch::Sketch s;
        s.addCircle(s.addPoint(cx, cy), 4);
        std::string sk;
        runCommand(tr("Sketch"), [&] {
            sk = doc_.addFeature("sketch", {{"plane", plane}, {"sketch", s.toJson()}, {"aligned", true}});
        });
        requireOk(sk);
        if (model_.sketch(sk)->shapes.profiles.size() != 2)
            throw std::runtime_error("the face around the circle is not a profile");
        viewport_->setStandardView(V3d_XposYnegZpos);
        viewport_->fitAll();
        actions_["extrude"]->trigger();
        if (!commandActive()) throw std::runtime_error("extrude did not start");
        pump();
        click(viewport_->worldToScreen(gp_Pnt(lo.x + 2, lo.y + 2, hi.z)));
        pump();
        const auto sel = viewport_->selection();
        if (sel.size() != 1 || sel[0].bodyId != sk || sel[0].name.rfind("face", 0) != 0)
            throw std::runtime_error("a click on the face beside the circle picked " +
                                     (sel.empty() ? std::string("nothing") : sel[0].bodyId + "|" + sel[0].name));
        out << "     picked " << QString::fromStdString(sel[0].name) << "\n";
        panel_->setLengthValue("distance", 5.0);
        {
            QAbstractButton* join = nullptr;
            for (QAbstractButton* bt : panel_->findChildren<QAbstractButton*>("join"))
                if (bt->isVisible()) join = bt;
            if (join) join->click();
            if (!join) throw std::runtime_error("no Join choice in the extrude panel");
        }
        updatePreview();
        shot("extrude-face-with-hole");
        acceptCommand();
        requireOk(doc_.features().back().id);
        if (model_.bodies().size() != 1) throw std::runtime_error("the extrusion did not join the box");
        const double v = kernel::massProperties(model_.bodies().front()).volume;
        const double want = 20 * 20 * 10 + (400 - 3.14159265358979 * 16) * 5;
        out << "     volume " << v << " mm3 (want " << want << ")\n";
        if (std::abs(v - want) > 1.0) throw std::runtime_error("the hole was not left out of the extrusion");
        modified_ = false;
        newDocument();
    });

    step("context: what is picked is what a command works on", [&] {
        std::string b;
        runCommand("Box", [&] { b = doc_.addFeature("box", {{"width", "30"}, {"depth", "20"}, {"height", "10"}}); });
        requireOk(b);
        viewport_->setStandardView(V3d_XposYnegZpos);
        viewport_->fitAll();
        pump();
        if (viewport_->selectionFilter() != SelectionFilter::Auto) throw std::runtime_error("the default picking is not Auto");
        const kernel::Body& body = model_.bodies().front();
        auto [lo, hi] = kernel::boundingBox(body);
        const QPointF top = viewport_->worldToScreen(gp_Pnt((lo.x + hi.x) / 2, (lo.y + hi.y) / 2, hi.z));

        // A click on the top face picks the face, not the body.
        click(top);
        auto c = selectionContext();
        if (c.faces.size() != 1) throw std::runtime_error("a click in Auto did not pick one face");
        // Fillet takes all edges of the picked face.
        actions_["fillet"]->trigger();
        if (!commandActive()) throw std::runtime_error("fillet did not start");
        core::Json params;
        QString err;
        panel_->currentParams(params, err);
        out << "     fillet edges from the picked face: " << int(params["edges"].size()) << "\n";
        if (params["edges"].size() != 4) throw std::runtime_error("the fillet did not take the 4 edges of the face");
        endCommand();
        pump();

        // Sketch on the picked face starts at once, on that face.
        click(top);
        actions_["sketch"]->trigger();
        pump();
        if (!sketchActive()) throw std::runtime_error("Sketch with a picked face did not start a sketch on it");
        if (sketchSession_.plane.find('|') == std::string::npos)
            throw std::runtime_error("the sketch is not on the picked face: " + sketchSession_.plane);
        out << "     sketch on " << QString::fromStdString(sketchSession_.plane) << "\n";
        // A rectangle picked whole: Fillet rounds its four corners together.
        {
            sketch::Sketch sk = sketchEditor_->sketch();
            const std::string p1 = sk.addPoint(-8, -5), p2 = sk.addPoint(8, -5), p3 = sk.addPoint(8, 5), p4 = sk.addPoint(-8, 5);
            const std::vector<std::string> lines{sk.addLine(p1, p2), sk.addLine(p2, p3), sk.addLine(p3, p4), sk.addLine(p4, p1)};
            sketchEditor_->begin(sketchEditor_->frame(), sk);
            sketchEditor_->setSelection(lines);
            sketchPanel_->toolAction(SketchEditor::Tool::Fillet)->trigger();
            pump();
            QWidget* popup = sketchEditor_->popupWidget();
            auto* r = popup ? popup->findChild<QLineEdit*>("sketchFilletInput") : nullptr;
            if (!r) throw std::runtime_error("picking a rectangle and Fillet opened no radius field");
            r->setText("2 mm");
            emit r->returnPressed();
            pump();
            int arcs = 0;
            for (const auto& cv : sketchEditor_->sketch().curves)
                if (cv.type == sketch::CurveType::Arc) ++arcs;
            out << "     rounded corners of the picked rectangle: " << arcs << "\n";
            if (arcs != 4) throw std::runtime_error("the picked rectangle got " + std::to_string(arcs) + " rounded corners, not 4");
            shot("context-sketch-fillet-rectangle");
        }
        cancelSketch();
        pump();

        // An origin plane picked in the browser: Sketch goes on it.
        viewport_->setSelectionFilter(SelectionFilter::Plane);
        viewport_->setSelection({PickedItem{"XZ", {}, {}, PickKind::Plane}});
        actions_["sketch"]->trigger();
        pump();
        if (!sketchActive() || sketchSession_.plane != "XZ")
            throw std::runtime_error("a picked origin plane did not start the sketch on it");
        cancelSketch();
        pump();

        // A double-click picks the whole body.
        viewport_->setSelectionFilter(SelectionFilter::Auto);
        pump();
        viewport_->setStandardView(V3d_XposYnegZpos);  // the sketches turned the view
        viewport_->fitAll();
        pump();
        const QPointF topAgain = viewport_->worldToScreen(gp_Pnt((lo.x + hi.x) / 2, (lo.y + hi.y) / 2, hi.z));
        hover(topAgain);
        mouse(QEvent::MouseButtonPress, topAgain, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        mouse(QEvent::MouseButtonRelease, topAgain, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        mouse(QEvent::MouseButtonDblClick, topAgain, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        mouse(QEvent::MouseButtonRelease, topAgain, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        pump();
        c = selectionContext();
        if (c.bodies.size() != 1) throw std::runtime_error("a double-click did not pick the whole body");
        viewport_->setSelectionFilter(SelectionFilter::Auto);
        modified_ = false;
        newDocument();
    });

    step("a rounding shows the edges it follows besides the picked one", [&] {
        std::string b;
        runCommand("Box", [&] { b = doc_.addFeature("box", {{"width", "40"}, {"depth", "40"}, {"height", "10"}}); });
        auto edgeWhere = [&](auto pred) {
            const kernel::Body& body = model_.bodies().back();
            for (const auto& n : kernel::edgeNames(body)) {
                Bnd_Box x;
                BRepBndLib::Add(kernel::findByName(body, n), x);
                if (pred(x)) return body.id + "|" + n;
            }
            return std::string();
        };
        const std::string corner = edgeWhere([](const Bnd_Box& x) {
            return x.CornerMin().X() > 39.9 && x.CornerMin().Y() > 39.9 && x.CornerMax().Z() - x.CornerMin().Z() > 9.9;
        });
        if (corner.empty()) throw std::runtime_error("no corner edge");
        const std::string bodyId = corner.substr(0, corner.find('|'));
        runCommand("Fillet", [&] {
            doc_.addFeature("fillet", {{"body", bodyId}, {"edges", core::Json::array({corner})}, {"radius", "10 mm"}});
        });
        // The top edge along y = 40 runs on smoothly into the rounded corner.
        const std::string top = edgeWhere([](const Bnd_Box& x) {
            return x.CornerMin().Y() > 39.9 && x.CornerMin().Z() > 9.9 && x.CornerMax().X() < 31;
        });
        if (top.empty()) throw std::runtime_error("no top edge");
        startCommand("fillet", {{"body", bodyId}, {"edges", core::Json::array({top})}, {"radius", "2 mm"}}, {});
        updatePreview();
        const QString status = panel_->statusText();
        out << "     status: " << status << "\n";
        if (!status.contains("2")) throw std::runtime_error("the panel does not say which edges the rounding follows");
        shot("fillet-tangent-chain");
        // Too large for the 10 mm side face: the panel says so, not just "failed".
        startCommand("fillet", {{"body", bodyId}, {"edges", core::Json::array({top})}, {"radius", "14 mm"}}, {});
        updatePreview();
        const QString tooWide = panel_->statusText();
        out << "     too large: " << tooWide << "\n";
        if (!tooWide.contains("10")) throw std::runtime_error("the panel does not name the face that is too narrow");
        endCommand();
        modified_ = false;
        newDocument();
    });

    step("a helper point is shown while it is placed and moves with the arrows", [&] {
        std::string b;
        runCommand("Box", [&] { b = doc_.addFeature("box", {{"width", "20"}, {"depth", "20"}, {"height", "10"}}); });
        const kernel::Body& body = model_.bodies().back();
        std::string top;
        for (const auto& n : kernel::faceNames(body))
            if (auto fr = kernel::planeOfFace(body, n); fr && fr->normal.z > 0.99) top = body.id + "|" + n;
        if (top.empty()) throw std::runtime_error("no top face");
        startCommand("construction_point",
                     {{"ref", top}, {"position", core::Json::array({"0", "0", "0"})}, {"translate", core::Json::array({"0", "0", "0"})}},
                     {});
        updatePreview();
        out << "     marker objects: " << viewport_->overlaySize("cmd-point") << ", arrows: " << viewport_->handleCount() << "\n";
        if (viewport_->overlaySize("cmd-point") == 0) throw std::runtime_error("the point is not shown while it is placed");
        if (viewport_->handleCount() != 3) throw std::runtime_error("no arrows to move the point");
        shot("point-placing");
        // Pulling the Z arrow up 5 mm, as a drag does.
        applyHandleValue("translate.z", 5);
        updatePreview();
        acceptCommand();
        if (commandActive()) throw std::runtime_error("the point was not created");
        const auto& pts = model_.points();
        if (pts.empty()) throw std::runtime_error("no point in the model");
        out << "     point: " << pts.back().position.x << ", " << pts.back().position.y << ", " << pts.back().position.z << "\n";
        if (std::abs(pts.back().position.z - 15) > 1e-6 || std::abs(pts.back().position.x - 10) > 1e-6)
            throw std::runtime_error("the point did not move with the arrow");
        if (viewport_->overlaySize("cmd-point") != 0) throw std::runtime_error("the marker stayed after the command");
        modified_ = false;
        newDocument();
    });

    step("a helper plane is shown while it is placed, with the arrow on it", [&] {
        runCommand("Box", [&] { doc_.addFeature("box", {{"width", "20"}, {"depth", "20"}, {"height", "10"}}); });
        startCommand("construction_plane", {{"plane", "XZ"}, {"offset", "30"}, {"angle", "30 deg"}, {"hinge", "x"}}, {});
        updatePreview();
        out << "     plane objects: " << viewport_->overlaySize("cmd-plane") << ", handles: " << viewport_->handleCount() << "\n";
        if (viewport_->overlaySize("cmd-plane") == 0 || !cmdPlane_) throw std::runtime_error("the plane is not shown while it is placed");
        if (viewport_->handleCount() < 2) throw std::runtime_error("no handles for the offset and the angle");
        viewport_->fitBox(gp_Pnt(-40, -60, -40), gp_Pnt(40, 30, 40));
        shot("plane-placing");
        applyHandleValue("offset", 40);
        updatePreview();
        acceptCommand();
        if (commandActive() || model_.planes().empty()) throw std::runtime_error("the plane was not created");
        const auto& o = model_.planes().back().frame.origin;
        out << "     plane origin: " << o.x << ", " << o.y << ", " << o.z << "\n";
        if (std::abs(std::hypot(o.x, o.y, o.z) - 40) > 1e-6) throw std::runtime_error("the offset did not follow the arrow");
        if (viewport_->overlaySize("cmd-plane") != 0) throw std::runtime_error("the plane preview stayed after the command");
        modified_ = false;
        newDocument();
    });

    step("hiding and showing a sketch of a big model is quick", [&] {
        QString path = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../../../examples/teapot3/teapot3.mdl");
        if (!QFile::exists(path))  // macOS: the program is inside Niveleer.app
            path = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../../../../../../examples/teapot3/teapot3.mdl");
        if (!QFile::exists(path)) {
            out << "     (no examples/teapot3/teapot3.mdl, skipped)\n";
            return;
        }
        if (!openFile(path)) throw std::runtime_error("cannot open the teapot");
        QTreeWidgetItem* sketch = nullptr;
        for (QTreeWidgetItemIterator it(browser_); *it; ++it)
            if ((*it)->text(0) == "Sketch1" && !(*it)->data(0, Qt::UserRole + 2).toString().isEmpty()) sketch = *it;
        if (!sketch) throw std::runtime_error("no Sketch1 in the browser");
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < 4; ++i) {
            emit browser_->itemClicked(sketch, 1);  // its eye
            QCoreApplication::processEvents();
        }
        const double ms = timer.elapsed() / 4.0;
        out << "     one toggle: " << ms << " ms\n";
        if (ms > 300) throw std::runtime_error("toggling a sketch takes too long");
        modified_ = false;
        newDocument();
    });

    step("an origin plane picked in the browser is shown by itself and goes with its selection", [&] {
        runCommand("Box", [&] { doc_.addFeature("box", {{"width", "20"}, {"depth", "20"}, {"height", "10"}}); });
        QTreeWidgetItem* xy = nullptr;
        for (QTreeWidgetItemIterator it(browser_); *it; ++it)
            if ((*it)->data(0, Qt::UserRole + 3).toString() == "XY") xy = *it;
        if (!xy) throw std::runtime_error("no XY plane in the browser");
        emit browser_->itemClicked(xy, 0);
        const auto sel = viewport_->selection();
        out << "     planes shown: " << viewport_->originPlaneCount() << ", selected: " << sel.size() << "\n";
        if (viewport_->originPlaneCount() != 1) throw std::runtime_error("not just the picked plane is shown");
        if (sel.size() != 1 || sel.front().bodyId != "XY") throw std::runtime_error("the plane is not selected");
        if (viewport_->selectionFilter() == SelectionFilter::Plane) throw std::runtime_error("the filter changed to planes");
        viewport_->clearSelection();
        if (viewport_->originPlaneCount() != 0) throw std::runtime_error("the plane stayed after its selection was cleared");
        modified_ = false;
        newDocument();
    });

    step("a project keeps designs and their versions; any version opens again, fast", [&] {
        const QString dir = QDir::temp().filePath("niveleer-smoke-project");
        QDir(dir).removeRecursively();
        projectPanel_->setRemember(false);
        QString err;
        if (!projectPanel_->createProject(dir, "Smoke Project", &err)) throw std::runtime_error(err.toStdString());
        io::Project* project = projectPanel_->project();

        newProjectDesign();
        if (designId_.isEmpty() || designVersion_ != 0) throw std::runtime_error("no new design in the project");
        const QString first = designId_;
        runCommand("Box", [&] { doc_.addFeature("box", {{"width", "40"}, {"depth", "30"}, {"height", "20"}}); });
        viewport_->fitAll();
        if (!saveDocument() || designVersion_ != 1) throw std::runtime_error("first save is not v1");
        runCommand("Cylinder", [&] { doc_.addFeature("cylinder", {{"radius", "8"}, {"height", "30"}}); });
        if (!saveDocument() || designVersion_ != 2) throw std::runtime_error("second save is not v2");
        const auto d = project->design(first.toStdString());
        if (!d || d->versions.size() != 2) throw std::runtime_error("two versions are not listed");
        if (d->versions[0].thumbnail.empty() || QImage(QString::fromStdWString(d->versions[0].thumbnail.wstring())).isNull())
            throw std::runtime_error("the version has no thumbnail");
        if (!windowTitle().contains("v2") || !windowTitle().contains("Smoke Project"))
            throw std::runtime_error("title does not show the design version: " + windowTitle().toStdString());

        openDesign(first, 1);
        if (doc_.features().size() != 1 || designVersion_ != 1) throw std::runtime_error("v1 did not open");
        QElapsedTimer t;
        t.start();
        openDesign(first, 2);
        const qint64 msBack = t.elapsed();
        if (doc_.features().size() != 2) throw std::runtime_error("v2 did not open");
        out << "     versions: " << d->versions.size() << ", reopening v2: " << msBack << " ms\n";
        if (msBack > 1500) throw std::runtime_error("reopening a version is slow");

        newProjectDesign();
        runCommand("Sphere", [&] { doc_.addFeature("sphere", {{"radius", "12"}}); });
        if (!saveDocument()) throw std::runtime_error("the second design was not saved");
        if (project->designs().size() != 2) throw std::runtime_error("the project does not list two designs");
        openDesign(first, 0);
        if (doc_.features().size() != 2) throw std::runtime_error("the newest version of the first design did not open");
        shotWidget(projectPanel_, "project-panel");
        if (const QString shots = qEnvironmentVariable("MODELER_SMOKE_SHOTS"); !shots.isEmpty())
            QFile::copy(QString::fromStdWString(project->design(first.toStdString())->versions.back().thumbnail.wstring()),
                        shots + "/project-thumbnail.png");

        // Saving the window's design to a file of its own leaves the project.
        projectPanel_->closeProject();
        if (!designId_.isEmpty()) throw std::runtime_error("the design stayed tied to a closed project");
        modified_ = false;
        newDocument();
        QDir(dir).removeRecursively();
    });

    step("the window carries the Niveleer name and icon", [&] {
        const QIcon icon = windowIcon();
        if (icon.isNull() || icon.availableSizes().size() < 4) throw std::runtime_error("no app icon in several sizes");
        if (!windowTitle().contains("Niveleer")) throw std::runtime_error("title has no app name: " + windowTitle().toStdString());
        const QImage img = brand::mark(64).toImage();
        const QColor centre = img.pixelColor(32, 12), corner = img.pixelColor(0, 0);
        out << "     icon sizes: " << icon.availableSizes().size() << ", corner alpha " << corner.alpha() << "\n";
        if (corner.alpha() != 0 || centre.alpha() != 255) throw std::runtime_error("the mark is not a tile on transparency");
        if (const QString dir = qEnvironmentVariable("MODELER_SMOKE_SHOTS"); !dir.isEmpty()) {
            brand::mark(256).save(dir + "/brand-mark.png");
            brand::splash(QCoreApplication::applicationVersion(), QCoreApplication::translate("Application", "Parametric 3D CAD")).save(dir + "/brand-splash.png");
        }
    });

    step("plugins switch off and on from the manager", [&] {
        runCommand("Box", [&] { doc_.addFeature("box", {{"width", "40"}, {"depth", "30"}, {"height", "20"}}); });
        viewport_->fitAll();
        {
            PluginDialog dlg(plugins_, userPluginDir(), this);
            connect(&dlg, &PluginDialog::pluginsChanged, this, &MainWindow::pluginsChanged);
            out << "     plugins: " << plugins_.plugins().size() << "\n";
            for (const auto& r : plugins_.plugins())
                out << "       " << QString::fromStdString(r.name) << ": " << PluginDialog::provides(r) << "\n";
            if (!plugins_.plugin("org.modeler.formats") || !plugins_.plugin("org.modeler.render"))
                throw std::runtime_error("the built-in plugins are missing");
            auto* list = dlg.findChild<QTreeWidget*>();
            QTreeWidgetItem* formats = nullptr;
            for (int i = 0; i < list->topLevelItemCount(); ++i)
                if (list->topLevelItem(i)->data(0, Qt::UserRole).toString() == "org.modeler.formats") formats = list->topLevelItem(i);
            if (!formats) throw std::runtime_error("the formats plugin is not listed");
            dlg.show();
            shotWidget(&dlg, "plugin-manager");
            formats->setCheckState(0, Qt::Unchecked);
            if (actions_["export"]->isVisible() || actions_["import"]->isVisible())
                throw std::runtime_error("import and export stayed in the menus with the formats plugin off");
            for (int i = 0; i < list->topLevelItemCount(); ++i)
                if (list->topLevelItem(i)->data(0, Qt::UserRole).toString() == "org.modeler.formats")
                    list->topLevelItem(i)->setCheckState(0, Qt::Checked);
            if (!actions_["export"]->isVisible() || !plugins_.findExporter("3mf"))
                throw std::runtime_error("the formats plugin did not come back");
            // The Render plugin off: render mode ends and its command goes away.
            QTreeWidgetItem* render = nullptr;
            for (int i = 0; i < list->topLevelItemCount(); ++i)
                if (list->topLevelItem(i)->data(0, Qt::UserRole).toString() == "org.modeler.render") render = list->topLevelItem(i);
            if (!render) throw std::runtime_error("the render plugin is not listed");
            showRender();
            render->setCheckState(0, Qt::Unchecked);
            QCoreApplication::processEvents();
            if (viewport_->renderMode() || actions_["render"]->isVisible())
                throw std::runtime_error("render stayed available with the render plugin off");
            actions_["render"]->trigger();
            if (viewport_->renderMode()) throw std::runtime_error("render mode started with the render plugin off");
            for (int i = 0; i < list->topLevelItemCount(); ++i)
                if (list->topLevelItem(i)->data(0, Qt::UserRole).toString() == "org.modeler.render")
                    list->topLevelItem(i)->setCheckState(0, Qt::Checked);
            QCoreApplication::processEvents();
            if (!actions_["render"]->isVisible()) throw std::runtime_error("the render plugin did not come back");
        }
        modified_ = false;
        newDocument();
    });

    step("the settings dialog changes the field of view and the mouse feel at once", [&] {
        runCommand("Box", [&] { doc_.addFeature("box", {{"width", "40"}, {"depth", "30"}, {"height", "20"}}); });
        if (!actions_["perspective"]->isChecked()) actions_["perspective"]->trigger();
        const double before = viewport_->fieldOfView();
        showSettings();
        auto* dlg = findChild<SettingsDialog*>();
        if (!dlg || !dlg->isVisible()) throw std::runtime_error("the settings dialog did not open");
        shotWidget(dlg, "settings");
        dlg->setFieldOfView(12);
        const auto cam = viewport_->cameraState();
        out << "     field of view: " << before << " -> " << cam.fovYDeg << " degrees\n";
        if (std::abs(cam.fovYDeg - 12.0) > 0.01) throw std::runtime_error("the camera kept its field of view");
        dlg->setFieldOfView(int(before));
        if (std::abs(viewport_->cameraState().fovYDeg - before) > 0.6) throw std::runtime_error("the field of view did not come back");
        // The projection cards and the View menu stay in step.
        actions_["perspective"]->trigger();
        if (!dlg->findChildren<QSlider*>("fieldOfView").value(0) || dlg->findChildren<QSlider*>("fieldOfView").value(0)->isEnabled())
            throw std::runtime_error("the field of view stayed adjustable in a parallel view");
        actions_["perspective"]->trigger();
        // The theme switches at once: the window palette, themed style sheets and the view.
        const theme::Mode modeBefore = theme::storedMode();
        auto* themes = dlg->findChild<ui::ChoiceCards*>("theme");
        if (!themes) throw std::runtime_error("the settings dialog has no theme choice");
        themes->findChild<QAbstractButton*>("dark")->click();
        QApplication::processEvents();
        if (!theme::isDark() || QApplication::palette().color(QPalette::Window).lightness() > 100)
            throw std::runtime_error("the dark theme did not apply");
        shotWidget(this, "theme-dark");
        themes->findChild<QAbstractButton*>("light")->click();
        QApplication::processEvents();
        if (theme::isDark() || QApplication::palette().color(QPalette::Window).lightness() < 150)
            throw std::runtime_error("the light theme did not come back");
        out << "     theme: dark and back to light\n";
        theme::setMode(modeBefore);  // the rest of the run keeps the theme it started with
        QApplication::processEvents();
        dlg->close();
        modified_ = false;
        newDocument();
    });

    part = "render";
    step("render mode draws the model in the view on the graphics card, and gives it materials", [&] {
        runCommand("Box", [&] { doc_.addFeature("box", {{"width", "40"}, {"depth", "30"}, {"height", "20"}}); });
        runCommand("Cylinder", [&] { doc_.addFeature("cylinder", {{"radius", "8"}, {"height", "40"}}); });
        viewport_->fitAll();
        showRender();
        if (!viewport_->renderMode() || dockStack_->currentWidget() != renderPanel_)
            throw std::runtime_error("render mode did not start");
        renderPanel_->setQuality(128);
        renderPanel_->applyMaterial("paint", {model_.bodies().front().id});
        renderPanel_->applyMaterial("chrome", {model_.bodies().back().id});
        {
            // Both bodies picked in the panel's list: one click dresses them both.
            auto* list = renderPanel_->findChild<QListWidget*>("renderBodies");
            if (!list || list->count() != 2) throw std::runtime_error("the panel does not list the bodies");
            list->selectAll();
            if (selectionContext().bodyIds.size() != 2) throw std::runtime_error("picking rows did not pick the bodies in the view");
            renderPanel_->applyMaterial("gold", {});
            const core::Json mats = doc_.extra("render").value("materials", core::Json::object());
            for (const auto& b : model_.bodies())
                if (mats.value(b.id, core::Json::object()).value("preset", std::string()) != "gold")
                    throw std::runtime_error("the material went to one body only");
            if (!list->item(0)->text().contains(QCoreApplication::translate("RenderPanel", "Gold")))
                throw std::runtime_error("the list does not show the new material");
            shot("render-two-bodies");
            list->clearSelection();
            if (!selectionContext().bodyIds.empty()) throw std::runtime_error("clearing the rows kept the view selection");
            renderPanel_->applyMaterial("paint", {model_.bodies().front().id});
            renderPanel_->applyMaterial("chrome", {model_.bodies().back().id});
        }
        QElapsedTimer t;
        t.start();
        while (viewport_->renderFrames() < 128 && t.elapsed() < 60000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        const qint64 live = t.elapsed();
        out << "     live passes: " << viewport_->renderFrames() << " in " << live << " ms\n";
        if (viewport_->renderFrames() < 128) throw std::runtime_error("the picture did not refine");
        shot("render-mode");
        t.restart();
        const QImage img = renderPanel_->renderPicture(QSize(480, 320), 64);
        out << "     picture: " << img.width() << " x " << img.height() << ", 64 passes in " << t.elapsed() << " ms\n";
        if (img.isNull()) throw std::runtime_error("no picture");
        // Not one flat colour: the model, its shading and the floor are there.
        int lo = 255, hi = 0;
        for (int y = 0; y < img.height(); y += 8)
            for (int x = 0; x < img.width(); x += 8) {
                const int g = qGray(img.pixel(x, y));
                lo = std::min(lo, g);
                hi = std::max(hi, g);
            }
        if (hi - lo < 60) throw std::runtime_error("the picture is flat");
        if (const QString dir = qEnvironmentVariable("MODELER_SMOKE_SHOTS"); !dir.isEmpty()) img.save(dir + "/render-picture.png");
        if (doc_.extra("render").value("materials", core::Json::object()).size() != 2)
            throw std::runtime_error("the materials were not kept with the design");
        {
            // The model's colours are the picture's: for a body, for one face, and off again; a metal keeps its own.
            const std::string box = model_.bodies().front().id, rod = model_.bodies().back().id;
            const auto greens = [&] {
                const QImage p = renderPanel_->renderPicture(QSize(480, 320), 64);
                int n = 0;
                for (int y = 0; y < p.height(); y += 2)
                    for (int x = 0; x < p.width(); x += 2) {
                        const QColor c = p.pixelColor(x, y);
                        if (c.green() > 1.5 * c.red() && c.green() > 1.5 * c.blue() && c.green() > 40) ++n;
                    }
                if (const QString dir = qEnvironmentVariable("MODELER_SMOKE_SHOTS"); !dir.isEmpty())
                    p.save(dir + QString("/render-colour-%1.png").arg(n));
                return n;
            };
            const auto same = [](const Viewport::SurfaceLook& a, const Viewport::SurfaceLook& b) {
                return std::equal(a.color, a.color + 3, b.color);
            };
            const auto chrome = viewport_->renderSurface(rod);
            const int before = greens();
            runCommand("Colour", [&] {
                mesh::setBodyColor(doc_, box, mesh::parseColor("#18a038"));
                mesh::setBodyColor(doc_, rod, mesh::parseColor("#18a038"));
            });
            // The view itself starts over with the new colour.
            QElapsedTimer again;
            again.start();
            while (viewport_->renderFrames() < 128 && again.elapsed() < 60000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            if (viewport_->renderFrames() < 128) throw std::runtime_error("the view did not refine after a colour change");
            shot("render-model-colour");
            const int body = greens();
            if (!same(viewport_->renderSurface(rod), chrome)) throw std::runtime_error("a metal took the model's colour");
            undoAct_->trigger();
            const int undone = greens();
            std::string top;
            for (const auto& n : kernel::faceNames(model_.bodies().front()))
                if (n.find(":zmax") != std::string::npos) top = n;
            if (top.empty()) throw std::runtime_error("the box has no top face");
            runCommand("Colour", [&] { mesh::setFaceColor(doc_, box, top, mesh::parseColor("#18a038")); });
            const int face = greens();
            undoAct_->trigger();
            out << "     green points: " << before << " before, " << body << " body, " << undone << " undone, " << face << " face\n";
            if (before > 20 || undone > 20) throw std::runtime_error("green without a green model");
            if (body < 500) throw std::runtime_error("the picture does not show the body's colour");
            if (face < 100 || face >= body) throw std::runtime_error("the picture does not show the face's colour");
        }
        renderPanel_->setEnvironment("contrast");
        if (viewport_->renderFrames() > 8) throw std::runtime_error("changing the light did not restart the passes");
        // Close up, orbit and back out while the passes run: the floor must not break the camera's depth range.
        renderPanel_->setEnvironment("studio");
        if (!actions_["perspective"]->isChecked()) actions_["perspective"]->trigger();
        const int errorsBefore = unhandledErrorCount();
        wheel(center(), 70);
        drag(Qt::RightButton, center(), center() + QPointF(120, 60));
        for (int i = 0; i < 20; ++i) QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        wheel(center(), -40);
        for (int i = 0; i < 20; ++i) QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        out << "     after close-up: " << viewport_->renderFrames() << " passes\n";
        if (unhandledErrorCount() != errorsBefore) throw std::runtime_error("the close-up broke the camera");
        if (actions_["perspective"]->isChecked()) actions_["perspective"]->trigger();
        wheel(center(), 70);  // and the same in a parallel view
        for (int i = 0; i < 20; ++i) QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        wheel(center(), -70);
        if (unhandledErrorCount() != errorsBefore) throw std::runtime_error("the close-up broke the parallel camera");
        // A finished picture, then a turn of the view: the passes start again
        // instead of showing a single noisy pass.
        if (!actions_["perspective"]->isChecked()) actions_["perspective"]->trigger();
        auto settle = [&](int ms) {
            QElapsedTimer w;
            w.start();
            while (w.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        };
        auto refined = [&](int frames) {
            QElapsedTimer w;
            w.start();
            while (viewport_->renderFrames() < frames && w.elapsed() < 60000)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
            return viewport_->renderFrames() >= frames;
        };
        // Many passes: a quick card does 128 of them before a restart could be seen.
        renderPanel_->setQuality(1024);
        QElapsedTimer full;
        full.start();
        if (!refined(1024)) throw std::runtime_error("the picture did not finish");
        out << "     1024 live passes in " << full.elapsed() << " ms, view " << viewport_->width() << " x " << viewport_->height() << "\n";
        settle(200);
        // The lowest pass count seen while turning: a restart shows even when the
        // passes run up again quickly, and a turn that did not happen is told apart.
        const gp_Dir beforeTurn = viewport_->viewDirection();
        int afterTurn = viewport_->renderFrames();
        {
            const QPointF c = center();
            mouse(QEvent::MouseButtonPress, c, Qt::RightButton, Qt::RightButton);
            for (int i = 1; i <= 10; ++i) {
                mouse(QEvent::MouseMove, c + QPointF(9.0 * i, 0), Qt::NoButton, Qt::RightButton);
                pump();
                afterTurn = std::min(afterTurn, viewport_->renderFrames());
            }
            mouse(QEvent::MouseButtonRelease, c + QPointF(90, 0), Qt::RightButton, Qt::NoButton);
            pump();
            afterTurn = std::min(afterTurn, viewport_->renderFrames());
        }
        if (viewport_->viewDirection().Angle(beforeTurn) < 0.05)
            throw std::runtime_error("the drag did not turn the finished picture");
        if (afterTurn >= 1024) throw std::runtime_error("turning a finished picture did not restart the passes");
        if (!refined(64)) throw std::runtime_error("the turned picture did not refine");
        // Minimized and restored: the picture is built up again.
        if (!refined(1024)) throw std::runtime_error("the picture did not finish");
        window()->showMinimized();
        settle(150);
        window()->showNormal();
        settle(60);
        const int afterRestore = viewport_->renderFrames();
        out << "     after a turn: " << afterTurn << " passes, after restore: " << afterRestore << "\n";
        if (afterRestore >= 1024) throw std::runtime_error("restoring the window did not restart the passes");
        if (!refined(64)) throw std::runtime_error("the restored picture did not refine");
        leaveRender();
        if (viewport_->renderMode()) throw std::runtime_error("render mode did not end");
        modified_ = false;
        newDocument();
    });

    step("render scenes stand the model on a table or against a wall at its true size, and make a render set", [&] {
        // A clean start even when the step before stopped half way.
        if (viewport_->renderMode()) leaveRender();
        modified_ = false;
        newDocument();
        runCommand("Box", [&] { doc_.addFeature("box", {{"width", "40"}, {"depth", "30"}, {"height", "20"}}); });
        viewport_->fitAll();
        showRender();
        if (!viewport_->renderMode()) throw std::runtime_error("render mode did not start");
        renderPanel_->setQuality(128);
        for (const auto& info : scenes::all()) {
            renderPanel_->setScene(info.id);
            QCoreApplication::processEvents();
            const std::string id = info.id.toStdString();
            if (viewport_->renderSceneObjects() < 3) throw std::runtime_error("the scene " + id + " is empty");
            const auto b = viewport_->renderModelBox();
            if (!info.wall && std::abs(b[2] - info.surfaceZ) > 0.05)
                throw std::runtime_error("the model does not stand on the table of " + id + ": z = " + std::to_string(b[2]));
            if (info.wall && std::abs(b[4]) > 0.05)
                throw std::runtime_error("the model is not against the wall of " + id + ": y = " + std::to_string(b[4]));
            const QImage img = renderPanel_->renderPicture(QSize(240, 180), 8);
            if (img.isNull()) throw std::runtime_error("no picture of the scene " + id);
            if (!shotDir.isEmpty()) img.save(shotDir + "/render-scene-" + info.id + ".png");
        }
        renderPanel_->setScene("desk");
        const std::size_t withReferences = viewport_->renderSceneObjects();
        renderPanel_->setReferences(false);
        if (viewport_->renderSceneObjects() >= withReferences) throw std::runtime_error("the size references did not go away");
        renderPanel_->setReferences(true);
        if (doc_.extra("render").value("scene", std::string()) != "desk") throw std::runtime_error("the scene was not kept with the design");
        if (model_.bodies().size() != 1) throw std::runtime_error("the scene entered the model");
        // Standing on its end: the 40 mm side goes up.
        Viewport::ScenePlacement side;
        side.hasSide = true;
        side.side[0] = 1, side.side[1] = 0, side.side[2] = 0;
        renderPanel_->setPlacement(side);
        {
            const auto b = viewport_->renderModelBox();
            if (std::abs(b[5] - b[2] - 40) > 0.1 || std::abs(b[2] - 740) > 0.05)
                throw std::runtime_error("the picked side did not go down onto the table");
        }
        renderPanel_->setPlacement(Viewport::ScenePlacement{});
        // With the mouse: pick a face under the middle of the view, then drag the model over the table.
        renderPanel_->pickSide();
        if (!viewport_->scenePicking()) throw std::runtime_error("picking the bottom face did not start");
        click(center());
        if (viewport_->scenePicking() || !renderPanel_->placement().hasSide) throw std::runtime_error("clicking a face did not choose the bottom");
        if (std::abs(viewport_->renderModelBox()[2] - 740) > 0.05) throw std::runtime_error("the model left the table after picking its bottom");
        const double x0 = viewport_->renderModelBox()[0];
        drag(Qt::LeftButton, center(), center() + QPointF(60, 0));
        if (std::abs(viewport_->renderModelBox()[0] - x0) < 1 || renderPanel_->placement().shiftX == 0)
            throw std::runtime_error("dragging did not move the model over the table");
        if (doc_.extra("render").value("placement", core::Json::object()).value("shift", core::Json::array()).size() != 2)
            throw std::runtime_error("the placement was not kept with the design");
        shot("render-scene-panel");
        // A quick render set: every kind of picture, the view put back afterwards.
        RenderSetRequest rq;
        rq.size = QSize(160, 120);
        rq.frames = 4;
        rq.turntableSize = QSize(160, 120);
        rq.turntableFrames = 4;
        rq.turntableSamples = 2;
        rq.outDir = QDir(QDir::tempPath()).filePath("niveleer-smoke-render-set");
        rq.baseName = "box";
        const QString lookBefore = viewport_->renderLook().scene;
        QElapsedTimer t;
        t.start();
        const RenderSetResult set = renderSet(*renderPanel_, rq);
        out << "     render set: " << set.files.size() << " files in " << t.elapsed() << " ms\n";
        if (!set.ok) throw std::runtime_error("the render set failed: " + set.warnings.join("; ").toStdString());
        QStringList kinds;
        for (const auto& f : set.files) {
            if (!QFileInfo::exists(f.path)) throw std::runtime_error("missing file " + f.path.toStdString());
            kinds << f.kind;
        }
        for (const char* k : {"cover", "view-iso", "view-front", "view-top", "view-back", "orientation"})
            if (!kinds.contains(k)) throw std::runtime_error(std::string("the render set has no ") + k);
        if (!kinds.contains("turntable-video") && !kinds.contains("turntable-frame")) throw std::runtime_error("the render set has no turntable");
        if (viewport_->renderLook().scene != lookBefore || doc_.extra("render").value("scene", std::string()) != "desk")
            throw std::runtime_error("the render set changed the design's render settings");
        leaveRender();
        if (viewport_->renderSceneObjects() != 0) throw std::runtime_error("the scene stayed after leaving the render mode");
        modified_ = false;
        newDocument();
    });

    step("a teapot and a tall thin part put on the desk stand upright, as designed", [&] {
        // The design's own pose is kept whenever it stands: here the teapot on its
        // foot ring (not on a side resting on the spout), the tall box on its end.
        auto standsUpright = [&](const char* what) {
            showRender();
            if (!viewport_->renderMode()) throw std::runtime_error("render mode did not start");
            renderPanel_->setScene("desk");
            renderPanel_->setPlacement(Viewport::ScenePlacement{});
            QCoreApplication::processEvents();
            const gp_Trsf t = viewport_->renderPlacement();
            const gp_XYZ up = t.VectorialPart().Column(3);
            const auto b = viewport_->renderModelBox();
            out << "     " << what << ": bottom " << b[2] << ", up " << up.X() << " " << up.Y() << " " << up.Z() << "\n";
            if (up.Z() < 0.999) throw std::runtime_error(std::string("the ") + what + " was laid down instead of standing as designed");
            if (std::abs(b[2] - 740) > 0.05) throw std::runtime_error(std::string("the ") + what + " does not stand on the table");
            leaveRender();
        };
        QString path = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../../../examples/teapot3/teapot3.mdl");
        if (!QFile::exists(path)) path = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../../../../../../examples/teapot3/teapot3.mdl");
        if (QFile::exists(path)) {
            if (!openFile(path)) throw std::runtime_error("cannot open the teapot");
            standsUpright("teapot");
            modified_ = false;
            newDocument();
        } else {
            out << "     (no examples/teapot3/teapot3.mdl, the teapot skipped)\n";
        }
        runCommand("Box", [&] { doc_.addFeature("box", {{"width", "10"}, {"depth", "20"}, {"height", "60"}}); });
        standsUpright("tall box");
        modified_ = false;
        newDocument();
    });

    part = "core2";
    step("command fields show what they measure", [&] {
        // Every drawing paints, in both themes' colours, without throwing.
        const auto all = diagrams::all();
        const diagrams::Values none;
        const int cols = 6, cw = 184, chh = 140;
        QImage sheet(cols * cw, static_cast<int>((all.size() + cols - 1) / cols) * chh, QImage::Format_ARGB32);
        sheet.fill(theme::color(theme::Role::Base));
        {
            QPainter p(&sheet);
            for (std::size_t i = 0; i < all.size(); ++i) {
                const QRectF cell(static_cast<double>(i % cols) * cw, static_cast<double>(i / cols) * chh, cw, chh);
                p.setPen(theme::color(theme::Role::Border));
                p.drawRect(cell.adjusted(0, 0, -1, -1));
                p.setPen(theme::color(theme::Role::Muted));
                p.drawText(cell.adjusted(4, 2, -4, 0), Qt::AlignTop | Qt::AlignLeft,
                           QString::fromStdString(all[i].first + " / " + all[i].second));
                diagrams::paint(p, cell.adjusted(6, 18, -6, -6), all[i].first, all[i].second, none);
            }
        }
        if (!shotDir.isEmpty()) sheet.save(shotDir + "/param-diagrams.png");
        const auto options = diagrams::allChoices();
        QImage cards(8 * 116, static_cast<int>((options.size() + 7) / 8) * 96, QImage::Format_ARGB32);
        cards.fill(theme::color(theme::Role::Base));
        {
            QPainter p(&cards);
            for (std::size_t i = 0; i < options.size(); ++i) {
                const QRectF cell(static_cast<double>(i % 8) * 116, static_cast<double>(i / 8) * 96, 116, 96);
                p.setPen(theme::color(theme::Role::Muted));
                p.drawText(cell.adjusted(2, 2, -2, 0), Qt::AlignTop | Qt::AlignLeft, QString::fromStdString(options[i][1] + " " + options[i][2]));
                diagrams::paintChoice(p, cell.adjusted(8, 20, -8, -8), options[i][0], options[i][1], options[i][2]);
            }
        }
        if (!shotDir.isEmpty()) cards.save(shotDir + "/choice-pictures.png");
        out << "     drawings: " << all.size() << ", pictures of options: " << options.size() << "\n";

        // The hole's fields: a drawing beside each size, following the type.
        createFeature("hole");
        if (!commandActive()) throw std::runtime_error("hole did not start");
        panel_->setChoiceValue("holeType", "counterbore");
        pump();
        const auto keys = panel_->diagramKeys();
        for (const char* k : {"diameter", "depth", "cbDiameter", "cbDepth", "csAngle"})
            if (std::find(keys.begin(), keys.end(), k) == keys.end())
                throw std::runtime_error(std::string("no drawing beside ") + k);
        shotWidget(panel_, "hole-diagrams");
        endCommand();
    });

    step("an arrow dragged towards the horizon stays near the model", [&] {
        // Seen from the side, the X axis runs to a vanishing point: dragging its
        // arrow past it used to send the value to thousands of metres, which
        // broke the camera's depth range and then the picking.
        createFeature("hole");
        if (!commandActive()) throw std::runtime_error("hole did not start");
        viewport_->setStandardView(V3d_XnegYneg);
        viewport_->fitAll();
        updatePreview();
        pump();
        QPointF grab, dir;
        if (!viewport_->handleScreenAxis("center.x", grab, dir)) throw std::runtime_error("no centre arrow");
        drag(Qt::LeftButton, grab, grab + dir * 3000.0);
        core::Json p;
        QString error;
        if (!panel_->currentParams(p, error)) throw std::runtime_error("unreadable parameters");
        const double x = evalLength(p["center"][0].is_string() ? p["center"][0].get<std::string>() : p["center"][0].dump())
                             .value_or(0.0);
        out << "     centre x after the drag: " << x << " mm\n";
        if (!std::isfinite(x) || std::abs(x) > 20000) throw std::runtime_error("the drag ran off towards the horizon");
        endCommand();
        viewport_->setStandardView(V3d_XposYnegZpos);
    });

    // Steps of the interface packages, each in its own file.
    {
        SmokeKit kit;
        kit.step = step;
        kit.pump = pump;
        kit.shot = shot;
        kit.shotWidget = shotWidget;
        kit.click = [&](QPointF p, Qt::KeyboardModifiers m) { click(p, m); };
        kit.hover = hover;
        kit.drag = [&](Qt::MouseButton b, QPointF from, QPointF to, Qt::KeyboardModifiers m) { drag(b, from, to, m); };
        kit.center = center;
        kit.out = &out;
        part = "interface";
        if (wanted("interface")) smokeInterface(kit);
        part = "panels";
        if (wanted("panels")) smokePanels(kit);
        part = "print";
        if (wanted("print")) smokePrint(kit);
        part = "commands";
        if (wanted("commands")) smokeCommands(kit);
        part = "previews";
        if (wanted("previews")) smokePreviews(kit);
        part = "analysis";
        if (wanted("analysis")) smokeAnalysis(kit);
        part = "assistant";
        if (wanted("assistant")) smokeAssistant(kit);
        part = "publish";
        if (wanted("publish")) smokePublish(kit);
        part = "ai";
        if (wanted("ai")) smokeAiChat(kit);
    }

    part = "parts";
    step("purchased parts: a screw on the picked face and a T-slot profile, named for the parts list", [&] {
        modified_ = false;
        newDocument();
        runCommand("Box", [&] {
            doc_.addFeature("box", {{"width", "40"}, {"depth", "40"}, {"height", "10"}, {"corner", core::Json::array({"0", "0", "0"})}});
        });
        const std::string plateId = model_.bodies().back().id;
        std::string top;
        for (const auto& n : kernel::faceNames(model_.bodies().back()))
            if (auto fr = kernel::planeOfFace(model_.bodies().back(), n); fr && fr->normal.z > 0.99) top = n;
        viewport_->fitAll();
        viewport_->setSelectionFilter(SelectionFilter::Face);
        viewport_->setSelection({{plateId, top, {}}});
        pump();
        auto start = [&](const char* id) {
            auto it = actions_.find(QString("cmd:") + id);
            if (it == actions_.end()) throw std::runtime_error(std::string("no toolbar action for ") + id);
            it->second->trigger();
            if (!commandActive() || !activeDescriptor()) throw std::runtime_error(std::string(id) + " did not start");
            updatePreview();
            const QString status = panel_->statusText();
            out << "     " << id << ": " << status << "\n";
            if (!status.contains(QString::fromUtf8("✔"))) throw std::runtime_error("the preview failed: " + status.toStdString());
        };
        auto named = [&](const std::string& part) {
            for (const auto& b : model_.bodies())
                if (b.name.find(part) != std::string::npos) return &b;
            return static_cast<const kernel::Body*>(nullptr);
        };
        start("parts.screw");
        if (!panel_->pickText("face").contains(objectName(plateId))) throw std::runtime_error("the face was not taken from the selection");
        QPointF grab, dir;
        if (!viewport_->handleScreenAxis("length", grab, dir)) throw std::runtime_error("the length arrow is not on screen");
        shot("cmd-part-screw");
        shotWidget(panel_, "cmd-part-screw-panel");
        acceptCommand();
        const kernel::Body* screw = named("socket head cap screw");
        if (!screw) throw std::runtime_error("no body named as a screw");
        const auto [lo, hi] = kernel::boundingBox(*screw);
        out << "     " << QString::fromStdString(screw->name) << ": z " << lo.z << " .. " << hi.z << "\n";
        if (std::abs(lo.z - 0) > 0.02 || std::abs(hi.z - 13) > 0.02) throw std::runtime_error("the screw is not seated on the face");
        viewport_->setSelection({});
        pump();
        start("parts.profile");
        acceptCommand();
        if (!named("T-slot profile 20")) throw std::runtime_error("no body named as a T-slot profile");
        viewport_->fitAll();
        pump();
        shot("parts-screw-profile");
        modified_ = false;
        newDocument();
    });

    step("purchased parts drop into picked holes: screw, insert and bearing, sized to the hole", [&] {
        struct Case {
            const char* hole;
            core::Json params;
            double wallRadius;
            const char* part;
            const char* sizeKey;
            const char* size;
            const char* shotName;
        };
        const Case cases[] = {
            {"bolt_hole", {{"size", "M4"}, {"head", "counterbore"}}, 2.0, "parts.screw", "size", "M4", "parts-screw-in-hole"},
            {"insert_hole", {{"size", "M3"}}, 2.0, "parts.insert", "size", "M3", "parts-insert-in-hole"},
            {"bearing_pocket", {{"bearing", "608"}}, 11.0, "parts.bearing", "bearing", "608", "parts-bearing-in-pocket"},
        };
        for (const Case& k : cases) {
            modified_ = false;
            newDocument();
            runCommand("Box", [&] {
                doc_.addFeature("box", {{"width", "40"}, {"depth", "40"}, {"height", "12"}, {"corner", core::Json::array({"0", "0", "0"})}});
            });
            const std::string plateId = model_.bodies().back().id;
            std::string top;
            for (const auto& n : kernel::faceNames(model_.bodies().back()))
                if (auto fr = kernel::planeOfFace(model_.bodies().back(), n); fr && fr->normal.z > 0.99) top = n;
            core::Json hp = k.params;
            hp["face"] = plateId + "|" + top;
            runCommand("Hole", [&] { doc_.addFeature(k.hole, hp); });
            // Pick the round wall of the hole, as a click inside it does.
            const kernel::Body& plate = *model_.body(plateId);
            std::string wall;
            double err = 1e9;
            for (const auto& n : kernel::faceNames(plate)) {
                const TopoDS_Shape f = kernel::findByName(plate, n);
                if (f.IsNull() || f.ShapeType() != TopAbs_FACE) continue;
                BRepAdaptor_Surface surf(TopoDS::Face(f));
                if (surf.GetType() == GeomAbs_Cylinder && std::abs(surf.Cylinder().Radius() - k.wallRadius) < err)
                    err = std::abs(surf.Cylinder().Radius() - k.wallRadius), wall = n;
            }
            if (wall.empty()) throw std::runtime_error(std::string("no round wall in the ") + k.hole);
            viewport_->setSelectionFilter(SelectionFilter::Face);
            viewport_->setSelection({{plateId, wall, {}}});
            pump();
            auto it = actions_.find(QString("cmd:") + k.part);
            if (it == actions_.end()) throw std::runtime_error(std::string("no toolbar action for ") + k.part);
            it->second->trigger();
            if (!commandActive()) throw std::runtime_error(std::string(k.part) + " did not start");
            updatePreview();
            const QString status = panel_->statusText();
            out << "     " << k.part << " in " << k.hole << ": " << status << "\n";
            if (!status.contains(QString::fromUtf8("✔"))) throw std::runtime_error("the preview failed: " + status.toStdString());
            viewport_->fitAll();
            pump();
            shot(k.shotName);
            acceptCommand();
            const core::FeatureRecord& f = doc_.features().back();
            const std::string size = f.params.value(k.sizeKey, "");
            out << "     size: " << QString::fromStdString(size) << ", body: "
                << QString::fromStdString(model_.bodies().back().name) << "\n";
            if (size != k.size) throw std::runtime_error(std::string("the size did not follow the hole: ") + size);
            // A heat-set insert is wider than its hole on purpose (it melts in).
            if (std::string(k.part) != "parts.insert" && kernel::interferes(*model_.body(plateId), model_.bodies().back()))
                throw std::runtime_error("the part cuts into the plate instead of sitting in the hole");
        }
        modified_ = false;
        newDocument();
    });

    if (!ran) {
        ++failures;
        out << "FAIL no step matches NIVELEER_SMOKE_PARTS\n";
    }
    out << "     " << ran << " steps\n";
    out << (failures ? "SMOKE TEST FAILED: " + QString::number(failures) + " failure(s)\n" : "SMOKE TEST PASSED\n");
    out.flush();
    return failures;
}

}  // namespace modeler::app
