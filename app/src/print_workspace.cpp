// The print workspace: state, plan, the print view and the layout edits.
// The panel is in print_panel.cpp, exports, slicers and the fit calibration
// in print_export.cpp.
// SPDX-License-Identifier: MIT
#include "print_workspace.h"

#include "main_window.h"
#include "print_text.h"
#include "printer_dialog.h"
#include "slicer_launch.h"
#include "theme.h"
#include "viewport.h"

#include <AIS_Shape.hxx>
#include <AIS_TextLabel.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <BRepBndLib.hxx>
#include <Graphic3d_AspectFillArea3d.hxx>
#include <Prs3d_Drawer.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Prs3d_ShadingAspect.hxx>
#include <TCollection_ExtendedString.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <gp_QuaternionSLerp.hxx>

#include <QTabWidget>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include "dock_layout.h"
#include <QEasingCurve>
#include <QIconEngine>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTimer>
#include <QToolButton>
#include <QVariantAnimation>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <sstream>

namespace modeler::app {

namespace {

Quantity_Color occColor(const QColor& c) {
    return Quantity_Color(c.redF(), c.greenF(), c.blueF(), Quantity_TOC_sRGB);
}

Quantity_Color occColor(const std::string& hex) {
    const QColor c(QString::fromStdString(hex));
    return occColor(c.isValid() ? c : QColor(0xd0, 0xd0, 0xd0));
}

// ----- Icons of the Print tab (drawn in code, in the colours of the theme) -----

class PrintIconEngine final : public QIconEngine {
public:
    explicit PrintIconEngine(QString name) : name_(std::move(name)) {}
    QIconEngine* clone() const override { return new PrintIconEngine(name_); }
    void paint(QPainter* p, const QRect& rect, QIcon::Mode mode, QIcon::State) override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        p->translate(rect.topLeft());
        const double s = std::min(rect.width(), rect.height()) / 64.0;
        p->scale(s, s);
        draw(*p, mode == QIcon::Disabled);
        p->restore();
    }
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        QPixmap pm(size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        paint(&p, QRect(QPoint(0, 0), size), mode, state);
        return pm;
    }

private:
    void draw(QPainter& p, bool disabled) const {
        QColor ink = theme::color(theme::Role::Text);
        QColor fill = theme::isDark() ? QColor(0x5f, 0x72, 0x87) : QColor(0xc9, 0xd5, 0xe2);
        QColor accent = theme::color(theme::Role::Accent);
        QColor warm = QColor(0xf2, 0xa9, 0x00);
        if (disabled) {
            ink.setAlphaF(0.35f);
            fill.setAlphaF(0.35f);
            accent.setAlphaF(0.35f);
            warm.setAlphaF(0.35f);
        }
        const QPen pen(ink, 3.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(pen);
        auto bed = [&](double y = 44) {
            // A bed in perspective: a flat parallelogram with grid lines.
            QPolygonF plate{{6, y + 8}, {46, y + 8}, {58, y - 6}, {18, y - 6}};
            p.setBrush(fill);
            p.drawPolygon(plate);
            p.setPen(QPen(ink, 1.4));
            for (int i = 1; i < 4; ++i) {
                const double t = i / 4.0;
                p.drawLine(QPointF(6 + 40 * t, y + 8), QPointF(18 + 40 * t, y - 6));
            }
            p.setPen(pen);
        };
        auto block = [&](QRectF r, const QColor& c) {
            p.setBrush(c);
            p.drawRoundedRect(r, 2, 2);
        };
        auto arrowArc = [&](bool left) {
            QPainterPath path;
            path.arcMoveTo(QRectF(12, 12, 40, 40), left ? 30 : 150);
            path.arcTo(QRectF(12, 12, 40, 40), left ? 30 : 150, left ? 240 : -240);
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
            const QPointF end = path.currentPosition();
            const double a = left ? -60 : 240;
            const double r = a * std::numbers::pi / 180;
            const QPointF d(std::cos(r), -std::sin(r));
            const QPointF n(-d.y(), d.x());
            p.setBrush(ink);
            p.drawPolygon(QPolygonF{end + d * 8, end + n * 7, end - n * 7});
        };
        const QString& n = name_;
        if (n == "bed") {
            bed();
            block(QRectF(22, 18, 16, 20), accent);
            block(QRectF(40, 24, 10, 14), fill);
        } else if (n == "lay-flat") {
            bed(48);
            p.setBrush(accent);
            p.drawPolygon(QPolygonF{{20, 46}, {44, 46}, {50, 38}, {26, 38}});
            p.setBrush(Qt::NoBrush);
            p.drawLine(QPointF(34, 8), QPointF(34, 30));
            p.setBrush(ink);
            p.drawPolygon(QPolygonF{{34, 34}, {28, 25}, {40, 25}});
        } else if (n == "orient") {
            bed();
            p.setBrush(fill);
            p.drawPolygon(QPolygonF{{24, 40}, {44, 40}, {34, 14}});
            p.setPen(QPen(accent, 3.2, Qt::SolidLine, Qt::RoundCap));
            p.drawArc(QRectF(10, 6, 44, 44), 30 * 16, 120 * 16);
        } else if (n == "arrange") {
            bed();
            block(QRectF(14, 22, 12, 14), accent);
            block(QRectF(30, 26, 10, 10), fill);
            block(QRectF(44, 20, 10, 16), fill);
        } else if (n == "plates") {
            p.setBrush(fill);
            p.drawRoundedRect(QRectF(6, 30, 26, 22), 3, 3);
            p.setBrush(accent);
            p.drawRoundedRect(QRectF(32, 12, 26, 22), 3, 3);
        } else if (n == "rot-left" || n == "rot-right") {
            arrowArc(n == "rot-left");
            p.setPen(QPen(ink, 2));
            p.drawText(QRectF(14, 20, 36, 24), Qt::AlignCenter, "90");
        } else if (n == "exclude") {
            block(QRectF(14, 16, 36, 32), fill);
            p.setPen(QPen(QColor(0xe0, 0x45, 0x3a), 4, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(10, 54), QPointF(54, 10));
        } else if (n == "pin") {
            p.setBrush(accent);
            p.drawEllipse(QPointF(32, 20), 11, 11);
            p.drawLine(QPointF(32, 31), QPointF(32, 56));
        } else if (n == "printer") {
            p.setBrush(fill);
            p.drawRect(QRectF(8, 8, 48, 48));
            p.drawLine(QPointF(8, 20), QPointF(56, 20));
            block(QRectF(26, 20, 12, 10), accent);
            p.drawLine(QPointF(32, 30), QPointF(32, 36));
            p.drawLine(QPointF(16, 48), QPointF(48, 48));
        } else if (n == "material") {
            p.setBrush(fill);
            p.drawEllipse(QPointF(30, 32), 22, 22);
            p.setBrush(accent);
            p.drawEllipse(QPointF(30, 32), 8, 8);
            p.setBrush(Qt::NoBrush);
            p.drawLine(QPointF(48, 46), QPointF(58, 58));
        } else if (n == "process") {
            for (int i = 0; i < 4; ++i) block(QRectF(10, 12 + i * 11, 44, 7), i == 3 ? accent : fill);
        } else if (n == "profiles") {
            p.setBrush(fill);
            p.drawRoundedRect(QRectF(8, 10, 34, 44), 3, 3);
            for (int i = 0; i < 3; ++i) p.drawLine(QPointF(14, 22 + i * 10), QPointF(36, 22 + i * 10));
            p.setBrush(accent);
            p.drawEllipse(QPointF(46, 44), 11, 11);
            p.setBrush(theme::color(theme::Role::Base));
            p.drawEllipse(QPointF(46, 44), 4, 4);
        } else if (n == "export-3mf" || n == "export-zip") {
            p.setBrush(fill);
            p.drawRoundedRect(QRectF(12, 6, 36, 46), 3, 3);
            p.setPen(QPen(ink, 2));
            QFont f = p.font();
            f.setPixelSize(13);
            f.setBold(true);
            p.setFont(f);
            p.drawText(QRectF(12, 12, 36, 20), Qt::AlignCenter, n == "export-3mf" ? "3MF" : "ZIP");
            p.setPen(pen);
            p.setBrush(accent);
            p.drawPolygon(QPolygonF{{30, 60}, {20, 46}, {26, 46}, {26, 36}, {34, 36}, {34, 46}, {40, 46}});
        } else if (n == "slicer") {
            for (int i = 0; i < 4; ++i) block(QRectF(14 + i * 2, 40 - i * 8, 36 - i * 4, 6), i % 2 ? fill : accent);
            p.setBrush(warm);
            p.drawPolygon(QPolygonF{{40, 6}, {54, 6}, {47, 18}});
        } else if (n == "calibrate") {
            p.setBrush(fill);
            p.drawRoundedRect(QRectF(4, 22, 56, 26), 3, 3);
            for (int i = 0; i < 4; ++i) {
                const double r = 4.5 + i * 0.6;
                p.setBrush(theme::color(theme::Role::Base));
                p.drawEllipse(QPointF(12 + i * 13.5, 35), r + 1.2, r + 1.2);
                p.setBrush(accent);
                p.drawEllipse(QPointF(12 + i * 13.5, 35), 4.5, 4.5);
            }
        } else {
            p.setBrush(fill);
            p.drawRoundedRect(QRectF(12, 12, 40, 40), 6, 6);
        }
    }
    QString name_;
};

QIcon printIcon(const QString& name) { return QIcon(new PrintIconEngine(name)); }

}  // namespace

// ----- Construction -----

PrintWorkspace::PrintWorkspace(MainWindow* window) : QObject(window), w_(window) {
    reloadProfiles();
    createActions();
    createToolbar();
    panel_ = createPanel();
    w_->dockStack_->addWidget(panel_);
    // Something else took the right-hand panel (a command, a sketch, render
    // mode): the print view ends, the design is shown as modelled.
    connect(w_->dockStack_, &QStackedWidget::currentChanged, this, [this] {
        if (active_ && w_->dockStack_->currentWidget() != panel_) setActive(false);
    });
    Viewport* v = w_->viewport_;
    v->printCanDrag = [this](const std::string& id) {
        if (layFlat_ || w_->commandActive()) return false;
        const auto* b = plan().find(id);
        return b && b->placed;
    };
    v->printDragged = [this](const std::string& id, double dx, double dy, bool finished) {
        dragPreview(id, dx, dy, finished);
    };
    connect(v, &Viewport::selectionChanged, this, [this] {
        if (active_) selectionChanged();
    });
    connect(v, &Viewport::handleDragged, this, [this](const QString& key, double value) {
        if (key != "print:rotate" || !active_) return;
        const auto sel = selectedBodies();
        if (sel.size() != 1) return;
        const auto* b = plan().find(sel.front());
        if (!b) return;
        const auto* pl = plan().layout.find(sel.front());
        if (rotating_.empty()) {
            rotating_ = sel.front();
            rotateStart_ = pl ? pl->rotationZ : 0;
        }
        lastRotateValue_ = value;
        // Live: turn the shown body about the vertical through its footprint.
        double minX = 1e300, maxX = -1e300, minY = 1e300, maxY = -1e300;
        for (const auto& q : b->footprint) {
            minX = std::min(minX, q.x), maxX = std::max(maxX, q.x);
            minY = std::min(minY, q.y), maxY = std::max(maxY, q.y);
        }
        const double off = sideBySide_ ? b->plate * platePitch() : 0;
        gp_Trsf turn;
        turn.SetRotation(gp_Ax1(gp_Pnt((minX + maxX) / 2 + off, (minY + maxY) / 2, 0), gp_Dir(0, 0, 1)),
                         (value - rotateStart_) * std::numbers::pi / 180);
        w_->viewport_->setPrintOffset(rotating_, turn);
        // Move the arrow along with the value.
        updateRotateHandle();
    });
    connect(v, &Viewport::handleReleased, this, [this](const QString& key) {
        if (key != "print:rotate" || rotating_.empty()) return;
        const std::string id = rotating_;
        rotating_.clear();
        w_->viewport_->setPrintOffset(id, gp_Trsf());
        setRotation(id, lastRotateValue_);
    });
    auto* escape = new QAction(this);
    escape->setShortcut(Qt::Key_Escape);
    escape->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    w_->viewport_->addAction(escape);
    connect(escape, &QAction::triggered, this, [this] {
        if (layFlat_) setLayFlatMode(false);
        else if (active_) w_->viewport_->clearSelection();
    });
    updateActions();
}

PrintWorkspace::~PrintWorkspace() = default;

QString PrintWorkspace::userProfileDir() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/profiles";
}

void PrintWorkspace::reloadProfiles() {
    profiles_ = print::ProfileLibrary::load({}, userProfileDir().toStdWString());
    ++profilesRevision_;
    planValid_ = false;
}

// ----- Actions and the Print tab -----

void PrintWorkspace::createActions() {
    auto make = [this](const char* key, const char* english, const char* tip, const QString& icon,
                       const std::function<void()>& fn, bool checkable = false) {
        auto* a = new QAction(printIcon(icon), pt(english), w_);
        a->setToolTip(pt(tip));
        a->setStatusTip(pt(tip));
        a->setProperty("englishText", QString::fromUtf8(english));
        a->setCheckable(checkable);
        a->setObjectName(QString("print:") + key);
        if (fn) connect(a, &QAction::triggered, this, fn);
        w_->actions_[QString("print:") + key] = a;
        return a;
    };
    make("view", "Print View", "Show the parts lying on the print beds, as they will be printed", "bed",
         [this] { setActive(w_->actions_["print:view"]->isChecked()); }, true);
    make("lay-flat", "Lay Flat", "Click a face: the part lies on it on the bed", "lay-flat",
         [this] { setLayFlatMode(w_->actions_["print:lay-flat"]->isChecked()); }, true);
    QAction* orient = make("auto-orient", "Auto Orient",
                           "Turn the selected parts (or all) so they need the least support", "orient",
                           [this] { setRestMode(targetBodies(), print::RestMode::AutoOverhang); });
    {
        auto* m = new QMenu(w_);
        m->addAction(pt("Least Support"), this, [this] { setRestMode(targetBodies(), print::RestMode::AutoOverhang); });
        m->addAction(pt("On the Largest Flat Face"), this,
                     [this] { setRestMode(targetBodies(), print::RestMode::AutoFlat); });
        m->addAction(pt("As Designed"), this, [this] { setRestMode(targetBodies(), print::RestMode::AsDesigned); });
        orient->setMenu(m);
        orient->setProperty("printPopup", "split");
    }
    QAction* arr = make("arrange", "Arrange", "Spread the parts over the plates of the printer, without overlaps",
                        "arrange", [this] { arrange(false); });
    {
        auto* m = new QMenu(w_);
        m->addAction(pt("Arrange (Pinned Parts Stay)"), this, [this] { arrange(false); });
        m->addAction(pt("Arrange All (Unpin Every Part)"), this, [this] { arrange(true); });
        arr->setMenu(m);
        arr->setProperty("printPopup", "split");
    }
    QAction* plates = make("plates", "Plates", "Show the plates side by side or one at a time", "plates", nullptr);
    platesMenu_ = new QMenu(w_);
    connect(platesMenu_, &QMenu::aboutToShow, this, [this] {
        platesMenu_->clear();
        QAction* side = platesMenu_->addAction(pt("Side by Side"), this, [this](bool on) { setSideBySide(on); });
        side->setCheckable(true);
        side->setChecked(sideBySide_);
        const int count = plan().plateCount;
        platesMenu_->addSeparator();
        for (int k = 0; k < count; ++k) {
            QAction* a = platesMenu_->addAction(pt("Plate %1").arg(k + 1), this, [this, k] { setCurrentPlate(k); });
            a->setCheckable(true);
            a->setChecked(k == plate_);
        }
        const auto sel = selectedBodies();
        if (!sel.empty()) {
            platesMenu_->addSeparator();
            QMenu* to = platesMenu_->addMenu(pt("Move Selection to Plate"));
            for (int k = 0; k <= count && k < plan().printer.maxPlates; ++k)
                to->addAction(k < count ? pt("Plate %1").arg(k + 1) : pt("New Plate"), this,
                              [this, sel, k] { moveToPlate(sel, k); });
        }
    });
    plates->setMenu(platesMenu_);
    plates->setProperty("printPopup", "instant");
    make("rotate-left", "Turn Left", "Turn the selected parts 90 degrees to the left on the bed", "rot-left",
         [this] { rotateBy(selectedBodies(), 90); });
    make("rotate-right", "Turn Right", "Turn the selected parts 90 degrees to the right on the bed", "rot-right",
         [this] { rotateBy(selectedBodies(), -90); });
    make("exclude", "Exclude", "Leave the selected parts out of the print", "exclude",
         [this] { setExcluded(selectedBodies(), w_->actions_["print:exclude"]->isChecked()); }, true);
    make("pin", "Pin", "Keep the selected parts where they are when arranging", "pin",
         [this] { setPinned(selectedBodies(), w_->actions_["print:pin"]->isChecked()); }, true);

    QAction* printer = make("printer", "Printer", "The printer of this design", "printer", nullptr);
    printerMenu_ = new QMenu(w_);
    printer->setMenu(printerMenu_);
    printer->setProperty("printPopup", "instant");
    QAction* material = make("material", "Material", "The material of this design", "material", nullptr);
    materialMenu_ = new QMenu(w_);
    material->setMenu(materialMenu_);
    material->setProperty("printPopup", "instant");
    QAction* process = make("process", "Settings", "Layer height, walls and infill used for the estimate", "process",
                            nullptr);
    processMenu_ = new QMenu(w_);
    process->setMenu(processMenu_);
    process->setProperty("printPopup", "instant");
    auto fillMenu = [this](QMenu* m, int kind) {
        m->clear();
        const auto& layout = plan().layout;
        auto add = [&](const std::string& id, const std::string& name, const std::string& current) {
            QAction* a = m->addAction(QString::fromStdString(name.empty() ? id : name));
            a->setCheckable(true);
            a->setChecked(id == current);
            connect(a, &QAction::triggered, this, [this, kind, id] {
                const auto& l = plan().layout;
                setProfiles(kind == 0 ? id : l.printerId, kind == 1 ? id : l.materialId, kind == 2 ? id : l.processId);
            });
        };
        if (kind == 0)
            for (const auto& p : profiles_.printers) add(p.id, p.name, plan().printer.id);
        if (kind == 1)
            for (const auto& p : profiles_.materials) add(p.id, p.name, plan().material.id);
        if (kind == 2)
            for (const auto& p : profiles_.processes) add(p.id, p.name, plan().process.id);
        (void)layout;
        m->addSeparator();
        m->addAction(w_->actions_["print:profiles"]);
    };
    connect(printerMenu_, &QMenu::aboutToShow, this, [this, fillMenu] { fillMenu(printerMenu_, 0); });
    connect(materialMenu_, &QMenu::aboutToShow, this, [this, fillMenu] { fillMenu(materialMenu_, 1); });
    connect(processMenu_, &QMenu::aboutToShow, this, [this, fillMenu] { fillMenu(processMenu_, 2); });
    make("profiles", "Profiles...", "Printers, materials and print settings: duplicate and edit your own", "profiles",
         [this] { showProfilesDialog(); });

    QAction* e3 = make("export-3mf", "Export 3MF", "Save the current plate as a 3MF file for a slicer", "export-3mf",
                       [this] { exportThreeMfInteractive({plate_, false}); });
    {
        auto* m = new QMenu(w_);
        m->addAction(pt("Current Plate..."), this, [this] { exportThreeMfInteractive({plate_, false}); });
        m->addAction(pt("All Plates in One File..."), this, [this] { exportThreeMfInteractive({-1, false}); });
        m->addAction(pt("One File per Plate..."), this, [this] { exportThreeMfInteractive({-1, true}); });
        e3->setMenu(m);
        e3->setProperty("printPopup", "split");
    }
    make("export-zip", "STL Files (ZIP)", "Save every part as an STL file lying on the bed, in one ZIP archive",
         "export-zip", [this] { exportStlZipInteractive(); });
    QAction* slicer = make("open-slicer", "Open in Slicer", "Open the current plate in a slicer", "slicer",
                           [this] { openInSlicer(); });
    slicerMenu_ = new QMenu(w_);
    connect(slicerMenu_, &QMenu::aboutToShow, this, [this] { updateSlicerActions(); });
    slicer->setMenu(slicerMenu_);
    slicer->setProperty("printPopup", "split");
    QAction* cal = make("calibrate", "Fit Calibration",
                        "Print a test piece to find the clearance your printer needs for fits", "calibrate",
                        [this] { addCalibrationPiece(); });
    {
        auto* m = new QMenu(w_);
        m->addAction(pt("Print a Test Piece"), this, [this] { addCalibrationPiece(); });
        m->addAction(pt("Which Peg Fit?..."), this, [this] { askCalibrationResult(); });
        cal->setMenu(m);
        cal->setProperty("printPopup", "split");
    }
#if !__has_include("modeler/generators/fasteners.h")
    cal->setVisible(false);
#endif
}

void PrintWorkspace::createToolbar() {
    auto group = [this](const QString& title, std::initializer_list<const char*> keys, bool compact) {
        QList<QAction*> list;
        for (const char* k : keys) list << w_->actions_[QString("print:") + k];
        QWidget* box = w_->addToolbarGroup("Print", title, list, compact);
        // Buttons with a menu: the arrow part opens it ("split"), or the whole
        // button does ("instant").
        for (auto* b : box->findChildren<QToolButton*>()) {
            QAction* a = b->defaultAction();
            if (!a || !a->menu()) continue;
            b->setPopupMode(a->property("printPopup").toString() == "instant" ? QToolButton::InstantPopup
                                                                              : QToolButton::MenuButtonPopup);
        }
    };
    group(pt("Printer"), {"printer", "material", "process", "profiles"}, false);
    group(pt("Layout"), {"view", "lay-flat", "auto-orient", "arrange", "plates"}, false);
    group(pt("Place"), {"rotate-left", "rotate-right", "exclude", "pin"}, true);
    group(pt("Export"), {"export-3mf", "export-zip"}, false);
    group(pt("Slicer"), {"open-slicer"}, false);
#if __has_include("modeler/generators/fasteners.h")
    group(pt("Calibrate"), {"calibrate"}, false);
#endif
}

void PrintWorkspace::updateActions() {
    auto& a = w_->actions_;
    a["print:view"]->setChecked(active_);
    a["print:lay-flat"]->setChecked(layFlat_);
    const auto sel = active_ ? selectedBodies() : std::vector<std::string>{};
    const bool any = !sel.empty();
    a["print:rotate-left"]->setEnabled(any);
    a["print:rotate-right"]->setEnabled(any);
    a["print:exclude"]->setEnabled(any);
    a["print:pin"]->setEnabled(any);
    bool excluded = any, pinned = any;
    if (any && planValid_) {
        for (const auto& id : sel)
            if (const auto* pl = plan_.layout.find(id)) {
                excluded = excluded && pl->excluded;
                pinned = pinned && pl->pinned;
            }
    }
    a["print:exclude"]->setChecked(any && excluded);
    a["print:pin"]->setChecked(any && pinned);
    // The default slicer button names the last used slicer (no search for
    // slicers here: that waits until the button or its menu is used).
    if (const QString last = slicers::lastUsedName(); !last.isEmpty()) {
        a["print:open-slicer"]->setText(pt("Open in %1").arg(last));
        a["print:open-slicer"]->setToolTip(pt("Open the current plate in %1").arg(last));
    } else {
        a["print:open-slicer"]->setText(pt("Open in Slicer"));
        a["print:open-slicer"]->setToolTip(pt("Open the current plate in a slicer"));
    }
}

// ----- Plan -----

std::vector<kernel::Body> PrintWorkspace::planBodies() {
    // The plan meshes the bodies it gets; it works on copies so the view's
    // presentations of the design bodies are never touched.
    std::vector<kernel::Body> out;
    std::map<std::string, CachedBody> next;
    for (const auto& b : w_->model_.bodies()) {
        if (b.shape.IsNull()) continue;
        auto it = detached_.find(b.id);
        CachedBody c;
        if (it != detached_.end() && it->second.tshape == b.shape.TShape().get() &&
            it->second.location == b.shape.Location()) {
            c = it->second;
        } else {
            c.tshape = b.shape.TShape().get();
            c.location = b.shape.Location();
            c.copy = kernel::detachedCopy(b);
        }
        c.copy.id = b.id;
        c.copy.name = b.name;
        c.copy.visible = b.visible;
        out.push_back(c.copy);
        next[b.id] = std::move(c);
    }
    detached_ = std::move(next);
    return out;
}

print::PrintPlan PrintWorkspace::buildPlan(const print::PrintLayout& layout, double tessellation, bool rearrange) {
    print::PlanOptions o;
    o.tessellation = {tessellation, 0.5, false};
    o.rearrange = rearrange;
    return print::buildPlan(planBodies(), layout, profiles_, o, w_->doc_.extra("render"));
}

std::string PrintWorkspace::planKey() const {
    std::ostringstream k;
    k << profilesRevision_ << '|' << w_->doc_.extra(print::kLayoutExtraKey).dump() << '|'
      << w_->doc_.extra("render").dump() << '|';
    for (const auto& b : w_->model_.bodies())
        k << b.id << ':' << b.name << ':' << std::hash<TopoDS_Shape>{}(b.shape) << ';';
    return k.str();
}

const print::PrintPlan& PrintWorkspace::plan() {
    const std::string key = planKey();
    if (planValid_ && key == planKey_) return plan_;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    try {
        plan_ = buildPlan(print::readLayout(w_->doc_), 0.05, false);
    } catch (const std::exception& e) {
        plan_ = print::PrintPlan{};
        plan_.warnings.push_back(e.what());
    }
    QApplication::restoreOverrideCursor();
    planKey_ = key;
    planValid_ = true;
    plate_ = std::clamp(plate_, 0, std::max(0, plan_.plateCount - 1));
    return plan_;
}

print::PrintLayout PrintWorkspace::editableLayout() { return plan().layout; }

void PrintWorkspace::commit(const QString& label, const print::PrintLayout& layout) {
    // The parts stay selected (their presentations are rebuilt at the new
    // place), so the next command works on them too.
    const auto selected = active_ ? selectedBodies() : std::vector<std::string>{};
    w_->runCommand(label, [&] { print::writeLayout(w_->doc_, layout); });
    if (!active_ || selected.empty() || layFlat_) return;
    std::vector<PickedItem> items;
    for (const auto& id : selected)
        if (const auto* b = plan().find(id); b && b->placed && !b->excluded && plateShown(b->plate))
            items.push_back(PickedItem{id, {}, {}});
    if (!items.empty()) w_->viewport_->setSelection(items);
}

void PrintWorkspace::designChanged() {
    applyNewDocumentClearance();
    if (!active_) {
        updateActions();  // the plan waits until it is needed (plan() checks its key)
        return;
    }
    // A sketch or a command took over: the print view ends.
    if (w_->sketchActive() || w_->commandActive()) {
        setActive(false);
        return;
    }
    plan();
    pushView();
    updatePanel();
    updateActions();
}

// ----- The print view -----

void PrintWorkspace::setActive(bool on) {
    if (on == active_) {
        updateActions();
        return;
    }
    Viewport* v = w_->viewport_;
    if (on) {
        if (w_->sketchActive()) w_->finishSketch();
        w_->endCommand();
        if (v->renderMode()) w_->leaveRender();
        active_ = true;
        // The print view has its own right-click menu.
        QObject::disconnect(v, &Viewport::contextMenuRequested, w_, &MainWindow::showViewportMenu);
        connect(v, &Viewport::contextMenuRequested, this, &PrintWorkspace::showContextMenu, Qt::UniqueConnection);
        w_->dockStack_->setCurrentWidget(panel_);
        w_->panelDock_->setWindowTitle(pt("Print"));
        DockLayout::open(w_->panelDock_);
        // The Print tab of the toolbar comes forward with the print view.
        for (int i = 0; w_->ribbon_ && i < w_->ribbon_->count(); ++i)
            if (w_->ribbon_->widget(i)->property("tabId").toString() == "Print" && w_->ribbon_->isTabVisible(i))
                w_->ribbon_->setCurrentIndex(i);
        plan();
        pushView();
        v->setBodies(w_->model_.bodies(), w_->hidden_);
        w_->refreshSceneExtras();  // sketches and planes stay with the design
        updatePanel();
        fitBeds();
        w_->statusBar()->showMessage(pt("Print view: drag a part to move it, click Lay Flat and a face to rest it on "
                                        "that face. Print View again goes back to the design."),
                                     8000);
    } else {
        active_ = false;
        fitKey_.clear();
        if (layFlat_) setLayFlatMode(false);
        if (animation_) animation_->stop();
        disconnect(v, &Viewport::contextMenuRequested, this, &PrintWorkspace::showContextMenu);
        connect(v, &Viewport::contextMenuRequested, w_, &MainWindow::showViewportMenu, Qt::UniqueConnection);
        v->setPrintView(false);
        v->setOverlay("print-beds", {});
        v->setOverlay("print-ring", {});
        if (!w_->commandActive()) v->clearHandles();
        v->setBodies(w_->model_.bodies(), w_->hidden_);
        w_->refreshSceneExtras();  // sketches and planes stay with the design
        if (w_->dockStack_->currentWidget() == panel_) w_->showIdlePanel();
    }
    updateActions();
}

double PrintWorkspace::platePitch() const {
    const double x = planValid_ ? plan_.printer.bedX : 220;
    return x + std::max(20.0, 0.15 * x);
}

bool PrintWorkspace::plateShown(int plate) const { return sideBySide_ || plate == plate_; }

gp_Trsf PrintWorkspace::viewTransform(const print::PlannedBody& b) const {
    gp_Trsf t = print::toTrsf(b.transform);
    if (sideBySide_ && b.plate != 0) {
        gp_Trsf off;
        off.SetTranslation(gp_Vec(b.plate * platePitch(), 0, 0));
        t = off.Multiplied(t);
    }
    return t;
}

std::set<std::string> PrintWorkspace::overlapping() const {
    std::set<std::string> out;
    if (!planValid_) return out;
    const auto& bodies = plan_.bodies;
    auto feature = [](const std::string& id) { return id.substr(0, id.find('.')); };
    for (std::size_t i = 0; i < bodies.size(); ++i)
        for (std::size_t j = i + 1; j < bodies.size(); ++j) {
            const auto& a = bodies[i];
            const auto& b = bodies[j];
            if (!a.placed || !b.placed || a.excluded || b.excluded || !a.solid || !b.solid || a.plate != b.plate)
                continue;
            // Parts of one feature kept together as designed (a test piece
            // printed in place: pegs standing in their holes) may nest.
            const auto* pa = plan_.layout.find(a.id);
            const auto* pb = plan_.layout.find(b.id);
            if (pa && pb && pa->pinned && pb->pinned && pa->rest == print::RestMode::AsDesigned &&
                pb->rest == print::RestMode::AsDesigned && feature(a.id) == feature(b.id))
                continue;
            if (print::convexOverlap(a.footprint, b.footprint, 0)) {
                out.insert(a.id);
                out.insert(b.id);
            }
        }
    return out;
}

bool PrintWorkspace::hasWarning(const print::PlannedBody& b) const {
    if (!b.solid || b.excluded) return false;
    return !b.placed || !b.fitsBed || overlapping().count(b.id);
}

QStringList PrintWorkspace::bodyWarnings(const print::PlannedBody& b) const {
    QStringList out;
    if (!b.solid) {
        out << pt("not a solid; it is not printed");
        return out;
    }
    if (b.excluded) return out;
    if (!b.placed) out << pt("no room on the plates");
    for (const auto& w : b.warnings) {
        if (w.find("taller than") != std::string::npos) out << pt("taller than the printer can build");
        else if (w.find("not inside the bed") != std::string::npos) out << pt("not inside the bed");
        else if (w.find("face it rested on is gone") != std::string::npos)
            out << pt("the face it rested on is gone; it lies on its largest flat face");
        else if (w.find("cannot be meshed") != std::string::npos) out << pt("cannot be meshed");
    }
    if (overlapping().count(b.id)) out << pt("overlaps another part");
    out.removeDuplicates();
    return out;
}

void PrintWorkspace::pushView() {
    if (!active_) return;
    const auto& p = plan();
    std::map<std::string, gp_Trsf> placement;
    std::map<std::string, Quantity_Color> tints;
    const auto overlaps = overlapping();
    const Quantity_Color warn = occColor(theme::color(theme::Role::Error));
    for (const auto& b : p.bodies) {
        if (!b.solid || !b.placed || b.excluded || !plateShown(b.plate)) continue;
        placement[b.id] = viewTransform(b);
        tints[b.id] = (!b.fitsBed || overlaps.count(b.id)) ? warn : occColor(b.color);
    }
    w_->viewport_->setPrintView(true, placement, tints);
    showBeds();
    updateRotateHandle();
    // Another printer or another number of plates: look at all beds again.
    const std::string key = p.printer.id + "|" + std::to_string(p.printer.bedX) + "|" + std::to_string(p.printer.bedY) +
                            "|" + std::to_string(sideBySide_ ? p.plateCount : 1);
    if (key != fitKey_ && !fitKey_.empty()) fitBeds();
    fitKey_ = key;
}

void PrintWorkspace::fitBeds() {
    const auto& p = plan();
    const auto& pr = p.printer;
    const int shown = sideBySide_ ? p.plateCount : 1;
    const double x1 = (shown - 1) * platePitch() + pr.bedX;
    const double y1 = pr.bedShape == print::BedShape::Circular ? pr.bedX : pr.bedY;
    double height = 10;
    for (const auto& b : p.bodies)
        if (b.placed && !b.excluded) {
            const auto box = print::meshBounds(b.mesh);
            if (!box.empty) height = std::max(height, box.max.z);
        }
    w_->viewport_->fitBox(gp_Pnt(-5, -12, 0), gp_Pnt(x1 + 5, y1 + 5, height));
}

void PrintWorkspace::showBeds() {
    const auto& p = plan();
    const auto& pr = p.printer;
    const bool round = pr.bedShape == print::BedShape::Circular;
    const double bx = pr.bedX, by = round ? pr.bedX : pr.bedY;
    std::vector<occ::handle<AIS_InteractiveObject>> objs;
    // A bed darker than light parts in both themes, with a grid only a little
    // lighter than the bed.
    auto mix = [](const QColor& a, const QColor& b, double t) {
        return QColor::fromRgbF(static_cast<float>(a.redF() * (1 - t) + b.redF() * t),
                                static_cast<float>(a.greenF() * (1 - t) + b.greenF() * t),
                                static_cast<float>(a.blueF() * (1 - t) + b.blueF() * t));
    };
    const bool dark = theme::isDark();
    const QColor surface = dark ? theme::color(theme::Role::Border).lighter(118) : theme::color(theme::Role::Subtle).lighter(118);
    const QColor lines = dark ? theme::color(theme::Role::Subtle) : theme::color(theme::Role::Panel);
    const Quantity_Color gridColor = occColor(mix(surface, lines, 0.22));
    const Quantity_Color majorColor = occColor(mix(surface, lines, 0.45));
    const Quantity_Color edgeColor = occColor(mix(surface, lines, 0.7));
    const Quantity_Color current = occColor(theme::color(theme::Role::Accent));
    const Quantity_Color label = occColor(theme::color(theme::Role::Muted));
    const int plates = sideBySide_ ? std::max(1, p.plateCount) : 1;
    for (int k = 0; k < plates; ++k) {
        const int plate = sideBySide_ ? k : plate_;
        const double ox = sideBySide_ ? k * platePitch() : 0;
        // The plate: a slab just below z = 0.
        TopoDS_Shape slab =
            round ? BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(ox + bx / 2, by / 2, -1.6), gp_Dir(0, 0, 1)), bx / 2, 1.5).Shape()
                  : BRepPrimAPI_MakeBox(gp_Pnt(ox, 0, -1.6), bx, by, 1.5).Shape();
        occ::handle<AIS_Shape> s = new AIS_Shape(slab);
        s->SetColor(occColor(surface));
        s->SetMaterial(Graphic3d_NameOfMaterial_Plastified);
        s->Attributes()->SetFaceBoundaryDraw(false);
        s->SetDisplayMode(AIS_Shaded);
        objs.push_back(s);
        // A subtle 10 mm grid, a line every 50 mm a little stronger.
        BRep_Builder bb;
        TopoDS_Compound grid, major;
        bb.MakeCompound(grid);
        bb.MakeCompound(major);
        const double z = 0.02;
        auto addLine = [&](gp_Pnt a, gp_Pnt b, bool strong) {
            if (a.Distance(b) < 1e-6) return;
            bb.Add(strong ? major : grid, BRepBuilderAPI_MakeEdge(a, b).Shape());
        };
        for (double x = 10; x < bx - 1e-6; x += 10) {
            double y0 = 0, y1 = by;
            if (round) {
                const double dx = x - bx / 2, r = bx / 2;
                if (std::abs(dx) >= r) continue;
                const double h = std::sqrt(r * r - dx * dx);
                y0 = by / 2 - h, y1 = by / 2 + h;
            }
            addLine(gp_Pnt(ox + x, y0, z), gp_Pnt(ox + x, y1, z), std::fmod(x, 50.0) < 1e-6);
        }
        for (double y = 10; y < by - 1e-6; y += 10) {
            double x0 = 0, x1 = bx;
            if (round) {
                const double dy = y - by / 2, r = bx / 2;
                if (std::abs(dy) >= r) continue;
                const double h = std::sqrt(r * r - dy * dy);
                x0 = bx / 2 - h, x1 = bx / 2 + h;
            }
            addLine(gp_Pnt(ox + x0, y, z), gp_Pnt(ox + x1, y, z), std::fmod(y, 50.0) < 1e-6);
        }
        for (auto [shape, width, color] : {std::tuple{grid, 1.0, gridColor}, std::tuple{major, 1.0, majorColor}}) {
            occ::handle<AIS_Shape> g = new AIS_Shape(shape);
            g->SetColor(color);
            g->SetWidth(width);
            g->SetDisplayMode(AIS_WireFrame);
            objs.push_back(g);
        }
        // The edge: the accent colour on the current plate.
        TopoDS_Compound edge;
        bb.MakeCompound(edge);
        if (round) {
            bb.Add(edge, BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(gp_Pnt(ox + bx / 2, by / 2, z), gp_Dir(0, 0, 1)), bx / 2)).Shape());
        } else {
            const gp_Pnt c[4] = {gp_Pnt(ox, 0, z), gp_Pnt(ox + bx, 0, z), gp_Pnt(ox + bx, by, z), gp_Pnt(ox, by, z)};
            for (int i = 0; i < 4; ++i) bb.Add(edge, BRepBuilderAPI_MakeEdge(c[i], c[(i + 1) % 4]).Shape());
        }
        occ::handle<AIS_Shape> e = new AIS_Shape(edge);
        e->SetColor(plate == plate_ && plates > 1 ? current : edgeColor);
        e->SetWidth(plate == plate_ && plates > 1 ? 3.0 : 2.0);
        e->SetDisplayMode(AIS_WireFrame);
        objs.push_back(e);
        // The printer's name and the plate number in front of the bed.
        occ::handle<AIS_TextLabel> t = new AIS_TextLabel();
        const QString text = (p.plateCount > 1 ? pt("Plate %1").arg(plate + 1) + "  ·  " : QString()) +
                             QString::fromStdString(pr.name);
        t->SetText(TCollection_ExtendedString(text.toUtf8().constData(), true));
        t->SetPosition(gp_Pnt(ox + 2, -7, 0));
        t->SetColor(plate == plate_ && plates > 1 ? current : label);
        t->SetHeight(14);
        t->SetFont("Segoe UI");
        t->SetHJustification(Graphic3d_HTA_LEFT);
        t->SetVJustification(Graphic3d_VTA_CENTER);
        objs.push_back(t);
    }
    w_->viewport_->setOverlay("print-beds", objs);
}

void PrintWorkspace::updateRotateHandle() {
    Viewport* v = w_->viewport_;
    if (w_->commandActive()) return;  // the command's own handles
    const auto sel = active_ && !layFlat_ ? selectedBodies() : std::vector<std::string>{};
    const auto* b = sel.size() == 1 ? plan().find(sel.front()) : nullptr;
    if (!b || !b->placed || !plateShown(b->plate)) {
        if (v->handleCount()) v->clearHandles();
        if (v->overlaySize("print-ring")) v->setOverlay("print-ring", {});
        return;
    }
    double minX = 1e300, maxX = -1e300, minY = 1e300, maxY = -1e300;
    for (const auto& q : b->footprint) {
        minX = std::min(minX, q.x), maxX = std::max(maxX, q.x);
        minY = std::min(minY, q.y), maxY = std::max(maxY, q.y);
    }
    const double off = sideBySide_ ? b->plate * platePitch() : 0;
    Viewport::DragHandle h;
    h.key = "print:rotate";
    h.angular = true;
    h.center = gp_Pnt((minX + maxX) / 2 + off, (minY + maxY) / 2, 0.5);
    h.axis = gp_Dir(0, 0, 1);
    h.zeroDir = gp_Dir(1, 0, 0);
    h.radius = std::hypot(maxX - minX, maxY - minY) / 2 + 6;
    const auto* pl = plan_.layout.find(b->id);
    h.value = !rotating_.empty() ? lastRotateValue_ : (pl ? pl->rotationZ : 0);
    h.minValue = -1e6;
    h.maxValue = 1e6;
    v->setHandles({h});
    // The ring the arrow travels on.
    if (rotating_.empty()) {
        occ::handle<AIS_Shape> ring = new AIS_Shape(
            BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(h.center, gp_Dir(0, 0, 1)), h.radius)).Shape());
        ring->SetColor(occColor(theme::color(theme::Role::Accent)));
        ring->SetWidth(1.5);
        ring->SetDisplayMode(AIS_WireFrame);
        v->setOverlay("print-ring", {ring});
    }
    v->redrawPrintView();
}

std::vector<std::string> PrintWorkspace::selectedBodies() const {
    std::vector<std::string> out;
    for (const auto& id : w_->selectionContext().bodyIds)
        if (planValid_ && plan_.find(id) && plan_.find(id)->solid) out.push_back(id);
    return out;
}

std::vector<std::string> PrintWorkspace::targetBodies() const {
    auto sel = selectedBodies();
    if (!sel.empty() || !planValid_) return sel;
    for (const auto& b : plan_.bodies)
        if (b.solid && !b.excluded) sel.push_back(b.id);
    return sel;
}

void PrintWorkspace::selectionChanged() {
    if (layFlat_) {
        const auto sel = w_->viewport_->selection();
        if (sel.size() == 1 && sel.front().kind == PickKind::Face && plan().find(sel.front().bodyId)) {
            const std::string body = sel.front().bodyId, face = sel.front().name;
            // After the selection signal has been handled everywhere.
            QTimer::singleShot(0, this, [this, body, face] {
                w_->viewport_->clearSelection();
                layFlatOnFace(body, face);
            });
            return;
        }
    }
    // A picked part makes its plate the current one.
    const auto sel = selectedBodies();
    if (sel.size() == 1)
        if (const auto* b = plan().find(sel.front()); b && b->placed && b->plate != plate_) {
            plate_ = b->plate;
            if (sideBySide_) showBeds();
        }
    updateRotateHandle();
    updateActions();
    syncPartsSelection();
}

void PrintWorkspace::setCurrentPlate(int plate) {
    plate = std::clamp(plate, 0, std::max(0, plan().plateCount - 1));
    if (plate == plate_) return;
    plate_ = plate;
    if (active_) {
        pushView();
        w_->viewport_->setBodies(w_->model_.bodies(), w_->hidden_);
        updatePanel();
    }
}

void PrintWorkspace::setSideBySide(bool on) {
    if (on == sideBySide_) return;
    sideBySide_ = on;
    if (active_) {
        pushView();
        w_->viewport_->setBodies(w_->model_.bodies(), w_->hidden_);
        updatePanel();
        fitBeds();
    }
}

void PrintWorkspace::setLayFlatMode(bool on) {
    if (on == layFlat_) {
        updateActions();
        return;
    }
    Viewport* v = w_->viewport_;
    if (on) {
        if (!active_) setActive(true);
        if (!active_) return;
        layFlat_ = true;
        savedFilter_ = static_cast<int>(v->selectionFilter());
        // A face already picked: lay it down at once (the selection is the context).
        const auto sel = v->selection();
        v->setSelectionFilter(SelectionFilter::Face);
        if (sel.size() == 1 && sel.front().kind == PickKind::Face && plan().find(sel.front().bodyId))
            layFlatOnFace(sel.front().bodyId, sel.front().name);
        w_->statusBar()->showMessage(pt("Click the face each part should lie on. Esc ends."), 6000);
    } else {
        layFlat_ = false;
        if (savedFilter_ >= 0) v->setSelectionFilter(static_cast<SelectionFilter>(savedFilter_));
        savedFilter_ = -1;
    }
    updateRotateHandle();
    updateActions();
    updatePanel();
}

// ----- Layout edits -----

void PrintWorkspace::layFlatOnFace(const std::string& bodyId, const std::string& faceName) {
    const auto* before = plan().find(bodyId);
    if (!before || !before->solid) return;
    // Only a flat face can carry the part.
    bool planar = false;
    for (const auto& c : planBodies())
        if (c.id == bodyId)
            for (const auto& f : print::planarFaces(c)) planar = planar || f.name == faceName;
    if (!planar) {
        w_->statusBar()->showMessage(pt("Only a flat face can lie on the bed."), 5000);
        return;
    }
    const gp_Trsf from = viewTransform(*before);
    auto layout = editableLayout();
    auto* pl = layout.find(bodyId);
    if (!pl) return;
    pl->rest = print::RestMode::Face;
    pl->restFace = print::makeFaceRef(bodyId, faceName);
    pl->rotationZ = 0;
    commit(pt("Lay Flat on Face"), layout);
    animateTo(bodyId, from);
}

void PrintWorkspace::setRestMode(const std::vector<std::string>& bodyIds, print::RestMode mode) {
    if (bodyIds.empty()) return;
    auto layout = editableLayout();
    std::map<std::string, gp_Trsf> before;
    for (const auto& id : bodyIds) {
        if (auto* pl = layout.find(id)) {
            pl->rest = mode;
            pl->restFace.clear();
            pl->rotationZ = 0;
        }
        if (const auto* b = plan_.find(id); b && b->placed) before[id] = viewTransform(*b);
    }
    commit(mode == print::RestMode::AutoOverhang ? pt("Auto Orient")
           : mode == print::RestMode::AutoFlat   ? pt("Lay on Largest Flat Face")
                                                 : pt("Print as Designed"),
           layout);
    if (before.size() == 1) animateTo(before.begin()->first, before.begin()->second);
}

void PrintWorkspace::rotateBy(const std::vector<std::string>& bodyIds, double degrees) {
    if (bodyIds.empty()) return;
    auto layout = editableLayout();
    for (const auto& id : bodyIds)
        if (auto* pl = layout.find(id)) {
            double a = std::fmod(pl->rotationZ + degrees, 360.0);
            if (a < 0) a += 360;
            pl->rotationZ = a;
        }
    commit(degrees > 0 ? pt("Turn Left") : pt("Turn Right"), layout);
}

void PrintWorkspace::setRotation(const std::string& bodyId, double degrees) {
    auto layout = editableLayout();
    auto* pl = layout.find(bodyId);
    if (!pl) return;
    double a = std::fmod(degrees, 360.0);
    if (a < 0) a += 360;
    if (std::abs(a - pl->rotationZ) < 1e-9) {
        pushView();
        w_->viewport_->setBodies(w_->model_.bodies(), w_->hidden_);
        return;
    }
    pl->rotationZ = a;
    commit(pt("Turn on Bed"), layout);
}

void PrintWorkspace::moveBy(const std::string& bodyId, double dx, double dy) {
    auto layout = editableLayout();
    auto* pl = layout.find(bodyId);
    if (!pl) return;
    const auto& pr = plan().printer;
    double viewX = (sideBySide_ ? pl->plate * platePitch() : 0) + pl->x + dx;
    int plate = pl->plate;
    if (sideBySide_) {
        plate = static_cast<int>(std::lround((viewX - pr.bedX / 2) / platePitch()));
        plate = std::clamp(plate, 0, std::max(0, pr.maxPlates - 1));
        viewX -= plate * platePitch();
    }
    pl->plate = plate;
    pl->x = viewX;
    pl->y += dy;
    pl->placed = true;
    pl->pinned = true;
    w_->viewport_->setPrintOffset(bodyId, gp_Trsf());
    commit(pt("Move on Bed"), layout);
}

void PrintWorkspace::setExcluded(const std::vector<std::string>& bodyIds, bool excluded) {
    if (bodyIds.empty()) return;
    auto layout = editableLayout();
    for (const auto& id : bodyIds)
        if (auto* pl = layout.find(id)) {
            pl->excluded = excluded;
            if (!excluded) pl->placed = false;  // back in: it gets a free spot
        }
    commit(excluded ? pt("Exclude from Print") : pt("Include in Print"), layout);
}

void PrintWorkspace::setPinned(const std::vector<std::string>& bodyIds, bool pinned) {
    if (bodyIds.empty()) return;
    auto layout = editableLayout();
    for (const auto& id : bodyIds)
        if (auto* pl = layout.find(id)) pl->pinned = pinned;
    commit(pinned ? pt("Pin") : pt("Unpin"), layout);
}

std::optional<std::pair<int, print::Vec2>> PrintWorkspace::freeSpot(const print::PrintLayout& layout,
                                                                    const std::string& bodyId, int plate) {
    const auto& p = plan();
    auto centred = [](const std::vector<print::Vec2>& hull, print::Vec2& centre) {
        double minX = 1e300, maxX = -1e300, minY = 1e300, maxY = -1e300;
        for (const auto& q : hull) {
            minX = std::min(minX, q.x), maxX = std::max(maxX, q.x);
            minY = std::min(minY, q.y), maxY = std::max(maxY, q.y);
        }
        centre = {(minX + maxX) / 2, (minY + maxY) / 2};
        std::vector<print::Vec2> out;
        for (const auto& q : hull) out.push_back({q.x - centre.x, q.y - centre.y});
        return out;
    };
    std::vector<print::ArrangeItem> items;
    std::size_t self = 0;
    for (const auto& b : p.bodies) {
        if (!b.solid || b.excluded || b.footprint.empty()) continue;
        const auto* pl = layout.find(b.id);
        if (!pl) continue;
        print::ArrangeItem it;
        it.id = b.id;
        print::Vec2 c;
        it.footprint = centred(b.footprint, c);
        if (b.id == bodyId) {
            self = items.size();
            it.fixed = false;
            it.allowRotation = false;
        } else {
            if (!pl->placed) continue;
            it.fixed = true;
            it.plate = pl->plate;
            it.position = {pl->x, pl->y};
        }
        items.push_back(std::move(it));
    }
    if (self >= items.size() || items[self].id != bodyId) return std::nullopt;
    print::ArrangeOptions o;
    o.spacing = layout.spacing;
    o.margin = layout.margin;
    o.allowRotation = false;
    o.centerOnPlate = false;
    o.firstPlate = plate;
    const auto r = print::arrange(items, p.printer, o);
    if (!r.items[self].placed) return std::nullopt;
    return std::pair{r.items[self].plate, r.items[self].position};
}

void PrintWorkspace::moveToPlate(const std::vector<std::string>& bodyIds, int plate) {
    if (bodyIds.empty()) return;
    auto layout = editableLayout();
    for (const auto& id : bodyIds) {
        auto* pl = layout.find(id);
        if (!pl) continue;
        pl->placed = false;  // not an obstacle for itself
        if (auto spot = freeSpot(layout, id, plate)) {
            pl->plate = spot->first;
            pl->x = spot->second.x;
            pl->y = spot->second.y;
            pl->placed = true;
            pl->pinned = true;
        }
    }
    commit(pt("Move to Plate"), layout);
    setCurrentPlate(plate);
}

void PrintWorkspace::arrange(bool unpinAll) {
    auto layout = editableLayout();
    if (unpinAll)
        for (auto& pl : layout.bodies) pl.pinned = false;
    print::PrintPlan p;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    try {
        p = buildPlan(layout, 0.05, true);
    } catch (const std::exception&) {
        QApplication::restoreOverrideCursor();
        return;
    }
    QApplication::restoreOverrideCursor();
    if (!active_) setActive(true);
    commit(pt("Arrange"), p.layout);
    if (!plan().notPlaced.empty())
        w_->statusBar()->showMessage(pt("Some parts do not fit on the bed of this printer."), 6000);
}

void PrintWorkspace::setProfiles(const std::string& printerId, const std::string& materialId,
                                 const std::string& processId) {
    auto layout = editableLayout();
    const bool printerChanged = layout.printerId != printerId && plan().printer.id != printerId;
    layout.printerId = printerId;
    layout.materialId = materialId;
    layout.processId = processId;
    if (printerChanged) {
        // Another bed: spread the parts again (pinned ones stay).
        try {
            layout = buildPlan(layout, 0.05, true).layout;
        } catch (const std::exception&) {
        }
    }
    commit(printerChanged ? pt("Change Printer") : pt("Change Print Profile"), layout);
}

void PrintWorkspace::showProfilesDialog() {
    const auto& l = plan().layout;
    ProfilesDialog dlg(userProfileDir(), plan().printer.id, plan().material.id, plan().process.id, w_);
    (void)l;
    dlg.exec();
    if (dlg.libraryChanged()) reloadProfiles();
    if (dlg.printerId() != plan().printer.id || dlg.materialId() != plan().material.id ||
        dlg.processId() != plan().process.id)
        setProfiles(dlg.printerId(), dlg.materialId(), dlg.processId());
    else if (dlg.libraryChanged())
        w_->refresh();
}

// ----- Mouse: drag on the bed, animation, context menu -----

void PrintWorkspace::dragPreview(const std::string& bodyId, double dx, double dy, bool finished) {
    if (finished) {
        if (std::abs(dx) < 1e-6 && std::abs(dy) < 1e-6) {
            w_->viewport_->setPrintOffset(bodyId, gp_Trsf());
            return;
        }
        moveBy(bodyId, dx, dy);
        return;
    }
    const auto* b = plan().find(bodyId);
    if (!b) return;
    gp_Trsf t;
    t.SetTranslation(gp_Vec(dx, dy, 0));
    w_->viewport_->setPrintOffset(bodyId, t);
    // Where would it land: on which plate, inside the bed, clear of the others?
    const auto& pr = plan_.printer;
    int plate = b->plate;
    double shiftX = dx;
    if (sideBySide_) {
        double minX = 1e300, maxX = -1e300;
        for (const auto& q : b->footprint) minX = std::min(minX, q.x), maxX = std::max(maxX, q.x);
        const double viewX = b->plate * platePitch() + (minX + maxX) / 2 + dx;
        plate = std::clamp(static_cast<int>(std::lround((viewX - pr.bedX / 2) / platePitch())), 0,
                           std::max(0, pr.maxPlates - 1));
        shiftX = dx + (b->plate - plate) * platePitch();
    }
    std::vector<print::Vec2> moved;
    for (const auto& q : b->footprint) moved.push_back({q.x + shiftX, q.y + dy});
    bool ok = print::insideBed(moved, pr, 0);
    for (const auto& o : plan_.bodies) {
        if (!ok) break;
        if (o.id == bodyId || !o.placed || o.excluded || !o.solid || o.plate != plate) continue;
        ok = !print::convexOverlap(moved, o.footprint, 0);
    }
    w_->viewport_->setPrintTint(bodyId, ok ? occColor(b->color) : occColor(theme::color(theme::Role::Error)));
}

void PrintWorkspace::animateTo(const std::string& bodyId, const gp_Trsf& from) {
    if (!active_ || !w_->interactive_) return;
    const auto* b = plan().find(bodyId);
    if (!b || !b->placed || !plateShown(b->plate)) return;
    const gp_Trsf to = viewTransform(*b);
    // Turn about the middle of the part, lifting it a little on the way.
    Bnd_Box box;
    for (const auto& c : planBodies())
        if (c.id == bodyId) BRepBndLib::Add(c.shape, box);
    if (box.IsVoid()) return;
    const gp_Pnt c = gp_Pnt((box.CornerMin().XYZ() + box.CornerMax().XYZ()) / 2);
    const double size = box.CornerMin().Distance(box.CornerMax());
    const gp_Quaternion q0 = from.GetRotation(), q1 = to.GetRotation();
    const gp_Pnt p0 = c.Transformed(from), p1 = c.Transformed(to);
    const gp_Trsf toInv = to.Inverted();
    if (animation_) animation_->stop();
    auto* anim = new QVariantAnimation(this);
    animation_ = anim;
    anim->setStartValue(0.0);
    anim->setEndValue(1.0);
    anim->setDuration(320);
    anim->setEasingCurve(QEasingCurve::InOutCubic);
    connect(anim, &QVariantAnimation::valueChanged, this, [=, this](const QVariant& v) {
        const double t = v.toDouble();
        const gp_Quaternion q = gp_QuaternionSLerp::Interpolate(q0, q1, t);
        gp_Trsf rot;
        rot.SetRotation(q);
        gp_Pnt pt = gp_Pnt(p0.XYZ() * (1 - t) + p1.XYZ() * t);
        pt.SetZ(pt.Z() + std::sin(t * std::numbers::pi) * 0.25 * size);
        gp_Trsf move;
        move.SetTranslation(gp_Vec(c.Transformed(rot), pt));
        const gp_Trsf now = move.Multiplied(rot);
        w_->viewport_->setPrintOffset(bodyId, now.Multiplied(toInv));
    });
    connect(anim, &QVariantAnimation::finished, this,
            [this, bodyId] { w_->viewport_->setPrintOffset(bodyId, gp_Trsf()); });
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

void PrintWorkspace::showContextMenu(const QPoint& globalPos) {
    if (!active_ || w_->commandActive()) return;
    QMenu menu(w_);
    const auto sel = selectedBodies();
    auto& a = w_->actions_;
    updateActions();
    if (!sel.empty()) {
        print::RestMode mode = print::RestMode::AutoFlat;
        bool same = true;
        for (std::size_t i = 0; i < sel.size(); ++i)
            if (const auto* pl = plan().layout.find(sel[i])) {
                if (i == 0) mode = pl->rest;
                else same = same && pl->rest == mode;
            }
        menu.addAction(a["print:lay-flat"]);
        QMenu* rest = menu.addMenu(pt("Rest"));
        auto restItem = [&](const QString& text, print::RestMode m) {
            QAction* item = rest->addAction(text, this, [this, sel, m] { setRestMode(sel, m); });
            item->setCheckable(true);
            item->setChecked(same && mode == m);
        };
        restItem(pt("On the Largest Flat Face"), print::RestMode::AutoFlat);
        restItem(pt("Least Support"), print::RestMode::AutoOverhang);
        restItem(pt("As Designed"), print::RestMode::AsDesigned);
        if (same && mode == print::RestMode::Face) {
            QAction* f = rest->addAction(pt("On a Picked Face"));
            f->setCheckable(true);
            f->setChecked(true);
            f->setEnabled(false);
        }
        menu.addAction(a["print:rotate-left"]);
        menu.addAction(a["print:rotate-right"]);
        menu.addSeparator();
        menu.addAction(a["print:exclude"]);
        menu.addAction(a["print:pin"]);
        QMenu* to = menu.addMenu(pt("Move to Plate"));
        const int count = plan().plateCount;
        for (int k = 0; k <= count && k < plan().printer.maxPlates; ++k)
            to->addAction(k < count ? pt("Plate %1").arg(k + 1) : pt("New Plate"), this,
                          [this, sel, k] { moveToPlate(sel, k); });
        menu.addSeparator();
    }
    menu.addAction(a["print:arrange"]);
    menu.addAction(a["print:auto-orient"]);
    QAction* side = menu.addAction(pt("Plates Side by Side"), this, [this](bool on) { setSideBySide(on); });
    side->setCheckable(true);
    side->setChecked(sideBySide_);
    menu.addSeparator();
    menu.addAction(a["print:export-3mf"]);
    menu.addAction(a["print:open-slicer"]);
    menu.addSeparator();
    if (auto it = a.find("fit"); it != a.end()) menu.addAction(it->second);
    QAction* back = menu.addAction(pt("Back to the Design"), this, [this] { setActive(false); });
    back->setIcon(printIcon("bed"));
    menu.exec(globalPos);
}

}  // namespace modeler::app
