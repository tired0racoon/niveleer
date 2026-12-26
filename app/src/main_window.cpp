// SPDX-License-Identifier: MIT
#include "main_window.h"
#include "packages.h"
#include "theme.h"

#include "brand.h"
#include "command_panel.h"
#include "descriptor_ui.h"
#include "sketch_editor.h"
#include "sketch_panel.h"
#include "error_text.h"
#include "icons.h"
#include "parameters_dialog.h"
#include "plugin_dialog.h"
#include "project_panel.h"
#include "render_panel.h"
#include "settings_dialog.h"
#include "viewport.h"

#include "modeler/io/mdl.h"

#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_XYZ.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <AIS_Shape.hxx>
#include <BRep_Builder.hxx>
#include <Prs3d_LineAspect.hxx>
#include <TopoDS_Compound.hxx>
#include <algorithm>
#include <map>

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDockWidget>
#include <QFileDialog>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QGridLayout>
#include <QRegularExpression>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QScrollArea>
#include <QSettings>
#include <QStandardPaths>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QTabWidget>
#include <QFrame>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace modeler::app {

using core::Json;

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

QString featureTypeLabel(const std::string& type) {
    if (QString g = descriptors::typeLabel(type); !g.isEmpty()) return g;  // [U3a] commands built from descriptors
    static const std::map<std::string, const char*> names = {
        {"box", QT_TRANSLATE_NOOP("FeatureTypes", "Box")},
        {"cylinder", QT_TRANSLATE_NOOP("FeatureTypes", "Cylinder")},
        {"sphere", QT_TRANSLATE_NOOP("FeatureTypes", "Sphere")},
        {"combine", QT_TRANSLATE_NOOP("FeatureTypes", "Combine")},
        {"split_body", QT_TRANSLATE_NOOP("FeatureTypes", "Split Body")},
        {"fillet", QT_TRANSLATE_NOOP("FeatureTypes", "Fillet")},
        {"chamfer", QT_TRANSLATE_NOOP("FeatureTypes", "Chamfer")},
        {"sketch", QT_TRANSLATE_NOOP("FeatureTypes", "Sketch")},
        {"extrude", QT_TRANSLATE_NOOP("FeatureTypes", "Extrude")},
        {"revolve", QT_TRANSLATE_NOOP("FeatureTypes", "Revolve")},
        {"sweep", QT_TRANSLATE_NOOP("FeatureTypes", "Sweep")},
        {"loft", QT_TRANSLATE_NOOP("FeatureTypes", "Loft")},
        {"shell", QT_TRANSLATE_NOOP("FeatureTypes", "Shell")},
        {"draft", QT_TRANSLATE_NOOP("FeatureTypes", "Draft")},
        {"hole", QT_TRANSLATE_NOOP("FeatureTypes", "Hole")},
        {"move", QT_TRANSLATE_NOOP("FeatureTypes", "Move/Copy")},
        {"mirror", QT_TRANSLATE_NOOP("FeatureTypes", "Mirror")},
        {"pattern_rect", QT_TRANSLATE_NOOP("FeatureTypes", "Rectangular Pattern")},
        {"pattern_circ", QT_TRANSLATE_NOOP("FeatureTypes", "Circular Pattern")},
        {"split_face", QT_TRANSLATE_NOOP("FeatureTypes", "Split Face")},
        {"cone", QT_TRANSLATE_NOOP("FeatureTypes", "Cone")},
        {"torus", QT_TRANSLATE_NOOP("FeatureTypes", "Torus")},
        {"construction_plane", QT_TRANSLATE_NOOP("FeatureTypes", "Plane")},
        {"construction_axis", QT_TRANSLATE_NOOP("FeatureTypes", "Axis")},
        {"construction_point", QT_TRANSLATE_NOOP("FeatureTypes", "Point")},
        {"remove", QT_TRANSLATE_NOOP("FeatureTypes", "Remove")},
        {"import", QT_TRANSLATE_NOOP("FeatureTypes", "Import")},
        {"surface_extrude", QT_TRANSLATE_NOOP("FeatureTypes", "Surface Extrude")},
        {"surface_revolve", QT_TRANSLATE_NOOP("FeatureTypes", "Surface Revolve")},
        {"surface_loft", QT_TRANSLATE_NOOP("FeatureTypes", "Surface Loft")},
        {"patch", QT_TRANSLATE_NOOP("FeatureTypes", "Patch")},
        {"stitch", QT_TRANSLATE_NOOP("FeatureTypes", "Stitch")},
        {"thicken", QT_TRANSLATE_NOOP("FeatureTypes", "Thicken")},
        {"offset_surface", QT_TRANSLATE_NOOP("FeatureTypes", "Offset Surface")},
        {"extend_surface", QT_TRANSLATE_NOOP("FeatureTypes", "Extend Surface")},
        {"trim_surface", QT_TRANSLATE_NOOP("FeatureTypes", "Trim Surface")},
        {"mesh_to_brep", QT_TRANSLATE_NOOP("FeatureTypes", "Mesh to B-rep")},
    };
    auto it = names.find(type);
    return it == names.end() ? qs(type) : QCoreApplication::translate("FeatureTypes", it->second);
}

// What the user should do in the command panel.
QString commandHint(const std::string& type) {
    static const std::map<std::string, const char*> hints = {
        {"box", QT_TRANSLATE_NOOP("CommandHints", "Pull the arrows in the view to size the box, or type the sizes "
                                                  "below. Ctrl while dragging turns off snapping.")},
        {"cylinder", QT_TRANSLATE_NOOP("CommandHints", "Pull the arrows in the view to change the radius and the "
                                                       "height, or type them below. The center is the middle of the "
                                                       "base.")},
        {"sphere", QT_TRANSLATE_NOOP("CommandHints", "Pull the arrow in the view to change the radius, or type it "
                                                     "below.")},
        {"combine", QT_TRANSLATE_NOOP("CommandHints", "Click the target body, then the tool bodies (Ctrl+click to add "
                                                      "more). Choose how they combine.")},
        {"split_body", QT_TRANSLATE_NOOP("CommandHints", "Click the body to split. It is cut by the plane below, or "
                                                         "by the surfaces of a tool body.")},
        {"fillet", QT_TRANSLATE_NOOP("CommandHints", "Click the edges to round, on one or several bodies (each click "
                                                     "adds one, a box selects many). Then drag an edge or the arrow, or "
                                                     "type the radius.")},
        {"chamfer", QT_TRANSLATE_NOOP("CommandHints", "Click the edges to bevel, on one or several bodies. Then drag an "
                                                      "edge or the arrow, or type the distance.")},
        {"sketch", QT_TRANSLATE_NOOP("CommandHints", "Click a plane to sketch on: one of the coloured origin planes, a "
                                                     "construction plane or a flat face of a body. Or use the XY / XZ / YZ "
                                                     "buttons.")},
        {"extrude", QT_TRANSLATE_NOOP("CommandHints", "Click closed regions of a sketch or flat faces (each click adds "
                                                      "one), then drag a region or the arrow, or type the distance. Up to "
                                                      "object stops at a face. Join adds to the bodies it touches, Cut "
                                                      "removes from them.")},
        {"revolve", QT_TRANSLATE_NOOP("CommandHints", "Click the profiles, then the axis: a line of the sketch, an edge, "
                                                      "or the X / Y / Z button. The profile must not cross the axis.")},
        {"sweep", QT_TRANSLATE_NOOP("CommandHints", "Click the profile, then the path curves (Ctrl+click to add more). "
                                                    "The profile should sit at the start of the path, across it.")},
        {"loft", QT_TRANSLATE_NOOP("CommandHints", "Click profiles in order (Ctrl+click to add): the solid passes "
                                                   "smoothly through them. Use sketches on offset planes.")},
        {"shell", QT_TRANSLATE_NOOP("CommandHints", "Click the faces to remove (open), on one or several bodies, then "
                                                    "drag a face or the arrow to set the wall thickness. Without faces "
                                                    "the body gets a closed hollow inside.")},
        {"draft", QT_TRANSLATE_NOOP("CommandHints", "Click the faces to tilt. They turn by the angle around the hinge "
                                                    "plane through the hinge point, across the pull direction.")},
        {"hole", QT_TRANSLATE_NOOP("CommandHints", "Select a flat face before starting to drill at its centre, or type "
                                                   "the centre and direction. Choose simple, counterbore or countersink.")},
        {"move", QT_TRANSLATE_NOOP("CommandHints", "Click the bodies, then pull the arrows or type the offset. A "
                                                   "rotation turns them around the axis through the rotation centre.")},
        {"mirror", QT_TRANSLATE_NOOP("CommandHints", "Click the bodies, then the mirror plane (or XY / XZ / YZ). Join "
                                                     "merges each mirror image with its original.")},
        {"pattern_rect", QT_TRANSLATE_NOOP("CommandHints", "Click the bodies, then set how many copies go in each "
                                                           "direction and how far apart.")},
        {"pattern_circ", QT_TRANSLATE_NOOP("CommandHints", "Click the bodies and the axis; copies are spread over the "
                                                           "angle (360 deg = full circle).")},
        {"split_face", QT_TRANSLATE_NOOP("CommandHints", "Click the faces to divide, then the plane that cuts them. The "
                                                         "body stays whole.")},
        {"cone", QT_TRANSLATE_NOOP("CommandHints", "Pull the arrows or type the radii and the height. Top radius 0 "
                                                   "makes a point.")},
        {"torus", QT_TRANSLATE_NOOP("CommandHints", "Ring radius to the middle of the tube, and the tube radius.")},
        {"construction_plane", QT_TRANSLATE_NOOP("CommandHints", "A helper plane for sketches and mirrors: offset from "
                                                                 "a plane or flat face (a round face gives the plane of its circles), optionally tilted. Click a curve or "
                                                                 "an edge for a plane across it at Position (0 = start, 1 = end).")},
        {"construction_axis", QT_TRANSLATE_NOOP("CommandHints", "Click a straight or round edge, a round face or a sketch "
                                                                "line. Or click a plane and pick a second plane: the axis "
                                                                "is where they meet.")},
        {"construction_point", QT_TRANSLATE_NOOP("CommandHints", "Click a circle (its centre), an edge (its middle) or a "
                                                                 "face (its centre), or type the position. Pull the arrows "
                                                                 "to move it.")},
        {"surface_extrude", QT_TRANSLATE_NOOP("CommandHints", "Click sketch curves or body edges (open or closed), then type "
                                                              "the distance. The result is a sheet without "
                                                              "volume; Thicken or Stitch makes solids from sheets.")},
        {"surface_revolve", QT_TRANSLATE_NOOP("CommandHints", "Click curves or edges, then the axis. The sheet sweeps around "
                                                              "the axis by the angle.")},
        {"surface_loft", QT_TRANSLATE_NOOP("CommandHints", "Click the curves of each section in order, one sketch after "
                                                           "another (Ctrl+click to add): a sheet passes through them.")},
        {"patch", QT_TRANSLATE_NOOP("CommandHints", "Click curves or edges forming a closed loop: a sheet fills it (flat "
                                                    "when the loop is flat). Useful to close an open side of a sheet.")},
        {"stitch", QT_TRANSLATE_NOOP("CommandHints", "Click sheets that meet along their edges: they become one body. "
                                                     "When they close a space completely, the result is a solid.")},
        {"thicken", QT_TRANSLATE_NOOP("CommandHints", "Click a sheet, then type the thickness. Both "
                                                      "sides puts half the thickness on each side.")},
        {"offset_surface", QT_TRANSLATE_NOOP("CommandHints", "Click sheets or bodies; a copy of their surface is made at "
                                                             "the distance along the normals (negative goes the other way).")},
        {"extend_surface", QT_TRANSLATE_NOOP("CommandHints", "Click a sheet made of one face; it grows past all its "
                                                             "edges by the distance.")},
        {"trim_surface", QT_TRANSLATE_NOOP("CommandHints", "Click a sheet, then a plane (the side its normal points to "
                                                           "stays) or a solid tool body (keep the part inside or outside "
                                                           "it).")},
        {"mesh_to_brep", QT_TRANSLATE_NOOP("CommandHints", "Click imported meshes (STL, OBJ): triangles are sewn, flat "
                                                           "neighbours merged into faces, and a closed mesh becomes a solid.")},
    };
    auto it = hints.find(type);
    return it == hints.end() ? QString() : QCoreApplication::translate("CommandHints", it->second);
}

QString fmt(double v, int decimals = 2) {
    QString s = QString::number(v, 'f', decimals);
    if (s.contains('.')) {
        while (s.endsWith('0')) s.chop(1);
        if (s.endsWith('.')) s.chop(1);
    }
    return s;
}

constexpr int kFeatureIdRole = Qt::UserRole + 1;
constexpr int kBodyIdRole = Qt::UserRole + 2;
constexpr int kOriginRole = Qt::UserRole + 3;  // "XY", "XZ" or "YZ": an origin plane

// Buttons for the choice parameters of a command.
std::map<std::string, std::vector<CommandPanel::Choice>> choicesFor(const std::string& type) {
    using C = CommandPanel::Choice;
    std::map<std::string, std::vector<C>> m;
    if (type == "combine") {
        m["operation"] = {C{"join", QCoreApplication::translate("Choices", "Join"), "join"}, C{"cut", QCoreApplication::translate("Choices", "Cut"), "cut"}, C{"intersect", QCoreApplication::translate("Choices", "Intersect"), "intersect"}};
    } else if (type == "extrude" || type == "revolve" || type == "sweep" || type == "loft" || type == "hole") {
        m["operation"] = {C{"new", QCoreApplication::translate("Choices", "New body"), "body"}, C{"join", QCoreApplication::translate("Choices", "Join"), "join"}, C{"cut", QCoreApplication::translate("Choices", "Cut"), "cut"},
                          C{"intersect", QCoreApplication::translate("Choices", "Intersect"), "intersect"}};
    }
    if (type == "extrude")
        m["extent"] = {C{"one", QCoreApplication::translate("Choices", "One side"), ""}, C{"symmetric", QCoreApplication::translate("Choices", "Symmetric"), ""}, C{"two", QCoreApplication::translate("Choices", "Two sides"), ""},
                       C{"to", QCoreApplication::translate("Choices", "Up to object"), ""}};
    if (type == "hole")
        m["holeType"] = {C{"simple", QCoreApplication::translate("Choices", "Simple"), ""}, C{"counterbore", QCoreApplication::translate("Choices", "Counterbore"), ""},
                         C{"countersink", QCoreApplication::translate("Choices", "Countersink"), ""}};
    if (type == "trim_surface")
        m["keep"] = {C{"outside", QCoreApplication::translate("Choices", "Outside the tool"), ""},
                     C{"inside", QCoreApplication::translate("Choices", "Inside the tool"), ""}};
    if (type == "construction_plane") m["hinge"] = {C{"x", QCoreApplication::translate("Choices", "X axis"), ""}, C{"y", QCoreApplication::translate("Choices", "Y axis"), ""}};
    return m;
}

}  // namespace

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent), plugins_([this](sdk::LogLevel level, const std::string& msg) {
          if (level >= sdk::LogLevel::Warning) statusBar()->showMessage(qs(msg), 8000);
      }) {
    viewport_ = new Viewport(this);
    setCentralWidget(viewport_);
    viewport_->setEmptyHint(tr("Start by creating a body: Box, Cylinder or Sphere on the toolbar above"));
    setIconSize(QSize(24, 24));

    createActions();
    createToolbar();
    createDocks();

    registerPackageFeatures(registry_);
    for (auto& c : packageCommands()) commands_.add(std::move(c));
    // Built-in plugins next to the program, installed ones in the user's folder;
    // the ones switched off stay off.
    {
        std::set<std::string> off;
        for (const QString& id : QSettings().value("plugins/disabled").toStringList()) off.insert(id.toStdString());
        plugins_.setDisabled(off);
    }
    plugins_.loadDirectory(QCoreApplication::applicationDirPath().toStdWString() + L"/plugins", true);
    plugins_.loadDirectory(userPluginDir().toStdWString(), false);
    plugins_.attach(&registry_, &commands_);  // plugin features and commands follow the plugins on and off
    pluginsChanged();
    initInterface();
    initPrintWorkspace();
    initGeneratedCommands();
    initAnalysisTools();

    previewTimer_ = new QTimer(this);
    previewTimer_->setSingleShot(true);
    previewTimer_->setInterval(250);
    connect(previewTimer_, &QTimer::timeout, this, &MainWindow::updatePreview);
    connect(theme::Notifier::instance(), &theme::Notifier::changed, this, [this] {
        viewport_->applyTheme();
        refresh();
        refreshSceneExtras();
        sketchEditor_->applyTheme();
    });

    connect(viewport_, &Viewport::selectionChanged, this, [this] {
        if (commandActive() && !syncingSelection_) {
            syncingSelection_ = true;
            panel_->applySelection(viewport_->selection());
            syncingSelection_ = false;
        }
        showSelectionInfo();
        updateSelectionPanel();
        if (renderPanel_ && viewport_->renderMode()) renderPanel_->selectionChanged();
    });
    connect(viewport_, &Viewport::selectionFilterChanged, this, [this](SelectionFilter f) {
        const char* key = f == SelectionFilter::Face   ? "select-face"
                          : f == SelectionFilter::Edge ? "select-edge"
                          : f == SelectionFilter::Body ? "select-body"
                          : f == SelectionFilter::Auto ? "select-auto"
                                                       : nullptr;
        if (key) actions_[key]->setChecked(true);
    });
    connect(viewport_, &Viewport::contextMenuRequested, this, &MainWindow::showViewportMenu);

    navHint_ = new QLabel(tr("Left: select · Ctrl+left: add · Right drag: orbit · Middle drag: pan · Wheel: zoom · "
                             "Right click: menu"),
                          this);
    theme::style(navHint_, "color: {muted}; padding-right: 6px;");
    statusBar()->addPermanentWidget(navHint_);

    resize(1400, 900);
    refresh();
}

MainWindow::~MainWindow() = default;

// ----- UI construction -----

void MainWindow::createActions() {
    auto make = [this](const QString& key, const QString& text, const QString& tip, auto slot,
                       const QKeySequence& shortcut = {}) {
        auto* a = new QAction(icons::icon(key), text, this);
        if (!shortcut.isEmpty()) a->setShortcut(shortcut);
        a->setToolTip(shortcut.isEmpty() ? tip : QString("%1 (%2)").arg(tip, shortcut.toString(QKeySequence::NativeText)));
        a->setStatusTip(tip);
        connect(a, &QAction::triggered, this, slot);
        actions_[key] = a;
        return a;
    };

    make("new", tr("&New"), tr("Start a new design"), &MainWindow::newDocument, QKeySequence::New);
    make("open", tr("&Open..."), tr("Open a design"), &MainWindow::openDocument, QKeySequence::Open);
    make("save", tr("&Save"), tr("Save the design"), [this] { saveDocument(); }, QKeySequence::Save);
    make("new_project", tr("New &Project..."), tr("Start a project: a folder for several designs and their versions"),
         [this] { projectPanel_->newProjectDialog(); });
    actions_["new_project"]->setIcon(icons::icon("folder"));
    make("open_project", tr("Open P&roject..."), tr("Open a project folder"), [this] { projectPanel_->openProjectDialog(); },
         QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    actions_["open_project"]->setIcon(icons::icon("folder"));
    make("saveas",
 tr("Save &As..."), tr("Save the design under a new name"), [this] { saveDocumentAs(); },
         QKeySequence::SaveAs);
    make("export", tr("&Export..."), tr("Export the bodies for 3D printing or other programs"),
         &MainWindow::exportDocument, QKeySequence(Qt::CTRL | Qt::Key_E));
    make("render", tr("&Render..."), tr("A photo-like picture of the model in the current view"), &MainWindow::showRender,
         QKeySequence(Qt::CTRL | Qt::Key_R));
    actions_["render"]->setIconText(tr("Render"));
    actions_["render"]->setCheckable(true);
    make("preferences", tr("&Settings..."), tr("View, mouse and interface settings"), &MainWindow::showSettings,
         QKeySequence(Qt::CTRL | Qt::Key_Comma));
    make("plugins", tr("&Plugins..."), tr("Switch plugins on and off, install and remove them"), &MainWindow::showPlugins);
    make("quit", tr("&Quit"), tr("Close Niveleer"), [this] { close(); }, QKeySequence::Quit);

    undoAct_ = make("undo", tr("&Undo"), tr("Undo the last change"), [this] {
        if (sketchActive()) {
            sketchEditor_->undo();
            return;
        }
        endCommand();
        if (undo_.undo()) setModified(true), refresh();
    }, QKeySequence::Undo);
    redoAct_ = make("redo", tr("&Redo"), tr("Redo the undone change"), [this] {
        if (sketchActive()) {
            sketchEditor_->redo();
            return;
        }
        endCommand();
        if (undo_.redo()) setModified(true), refresh();
    }, QKeySequence::Redo);
    undoAct_->setIconText(tr("Undo"));
    redoAct_->setIconText(tr("Redo"));
    make("parameters", tr("&Parameters..."), tr("Named values that drive the design"), &MainWindow::editParameters,
         QKeySequence(Qt::CTRL | Qt::Key_P));
    actions_["parameters"]->setIconText(tr("Parameters"));

    make("box", tr("&Box"), tr("Create a rectangular box"), [this] { createPrimitive("box"); });
    make("cylinder", tr("&Cylinder"), tr("Create a cylinder"), [this] { createPrimitive("cylinder"); });
    make("sphere", tr("&Sphere"), tr("Create a sphere"), [this] { createPrimitive("sphere"); });

    make("join", tr("&Join"), tr("Merge bodies into one"), [this] { createCombine("join"); });
    make("cut", tr("C&ut"), tr("Subtract tool bodies from a target body"), [this] { createCombine("cut"); });
    make("intersect", tr("&Intersect"), tr("Keep only the volume shared by the bodies"),
         [this] { createCombine("intersect"); });
    make("split", tr("&Split Body"), tr("Divide a body with a plane or another body"), &MainWindow::createSplit);
    make("fillet", tr("&Fillet"), tr("Round the selected edges"), [this] { createEdgeFeature("fillet"); });
    make("chamfer", tr("C&hamfer"), tr("Bevel the selected edges"), [this] { createEdgeFeature("chamfer"); });

    make("sketch", tr("&Sketch"), tr("Draw a 2D sketch on a plane or a flat face"), [this] { createSketch(); },
         QKeySequence(Qt::Key_K));
    make("extrude", tr("&Extrude"), tr("Pull a sketch profile or a flat face into a solid"),
         [this] { createFeature("extrude"); }, QKeySequence(Qt::Key_E));
    make("revolve", tr("&Revolve"), tr("Turn a profile around an axis"), [this] { createFeature("revolve"); });
    make("sweep", tr("S&weep"), tr("Move a profile along a path"), [this] { createFeature("sweep"); });
    make("loft", tr("&Loft"), tr("Solid passing through several profiles"), [this] { createFeature("loft"); });
    make("cone", tr("C&one"), tr("Create a cone"), [this] { createFeature("cone"); });
    make("torus", tr("&Torus"), tr("Create a torus (ring)"), [this] { createFeature("torus"); });
    make("construction_plane", tr("&Plane"), tr("Helper plane for sketches and mirrors"),
         [this] { createFeature("construction_plane"); });
    make("construction_axis", tr("A&xis"), tr("Helper axis: along an edge, through a round face, or where two planes meet"),
         [this] { createFeature("construction_axis"); });
    make("construction_point", tr("Poin&t"), tr("Helper point: the centre of a circle, the middle of an edge or a face"),
         [this] { createFeature("construction_point"); });
    make("remove", tr("Re&move Bodies"), tr("Take the selected bodies out of the design (kept in the history)"),
         [this] {
             if (sketchActive()) sketchEditor_->deleteSelection();
             else removeSelectedBodies();
         },
         QKeySequence::Delete);
    make("hide-selected", tr("&Hide"), tr("Hide the selected bodies"), [this] {
        for (const auto& id : selectionContext().bodyIds) hidden_.insert(id);
        viewport_->setBodies(model_.bodies(), hidden_);
        rebuildBrowser();
        updateSelectionPanel();
    });
    make("shell", tr("S&hell"), tr("Hollow a body, leaving walls of a given thickness"), [this] { createFeature("shell"); });
    make("draft", tr("&Draft"), tr("Tilt faces by an angle (for moulded parts)"), [this] { createFeature("draft"); });
    make("hole", tr("H&ole"), tr("Drill a hole, with counterbore or countersink"), [this] { createFeature("hole"); });
    make("surface_extrude", tr("Extrude S&urface"), tr("Sheet swept straight from curves or edges"),
         [this] { createFeature("surface_extrude"); });
    make("surface_revolve", tr("Revolve Surface"), tr("Sheet swept around an axis"), [this] { createFeature("surface_revolve"); });
    make("surface_loft", tr("Loft Surface"), tr("Sheet passing through several curves"), [this] { createFeature("surface_loft"); });
    make("patch", tr("&Patch"), tr("Fill a closed loop of curves or edges with a sheet"), [this] { createFeature("patch"); });
    make("stitch", tr("S&titch"), tr("Join sheets along their edges; closed sheets become a solid"),
         [this] { createFeature("stitch"); });
    make("thicken", tr("T&hicken"), tr("Give a sheet a thickness"), [this] { createFeature("thicken"); });
    make("offset_surface", tr("&Offset Surface"), tr("Copy the surface of sheets or bodies at a distance"),
         [this] { createFeature("offset_surface"); });
    make("extend_surface", tr("E&xtend Surface"), tr("Grow a sheet past its edges"), [this] { createFeature("extend_surface"); });
    make("trim_surface", tr("T&rim Surface"), tr("Cut a sheet with a plane or a body"), [this] { createFeature("trim_surface"); });
    make("mesh_to_brep", tr("&Mesh to B-rep"), tr("Turn an imported mesh into faces, and a closed mesh into a solid"),
         [this] { createFeature("mesh_to_brep"); });
    make("split_face", tr("Split &Face"), tr("Divide faces with a plane"), [this] { createFeature("split_face"); });
    make("move", tr("&Move/Copy"), tr("Move, rotate or copy bodies"), [this] { createFeature("move"); },
         QKeySequence(Qt::Key_M));
    make("mirror", tr("M&irror"), tr("Mirror bodies across a plane"), [this] { createFeature("mirror"); });
    make("pattern_rect", tr("&Rectangular Pattern"), tr("Copies of bodies in rows and columns"),
         [this] { createFeature("pattern_rect"); });
    make("pattern_circ", tr("&Circular Pattern"), tr("Copies of bodies around an axis"),
         [this] { createFeature("pattern_circ"); });
    make("import", tr("&Import..."), tr("Bring in bodies from a STEP file or another format"),
         [this] { importDocument(); }, QKeySequence(Qt::CTRL | Qt::Key_I));

    make("fit", tr("&Fit All"), tr("Zoom to show everything"), [this] { viewport_->fitAll(); },
         QKeySequence(Qt::Key_F));
    make("home", tr("&Home"), tr("Isometric view"),
         [this] { viewport_->setStandardView(V3d_XposYnegZpos, true); }, QKeySequence(Qt::Key_H));
    make("view-top", tr("&Top"), tr("Look from above"), [this] { viewport_->setStandardView(V3d_Zpos, true); });
    make("view-front", tr("F&ront"), tr("Look from the front"),
         [this] { viewport_->setStandardView(V3d_Yneg, true); });
    make("view-right", tr("&Right"), tr("Look from the right"),
         [this] { viewport_->setStandardView(V3d_Xpos, true); });
    QAction* wire = make("wireframe", tr("&Wireframe"), tr("Show edges only"), [](bool) {});
    wire->setCheckable(true);
    connect(wire, &QAction::toggled, viewport_, &Viewport::setWireframe);
    QAction* grid = make("grid", tr("&Grid"), tr("Show the ground grid and the origin axes"), [](bool) {});
    grid->setCheckable(true);
    grid->setChecked(QSettings().value("view/grid", true).toBool());
    viewport_->setGridVisible(grid->isChecked());
    connect(grid, &QAction::toggled, viewport_, &Viewport::setGridVisible);
    connect(grid, &QAction::toggled, this, [](bool on) { QSettings().setValue("view/grid", on); });
    QAction* persp = make("perspective", tr("&Perspective"),
                          tr("Show depth with perspective; turn off for a parallel (orthographic) view"), [](bool) {});
    persp->setCheckable(true);
    persp->setChecked(QSettings().value("view/perspective", true).toBool());
    SettingsDialog::applyStored(viewport_);
    viewport_->setPerspective(persp->isChecked());
    connect(persp, &QAction::toggled, this, [this](bool on) {
        viewport_->setPerspective(on);
        QSettings().setValue("view/perspective", on);
    });
    QAction* freeOrbit = make("free-orbit", tr("Free &Orbit"),
                              tr("Rotate freely around the screen axes instead of keeping the floor level"),
                              [](bool) {});
    freeOrbit->setCheckable(true);
    freeOrbit->setChecked(QSettings().value("view/freeOrbit", false).toBool());
    viewport_->setTurntableOrbit(!freeOrbit->isChecked());
    connect(freeOrbit, &QAction::toggled, this, [this](bool on) {
        viewport_->setTurntableOrbit(!on);
        QSettings().setValue("view/freeOrbit", on);
    });

    filterGroup_ = new QActionGroup(this);
    for (auto [key, text, tip, filter] :
         {std::tuple{"select-auto", tr("Auto"),
                    tr("Click selects what is under the cursor: a face, an edge, a sketch region or curve, a plane. "
                       "Double-click selects the whole body"),
                    SelectionFilter::Auto},
         std::tuple{"select-body", tr("Bodies"), tr("Click selects whole bodies"), SelectionFilter::Body},
          std::tuple{"select-face", tr("Faces"), tr("Click selects faces"), SelectionFilter::Face},
          std::tuple{"select-edge", tr("Edges"), tr("Click selects edges"), SelectionFilter::Edge}}) {
        QAction* a = make(key, text, tip, [this, f = filter] { viewport_->setSelectionFilter(f); });
        a->setCheckable(true);
        filterGroup_->addAction(a);
    }
    actions_["select-auto"]->setChecked(true);

    // Command panel keys, active only while a command runs.
    auto* acceptAct = new QAction(this);
    acceptAct->setShortcuts({QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)});
    connect(acceptAct, &QAction::triggered, this, [this] {
        if (sketchActive()) finishSketch();
        else if (commandActive()) acceptCommand();
    });
    addAction(acceptAct);
    auto* cancelAct = new QAction(this);
    cancelAct->setShortcut(QKeySequence(Qt::Key_Escape));
    connect(cancelAct, &QAction::triggered, this, [this] {
        if (sketchActive()) {
            // Esc ends what is being drawn, then returns to selecting.
            if (sketchEditor_->tool() == SketchEditor::Tool::Select) sketchEditor_->setSelection({});
            else sketchEditor_->setTool(SketchEditor::Tool::Select);
        } else if (viewport_->renderMode() && viewport_->selection().empty()) {
            leaveRender();
        } else if (commandActive()) {
            endCommand();
        } else {
            viewport_->clearSelection();
        }
    });
    addAction(cancelAct);

    // Menus
    auto addAll = [this](QMenu* m, std::initializer_list<const char*> keys) {
        for (const char* k : keys) {
            if (!*k) m->addSeparator();
            else m->addAction(actions_[k]);
        }
    };
    addAll(menuBar()->addMenu(tr("&File")), {"new", "open", "save", "saveas", "", "new_project", "open_project", "", "import", "export", "render", "", "quit"});
    addAll(menuBar()->addMenu(tr("&Edit")), {"undo", "redo", "", "parameters"});
    addAll(menuBar()->addMenu(tr("&Create")), {"sketch", "", "extrude", "revolve", "sweep", "loft", "", "box", "cylinder",
                                                "sphere", "cone", "torus", "", "construction_plane", "construction_axis",
                                                "construction_point"});
    addAll(menuBar()->addMenu(tr("&Modify")), {"fillet", "chamfer", "shell", "draft", "hole", "", "split", "split_face", "",
                                                "join", "cut", "intersect", "", "move", "mirror", "pattern_rect", "remove",
                                                "pattern_circ"});
    addAll(menuBar()->addMenu(tr("S&urface")), {"surface_extrude", "surface_revolve", "surface_loft", "patch", "",
                                                 "stitch", "thicken", "offset_surface", "extend_surface", "trim_surface",
                                                 "", "mesh_to_brep"});
    addAll(menuBar()->addMenu(tr("&Select")), {"select-auto", "select-body", "select-face", "select-edge"});
    addAll(menuBar()->addMenu(tr("&View")),
           {"fit", "home", "view-top", "view-front", "view-right", "", "wireframe", "grid", "perspective", "", "free-orbit"});
    {
        // Section view: cut the model in the middle to see inside.
        QMenu* view = nullptr;
        for (QAction* a : menuBar()->actions())
            if (a->menu() && a->text() == tr("&View")) view = a->menu();
        if (view) {
            QMenu* sec = view->addMenu(icons::icon("section"), tr("&Section"));
            auto* group = new QActionGroup(this);
            for (auto [axis, text] : {std::pair{-1, tr("Off")}, std::pair{0, tr("Across X")}, std::pair{1, tr("Across Y")},
                                      std::pair{2, tr("Across Z")}}) {
                QAction* a = sec->addAction(text);
                a->setCheckable(true);
                a->setChecked(axis < 0);
                group->addAction(a);
                connect(a, &QAction::triggered, this, [this, axis = axis] { setSection(axis); });
                actions_[QString("section%1").arg(axis)] = a;
            }
            sec->addSeparator();
            QAction* flip = sec->addAction(tr("Show the Other Half"));
            flip->setCheckable(true);
            connect(flip, &QAction::toggled, this, [this](bool on) {
                sectionFlip_ = on;
                setSection(viewport_->sectionAxis());
            });
        }
    }

    QMenu* settings = menuBar()->addMenu(tr("&Settings"));
    settings->addAction(actions_["preferences"]);
    settings->addSeparator();
    settings->addAction(actions_["plugins"]);
    QMenu* lang = settings->addMenu(tr("&Language"));
    auto* langGroup = new QActionGroup(this);
    const QString current = QSettings().value("language", "auto").toString();
    for (auto [code, name] : {std::pair{"auto", tr("System default")}, std::pair{"en", QString("English")},
                              std::pair{"ru", QString::fromUtf8("Русский")}}) {
        QAction* a = lang->addAction(name);
        a->setCheckable(true);
        a->setChecked(current == code);
        langGroup->addAction(a);
        connect(a, &QAction::triggered, this, [this, c = QString(code)] { setLanguage(c); });
    }

    QMenu* help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("&About Niveleer"), this, &MainWindow::about);
}

void MainWindow::createToolbar() {
    // Tabs of labelled groups: big icons with text, a caption below each group,
    // so every command is visible and named. Packages add their own groups
    // through addToolbarGroup(); tabs appear on first use.
    QToolBar* tb = addToolBar(tr("Commands"));
    tb->setObjectName("commands");
    tb->setMovable(false);
    theme::style(tb, "QToolBar { spacing: 2px; padding: 2px; }");
    ribbon_ = new QTabWidget(tb);
    ribbon_->setObjectName("ribbon");
    ribbon_->setDocumentMode(true);
    ribbon_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tb->addWidget(ribbon_);

    auto group = [&](const QString& title, std::initializer_list<const char*> keys, bool compact = false,
                     const QString& tab = "Model") {
        QList<QAction*> list;
        for (const char* k : keys) list << actions_[k];
        addToolbarGroup(tab, title, list, compact);
    };
    group(tr("History"), {"undo", "redo"}, true);
    group(tr("Sketch"), {"sketch"});
    group(tr("Create"), {"extrude", "revolve"});
    group(tr("More shapes"), {"sweep", "loft", "box", "cylinder", "sphere", "cone", "torus", "construction_plane",
                              "construction_axis", "construction_point"},
          true);
    group(tr("Modify"), {"fillet", "shell"});
    group(tr("More"), {"chamfer", "draft", "hole", "split", "split_face", "join", "cut", "intersect"}, true);
    group(tr("Arrange"), {"move", "mirror", "pattern_rect", "pattern_circ"}, true);
    group(tr("Surface"), {"surface_extrude", "surface_revolve", "surface_loft", "patch", "stitch", "thicken",
                          "offset_surface", "extend_surface", "trim_surface", "mesh_to_brep"},
          true);
    group(tr("Design"), {"parameters", "export", "render"});
    group(tr("History"), {"undo", "redo"}, true, "View");
    group(tr("Select"), {"select-auto", "select-body", "select-face", "select-edge"}, true, "View");
    group(tr("View"), {"fit", "home", "view-top", "view-front", "view-right", "wireframe", "grid"}, true, "View");
}

QString MainWindow::toolbarTabTitle(const QString& tab) const {
    if (tab == "Model") return tr("Model");
    if (tab == "Sketch") return tr("Sketch");
    if (tab == "Print") return tr("Print");
    if (tab == "View") return tr("View");
    return tab;
}

QWidget* MainWindow::addToolbarGroup(const QString& tab, const QString& title, const QList<QAction*>& actions,
                                     bool compact) {
    // The tab page: groups from left to right, with a stretch at the end.
    QWidget* page = nullptr;
    for (int i = 0; i < ribbon_->count(); ++i)
        if (ribbon_->widget(i)->property("tabId").toString() == tab) page = ribbon_->widget(i);
    if (!page) {
        page = new QWidget;
        page->setProperty("tabId", tab);
        auto* row = new QHBoxLayout(page);
        row->setContentsMargins(2, 2, 2, 0);
        row->setSpacing(0);
        row->addStretch(1);
        ribbon_->addTab(page, toolbarTabTitle(tab));
    }
    auto* row = static_cast<QHBoxLayout*>(page->layout());

    auto* box = new QWidget(page);
    box->setObjectName("toolbarGroup");
    box->setProperty("groupTitle", title);
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(4, 0, 4, 0);
    v->setSpacing(0);
    auto* grid = new QGridLayout();
    grid->setSpacing(0);
    int i = 0;
    const int n = static_cast<int>(actions.size());
    const int perRow = compact ? (n + 1) / 2 : n;
    for (QAction* a : actions) {
        auto* b = new QToolButton(box);
        b->setDefaultAction(a);
        b->setVisible(a->isVisible());
        connect(a, &QAction::changed, b, [b, a] { b->setVisible(a->isVisible()); });
        b->setAutoRaise(true);
        if (compact) {
            b->setToolButtonStyle(Qt::ToolButtonIconOnly);
            b->setIconSize(QSize(22, 22));
        } else {
            b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
            b->setIconSize(QSize(30, 30));
            b->setMinimumWidth(58);
        }
        grid->addWidget(b, i / std::max(1, perRow), i % std::max(1, perRow));
        ++i;
    }
    v->addLayout(grid);
    auto* caption = new QLabel(title, box);
    caption->setAlignment(Qt::AlignCenter);
    theme::style(caption, "color: {muted}; font-size: 8pt; border-top: 1px solid {border}; padding-top: 1px;");
    v->addWidget(caption);
    // Before the stretch; a thin separator between groups.
    if (row->count() > 1) {
        auto* sep = new QFrame(page);
        sep->setFrameShape(QFrame::VLine);
        sep->setFrameShadow(QFrame::Plain);
        theme::style(sep, "color: {border};");
        row->insertWidget(row->count() - 1, sep);
    }
    row->insertWidget(row->count() - 1, box);
    return box;
}

void MainWindow::createDocks() {
    browser_ = new QTreeWidget(this);
    browser_->setHeaderHidden(true);
    browser_->setIconSize(QSize(18, 18));
    browser_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(browser_, &QTreeWidget::customContextMenuRequested, this, &MainWindow::showBrowserMenu);
    connect(browser_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int) {
        const std::string id = item->data(0, kBodyIdRole).toString().toStdString();
        if (id.empty()) return;
        const bool visible = item->checkState(0) == Qt::Checked;
        if (visible == !hidden_.count(id)) return;
        if (visible) hidden_.erase(id);
        else hidden_.insert(id);
        viewport_->setBodies(model_.bodies(), hidden_);
        refreshSceneExtras();
    });
    connect(browser_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
        // Clicking an item in the browser selects it in the view: then a
        // command started next works on it (Sketch on a picked plane, ...).
        if (commandActive() || sketchActive()) return;
        const std::string origin = item->data(0, kOriginRole).toString().toStdString();
        if (!origin.empty()) {
            viewport_->focusOriginPlane(origin);  // that plane alone, selected
            return;
        }
        const std::string id = item->data(0, kBodyIdRole).toString().toStdString();
        if (id.empty()) return;
        if (model_.body(id)) {
            viewport_->setSelectionFilter(SelectionFilter::Body);
            viewport_->setSelection({PickedItem{id, {}, {}}});
            return;
        }
        PickKind kind = PickKind::Plane;
        if (std::any_of(model_.axes().begin(), model_.axes().end(), [&](const auto& a) { return a.id == id; }))
            kind = PickKind::Axis;
        else if (std::any_of(model_.points().begin(), model_.points().end(), [&](const auto& p) { return p.id == id; }))
            kind = PickKind::Point;
        else if (std::none_of(model_.planes().begin(), model_.planes().end(), [&](const auto& p) { return p.id == id; }))
            return;  // a sketch: double-click edits it
        viewport_->setSelectionFilter(SelectionFilter::Auto);
        viewport_->setSelection({PickedItem{id, {}, {}, kind}});
    });
    connect(browser_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int) {
        const std::string fid = item->data(0, kFeatureIdRole).toString().toStdString();
        if (!fid.empty()) editFeature(fid);
        else if (item->data(0, Qt::UserRole).toString() == "parameters") editParameters();
    });
    auto* browserDock = new QDockWidget(tr("Browser"), this);
    browserDock->setObjectName("browser");
    browserDock->setWidget(browser_);
    addDockWidget(Qt::LeftDockWidgetArea, browserDock);

    projectPanel_ = new ProjectPanel(this);
    connect(projectPanel_, &ProjectPanel::openRequested, this, &MainWindow::openDesign);
    connect(projectPanel_, &ProjectPanel::newDesignRequested, this, &MainWindow::newProjectDesign);
    connect(projectPanel_, &ProjectPanel::saveRequested, this, [this] {
        if (designId_.isEmpty()) addToProject();
        else saveProjectVersion();
    });
    connect(projectPanel_, &ProjectPanel::projectChanged, this, [this] {
        // The design in the window belongs to the project that was open.
        if (!designId_.isEmpty()) {
            designId_.clear();
            designVersion_ = 0;
            setModified(true);
        }
        projectPanel_->setCurrent({}, 0, false);
        updateTitle();
    });
    connect(projectPanel_, &ProjectPanel::designRenamed, this, [this] { updateTitle(); });
    connect(projectPanel_, &ProjectPanel::designRemoved, this, [this](const QString& id) {
        if (id != designId_) return;
        designId_.clear();  // keep the model in the window, unsaved
        designVersion_ = 0;
        setModified(true);
    });
    auto* projectDock = new QDockWidget(tr("Project"), this);
    projectDock->setObjectName("project");
    projectDock->setWidget(projectPanel_);
    addDockWidget(Qt::LeftDockWidgetArea, projectDock);
    splitDockWidget(projectDock, browserDock, Qt::Vertical);
    projectPanel_->setCurrent({}, 0, false);

    timeline_ = new QListWidget(this);
    timeline_->setViewMode(QListView::IconMode);
    timeline_->setFlow(QListView::LeftToRight);
    timeline_->setWrapping(false);
    timeline_->setMovement(QListView::Static);
    timeline_->setIconSize(QSize(30, 30));
    timeline_->setGridSize(QSize(86, 60));
    timeline_->setFixedHeight(84);
    timeline_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    timeline_->setContextMenuPolicy(Qt::CustomContextMenu);
    theme::style(timeline_, "QListWidget { background: {panel}; }");
    connect(timeline_, &QListWidget::customContextMenuRequested, this, &MainWindow::showTimelineMenu);
    connect(timeline_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        const std::string fid = item->data(kFeatureIdRole).toString().toStdString();
        if (!fid.empty()) editFeature(fid);
    });
    auto* timelineDock = new QDockWidget(tr("Timeline"), this);
    timelineDock->setObjectName("timeline");
    timelineDock->setWidget(timeline_);
    addDockWidget(Qt::BottomDockWidgetArea, timelineDock);

    panel_ = new CommandPanel(this);
    panel_->setBodyNamer([this](const std::string& id) { return objectName(id); });
    connect(panel_, &CommandPanel::paramsChanged, this, &MainWindow::schedulePreview);
    panel_->setEvaluator([this](const QString& text) { return evalLength(text.toStdString()); });
    connect(viewport_, &Viewport::handleDragged, this, [this](const QString& key, double value) {
        if (!commandActive()) return;
        applyHandleValue(key.toStdString(), value);
        updatePreview();  // follow the mouse without waiting for the preview timer
    });
    connect(panel_, &CommandPanel::accepted, this, &MainWindow::acceptCommand);
    connect(panel_, &CommandPanel::cancelled, this, &MainWindow::endCommand);
    connect(panel_, &CommandPanel::pickFieldActivated, this, [this](CommandPanel::Pick kind) {
        // Picking a geometry field: switch the filter and show its current value.
        syncingSelection_ = true;
        refreshSceneExtras();  // shows used sketches for profile and curve fields
        SelectionFilter f = SelectionFilter::Body;
        switch (kind) {
            case CommandPanel::Pick::Edges: f = SelectionFilter::Edge; break;
            case CommandPanel::Pick::Faces: f = SelectionFilter::Face; break;
            case CommandPanel::Pick::Profiles: f = SelectionFilter::Profile; break;
            case CommandPanel::Pick::Curves: f = SelectionFilter::Curve; break;
            case CommandPanel::Pick::Axis:
            case CommandPanel::Pick::Target:
            case CommandPanel::Pick::Point: f = SelectionFilter::Reference; break;
            case CommandPanel::Pick::Plane: f = SelectionFilter::Plane; break;
            default: break;
        }
        // Fields that take several items: each click adds or removes one.
        viewport_->setAdditiveClicks(panel_->activePickIsMulti());
        viewport_->setSelectionFilter(f);
        viewport_->setSelection(panel_->selectionForActiveField());
        syncingSelection_ = false;
        showSelectionInfo();
    });
    sketchEditor_ = new SketchEditor(viewport_, this);
    sketchPanel_ = new SketchPanel(sketchEditor_, this);
    connect(sketchPanel_, &SketchPanel::finished, this, &MainWindow::finishSketch);
    connect(sketchPanel_, &SketchPanel::cancelled, this, &MainWindow::cancelSketch);
    connect(sketchEditor_, &SketchEditor::changed, this, &MainWindow::updateActions);
    connect(viewport_, &Viewport::helperDoubleClicked, this, [this](const QString& id) {
        if (!sketchActive() && doc_.feature(id.toStdString())) editFeature(id.toStdString());
    });
    connect(sketchEditor_, &SketchEditor::message, this, [this](const QString& m) { statusBar()->showMessage(m, 6000); });
    // Projecting picks body edges and faces under the cursor; other tools pick
    // only sketch items, which the editor handles itself.
    connect(sketchEditor_, &SketchEditor::toolChanged, this, [this] {
        if (!sketchEditor_->isActive()) return;
        viewport_->setSelectionFilter(sketchEditor_->tool() == SketchEditor::Tool::Project ? SelectionFilter::Reference
                                                                                        : SelectionFilter::None);
    });
    dockStack_ = new QStackedWidget(this);
    dockStack_->addWidget(panel_);
    {
        // Scrolls instead of squeezing the tool buttons together on short screens.
        auto* scroll = new QScrollArea(dockStack_);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setWidget(sketchPanel_);
        dockStack_->addWidget(scroll);
    }
    dockStack_->addWidget(createSelectionPanel());
    {
        RenderPanel::Host host;
        host.load = [this] { return doc_.extra("render"); };
        host.save = [this](const core::Json& j) {
            if (doc_.extra("render") == j) return;
            doc_.setExtra("render", j);
            setModified(true);
        };
        host.bodies = [this] {
            std::vector<std::pair<std::string, QString>> out;
            for (const auto& b : model_.bodies())
                if (!hidden_.count(b.id) && !b.shape.IsNull()) out.emplace_back(b.id, objectName(b.id));
            return out;
        };
        host.selectedBodies = [this] { return selectionContext().bodyIds; };
        host.selectBodies = [this](const std::vector<std::string>& ids) {
            std::vector<PickedItem> items;
            for (const auto& id : ids) items.push_back(PickedItem{id, {}, {}});
            viewport_->setSelection(items);
        };
        host.documentName = [this] {
            if (!designId_.isEmpty()) return currentDesignName();
            return filePath_.isEmpty() ? tr("design") : QFileInfo(filePath_).completeBaseName();
        };
        renderPanel_ = new RenderPanel(viewport_, std::move(host), dockStack_);
        connect(renderPanel_, &RenderPanel::closeRequested, this, &MainWindow::leaveRender);
        connect(viewport_, &Viewport::surfaceDropped, this, [this](const QString& preset, const std::string& bodyId) {
            renderPanel_->applyMaterial(preset, {bodyId});
        });
        dockStack_->addWidget(renderPanel_);
    }
    // The panel stays open with a fixed width: starting or ending a command
    // swaps its page and never resizes the view (which shifted the model).
    panelDock_ = new QDockWidget(tr("Command"), this);
    panelDock_->setObjectName("command");
    panelDock_->setWidget(dockStack_);
    panelDock_->setFeatures(QDockWidget::DockWidgetMovable);
    dockStack_->setMinimumWidth(300);
    dockStack_->setMaximumWidth(340);
    addDockWidget(Qt::RightDockWidgetArea, panelDock_);
    showIdlePanel();
}

// ----- State -> UI -----

void MainWindow::refresh() {
    QApplication::setOverrideCursor(Qt::WaitCursor);
    model_.recompute();
    QApplication::restoreOverrideCursor();
    updatePrintPlan();
    viewport_->setBodies(model_.bodies(), hidden_);
    refreshSceneExtras();
    rebuildBrowser();
    rebuildTimeline();
    updateActions();
    updateTitle();
    if (renderPanel_ && viewport_->renderMode()) renderPanel_->refreshBodies();
    analysisRefreshed();  // [U3b] print check, textured preview, colours
}

void MainWindow::rebuildBrowser() {
    QSignalBlocker block(browser_);
    browser_->clear();
    QFont bold = browser_->font();
    bold.setBold(true);

    auto* params = new QTreeWidgetItem(browser_, {tr("Parameters (%1)").arg(doc_.parameters().all().size())});
    params->setIcon(0, icons::icon("parameters"));
    params->setFont(0, bold);
    params->setData(0, Qt::UserRole, "parameters");
    params->setToolTip(0, tr("Double-click to edit the parameters"));
    auto values = doc_.parameters().evaluate();
    for (const auto& p : doc_.parameters().all()) {
        const auto& v = values[p.name];
        QString text = qs(p.name) + " = " + qs(p.expression);
        // Show the computed value only for formulas, not for plain "60 mm".
        static const QRegularExpression literal(R"(^\s*[-+]?\d*\.?\d+\s*[A-Za-z]*\s*$)");
        if (v.value && !literal.match(qs(p.expression)).hasMatch())
            text += QString::fromUtf8("  → ") + fmt(v.value->value, 4);
        auto* it = new QTreeWidgetItem(params, {text});
        if (!v.value) {
            it->setForeground(0, theme::color(theme::Role::Error));
            it->setToolTip(0, qs(v.error));
        }
    }

    // The origin planes: click one, then Sketch.
    auto* origin = new QTreeWidgetItem(browser_, {tr("Origin")});
    origin->setIcon(0, icons::icon("folder"));
    origin->setFont(0, bold);
    for (auto [id, text] : {std::pair{"XY", tr("XY plane (top)")}, std::pair{"XZ", tr("XZ plane (front)")},
                            std::pair{"YZ", tr("YZ plane (right)")}}) {
        auto* it = new QTreeWidgetItem(origin, {text});
        it->setIcon(0, icons::icon("construction_plane"));
        it->setData(0, kOriginRole, QString(id));
        it->setToolTip(0, tr("Click to select, then start a sketch or a plane on it"));
    }

    auto* bodies = new QTreeWidgetItem(browser_, {tr("Bodies (%1)").arg(model_.bodies().size())});
    bodies->setIcon(0, icons::icon("folder"));
    bodies->setFont(0, bold);
    for (const auto& b : model_.bodies()) {
        auto* it = new QTreeWidgetItem(bodies, {qs(b.name)});
        it->setIcon(0, icons::icon("body"));
        it->setData(0, kBodyIdRole, qs(b.id));
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(0, hidden_.count(b.id) ? Qt::Unchecked : Qt::Checked);
        auto mp = kernel::massProperties(b);
        it->setToolTip(0, tr("Volume: %1 mm³\nArea: %2 mm²\nCheckbox: show or hide")
                              .arg(fmt(mp.volume, 3), fmt(mp.area, 3)));
    }

    if (!model_.sketches().empty()) {
        auto* sketches = new QTreeWidgetItem(browser_, {tr("Sketches (%1)").arg(model_.sketches().size())});
        sketches->setIcon(0, icons::icon("folder"));
        sketches->setFont(0, bold);
        for (const auto& s : model_.sketches()) {
            auto* it = new QTreeWidgetItem(sketches, {qs(s.name)});
            it->setIcon(0, icons::icon("sketch"));
            it->setData(0, kBodyIdRole, qs(s.id));
            it->setData(0, kFeatureIdRole, qs(s.id));
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            it->setCheckState(0, hidden_.count(s.id) ? Qt::Unchecked : Qt::Checked);
            QString tip = tr("Profiles: %1\nDouble-click to edit\nCheckbox: show or hide").arg(s.shapes.profiles.size());
            if (s.solve.degreesOfFreedom > 0) tip += "\n" + tr("Not fully constrained (%1 degrees of freedom)").arg(s.solve.degreesOfFreedom);
            it->setToolTip(0, tip);
        }
    }
    const std::size_t helpers = model_.planes().size() + model_.axes().size() + model_.points().size();
    if (helpers) {
        auto* group = new QTreeWidgetItem(browser_, {tr("Construction (%1)").arg(helpers)});
        group->setIcon(0, icons::icon("folder"));
        group->setFont(0, bold);
        auto addHelper = [&](const std::string& id, const std::string& name, const char* icon) {
            auto* it = new QTreeWidgetItem(group, {qs(name)});
            it->setIcon(0, icons::icon(icon));
            it->setData(0, kBodyIdRole, qs(id));
            it->setData(0, kFeatureIdRole, qs(id));
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            it->setCheckState(0, hidden_.count(id) ? Qt::Unchecked : Qt::Checked);
        };
        for (const auto& p : model_.planes()) addHelper(p.id, p.name, "construction_plane");
        for (const auto& a : model_.axes()) addHelper(a.id, a.name, "construction_axis");
        for (const auto& p : model_.points()) addHelper(p.id, p.name, "construction_point");
    }

    auto* feats = new QTreeWidgetItem(browser_, {tr("Features (%1)").arg(doc_.features().size())});
    feats->setIcon(0, icons::icon("folder"));
    feats->setFont(0, bold);
    for (const auto& f : doc_.features()) {
        auto st = model_.status(f.id);
        auto* it = new QTreeWidgetItem(feats, {qs(f.name)});
        it->setData(0, kFeatureIdRole, qs(f.id));
        QIcon ic = icons::featureIcon(f.type);
        QString tip = featureTypeLabel(f.type) + "\n" + tr("Double-click to edit");
        switch (st.health) {
            case features::FeatureHealth::Error:
                ic = icons::badged(ic, icons::kCut);
                it->setForeground(0, theme::color(theme::Role::Error));
                break;
            case features::FeatureHealth::Warning: ic = icons::badged(ic, icons::kWarn); break;
            case features::FeatureHealth::Suppressed:
            case features::FeatureHealth::RolledBack:
                ic = icons::faded(ic);
                it->setForeground(0, theme::color(theme::Role::Subtle));
                break;
            case features::FeatureHealth::Ok: break;
        }
        if (!st.message.empty()) tip += "\n" + errorText(st.message);
        it->setIcon(0, ic);
        it->setToolTip(0, tip);
    }
    browser_->expandAll();
}

void MainWindow::rebuildTimeline() {
    timeline_->clear();
    const auto& fs = doc_.features();
    for (std::size_t i = 0; i <= fs.size(); ++i) {
        if (i == doc_.marker()) {
            auto* marker = new QListWidgetItem(icons::icon("marker"), QString());
            marker->setToolTip(tr("History marker: features to the right are rolled back.\nRight-click a feature to "
                                  "move the marker."));
            marker->setFlags(Qt::ItemIsEnabled);
            marker->setSizeHint(QSize(24, 56));
            timeline_->addItem(marker);
        }
        if (i == fs.size()) break;
        const auto& f = fs[i];
        auto st = model_.status(f.id);
        QIcon ic = icons::featureIcon(f.type);
        QString tip = QString("<b>%1</b> — %2").arg(qs(f.name).toHtmlEscaped(), featureTypeLabel(f.type));
        switch (st.health) {
            case features::FeatureHealth::Error:
                ic = icons::badged(ic, icons::kCut);
                tip += "<br><span style='color:" + theme::hex(theme::Role::Error) + "'>" + tr("Error: %1").arg(errorText(st.message).toHtmlEscaped()) +
                       "</span>";
                break;
            case features::FeatureHealth::Warning:
                ic = icons::badged(ic, icons::kWarn);
                tip += "<br>" + tr("Warning: %1").arg(errorText(st.message).toHtmlEscaped());
                if (!st.repairs.empty())
                    tip += "<br>" + tr("A reference changed after an earlier edit. Right-click: Accept Changed References.");
                break;
            case features::FeatureHealth::Suppressed:
                ic = icons::faded(ic);
                tip += "<br>" + tr("Suppressed");
                break;
            case features::FeatureHealth::RolledBack:
                ic = icons::faded(ic);
                tip += "<br>" + tr("Rolled back");
                break;
            case features::FeatureHealth::Ok: break;
        }
        tip += "<br><i>" + tr("Double-click to edit, right-click for more") + "</i>";
        auto* item = new QListWidgetItem(ic, qs(f.name));
        item->setData(kFeatureIdRole, qs(f.id));
        item->setToolTip(tip);
        if (st.health == features::FeatureHealth::Error) item->setForeground(theme::color(theme::Role::Error));
        else if (st.health != features::FeatureHealth::Ok && st.health != features::FeatureHealth::Warning)
            item->setForeground(theme::color(theme::Role::Subtle));
        timeline_->addItem(item);
    }
    timeline_->scrollToBottom();
    if (timeline_->count()) timeline_->scrollToItem(timeline_->item(timeline_->count() - 1));
}

void MainWindow::updateActions() {
    if (sketchActive()) {
        // While sketching, undo and redo step through the sketch's own edits.
        undoAct_->setEnabled(sketchEditor_->canUndo());
        redoAct_->setEnabled(sketchEditor_->canRedo());
        undoAct_->setText(tr("&Undo in Sketch"));
        redoAct_->setText(tr("&Redo in Sketch"));
        undoAct_->setToolTip(undoAct_->text().remove('&') + " (Ctrl+Z)");
        redoAct_->setToolTip(redoAct_->text().remove('&') + " (Ctrl+Y)");
        return;
    }
    undoAct_->setEnabled(undo_.canUndo());
    redoAct_->setEnabled(undo_.canRedo());
    undoAct_->setText(undo_.canUndo() ? tr("&Undo %1").arg(qs(undo_.undoLabel())) : tr("&Undo"));
    redoAct_->setText(undo_.canRedo() ? tr("&Redo %1").arg(qs(undo_.redoLabel())) : tr("&Redo"));
    undoAct_->setToolTip(undoAct_->text().remove('&') + " (Ctrl+Z)");
    redoAct_->setToolTip(redoAct_->text().remove('&') + " (Ctrl+Y)");
}

void MainWindow::updateTitle() {
    QString name = filePath_.isEmpty() ? tr("Untitled") : QFileInfo(filePath_).fileName();
    if (!designId_.isEmpty() && projectPanel_ && projectPanel_->project()) {
        const QString version = designVersion_ ? QString(" v%1").arg(designVersion_) : tr(" (not saved)");
        name = currentDesignName() + version + (modified_ ? "*" : "") + " · " +
               QString::fromStdString(projectPanel_->project()->name());
        setWindowTitle(name + " — Niveleer");
        return;
    }
    setWindowTitle(name + (modified_ ? "*" : "") + " — Niveleer");
}

void MainWindow::setModified(bool m) {
    modified_ = m;
    updateTitle();
    if (projectPanel_ && !designId_.isEmpty()) projectPanel_->setCurrent(designId_, designVersion_, m);
}

// Selection details with measurements, e.g. "Edge (circle R5): length 31.42 mm".
void MainWindow::showSelectionInfo() {
    const auto sel = viewport_->selection();
    if (sel.empty()) {
        statusBar()->clearMessage();
        return;
    }
    using K = kernel::ShapeMeasure::Kind;
    auto kindName = [](const kernel::ShapeMeasure& m) -> QString {
        switch (m.kind) {
            case K::Line: return tr("line");
            case K::Circle: return tr("circle R%1").arg(fmt(m.radius));
            case K::Ellipse: return tr("ellipse");
            case K::Curve: return tr("curve");
            case K::Plane: return tr("plane");
            case K::Cylinder: return tr("cylinder R%1").arg(fmt(m.radius));
            case K::Cone: return tr("cone");
            case K::Sphere: return tr("sphere R%1").arg(fmt(m.radius));
            case K::Torus: return tr("torus R%1").arg(fmt(m.radius));
            case K::Surface: return tr("surface");
            case K::Unknown: break;
        }
        return {};
    };
    if (sel.size() == 1) {
        const auto& s = sel.front();
        if (s.name.empty()) {
            const kernel::Body* b = model_.body(s.bodyId);
            if (!b) return;
            auto mp = kernel::massProperties(*b);
            statusBar()->showMessage(tr("Body %1: volume %2 mm³, area %3 mm²")
                                         .arg(qs(b->name), fmt(mp.volume, 3), fmt(mp.area, 3)));
            return;
        }
        const auto m = kernel::measure(s.shape);
        if (s.shape.ShapeType() == TopAbs_EDGE)
            statusBar()->showMessage(tr("Edge (%1): length %2 mm").arg(kindName(m), fmt(m.length, 3)));
        else
            statusBar()->showMessage(tr("Face (%1): area %2 mm²").arg(kindName(m), fmt(m.area, 3)));
        return;
    }
    double length = 0, area = 0, volume = 0;
    for (const auto& s : sel) {
        if (s.name.empty()) {
            if (const kernel::Body* b = model_.body(s.bodyId)) volume += kernel::massProperties(*b).volume;
        } else {
            const auto m = kernel::measure(s.shape);
            length += m.length;
            area += m.area;
        }
    }
    QString total = length > 0 ? tr("total length %1 mm").arg(fmt(length, 3))
                    : area > 0 ? tr("total area %1 mm²").arg(fmt(area, 3))
                               : tr("total volume %1 mm³").arg(fmt(volume, 3));
    statusBar()->showMessage(tr("Selected items: %1, %2").arg(sel.size()).arg(total));
}

// ----- Command helpers -----

void MainWindow::runCommand(const QString& label, const std::function<void()>& mutate) {
    try {
        core::UndoTransaction t(undo_, label.toStdString());
        mutate();
    } catch (const std::exception& e) {
        if (interactive_) QMessageBox::warning(this, tr("Operation failed"), errorText(e.what()));
        else throw;
    }
    setModified(true);
    refresh();
}

MainWindow::Trial MainWindow::runTrial(const std::string& featureId, const std::string& type,
                                       const Json& params) const {
    core::Document scratch = doc_;  // the copy keeps the clean state, so only the edit is recomputed
    std::string id = featureId;
    try {
        if (id.empty()) id = scratch.addFeature(type, params);
        else scratch.setFeatureParams(id, params);
    } catch (const std::exception& e) {
        return {errorText(e.what()), {}};
    }
    features::Model m(scratch, model_);
    m.recompute();
    Trial t;
    auto st = m.status(id);
    if (st.health == features::FeatureHealth::Error) t.error = errorText(st.message);
    t.bodies = m.bodies();
    for (const auto& p : m.planes())
        if (p.id == id) t.plane = p.frame;
    return t;
}

bool MainWindow::commandActive() const { return panel_ && panel_->isActive(); }

void MainWindow::startCommand(const std::string& type, const Json& params, const std::string& featureId) {
    if (viewport_->renderMode()) leaveRender();
    endCommand();
    if (sketchActive()) finishSketch();
    panel_->setChoices(choicesFor(type));
    cmd_.type = type;
    cmd_.featureId = featureId;
    QString title;
    if (featureId.empty()) {
        title = featureTypeLabel(type);
        cmd_.label = tr("Create %1").arg(featureTypeLabel(type));
    } else {
        const core::FeatureRecord* f = doc_.feature(featureId);
        title = tr("Edit %1").arg(f ? qs(f->name) : qs(featureId));
        cmd_.label = title;
    }
    dockStack_->setCurrentWidget(panel_);
    panelDock_->setWindowTitle(tr("Command"));
    panelDock_->show();
    panelDock_->raise();
    panel_->start(title, icons::featureIcon(type), commandHint(type), params);
    updatePreview();  // handles and preview right away, not after the typing delay
}

void MainWindow::schedulePreview() {
    if (commandActive()) previewTimer_->start();
}

void MainWindow::updatePreview() {
    previewTimer_->stop();
    if (!commandActive()) return;
    Json params;
    QString err;
    if (!panel_->currentParams(params, err)) {
        panel_->setStatus(err);
        viewport_->clearPreview();
        return;
    }
    if (cmd_.type == "sketch") {
        // Choosing the plane of a new sketch: start sketching once it is picked.
        panel_->setStatus(params.value("plane", std::string()).empty() ? tr("Pick a plane") : QString(), false);
        if (!params.value("plane", std::string()).empty()) QTimer::singleShot(0, this, &MainWindow::acceptCommand);
        return;
    }
    if (const QString missing = panel_->missingPick(); !missing.isEmpty()) {
        // Not an error yet: the user is still picking.
        panel_->setStatus(tr("Select: %1").arg(missing), false);
        viewport_->clearPreview();
        updateHandles();
        return;
    }
    Trial t = runTrial(cmd_.featureId, cmd_.type, params);
    if (!t.error.isEmpty() && (cmd_.type == "fillet" || cmd_.type == "chamfer")) {
        // Too large: say how large it can be.
        // Say why, when the reason is plain: the face beside the edge is narrower.
        const char* key = cmd_.type == "fillet" ? "radius" : "distance";
        const auto wanted = params.contains(key) && params[key].is_string() ? evalLength(params[key].get<std::string>())
                                                                            : std::nullopt;
        std::optional<double> room;
        for (const auto& [bodyId, picked] : edgesByBody(params))
            for (const auto& b : model_.bodies())
                if (b.id == bodyId) try {
                        if (auto r = kernel::roomAroundEdges(b, picked); r && (!room || r->width < *room)) room = r->width;
                    } catch (const std::exception&) {
                    }
        if (wanted && room && *wanted >= *room - 1e-6)
            t.error = (cmd_.type == "fillet"
                           ? tr("The radius (%1 mm) does not fit: the face beside the edge is only %2 mm wide, "
                                "and a rounding cannot be wider than the faces it lies on.")
                           : tr("The distance (%1 mm) does not fit: the face beside the edge is only %2 mm wide, "
                                "and a bevel cannot be wider than the faces it lies on."))
                          .arg(QString::number(*wanted, 'g', 6), QString::number(*room, 'g', 6));
        if (auto most = largestWorkingSize(params))
            t.error += "\n" + tr("The largest that works here: about %1 mm").arg(QString::number(*most, 'f', 2));
    }
    panel_->setStatus(t.error);
    if (activeDescriptor()) generatedPreviewResult(t);  // [U3a]
    if (t.error.isEmpty()) viewport_->setPreview(t.bodies, hidden_);
    else viewport_->clearPreview();
    if (cmd_.type == "fillet" || cmd_.type == "chamfer") showTangentChain(params, t.error.isEmpty());
    if (cmd_.type == "construction_plane") {
        cmdPlane_ = t.error.isEmpty() ? t.plane : std::nullopt;
        showPlanePreview(cmdPlane_);
    }
    updateHandles();
}

// The picked edges ("<body>|<edge>") by body.
std::map<std::string, std::vector<std::string>> MainWindow::edgesByBody(const Json& params) {
    std::map<std::string, std::vector<std::string>> byBody;
    if (params.contains("edges") && params["edges"].is_array())
        for (const auto& e : params["edges"])
            if (e.is_string()) {
                const std::string s = e.get<std::string>();
                const auto bar = s.find('|');
                if (bar != std::string::npos) byBody[s.substr(0, bar)].push_back(s.substr(bar + 1));
            }
    return byBody;
}

void MainWindow::showTangentChain(const Json& params, bool say) {
    // A rounding or bevel cannot end where an edge runs on smoothly into the
    // next one, so it follows such edges too. Show those before it is applied.
    std::vector<occ::handle<AIS_InteractiveObject>> objs;
    int extra = 0;
    const auto byBody = edgesByBody(params);
    BRep_Builder bb;
    TopoDS_Compound shown;
    bb.MakeCompound(shown);
    for (const auto& [bodyId, picked] : byBody)
        for (const auto& b : model_.bodies()) {
            if (b.id != bodyId) continue;
            try {
                for (const auto& name : kernel::tangentChain(b, picked)) {
                    if (std::find(picked.begin(), picked.end(), name) != picked.end()) continue;
                    const TopoDS_Shape edge = kernel::findByName(b, name);
                    if (edge.IsNull()) continue;
                    bb.Add(shown, edge);
                    ++extra;
                }
            } catch (const std::exception&) {
                // Edited in the past: the edges belong to an earlier body. Nothing to show.
            }
        }
    if (extra > 0) {
        occ::handle<AIS_Shape> a = new AIS_Shape(shown);
        const Quantity_Color c(0.95, 0.55, 0.10, Quantity_TOC_sRGB);
        a->SetColor(c);
        a->SetWidth(3.0);
        a->Attributes()->SetWireAspect(new Prs3d_LineAspect(c, Aspect_TOL_DASH, 3.0));
        a->SetZLayer(Graphic3d_ZLayerId_Topmost);
        objs.push_back(a);
        if (say)
            panel_->setStatus(tr("%n more edge(s) run on smoothly from the picked ones and are rounded with them (dashed): "
                                 "a rounding cannot stop in the middle of a smooth run.",
                                 nullptr, extra),
                              false);
    }
    viewport_->setOverlay("edge-chain", objs);
}

std::optional<double> MainWindow::largestWorkingSize(const Json& params) {
    const char* key = cmd_.type == "fillet" ? "radius" : "distance";
    if (!params.contains(key)) return std::nullopt;
    const std::string text = params[key].is_string() ? params[key].get<std::string>() : params[key].dump();
    const auto wanted = evalLength(text);
    if (!wanted || *wanted <= 0) return std::nullopt;
    // Remembered for the same command, edges and failing size: the preview
    // runs again on every change.
    Json probe = params;
    probe.erase(key);
    const std::string cacheKey = cmd_.type + probe.dump();
    if (cacheKey == largestCache_.key && *wanted >= largestCache_.failing) return largestCache_.most;
    double lo = 0, hi = *wanted;
    bool any = false;
    for (int i = 0; i < 8; ++i) {
        const double mid = (lo + hi) / 2;
        probe[key] = QString::number(mid, 'g', 8).toStdString() + " mm";
        if (runTrial(cmd_.featureId, cmd_.type, probe).error.isEmpty()) lo = mid, any = true;
        else hi = mid;
    }
    std::optional<double> most;
    if (any) most = std::floor(lo * 100) / 100;
    largestCache_ = {cacheKey, *wanted, most};
    return most;
}

std::optional<double> MainWindow::evalLength(const std::string& text) const {
    try {
        return core::evaluateExpression(text, core::ValueKind::Length,
                                        core::makeResolver(doc_.parameters().evaluate()));
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::optional<double> MainWindow::evalNumber(const std::string& text) const {
    try {
        return core::evaluateExpression(text, core::ValueKind::Unitless,
                                        core::makeResolver(doc_.parameters().evaluate()));
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

void MainWindow::acceptCommand() {
    if (!commandActive()) return;
    Json params;
    QString err;
    if (!panel_->currentParams(params, err)) {
        panel_->setStatus(err);
        return;
    }
    if (cmd_.type == "sketch") {
        const std::string plane = params.value("plane", std::string());
        if (plane.empty()) {
            panel_->setStatus(tr("Pick a plane"));
            return;
        }
        try {
            features::resolvePlane(plane, model_.current());
        } catch (const std::exception& e) {
            panel_->setStatus(errorText(e.what()));
            return;
        }
        endCommand();
        startSketchEditing({}, plane, params.value("offset", Json("0 mm")));
        return;
    }
    Trial t = runTrial(cmd_.featureId, cmd_.type, params);
    if (!t.error.isEmpty()) {
        panel_->setStatus(t.error);
        return;
    }
    const ActiveCommand cmd = cmd_;
    endCommand();
    hideConsumedSketches(params);
    runCommand(cmd.label, [&] {
        if (cmd.featureId.empty())  // remembers the plugin of the type ([U3a])
            features::addRegisteredFeature(doc_, registry_, cmd.type, params, generatedFeatureName(cmd.type));
        else doc_.setFeatureParams(cmd.featureId, params);
    });
    viewport_->clearSelection();
}

void MainWindow::endCommand() {
    if (!panel_ || !panel_->isActive()) return;
    previewTimer_->stop();
    panel_->stop();
    viewport_->clearPreview();
    viewport_->clearHandles();
    viewport_->setOverlay("edge-chain", {});
    viewport_->setOverlay("cmd-point", {});
    viewport_->setOverlay("cmd-plane", {});
    cmdPlane_.reset();
    viewport_->setAdditiveClicks(false);
    cmd_ = {};
    viewport_->setSelectionFilter(SelectionFilter::Auto);  // the command's pick filter ends with it
    refreshSceneExtras();  // used sketches hide again
    showIdlePanel();
}

void MainWindow::createPrimitive(const std::string& type) {
    Json p;
    if (type == "box")
        p = {{"width", "20 mm"}, {"depth", "20 mm"}, {"height", "20 mm"}, {"corner", Json::array({"0", "0", "0"})}};
    else if (type == "cylinder")
        p = {{"radius", "10 mm"}, {"height", "20 mm"}, {"center", Json::array({"0", "0", "0"})},
             {"axis", Json::array({"0", "0", "1"})}};
    else
        p = {{"radius", "10 mm"}, {"center", Json::array({"0", "0", "0"})}};
    startCommand(type, p, {});
}

void MainWindow::createCombine(const std::string& operation) {
    // Pre-selected bodies fill the fields: the first is the target.
    std::string target;
    Json tools = Json::array();
    for (const auto& id : selectionContext().bodyIds) {
        if (target.empty()) target = id;
        else tools.push_back(id);
    }
    startCommand("combine", {{"target", target}, {"tools", tools}, {"operation", operation}, {"keepTools", false}},
                 {});
}

void MainWindow::createSplit() {
    // The first body is cut; by a second body, by a picked plane, or by a
    // level plane through its middle.
    const SelectionContext c = selectionContext();
    std::string target, tool;
    if (!c.bodyIds.empty()) target = c.bodyIds[0];
    if (c.bodyIds.size() > 1) tool = c.bodyIds[1];
    std::optional<kernel::Frame> cutPlane;
    if (!c.planes.empty() || (!c.bodies.empty() && !c.faces.empty())) {
        try {
            if (const std::string ref = contextPlane(c); !ref.empty()) cutPlane = features::resolvePlane(ref, model_.current());
        } catch (const std::exception&) {
        }
    }
    Json p = {{"target", target}};
    auto f = [](double v) { return QString::number(v, 'g', 6).toStdString(); };
    if (!tool.empty()) {
        p["tool"] = tool;
    } else if (cutPlane) {
        p["origin"] = Json::array({f(cutPlane->origin.x), f(cutPlane->origin.y), f(cutPlane->origin.z)});
        p["normal"] = Json::array({f(cutPlane->normal.x), f(cutPlane->normal.y), f(cutPlane->normal.z)});
    } else {
        kernel::Vec3 c{};
        if (const kernel::Body* b = target.empty() ? nullptr : model_.body(target)) c = kernel::massProperties(*b).centroid;
        p["origin"] = Json::array({f(c.x), f(c.y), f(c.z)});
        p["normal"] = Json::array({"0", "0", "1"});
    }
    startCommand("split_body", p, {});
}

void MainWindow::createEdgeFeature(const std::string& type) {
    // Edges picked beforehand, on any number of bodies ("<body>|<edge>"); a
    // picked face stands for all of its edges.
    Json edges = Json::array();
    std::string body;
    for (const auto& e : contextEdges(selectionContext())) {
        if (body.empty()) body = e.substr(0, e.find('|'));
        edges.push_back(e);
    }
    Json p = {{"body", body}, {"edges", edges}};
    p[type == "fillet" ? "radius" : "distance"] = "1 mm";
    startCommand(type, p, {});
}

void MainWindow::editFeature(const std::string& featureId) {
    const core::FeatureRecord* f = doc_.feature(featureId);
    if (!f) return;
    if (f->type == "sketch") {
        if (sketchActive()) finishSketch();
        endCommand();
        startSketchEditing(featureId, {}, {});
        return;
    }
    if (editGeneratedFeature(featureId)) return;  // [U3a] commands built from descriptors
    const Json params = f->params;
    const std::string type = f->type;
    startCommand(type, params, featureId);
}

void MainWindow::editParameters() {
    endCommand();
    ParametersDialog dlg(doc_.parameters(), this);
    dlg.setCustomizable(customizableNames());  // [U3b]
    if (dlg.exec() != QDialog::Accepted) return;
    runCommand(tr("Change parameters"), [&] {
        const core::ParameterTable& next = dlg.table();
        std::vector<std::string> removed;
        for (const auto& p : doc_.parameters().all())
            if (!next.find(p.name)) removed.push_back(p.name);
        for (const auto& n : removed) doc_.removeParameter(n);
        // Insert in dependency-safe order: retry until everything is accepted.
        std::vector<core::Parameter> pending(next.all().begin(), next.all().end());
        for (int pass = 0; !pending.empty() && pass < 64; ++pass) {
            std::vector<core::Parameter> later;
            for (const auto& p : pending) {
                const core::Parameter* cur = doc_.parameters().find(p.name);
                if (cur && *cur == p) continue;
                try {
                    doc_.setParameter(p);
                } catch (const core::ExpressionError&) {
                    later.push_back(p);
                }
            }
            if (later.size() == pending.size()) throw core::ExpressionError("Parameters reference each other in a cycle");
            pending = std::move(later);
        }
        storeCustomizable(dlg.customizable());  // [U3b]
    });
}

void MainWindow::showTimelineMenu(const QPoint& pos) {
    QListWidgetItem* item = timeline_->itemAt(pos);
    const std::string fid = item ? item->data(kFeatureIdRole).toString().toStdString() : std::string();
    QMenu menu(this);
    if (!fid.empty()) {
        endCommand();
        const auto idx = *doc_.indexOf(fid);
        const core::FeatureRecord f = *doc_.feature(fid);
        menu.addAction(icons::icon("edit"), tr("Edit..."), this, [this, fid] { editFeature(fid); });
        if (const auto st = model_.status(fid); !st.repairs.empty()) {
            // Writes the names the fallback found into the feature, so the
            // reference is exact again (and the warning goes away).
            menu.addAction(icons::icon("finish-sketch"), tr("Accept Changed References"), this, [this, fid, st] {
                runCommand(tr("Accept changed references"), [&] {
                    doc_.setFeatureParams(fid, features::applyRepairs(doc_.feature(fid)->params, st.repairs));
                });
            });
        }
        menu.addAction(tr("Rename..."), this, [this, fid, f] {
            bool ok = false;
            QString n = QInputDialog::getText(this, tr("Rename"), tr("Name:"), QLineEdit::Normal, qs(f.name), &ok);
            if (ok && !n.trimmed().isEmpty())
                runCommand(tr("Rename"), [&] { doc_.renameFeature(fid, n.trimmed().toStdString()); });
        });
        menu.addAction(icons::icon("suppress"), f.suppressed ? tr("Unsuppress") : tr("Suppress"), this, [this, fid, f] {
            runCommand(f.suppressed ? tr("Unsuppress") : tr("Suppress"), [&] { doc_.setSuppressed(fid, !f.suppressed); });
        });
        menu.addSeparator();
        menu.addAction(icons::icon("marker"), tr("Roll History Marker Here"), this,
                       [this, idx] { runCommand(tr("Move history marker"), [&] { doc_.setMarker(idx + 1); }); });
        if (idx > 0)
            menu.addAction(tr("Move Earlier"), this,
                           [this, fid, idx] { runCommand(tr("Reorder"), [&] { doc_.moveFeature(fid, idx - 1); }); });
        if (idx + 1 < doc_.features().size())
            menu.addAction(tr("Move Later"), this,
                           [this, fid, idx] { runCommand(tr("Reorder"), [&] { doc_.moveFeature(fid, idx + 1); }); });
        menu.addSeparator();
        menu.addAction(icons::icon("delete"), tr("Delete"), this,
                       [this, fid] { runCommand(tr("Delete"), [&] { doc_.removeFeature(fid); }); });
        menu.addSeparator();
    }
    menu.addAction(tr("Roll History Marker to End"), this, [this] {
        runCommand(tr("Move history marker"), [&] { doc_.setMarker(doc_.features().size()); });
    });
    menu.addAction(tr("Roll History Marker to Start"), this,
                   [this] { runCommand(tr("Move history marker"), [&] { doc_.setMarker(0); }); });
    menu.exec(timeline_->viewport()->mapToGlobal(pos));
}

void MainWindow::showBrowserMenu(const QPoint& pos) {
    QTreeWidgetItem* item = browser_->itemAt(pos);
    if (!item) return;
    const std::string fid = item->data(0, kFeatureIdRole).toString().toStdString();
    const std::string bodyId = item->data(0, kBodyIdRole).toString().toStdString();
    QMenu menu(this);
    if (fid.empty() && !bodyId.empty() && model_.body(bodyId)) {
        menu.addAction(icons::icon("rename"), tr("Rename..."), this, [this, bodyId] { renameBody(bodyId); });
        const std::string owner = bodyId.substr(0, bodyId.find('.'));
        if (doc_.feature(owner))
            menu.addAction(icons::icon("edit"), tr("Edit the Feature That Made It..."), this,
                           [this, owner] { editFeature(owner); });
        menu.exec(browser_->viewport()->mapToGlobal(pos));
        return;
    }
    if (fid.empty()) return;
    const core::FeatureRecord* f = doc_.feature(fid);
    if (f && f->type == "sketch")
        menu.addAction(icons::icon("sketch"), tr("Edit Sketch"), this, [this, fid] { editFeature(fid); });
    else
        menu.addAction(icons::icon("edit"), tr("Edit..."), this, [this, fid] { editFeature(fid); });
    menu.addAction(icons::icon("delete"), tr("Delete"), this,
                   [this, fid] { runCommand(tr("Delete"), [&] { doc_.removeFeature(fid); }); });
    menu.exec(browser_->viewport()->mapToGlobal(pos));
}

// Right click in the view: commands that fit what is selected.
void MainWindow::showViewportMenu(const QPoint& globalPos) {
    if (commandActive()) return;  // right click while picking would be confusing
    const auto sel = viewport_->selection();
    QMenu menu(this);
    const SelectionContext c = selectionContext();
    // The same commands as the selection panel, for one item or many.
    for (const QString& key : actionsForSelection()) {
        if (key == "sketch")
            menu.addAction(icons::icon("sketch"), c.planes.empty() ? tr("Sketch on This Face") : tr("Sketch on This Plane"),
                           this, [this] { createSketch(); });
        else if (key != "hide-selected")
            menu.addAction(actions_[key]);
    }
    if (!menu.isEmpty()) menu.addSeparator();
    // One helper plane, axis or point: change it (also by double-click) or delete it.
    if (c.count == 1 && (c.planes.size() + c.axes.size() + c.points.size()) == 1) {
        const PickedItem& h = !c.planes.empty() ? c.planes.front() : !c.axes.empty() ? c.axes.front() : c.points.front();
        const std::string fid = h.bodyId;
        if (const core::FeatureRecord* f = doc_.feature(fid)) {
            menu.addAction(icons::icon("edit"), tr("Edit %1...").arg(qs(f->name)), this, [this, fid] { editFeature(fid); });
            menu.addAction(icons::icon("delete"), tr("Delete"), this,
                           [this, fid] { runCommand(tr("Delete"), [&] { doc_.removeFeature(fid); }); });
            menu.addSeparator();
        }
    }
    if (!c.bodyIds.empty()) {
        // For picked bodies, or the body of a picked face or edge.
        if (c.bodyIds.size() == 1) {
            const std::string bid = c.bodyIds.front();
            menu.addAction(icons::icon("rename"), tr("Rename..."), this, [this, bid] { renameBody(bid); });
        }
        // The feature that created the body ("f5.b1" comes from feature f5).
        // A picked face: the feature that made that face ("f7:side[l2]" comes from f7).
        const std::string id = c.bodyIds.front();
        std::string fid = id.substr(0, id.find('.'));
        if (c.count == 1 && c.faces.size() == 1) {
            const std::string& n = c.faces.front().name;
            if (const std::string made = n.substr(0, n.find(':')); doc_.feature(made)) fid = made;
        }
        if (const core::FeatureRecord* f = doc_.feature(fid)) {
            menu.addAction(icons::icon("edit"), tr("Edit %1...").arg(qs(f->name)), this,
                           [this, fid] { editFeature(fid); });
        }
        menu.addAction(icons::icon("hide"), tr("Hide"), this, [this, ids = c.bodyIds] {
            for (const auto& id : ids) hidden_.insert(id);
            viewport_->setBodies(model_.bodies(), hidden_);
            rebuildBrowser();
        });
        menu.addSeparator();
    }
    analysisViewportMenu(&menu);  // [U3b] Colour..., Texture...
    if (!hidden_.empty()) {
        menu.addAction(icons::icon("show"), tr("Show All Bodies"), this, [this] {
            hidden_.clear();
            viewport_->setBodies(model_.bodies(), hidden_);
            rebuildBrowser();
        });
    }
    if (sel.empty()) {
        QMenu* create = menu.addMenu(tr("Create"));
        create->addAction(actions_["box"]);
        create->addAction(actions_["cylinder"]);
        create->addAction(actions_["sphere"]);
        create->addAction(actions_["cone"]);
        create->addAction(actions_["torus"]);
        create->addSeparator();
        create->addAction(actions_["sketch"]);
        create->addAction(actions_["construction_plane"]);
    }
    QMenu* select = menu.addMenu(tr("Select"));
    select->addActions(filterGroup_->actions());
    menu.addSeparator();
    menu.addAction(actions_["fit"]);
    menu.addAction(actions_["home"]);
    menu.exec(globalPos);
}

// ----- Files -----

bool MainWindow::confirmDiscard() {
    if (!modified_) return true;
    auto r = QMessageBox::question(this, tr("Unsaved changes"), tr("Save changes to the current design?"),
                                   QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (r == QMessageBox::Save) return saveDocument();
    return r == QMessageBox::Discard;
}

void MainWindow::newDocument() {
    if (!confirmDiscard()) return;
    endCommand();
    if (viewport_->renderMode()) leaveRender();  // its materials belong to the design
    doc_.restore(core::Document());
    undo_.clear();
    hidden_.clear();
    filePath_.clear();
    designId_.clear();
    designVersion_ = 0;
    if (projectPanel_) projectPanel_->setCurrent({}, 0, false);
    model_.recomputeAll();
    setModified(false);
    refresh();
}

void MainWindow::openDocument() {
    if (!confirmDiscard()) return;
    QString path = QFileDialog::getOpenFileName(this, tr("Open Design"), {}, tr("Niveleer designs (*.mdl *.json)"));
    if (!path.isEmpty()) openFile(path);
}

bool MainWindow::openFile(const QString& path) {
    try {
        core::Document loaded = io::loadDocument(path.toStdWString());
        loadDocument(loaded);
        filePath_ = path;
        designId_.clear();
        designVersion_ = 0;
        if (projectPanel_) projectPanel_->setCurrent({}, 0, false);
        updateTitle();
        return true;
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Open failed"), qs(e.what()));
        return false;
    }
}

void MainWindow::loadDocument(const core::Document& loaded) {
    endCommand();
    if (viewport_->renderMode()) leaveRender();
    doc_.restore(loaded);
    undo_.clear();
    hidden_.clear();
    // recompute(), not recomputeAll(): results computed before (another version,
    // a design opened earlier) come from the cache, so going back is instant.
    model_.recompute();
    setModified(false);
    refresh();
    viewport_->fitAll();
}

bool MainWindow::saveDocument() {
    if (!designId_.isEmpty() && projectPanel_ && projectPanel_->project()) return saveProjectVersion();
    if (filePath_.isEmpty() && projectPanel_ && projectPanel_->project()) return addToProject();
    if (filePath_.isEmpty() || !filePath_.endsWith(".mdl", Qt::CaseInsensitive)) return saveDocumentAs();
    try {
        io::saveDocument(doc_, filePath_.toStdWString());
        setModified(false);
        statusBar()->showMessage(tr("Saved %1").arg(filePath_), 4000);
        return true;
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Save failed"), qs(e.what()));
        return false;
    }
}

bool MainWindow::saveDocumentAs() {
    QString path = QFileDialog::getSaveFileName(this, tr("Save Design"), filePath_, tr("Niveleer design (*.mdl)"));
    if (path.isEmpty()) return false;
    if (!path.endsWith(".mdl", Qt::CaseInsensitive)) path += ".mdl";
    filePath_ = path;
    designId_.clear();  // a file of its own from now on
    designVersion_ = 0;
    if (projectPanel_) projectPanel_->setCurrent({}, 0, false);
    return saveDocument();
}

void MainWindow::exportDocument() {
    auto exporters = plugins_.exporters();
    if (exporters.empty()) {
        QMessageBox::information(this, tr("Export"), tr("No export plugins are installed."));
        return;
    }
    QStringList filters;
    for (auto* e : exporters) {
        QStringList exts;
        for (const QString& x : QString(e->fileExtensions()).split(';', Qt::SkipEmptyParts)) exts << "*." + x;
        filters << QString("%1 (%2)").arg(QString::fromUtf8(e->displayName()), exts.join(' '));
    }
    QString selected;
    const QString base = filePath_.isEmpty() ? tr("design") : QFileInfo(filePath_).completeBaseName();
    QString path = QFileDialog::getSaveFileName(this, tr("Export"), base, filters.join(";;"), &selected);
    if (path.isEmpty()) return;
    sdk::IExporter* exporter = exporters[static_cast<std::size_t>(std::max<qsizetype>(0, filters.indexOf(selected)))];
    const QString ext = QString(exporter->fileExtensions()).split(';').first();
    if (QFileInfo(path).suffix().isEmpty()) path += "." + ext;

    std::vector<kernel::Body> bodies = model_.bodies();
    for (auto& b : bodies) b.visible = !hidden_.count(b.id);
    std::vector<pluginhost::ExportMessage> messages;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = pluginhost::exportBodies(*exporter, bodies, base.toStdString(), path.toStdWString(), "{}", messages);
    QApplication::restoreOverrideCursor();
    QStringList text;
    for (const auto& m : messages) text << qs(m.text);
    if (!ok) QMessageBox::warning(this, tr("Export failed"), text.join("\n"));
    else statusBar()->showMessage(tr("Exported to %1").arg(path), 6000);
}

QString MainWindow::userPluginDir() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/plugins";
}

void MainWindow::pluginsChanged() {
    // Feature types may have come or gone: features of a missing plugin fall back
    // to their saved geometry, and come back to life with the plugin.
    model_.recomputeTypesChanged();
    generatedCommandsChanged();
    QStringList off;
    for (const auto& id : plugins_.disabled()) off << qs(id);
    QSettings().setValue("plugins/disabled", off);
    // A plugin that is off leaves nothing behind: its commands disappear from
    // the menus and the toolbar instead of turning grey.
    const bool canExport = !plugins_.exporters().empty();
    const bool canImport = !plugins_.importers().empty();
    const bool canRender = !plugins_.renderers().empty();
    if (!canRender && viewport_ && viewport_->renderMode()) leaveRender();
    for (auto [key, on] : {std::pair{"export", canExport}, std::pair{"import", canImport}, std::pair{"render", canRender}})
        if (actions_.count(key)) {
            actions_[key]->setVisible(on);
            actions_[key]->setEnabled(on);
        }
}

void MainWindow::showPlugins() {
    PluginDialog dlg(plugins_, userPluginDir(), this);
    connect(&dlg, &PluginDialog::pluginsChanged, this, &MainWindow::pluginsChanged);
    dlg.exec();
}

void MainWindow::showRender() {
    if (plugins_.renderers().empty() && !viewport_->renderMode()) return;  // the Render plugin is off
    if (viewport_->renderMode()) leaveRender();
    else enterRender();
}

void MainWindow::enterRender() {
    if (sketchActive()) finishSketch();
    endCommand();
    viewport_->setRenderMode(true);
    refreshSceneExtras();  // sketches and helpers are not part of the picture
    dockStack_->setCurrentWidget(renderPanel_);
    panelDock_->setWindowTitle(tr("Render"));
    panelDock_->show();
    renderPanel_->activate();
    actions_["render"]->setChecked(true);
    statusBar()->showMessage(tr("Render mode: orbit and zoom as usual, the picture refines when the view is still. "
                                "Drag a material onto a body. Esc goes back."),
                             8000);
}

void MainWindow::leaveRender() {
    viewport_->setRenderMode(false);
    actions_["render"]->setChecked(false);
    refreshSceneExtras();
    showIdlePanel();
}

int MainWindow::renderToFile(const QString& design, const QString& picture, int samples, const QString& material) {
    if (plugins_.renderers().empty()) {
        std::fprintf(stderr, "Rendering needs the Render plugin, which is switched off.\n");
        return 1;
    }
    if (!openFile(design)) return 1;
    viewport_->setFocus();
    actions_["home"]->trigger();
    viewport_->fitAll();
    for (int i = 0; i < 5; ++i) QCoreApplication::processEvents();
    if (!material.isEmpty()) {
        // "preset" or "preset:#rrggbb", for every body.
        core::Json r = doc_.extra("render");
        if (!r.is_object()) r = core::Json::object();
        for (const auto& b : model_.bodies()) {
            core::Json m{{"preset", material.section(':', 0, 0).toStdString()}};
            if (material.contains(':')) m["color"] = material.section(':', 1).toStdString();
            r["materials"][b.id] = m;
        }
        doc_.setExtra("render", r);
    }
    enterRender();
    for (int i = 0; i < 5; ++i) QCoreApplication::processEvents();
    QElapsedTimer t;
    t.start();
    const QSize size = viewport_->size() * viewport_->devicePixelRatioF();
    const QImage img = renderPanel_->renderPicture(size, samples);
    std::printf("render: %d x %d, %d passes, %lld ms\n", img.width(), img.height(), samples,
                static_cast<long long>(t.elapsed()));
    modified_ = false;
    return !img.isNull() && img.save(picture) ? 0 : 3;
}

void MainWindow::closeEvent(QCloseEvent* e) {
    if (confirmDiscard()) e->accept();
    else e->ignore();
}

void MainWindow::setLanguage(const QString& code) {
    QSettings().setValue("language", code);
    QMessageBox::information(this, tr("Language"), tr("The language will change after restarting Niveleer."));
}

void MainWindow::about() {
    QMessageBox box(this);
    box.setWindowTitle(tr("About Niveleer"));
    box.setIconPixmap(brand::mark(96));
    box.setTextFormat(Qt::RichText);
    box.setText(tr("<h2 style='margin-bottom:0'>Niveleer %1</h2>"
                   "<p style='color:%2; margin-top:2px'>Parametric 3D CAD</p>"
                   "<p>Open source, MIT License.</p>"
                   "<p>Geometry kernel: Open CASCADE Technology (LGPL 2.1). UI: Qt (LGPL 3).</p>"
                   "<p>Niveleer is an independent project and is not affiliated with any CAD vendor.</p>")
                    .arg(QCoreApplication::applicationVersion())
                    .arg(theme::hex(theme::Role::Muted)));
    box.setStandardButtons(QMessageBox::Ok);
    box.exec();
}


void MainWindow::showSettings() {
    if (auto* open = findChild<SettingsDialog*>()) {
        open->raise();
        open->activateWindow();
        return;
    }
    auto* dlg = new SettingsDialog(viewport_, actions_["perspective"], actions_["free-orbit"], actions_["grid"], this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->show();  // modeless: the view behind it shows each change at once
}

}  // namespace modeler::app
