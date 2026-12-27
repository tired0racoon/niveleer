// U3b: the print check panel and heat map, surface textures, colours per
// body and face, and the Customize window.
// SPDX-License-Identifier: MIT
#include "main_window.h"

#include "analysis_panel.h"
#include "analysis_tools.h"
#include "background_task.h"
#include "command_panel.h"
#include "customize_dialog.h"
#include "mesh_overlay.h"
#include "smoke_kit.h"
#include "print_workspace.h"
#include "texture_panel.h"
#include "theme.h"
#include "viewport.h"
#include "window_shot.h"

#include "modeler/mesh/color.h"
#include "modeler/mesh/features.h"
#include "modeler/mesh/texture.h"
#include "modeler/print/layout.h"
#include "modeler/print/plan.h"

#include <AIS_Shape.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepTools.hxx>
#include <GProp_GProps.hxx>
#include <TopoDS.hxx>

#include <QAction>
#include <QApplication>
#include <QColorDialog>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSlider>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTextStream>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>

#include <algorithm>
#include <functional>
#include <memory>
#include <cmath>
#include <numbers>
#include <sstream>

namespace modeler::app {

namespace {

using Json = nlohmann::json;

QString qs(const std::string& s) { return QString::fromStdString(s); }

QString num(double v, int decimals = 2) {
    QString s = QString::number(v, 'f', decimals);
    if (s.contains('.')) {
        while (s.endsWith('0')) s.chop(1);
        if (s.endsWith('.')) s.chop(1);
    }
    return s;
}

Quantity_Color occColor(const QColor& c) { return Quantity_Color(c.redF(), c.greenF(), c.blueF(), Quantity_TOC_sRGB); }
Quantity_Color occColor(const mesh::Rgba& c) {
    return Quantity_Color(c.r / 255.0, c.g / 255.0, c.b / 255.0, Quantity_TOC_sRGB);
}
const Quantity_Color kPlainBody(0.74, 0.78, 0.84, Quantity_TOC_sRGB);  // as the view draws bodies

// ----- Toolbar icons, drawn here so they follow the theme -----

QIcon drawIcon(const std::function<void(QPainter&)>& draw) {
    QPixmap pm(64, 64);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    draw(p);
    return QIcon(pm);
}

QIcon checkIcon() {
    return drawIcon([](QPainter& p) {
        const QColor ink = theme::color(theme::Role::Text);
        // A part on the bed under a magnifier.
        p.setPen(QPen(ink, 3.5, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(6, 54), QPointF(44, 54));
        p.setBrush(theme::color(theme::Role::Subtle));
        p.setPen(QPen(ink, 2.5));
        p.drawRect(QRectF(12, 30, 20, 22));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(theme::color(theme::Role::Accent), 5, Qt::SolidLine, Qt::RoundCap));
        p.drawEllipse(QPointF(40, 22), 13, 13);
        p.drawLine(QPointF(49.5, 31.5), QPointF(59, 41));
        p.setPen(QPen(theme::color(theme::Role::Success), 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(QPolygonF({QPointF(34, 22), QPointF(39, 27), QPointF(47, 17)}));
    });
}

QIcon heatIcon() {
    return drawIcon([](QPainter& p) {
        QLinearGradient g(QPointF(6, 58), QPointF(58, 6));
        for (int i = 0; i <= 10; ++i) g.setColorAt(i / 10.0, heatColor(i / 10.0));
        QPainterPath path;
        path.addRoundedRect(QRectF(8, 8, 48, 48), 9, 9);
        p.fillPath(path, g);
        p.setPen(QPen(theme::color(theme::Role::Text), 2.5));
        p.drawPath(path);
    });
}

QIcon textureIcon() { return QIcon(TexturePanel::patternPixmap("knurl", 64)); }

QIcon colorIcon() {
    return drawIcon([](QPainter& p) {
        p.setPen(QPen(theme::color(theme::Role::Text), 2));
        const QColor cs[] = {QColor("#d63a3a"), QColor("#4caf50"), QColor("#2f8fd8")};
        const QPointF at[] = {QPointF(24, 24), QPointF(40, 24), QPointF(32, 39)};
        for (int i = 0; i < 3; ++i) {
            QColor c = cs[i];
            c.setAlpha(210);
            p.setBrush(c);
            p.drawEllipse(at[i], 15, 15);
        }
    });
}

QIcon customizeIcon() {
    return drawIcon([](QPainter& p) {
        const QColor ink = theme::color(theme::Role::Text);
        const double knobs[] = {38, 20, 46};
        for (int i = 0; i < 3; ++i) {
            const double y = 14 + i * 18;
            p.setPen(QPen(ink, 4, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(8, y), QPointF(56, y));
            p.setPen(QPen(ink, 2.5));
            p.setBrush(theme::color(theme::Role::Accent));
            p.drawEllipse(QPointF(knobs[i], y), 7, 7);
        }
    });
}

// "<body>|<face>" -> pair (the face name itself may contain '|').
AnalysisTools::FaceRef splitRef(const std::string& ref) {
    const auto bar = ref.find('|');
    if (bar == std::string::npos) return {ref, {}};
    return {ref.substr(0, bar), ref.substr(bar + 1)};
}

// The textured faces of a body as an overlay mesh with smooth normals.
OverlayMesh texturedPart(const mesh::TriMesh& m, const std::set<std::string>& faceNames, const Json& colors,
                         std::size_t& triangles) {
    OverlayMesh out;
    std::vector<int> faceUsed(m.faces.size(), 0);
    std::vector<std::optional<mesh::Rgba>> faceColor(m.faces.size());
    bool anyColor = false;
    const auto bodyColor = mesh::bodyColor(colors, m.bodyId);
    for (std::size_t f = 0; f < m.faces.size(); ++f) {
        faceUsed[f] = faceNames.count(m.faces[f].name) ? 1 : 0;
        faceColor[f] = mesh::faceColor(colors, m.bodyId, m.faces[f].name);
        if (!faceColor[f]) faceColor[f] = bodyColor;
        anyColor = anyColor || faceColor[f].has_value();
    }
    std::vector<std::int64_t> remap(m.positions.size(), -1);
    std::vector<mesh::Vec3d> normals;
    std::vector<mesh::Rgba> colorsOut;
    for (std::size_t t = 0; t < m.triangles.size(); ++t) {
        const int f = m.triangleFace[t];
        if (f < 0 || !faceUsed[static_cast<std::size_t>(f)]) continue;
        const auto& tri = m.triangles[t];
        const mesh::Vec3d a = m.positions[tri[0]], b = m.positions[tri[1]], c = m.positions[tri[2]];
        const mesh::Vec3d n = mesh::cross(b - a, c - a);  // length = 2 x area: area weighted
        for (int k = 0; k < 3; ++k) {
            const std::uint32_t v = tri[static_cast<std::size_t>(k)];
            if (remap[v] < 0) {
                remap[v] = static_cast<std::int64_t>(out.positions.size() / 3);
                out.positions.push_back(static_cast<float>(m.positions[v].x));
                out.positions.push_back(static_cast<float>(m.positions[v].y));
                out.positions.push_back(static_cast<float>(m.positions[v].z));
                normals.push_back({});
                colorsOut.push_back(faceColor[static_cast<std::size_t>(f)].value_or(mesh::Rgba{189, 199, 214, 255}));
            }
            normals[static_cast<std::size_t>(remap[v])] += n;
            out.indices.push_back(static_cast<std::uint32_t>(remap[v]));
        }
        ++triangles;
    }
    for (const auto& n : normals) {
        const mesh::Vec3d u = mesh::normalized(n);
        out.normals.push_back(static_cast<float>(u.x));
        out.normals.push_back(static_cast<float>(u.y));
        out.normals.push_back(static_cast<float>(u.z));
    }
    if (anyColor)
        for (const auto& c : colorsOut) {
            out.colors.push_back(c.r);
            out.colors.push_back(c.g);
            out.colors.push_back(c.b);
        }
    return out;
}

// The parameter expression for a slider value.
std::string expressionFor(double value, core::ValueKind kind) {
    std::ostringstream s;
    s.precision(10);
    s << value;
    if (kind == core::ValueKind::Length) return s.str() + " mm";
    if (kind == core::ValueKind::Angle) return s.str() + " deg";
    return s.str();
}

double niceStep(double span) {
    if (!(span > 0)) return 1;
    return std::pow(10.0, std::ceil(std::log10(span / 1000.0)));
}

}  // namespace

// ===== MainWindow hooks =====

void MainWindow::initAnalysisTools() {
    analysis_ = new AnalysisTools(this);
    analysis_->init();
}

void MainWindow::analysisRefreshed() {
    if (analysis_) analysis_->refreshed();
}

void MainWindow::analysisViewportMenu(QWidget* menu) {
    if (auto* m = qobject_cast<QMenu*>(menu); m && analysis_) analysis_->viewportMenu(*m);
}

std::set<std::string> MainWindow::customizableNames() const {
    return analysis_ ? analysis_->customizable() : std::set<std::string>{};
}

void MainWindow::storeCustomizable(const std::set<std::string>& names) {
    if (analysis_) analysis_->storeCustomizable(names);
}

bool MainWindow::runCustomizer(const QString& design) {
    if (!openFile(design)) return false;
    CustomizeDialog* dlg = analysis_->openCustomize(true);
    return dlg != nullptr;
}

// ===== AnalysisTools =====

AnalysisTools::AnalysisTools(MainWindow* window) : QObject(window), w_(window) {}

AnalysisTools::~AnalysisTools() = default;

const print::ProfileLibrary& AnalysisTools::profiles() const {
    return w_->print_ ? w_->print_->profiles() : profiles_;
}

void AnalysisTools::init() {
    try {
        const QString user = PrintWorkspace::userProfileDir();  // the same folder as the Print tab
        profiles_ = print::ProfileLibrary::load({}, user.toStdWString());
    } catch (const std::exception&) {
        profiles_ = print::ProfileLibrary::builtinPresets();
    }

    // ----- Actions -----
    auto make = [this](const QString& key, const QString& text, const char* english, const QString& tip) {
        auto* a = new QAction(text, w_);
        a->setToolTip(tip);
        a->setStatusTip(tip);
        a->setProperty("englishText", QString::fromLatin1(english));
        w_->actions_[key] = a;
        actions_[key] = a;
        return a;
    };
    QAction* check = make("analysis:check", tr("Check for Printing"), "Check for Printing",
                          tr("Find what would print badly: thin walls, overhangs, flat holes, and more"));
    check->setIconText(tr("Check"));
    check->setCheckable(true);
    connect(check, &QAction::triggered, this, [this](bool on) {
        if (on) showCheck(true);
        else checkDock_->hide();
    });
    QAction* heat = make("analysis:heatmap", tr("Heat Map"), "Heat Map",
                         tr("Colour the model where the print check finds problems"));
    heat->setCheckable(true);
    connect(heat, &QAction::triggered, this, [this](bool on) { setHeatMap(on, heatCheck_); });
    QAction* textures = make("texture:panel", tr("Textures"), "Textures",
                             tr("Press patterns into faces of the printed part and colour faces"));
    textures->setCheckable(true);
    connect(textures, &QAction::triggered, this, [this](bool on) {
        if (on) showTextures();
        else texDock_->hide();
    });
    QAction* colour = make("texture:color", tr("Colour..."), "Colour...",
                           tr("Colour the picked faces or bodies (exported to 3MF)"));
    colour->setIconText(tr("Colour"));
    connect(colour, &QAction::triggered, this, [this] {
        const auto faces = pickedFaces();
        const auto bodies = pickedBodies();
        if (faces.empty() && bodies.empty()) {
            w_->statusBar()->showMessage(tr("Pick faces or bodies first, then choose their colour"), 6000);
            return;
        }
        const QColor c = QColorDialog::getColor(QColor("#e07a1f"), w_, tr("Colour"));
        if (c.isValid()) applyColor(faces, bodies, c);
    });
    QAction* customize = make("analysis:customize", tr("Customize..."), "Customize...",
                              tr("Sliders for the parameters marked as customizable; the model follows live"));
    customize->setIconText(tr("Customize"));
    connect(customize, &QAction::triggered, this, [this] { openCustomize(false); });
    refreshIcons();
    connect(theme::Notifier::instance(), &theme::Notifier::changed, this, &AnalysisTools::refreshIcons);

    w_->addToolbarGroup("Print", tr("Check"), {check, heat});
    w_->addToolbarGroup("Model", tr("Appearance"), {textures, colour});
    w_->addToolbarGroup("Model", tr("Customize"), {customize});

    // ----- Print check dock -----
    panel_ = new AnalysisPanel;
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(panel_);
    checkDock_ = new QDockWidget(tr("Print Check"), w_);
    checkDock_->setObjectName("printCheck");
    checkDock_->setWidget(scroll);
    checkDock_->setMinimumWidth(320);
    w_->addDockWidget(Qt::RightDockWidgetArea, checkDock_);
    w_->tabifyDockWidget(w_->panelDock_, checkDock_);
    checkDock_->hide();
    connect(checkDock_, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        actions_["analysis:check"]->setChecked(checkDock_->isVisible());
        if (visible && reportStale_) scheduleCheck(50);
        if (!visible) clearFocus();
    });
    checker_ = new BackgroundTask(this);
    debounce_ = new QTimer(this);
    debounce_->setSingleShot(true);
    connect(debounce_, &QTimer::timeout, this, &AnalysisTools::runCheckNow);
    busyTick_ = new QTimer(this);
    busyTick_->setInterval(100);
    connect(busyTick_, &QTimer::timeout, this, [this] { panel_->setBusy(true, checker_->elapsedMs()); });
    checker_->onStateChanged = [this] {
        const bool busy = checker_->busy();
        panel_->setBusy(busy, checker_->elapsedMs());
        if (busy) busyTick_->start();
        else busyTick_->stop();
    };
    {
        std::vector<AnalysisPanel::CheckInfo> checks;
        const auto registry = analysis::CheckRegistry::withBuiltins();
        for (const auto* c : registry.all()) checks.push_back({c->id(), true});
        panel_->setChecks(checks);
    }
    connect(panel_, &AnalysisPanel::runRequested, this, &AnalysisTools::runCheckNow);
    connect(panel_, &AnalysisPanel::closeRequested, checkDock_, &QDockWidget::hide);
    connect(panel_, &AnalysisPanel::checkToggled, this, [this](const std::string& id, bool on) {
        Json extra = analysisExtra();
        Json& checks = extra["checks"];
        if (!checks.is_object()) checks = Json::object();
        if (on) {
            if (checks.contains(id)) checks[id].erase("enabled");
            if (checks.contains(id) && checks[id].empty()) checks.erase(id);
        } else {
            checks[id]["enabled"] = false;
        }
        writeAnalysisExtra(extra, on ? tr("Check %1").arg(AnalysisPanel::checkName(id))
                                     : tr("Skip %1").arg(AnalysisPanel::checkName(id)));
    });
    connect(panel_, &AnalysisPanel::thresholdsEdited, this,
            [this](std::optional<double> nozzle, std::optional<double> overhang, std::optional<double> minWall) {
                Json extra = analysisExtra();
                Json s = Json::object();
                if (nozzle) s["nozzle"] = *nozzle;
                if (overhang) s["overhangAngle"] = *overhang;
                if (minWall) s["minWall"] = *minWall;
                if (s.empty()) extra.erase("settings");
                else extra["settings"] = s;
                writeAnalysisExtra(extra, tr("Print check thresholds"));
            });
    connect(panel_, &AnalysisPanel::issueHovered, this, [this](int i) { highlightIssue(i, false); });
    connect(panel_, &AnalysisPanel::issueActivated, this, [this](int i) { highlightIssue(i, true); });
    connect(panel_, &AnalysisPanel::fixRequested, this, &AnalysisTools::applyFix);
    panel_->setAdjustable([this](const analysis::Fix& fix) { return fixCommand(fix) != nullptr; });
    connect(panel_, &AnalysisPanel::heatMapChanged, this, &AnalysisTools::setHeatMap);
    // A command or a sketch needs the command panel in front.
    connect(w_->dockStack_, &QStackedWidget::currentChanged, this, [this](int) {
        if (w_->commandActive() || w_->sketchActive()) w_->panelDock_->raise();
        updateDepthHandle();
    });

    // ----- Textures dock -----
    texPanel_ = new TexturePanel;
    auto* texScroll = new QScrollArea;
    texScroll->setWidgetResizable(true);
    texScroll->setFrameShape(QFrame::NoFrame);
    texScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    texScroll->setWidget(texPanel_);
    texDock_ = new QDockWidget(tr("Textures"), w_);
    texDock_->setObjectName("textures");
    texDock_->setWidget(texScroll);
    texDock_->setMinimumWidth(320);
    w_->addDockWidget(Qt::RightDockWidgetArea, texDock_);
    w_->tabifyDockWidget(w_->panelDock_, texDock_);
    texDock_->hide();
    connect(texDock_, &QDockWidget::visibilityChanged, this, [this] {
        actions_["texture:panel"]->setChecked(texDock_->isVisible());
        updateDepthHandle();
    });
    texturer_ = new BackgroundTask(this);
    texturer_->onStateChanged = [this] {
        if (texturer_->busy()) texPanel_->setPreviewStatus(tr("Building the textured preview…"), true);
    };
    editTimer_ = new QTimer(this);
    editTimer_->setSingleShot(true);
    editTimer_->setInterval(400);
    connect(editTimer_, &QTimer::timeout, this, [this] {
        std::vector<FaceRef> faces;
        const auto tex = mesh::readTextures(w_->doc_);
        for (const auto& f : pickedFaces())
            if (tex.count(f.first + "|" + f.second)) faces.push_back(f);
        if (!faces.empty()) applyTexture(faces, editedParams_);
    });
    connect(texPanel_, &TexturePanel::applyRequested, this, [this](const std::string& text) {
        const Json params = Json::parse(text);
        const auto faces = pickedFaces();
        if (faces.empty()) {
            w_->statusBar()->showMessage(tr("Pick faces first, or drag the pattern onto a face"), 6000);
            return;
        }
        applyTexture(faces, params);
    });
    connect(texPanel_, &TexturePanel::paramsEdited, this,
            [this](const std::string& text) { textureParamsEdited(Json::parse(text)); });
    connect(texPanel_, &TexturePanel::clearRequested, this, [this] { clearTexture(pickedFaces()); });
    connect(texPanel_, &TexturePanel::colorRequested, this,
            [this](const QColor& c) { applyColor(pickedFaces(), pickedBodies(), c); });
    connect(texPanel_, &TexturePanel::clearColorRequested, this,
            [this] { applyColor(pickedFaces(), pickedBodies(), QColor()); });
    connect(texPanel_, &TexturePanel::showTexturesToggled, this, [this](bool on) {
        showTextures_ = on;
        updateTexturePreview();
    });
    connect(texPanel_, &TexturePanel::faceActivated, this, [this](const std::string& bodyId, const std::string& face) {
        const kernel::Body* b = w_->model_.body(bodyId);
        if (!b) return;
        w_->viewport_->setSelectionFilter(SelectionFilter::Auto);
        w_->viewport_->setSelection({PickedItem{bodyId, face, kernel::findByName(*b, face), PickKind::Face}});
    });
    connect(texPanel_, &TexturePanel::closeRequested, texDock_, &QDockWidget::hide);

    connect(w_->viewport_, &Viewport::selectionChanged, this, &AnalysisTools::selectionChanged);
    connect(w_->viewport_, &Viewport::handleDragged, this, [this](const QString& key, double value) {
        if (key == "texture-depth") texPanel_->setDepth(value);
    });
    connect(w_->viewport_, &Viewport::handleReleased, this, [this](const QString& key) {
        if (key != "texture-depth") return;
        editedParams_ = texPanel_->params();
        editTimer_->stop();
        std::vector<FaceRef> faces;
        const auto tex = mesh::readTextures(w_->doc_);
        for (const auto& f : pickedFaces())
            if (tex.count(f.first + "|" + f.second)) faces.push_back(f);
        if (!faces.empty()) applyTexture(faces, editedParams_);
    });
    w_->viewport_->installEventFilter(this);
}

void AnalysisTools::refreshIcons() {
    actions_["analysis:check"]->setIcon(checkIcon());
    actions_["analysis:heatmap"]->setIcon(heatIcon());
    actions_["texture:panel"]->setIcon(textureIcon());
    actions_["texture:color"]->setIcon(colorIcon());
    actions_["analysis:customize"]->setIcon(customizeIcon());
}

QString AnalysisTools::bodyName(const std::string& id) const { return w_->objectName(id); }

// ----- After every change of the design -----

void AnalysisTools::refreshed() {
    // Relative image paths are looked up next to the design.
    const std::string dir = w_->filePath_.isEmpty() ? std::string() : QFileInfo(w_->filePath_).absolutePath().toStdString();
    if (dir != imageDir_) {
        imageDir_ = dir;
        mesh::setImageDirectory(dir);
    }
    // The state the print check depends on.
    std::ostringstream key;
    key << w_->doc_.revision() << '|';
    for (const auto& id : w_->hidden_) key << id << ',';
    if (key.str() != stateKey_) {
        stateKey_ = key.str();
        if (checkedKey_ != stateKey_) {
            reportStale_ = true;
            clearFocus();
            if (checkWanted()) {
                panel_->setStale();
                scheduleCheck(600);
            }
        }
    }
    updateCheckPanel();
    updateLooks();
    updateTexturePreview();
    updateTextureList();
    selectionChanged();
}

// ----- Print check -----

Json AnalysisTools::analysisExtra() const {
    Json e = w_->doc_.extra("analysis");
    return e.is_object() ? e : Json::object();
}

void AnalysisTools::writeAnalysisExtra(const Json& extra, const QString& label) {
    const Json value = extra.empty() ? Json() : extra;
    if (w_->doc_.extra("analysis") == value) return;
    w_->runCommand(label, [&] { w_->doc_.setExtra("analysis", value); });
}

AnalysisTools::Effective AnalysisTools::effectiveSettings() const {
    Effective e;
    const print::PrintLayout layout = print::layoutFromJson(w_->doc_.extra(print::kLayoutExtraKey));
    const print::PrinterProfile printer = profiles().printerOrDefault(layout.printerId);
    const print::ProcessProfile process = profiles().processOrDefault(layout.processId);
    analysis::PrintSettings& s = e.settings;
    s.bedX = printer.bedX;
    s.bedY = printer.bedY;
    s.bedZ = printer.bedZ;
    s.roundBed = printer.bedShape == print::BedShape::Circular;
    s.layer = process.layerHeight;
    e.printer = qs(printer.name.empty() ? printer.id : printer.name);
    e.profileNozzle = printer.nozzleDiameter;
    e.profileOverhang = layout.overhangAngle;
    const Json over = analysisExtra().value("settings", Json::object());
    auto value = [&](const char* k) -> std::optional<double> {
        if (over.is_object() && over.contains(k) && over[k].is_number()) return over[k].get<double>();
        return std::nullopt;
    };
    const auto nozzle = value("nozzle");
    const auto overhang = value("overhangAngle");
    const auto minWall = value("minWall");
    e.nozzleSet = nozzle.has_value();
    e.overhangSet = overhang.has_value();
    e.minWallSet = minWall.has_value();
    s.nozzle = nozzle.value_or(e.profileNozzle);
    s.overhangAngle = overhang.value_or(e.profileOverhang);
    e.profileMinWall = 2 * s.nozzle;
    s.minWall = minWall.value_or(e.profileMinWall);
    s.minDetail = s.nozzle;
    return e;
}

bool AnalysisTools::checkWanted() const { return (checkDock_ && checkDock_->isVisible()) || heatOn_; }

void AnalysisTools::scheduleCheck(int delayMs) { debounce_->start(delayMs); }

void AnalysisTools::showCheck(bool run) {
    checkDock_->show();
    checkDock_->raise();
    if (run && (reportStale_ || !haveReport_)) scheduleCheck(0);
}

void AnalysisTools::runCheckNow() {
    debounce_->stop();
    const Effective eff = effectiveSettings();
    analysis::AnalysisRequest request;
    try {
        request = analysis::requestFromModel(w_->model_, eff.settings);
        auto& bodies = request.bodies;
        bodies.erase(std::remove_if(bodies.begin(), bodies.end(),
                                    [&](const analysis::BodyInput& b) {
                                        return w_->hidden_.count(b.body.id) > 0 || b.body.shape.IsNull();
                                    }),
                     bodies.end());
        const Json checks = analysisExtra().value("checks", Json::object());
        if (checks.is_object() && !checks.empty()) analysis::applyOptions(request, {{"checks", checks}});
    } catch (const std::exception& e) {
        checkError_ = tr("The check could not start: %1").arg(qs(e.what()));
        panel_->setError(checkError_);
        return;
    }
    // The orientation chosen in the print layout, when there is one: the
    // plan is computed on copies of the bodies, in the worker.
    const Json layoutJson = w_->doc_.extra(print::kLayoutExtraKey);
    std::vector<kernel::Body> copies;
    if (!layoutJson.is_null())
        for (const auto& b : w_->model_.bodies())
            if (!b.shape.IsNull()) copies.push_back(kernel::detachedCopy(b));
    const Json render = w_->doc_.extra("render");
    const std::string key = stateKey_;
    const print::ProfileLibrary library = profiles();  // a copy for the worker
    panel_->setThresholds({eff.printer, eff.settings.nozzle, eff.settings.overhangAngle, eff.settings.minWall,
                           eff.profileNozzle, eff.profileOverhang, eff.profileMinWall, eff.nozzleSet, eff.overhangSet,
                           eff.minWallSet});
    checker_->submit([this, request = std::move(request), copies = std::move(copies), layoutJson, render, key,
                      library]() mutable -> std::function<void()> {
        try {
            if (!copies.empty()) {
                const print::PrintPlan plan =
                    print::buildPlan(copies, print::layoutFromJson(layoutJson), library, {}, render);
                for (auto& b : request.bodies)
                    if (const print::PlannedBody* pb = plan.find(b.body.id); pb && pb->solid && !pb->excluded)
                        b.placement = pb->transform;
            }
            auto report = std::make_shared<analysis::Report>(analysis::analyze(request));
            return [this, report, key] {
                checkedKey_ = key;
                reportArrived(std::move(*report));
            };
        } catch (const std::exception& e) {
            const QString msg = qs(e.what());
            return [this, msg] {
                checkError_ = tr("The check failed: %1").arg(msg);
                panel_->setError(checkError_);
            };
        }
    });
}

void AnalysisTools::reportArrived(analysis::Report report) {
    report_ = std::move(report);
    haveReport_ = true;
    reportStale_ = checkedKey_ != stateKey_;
    checkError_.clear();
    panel_->setReport(report_, [this](const std::string& id) { return bodyName(id); });
    // Checks that paint something can be shown as a heat map.
    std::vector<std::string> heat;
    for (const auto& id : report_.checks) {
        bool any = false;
        for (const auto& b : report_.bodies)
            if (auto it = b.heat.find(id); it != b.heat.end())
                any = any || std::any_of(it->second.begin(), it->second.end(), [](float v) { return v > 0.01f; });
        if (any) heat.push_back(id);
    }
    panel_->setHeatChecks(heat);
    if (std::find(heat.begin(), heat.end(), heatCheck_) == heat.end()) {
        // The check with the worst issue first.
        heatCheck_.clear();
        analysis::Severity worst = analysis::Severity::Info;
        for (const auto& issue : report_.issues)
            if (std::find(heat.begin(), heat.end(), issue.checkId) != heat.end() &&
                (heatCheck_.empty() || issue.severity > worst)) {
                heatCheck_ = issue.checkId;
                worst = issue.severity;
            }
        if (heatCheck_.empty() && !heat.empty()) heatCheck_ = heat.front();
    }
    panel_->setHeatMap(heatOn_, heatCheck_);
    rebuildHeat();
    if (reportStale_ && checkWanted()) scheduleCheck(100);
}

void AnalysisTools::updateCheckPanel() {
    const Effective eff = effectiveSettings();
    panel_->setThresholds({eff.printer, eff.settings.nozzle, eff.settings.overhangAngle, eff.settings.minWall,
                           eff.profileNozzle, eff.profileOverhang, eff.profileMinWall, eff.nozzleSet, eff.overhangSet,
                           eff.minWallSet});
    std::vector<AnalysisPanel::CheckInfo> checks;
    const Json opts = analysisExtra().value("checks", Json::object());
    const auto registry = analysis::CheckRegistry::withBuiltins();
    for (const auto* c : registry.all()) {
        bool on = true;
        if (opts.is_object() && opts.contains(c->id()) && opts[c->id()].is_object())
            on = opts[c->id()].value("enabled", true);
        checks.push_back({c->id(), on});
    }
    panel_->setChecks(checks);
}

void AnalysisTools::setHeatMap(bool on, const std::string& checkId) {
    heatOn_ = on;
    if (!checkId.empty()) heatCheck_ = checkId;
    actions_["analysis:heatmap"]->setChecked(on);
    panel_->setHeatMap(on, heatCheck_);
    if (on && (reportStale_ || !haveReport_)) scheduleCheck(0);
    rebuildHeat();
}

void AnalysisTools::rebuildHeat() {
    Viewport* view = w_->viewport_;
    if (!heatOn_ || !haveReport_ || reportStale_ || heatCheck_.empty()) {
        view->setBodyDecorations("heat", {});
    } else {
        std::map<std::string, std::vector<occ::handle<AIS_InteractiveObject>>> byBody;
        for (const auto& b : report_.bodies) {
            auto it = b.heat.find(heatCheck_);
            if (it == b.heat.end()) continue;
            const auto& m = b.mesh;
            OverlayMesh om;
            for (std::size_t t = 0; t < m.triangleCount() && t < it->second.size(); ++t) {
                const float h = it->second[t];
                if (h <= 0.01f) continue;
                const analysis::Vec3 n = m.normal(t);
                // Bright, true colours with a little fixed shading, so the shape still reads.
                const double lit = 0.72 + 0.28 * std::max(0.0, n.x * 0.32 - n.y * 0.48 + n.z * 0.82);
                QColor c = heatColor(h);
                c.setRgbF(c.redF() * lit, c.greenF() * lit, c.blueF() * lit);
                for (int k = 0; k < 3; ++k) {
                    const analysis::Vec3 p = m.corner(t, k);
                    om.indices.push_back(static_cast<std::uint32_t>(om.positions.size() / 3));
                    om.positions.insert(om.positions.end(), {float(p.x), float(p.y), float(p.z)});
                    om.normals.insert(om.normals.end(), {float(n.x), float(n.y), float(n.z)});
                    om.colors.insert(om.colors.end(), {std::uint8_t(c.red()), std::uint8_t(c.green()), std::uint8_t(c.blue())});
                }
            }
            if (om.empty()) continue;
            byBody[b.bodyId].push_back(new MeshOverlay(std::move(om), kPlainBody, 0.0, true, false));
        }
        view->setBodyDecorations("heat", std::move(byBody));
    }
    // The legend: what the colours mean for this check.
    const auto& s = report_.settings;
    const std::string& c = heatCheck_;
    if (c == "thin_walls") panel_->setLegend(tr("thinnest"), tr("%1 mm and thicker").arg(num(s.minWall)));
    else if (c == "small_details") panel_->setLegend(tr("smallest"), tr("%1 mm and larger").arg(num(s.minDetail)));
    else if (c == "overhangs") panel_->setLegend(tr("flat ceiling"), tr("up to %1° prints").arg(num(s.overhangAngle, 0)));
    else if (c == "stability") panel_->setLegend(tr("on the bed"), {});
    else panel_->setLegend({}, {});
}

void AnalysisTools::clearFocus() {
    if (w_->viewport_->overlaySize("analysis-focus")) w_->viewport_->setOverlay("analysis-focus", {});
}

void AnalysisTools::highlightIssue(int index, bool go) {
    if (index < 0 || index >= static_cast<int>(report_.issues.size()) || reportStale_) {
        clearFocus();
        return;
    }
    const analysis::Issue& issue = report_.issues[static_cast<std::size_t>(index)];
    Viewport* view = w_->viewport_;
    std::vector<occ::handle<AIS_InteractiveObject>> objs;
    std::vector<PickedItem> picks;
    const QColor accent = theme::color(theme::Role::Accent);
    if (const kernel::Body* b = w_->model_.body(issue.bodyId)) {
        for (const auto& name : issue.faceNames) {
            const TopoDS_Shape face = kernel::findByName(*b, name);
            if (face.IsNull()) continue;
            occ::handle<AIS_Shape> ais = new AIS_Shape(face);
            ais->SetDisplayMode(AIS_Shaded);
            ais->SetColor(occColor(QColor(255, 140, 40)));
            ais->SetTransparency(0.25);
            ais->SetPolygonOffsets(Aspect_POM_Fill, -1.0f, -6.0f);
            objs.push_back(ais);
            picks.push_back(PickedItem{issue.bodyId, name, face, PickKind::Face});
        }
    }
    // A marker at the place itself.
    const gp_Pnt at(issue.location.x, issue.location.y, issue.location.z);
    const double r = std::max(0.3, view->pixelSize() * 6);
    occ::handle<AIS_Shape> marker = new AIS_Shape(BRepPrimAPI_MakeSphere(at, r).Shape());
    marker->SetDisplayMode(AIS_Shaded);
    marker->SetColor(occColor(accent));
    marker->SetZLayer(Graphic3d_ZLayerId_Topmost);
    objs.push_back(marker);
    view->setOverlay("analysis-focus", objs);
    if (go) {
        // Pick the faces, so the next command works on them, and look there.
        if (!picks.empty() && !w_->commandActive() && !w_->sketchActive()) {
            view->setSelectionFilter(SelectionFilter::Auto);
            view->setSelection(picks);
        }
        view->centerOn(at, w_->interactive_);
    }
}

std::optional<std::string> AnalysisTools::restFaceFor(const std::string& bodyId, const analysis::Vec3& up) const {
    const analysis::BodyReport* b = report_.body(bodyId);
    if (!b) return std::nullopt;
    const double len = std::sqrt(up.x * up.x + up.y * up.y + up.z * up.z);
    if (len <= 0) return std::nullopt;
    std::map<std::uint32_t, double> area;
    for (std::size_t t = 0; t < b->mesh.triangleCount(); ++t) {
        const auto n = b->mesh.normal(t);
        if ((n.x * up.x + n.y * up.y + n.z * up.z) / len < -0.995) area[b->mesh.triangleFace[t]] += b->mesh.triangleAreas[t];
    }
    if (area.empty()) return std::nullopt;
    const auto best = std::max_element(area.begin(), area.end(), [](auto& a, auto& c) { return a.second < c.second; });
    return b->mesh.faceNames[best->first];
}

const features::CommandDescriptor* AnalysisTools::fixCommand(const analysis::Fix& fix) const {
    if (fix.kind != analysis::FixKind::Feature) return nullptr;
    if (!fix.commandId.empty())
        if (const features::CommandDescriptor* d = w_->commands_.find(fix.commandId); d && !d->featureType.empty())
            return d;
    return w_->descriptorForType(fix.featureType);
}

void AnalysisTools::applyFix(int index, int alternative) {
    if (index < 0 || index >= static_cast<int>(report_.issues.size())) return;
    const analysis::Issue issue = report_.issues[static_cast<std::size_t>(index)];
    if (alternative == -2) {
        // The fix in the command panel, filled in: the user adjusts it and presses OK.
        const features::CommandDescriptor* found = issue.fix ? fixCommand(*issue.fix) : nullptr;
        if (!found || w_->commandActive() || w_->sketchActive()) return;
        const features::CommandDescriptor d = *found;
        Json p = Json::object();
        for (const auto& in : d.inputs)
            if (!in.defaultValue.is_null()) p[in.key] = in.defaultValue;
        if (d.fixedParams.is_object())
            for (auto it = d.fixedParams.begin(); it != d.fixedParams.end(); ++it) p[it.key()] = it.value();
        for (auto it = issue.fix->params.begin(); it != issue.fix->params.end(); ++it) p[it.key()] = it.value();
        clearFocus();
        w_->startGeneratedCommand(d, p, std::string());
        return;
    }
    std::optional<analysis::Fix> chosen = issue.fix;
    if (alternative >= 0 && alternative < static_cast<int>(issue.alternatives.size()))
        chosen = issue.alternatives[static_cast<std::size_t>(alternative)];
    if (!chosen) return;
    const analysis::Fix fix = *chosen;
    const QString label = tr("Fix: %1").arg(AnalysisPanel::fixText(fix));
    clearFocus();
    using analysis::FixKind;
    switch (fix.kind) {
        case FixKind::Feature:
            // A history step: undoable, and it stays editable like any feature.
            w_->runCommand(label, [&] { w_->doc_.addFeature(fix.featureType, fix.params); });
            break;
        case FixKind::EditFeature: {
            const std::string fid = fix.params.value("feature", std::string());
            const std::string type = fix.params.value("type", std::string());
            if (!w_->doc_.feature(fid) || type.empty()) return;
            w_->runCommand(label, [&] {
                // The type changes in place, so the feature keeps its id and place.
                Json j = w_->doc_.toJson();
                for (auto& f : j["features"]) {
                    if (f.value("id", std::string()) != fid) continue;
                    f["type"] = type;
                    if (fix.params.contains("renameParams") && f.contains("params"))
                        for (auto it = fix.params["renameParams"].begin(); it != fix.params["renameParams"].end(); ++it)
                            if (f["params"].contains(it.key())) {
                                f["params"][it.value().get<std::string>()] = f["params"][it.key()];
                                f["params"].erase(it.key());
                            }
                }
                w_->doc_.restore(core::Document::fromJson(j));
            });
            break;
        }
        case FixKind::Layout: {
            const std::string bodyId = fix.params.value("body", issue.bodyId);
            w_->runCommand(label, [&] {
                print::PrintLayout layout = print::readLayout(w_->doc_);
                print::syncLayout(layout, w_->model_.bodies());
                print::BodyPlacement* p = layout.find(bodyId);
                if (!p) throw std::runtime_error("The part is not in the print layout");
                if (fix.params.contains("up") && fix.params["up"].is_array() && fix.params["up"].size() == 3) {
                    const analysis::Vec3 up{fix.params["up"][0].get<double>(), fix.params["up"][1].get<double>(),
                                            fix.params["up"][2].get<double>()};
                    if (const auto face = restFaceFor(bodyId, up)) {
                        p->rest = print::RestMode::Face;
                        p->restFace = print::makeFaceRef(bodyId, *face);
                    } else {
                        p->rest = print::RestMode::AutoOverhang;
                    }
                    p->rotationZ = 0;
                }
                if (fix.params.contains("rotateZ") && fix.params["rotateZ"].is_number())
                    p->rotationZ = fix.params["rotateZ"].get<double>();
                p->placed = false;  // a free spot for the new footprint
                print::writeLayout(w_->doc_, layout);
            });
            break;
        }
        case FixKind::Slicer:
        case FixKind::Advice: {
            const QString text = AnalysisPanel::fixText(fix);
            w_->statusBar()->showMessage(text, 10000);
            if (w_->interactive_)
                QMessageBox::information(w_, tr("Print Check"),
                                         fix.kind == FixKind::Slicer
                                             ? text + "\n\n" + tr("This is set in the slicer, not in the design.")
                                             : text);
            break;
        }
    }
}

// ----- Textures and colours -----

std::vector<AnalysisTools::FaceRef> AnalysisTools::pickedFaces() const {
    std::vector<FaceRef> out;
    for (const auto& p : w_->viewport_->selection())
        if (!p.name.empty() && !p.shape.IsNull() && p.shape.ShapeType() == TopAbs_FACE && w_->model_.body(p.bodyId))
            out.emplace_back(p.bodyId, p.name);
    return out;
}

std::vector<std::string> AnalysisTools::pickedBodies() const {
    std::vector<std::string> out;
    for (const auto& p : w_->viewport_->selection())
        if (p.name.empty() && w_->model_.body(p.bodyId)) out.push_back(p.bodyId);
    return out;
}

void AnalysisTools::showTextures() {
    texDock_->show();
    texDock_->raise();
    selectionChanged();
}

void AnalysisTools::applyTexture(const std::vector<FaceRef>& faces, const Json& params) {
    if (faces.empty()) return;
    Json p = params;
    Json refs = Json::array();
    for (const auto& [b, f] : faces) refs.push_back(b + "|" + f);
    p["faces"] = refs;
    const QString name = TexturePanel::patternName(params.value("pattern", std::string("knurl")));
    w_->runCommand(tr("Texture %1").arg(name), [&] { mesh::applyMeshAction(w_->doc_, {{"action", "texture"}}, p); });
}

void AnalysisTools::clearTexture(const std::vector<FaceRef>& faces) {
    if (faces.empty()) return;
    Json refs = Json::array();
    for (const auto& [b, f] : faces) refs.push_back(b + "|" + f);
    w_->runCommand(tr("Remove texture"),
                   [&] { mesh::applyMeshAction(w_->doc_, {{"action", "texture-clear"}}, {{"faces", refs}}); });
}

void AnalysisTools::applyColor(const std::vector<FaceRef>& faces, const std::vector<std::string>& bodies,
                               const QColor& color) {
    if (faces.empty() && bodies.empty()) {
        w_->statusBar()->showMessage(tr("Pick faces or bodies first, or drag the colour onto a face"), 6000);
        return;
    }
    Json p = {{"color", color.isValid() ? color.name().toStdString() : std::string()}};
    Json f = Json::array(), b = Json::array();
    for (const auto& [body, face] : faces) f.push_back(body + "|" + face);
    for (const auto& body : bodies) b.push_back(body);
    p["faces"] = f;
    p["bodies"] = b;
    w_->runCommand(color.isValid() ? tr("Colour") : tr("Clear colour"),
                   [&] { mesh::applyMeshAction(w_->doc_, {{"action", "color"}}, p); });
}

void AnalysisTools::textureParamsEdited(const Json& params) {
    editedParams_ = params;
    editTimer_->start();
}

void AnalysisTools::updateLooks() {
    const Json colors = w_->doc_.extra(mesh::kColorsExtra);
    std::map<std::string, Viewport::BodyLook> looks;
    if (colors.is_object())
        for (auto it = colors.begin(); it != colors.end(); ++it) {
            if (!it.value().is_string()) continue;
            const auto c = mesh::parseColor(it.value().get<std::string>());
            if (!c) continue;
            const auto [body, face] = splitRef(it.key());
            auto& look = looks[body];
            if (face.empty()) {
                look.hasColor = true;
                look.color = occColor(*c);
            } else {
                look.faceColors[face] = occColor(*c);
            }
        }
    std::map<std::string, std::vector<occ::handle<AIS_InteractiveObject>>> overlays;
    for (const auto& [id, t] : textured_) {
        if (t.overlay.IsNull()) continue;
        looks[id].hiddenFaces = t.faces;
        overlays[id].push_back(t.overlay);
    }
    w_->viewport_->setBodyDecorations("texture", std::move(overlays));
    w_->viewport_->setBodyLooks(std::move(looks));
}

void AnalysisTools::updateTexturePreview() {
    const Json textures = w_->doc_.extra(mesh::kTexturesExtra);
    const Json colors = w_->doc_.extra(mesh::kColorsExtra);
    if (!showTextures_ || !textures.is_object() || textures.empty()) {
        texturer_->cancel();
        if (!textured_.empty()) {
            textured_.clear();
            updateLooks();
        }
        texPanel_->setPreviewStatus(showTextures_ || !textures.is_object() || textures.empty()
                                        ? QString()
                                        : tr("Textures are hidden; the export still has them."),
                                    false);
        return;
    }
    struct Input {
        std::string id;
        kernel::Body body;
        Json textures, colors;
        std::string key;
        std::set<std::string> faces;
    };
    std::vector<Input> inputs;
    std::set<std::string> keep;
    for (const auto& b : w_->model_.bodies()) {
        if (b.shape.IsNull() || w_->hidden_.count(b.id)) continue;
        Json mine = Json::object();
        std::set<std::string> faces;
        for (auto it = textures.begin(); it != textures.end(); ++it) {
            const auto [body, face] = splitRef(it.key());
            if (body != b.id) continue;
            mine[it.key()] = it.value();
            faces.insert(face);
        }
        if (mine.empty()) continue;
        Json myColors = Json::object();
        if (colors.is_object())
            for (auto it = colors.begin(); it != colors.end(); ++it)
                if (splitRef(it.key()).first == b.id) myColors[it.key()] = it.value();
        const std::string key = mine.dump() + myColors.dump();
        keep.insert(b.id);
        auto cached = textured_.find(b.id);
        if (cached != textured_.end() && cached->second.shape.IsSame(b.shape) && cached->second.key == key) continue;
        if (cached != textured_.end()) textured_.erase(cached);  // smooth until the new preview is ready
        inputs.push_back({b.id, kernel::detachedCopy(b), mine, myColors, key, faces});
    }
    bool dropped = false;
    for (auto it = textured_.begin(); it != textured_.end();)
        if (!keep.count(it->first)) {
            it = textured_.erase(it);
            dropped = true;
        } else {
            ++it;
        }
    if (dropped || !inputs.empty()) updateLooks();
    if (inputs.empty()) {
        if (!texturer_->busy()) {
            std::size_t tris = 0;
            for (const auto& [id, t] : textured_) tris += t.triangles;
            texPanel_->setPreviewStatus(textureWarnings_.isEmpty()
                                            ? tr("Textured preview: %1 triangles.").arg(tris)
                                            : textureWarnings_,
                                        false);
        }
        return;
    }
    mesh::TextureOptions options;
    options.nozzle = effectiveSettings().settings.nozzle;
    texturer_->submit([this, inputs = std::move(inputs), options]() -> std::function<void()> {
        struct Output {
            std::string id, key;
            TopoDS_Shape shape;
            OverlayMesh mesh;
            std::set<std::string> faces;
            std::size_t triangles = 0;
            std::vector<std::string> warnings;
        };
        auto outputs = std::make_shared<std::vector<Output>>();
        for (const auto& in : inputs) {
            Output o;
            o.id = in.id;
            o.key = in.key;
            o.shape = in.body.shape;
            o.faces = in.faces;
            try {
                mesh::MeshOptions meshing;
                meshing.linearDeflection = 0.02;
                const mesh::TextureResult r = mesh::texturedMesh(in.body, in.textures, options, meshing);
                o.mesh = texturedPart(r.mesh, in.faces, in.colors, o.triangles);
                o.warnings = r.warnings;
            } catch (const std::exception& e) {
                o.warnings.push_back(e.what());
            }
            outputs->push_back(std::move(o));
        }
        return [this, outputs] {
            QStringList warnings;
            for (auto& o : *outputs) {
                for (const auto& w : o.warnings) warnings << qs(w);
                // The body may have changed meanwhile: the shape must still be the one shown.
                const kernel::Body* b = w_->model_.body(o.id);
                if (!b) continue;
                TexturedBody t;
                t.shape = b->shape;
                t.key = o.key;
                t.faces = o.faces;
                t.triangles = o.triangles;
                if (!o.mesh.empty()) t.overlay = new MeshOverlay(std::move(o.mesh), kPlainBody, 0.0, false);
                else t.faces.clear();
                textured_[o.id] = std::move(t);
            }
            textureWarnings_ = warnings.isEmpty() ? QString() : warnings.join("\n");
            updateLooks();
            // A newer state may need another run (shapes changed while this one ran).
            updateTexturePreview();
        };
    });
    texPanel_->setPreviewStatus(tr("Building the textured preview…"), true);
}

void AnalysisTools::updateTextureList() {
    std::vector<TexturePanel::Entry> entries;
    for (const auto& [ref, spec] : mesh::readTextures(w_->doc_)) {
        const auto [body, face] = splitRef(ref);
        // The face by its shape and size: the stable names are for the program.
        QString where = qs(face);
        if (const kernel::Body* b = w_->model_.body(body)) {
            const TopoDS_Shape shape = kernel::findByName(*b, face);
            if (!shape.IsNull()) {
                const auto m = kernel::measure(shape);
                const QString area = num(m.area, 0);
                where = m.kind == kernel::ShapeMeasure::Kind::Plane      ? tr("flat face %1 mm²").arg(area)
                        : m.kind == kernel::ShapeMeasure::Kind::Cylinder ? tr("round face %1 mm²").arg(area)
                                                                         : tr("face %1 mm²").arg(area);
            }
        }
        QString text = tr("%1 · %2: %3, %4 mm, depth %5 mm")
                           .arg(bodyName(body), where, TexturePanel::patternName(mesh::toString(spec.pattern)),
                                num(spec.scale), num(spec.depth));
        if (!w_->model_.body(body)) text += QStringLiteral(" ") + tr("(body gone)");
        entries.push_back({body, face, text});
    }
    texPanel_->setTexturedFaces(entries);
}

void AnalysisTools::selectionChanged() {
    if (!texPanel_) return;
    const auto faces = pickedFaces();
    const auto bodies = pickedBodies();
    const Json textures = w_->doc_.extra(mesh::kTexturesExtra);
    std::optional<Json> shown;
    for (const auto& [b, f] : faces) {
        const std::string ref = b + "|" + f;
        if (textures.is_object() && textures.contains(ref)) {
            shown = textures[ref];
            break;
        }
    }
    QString info;
    if (!faces.empty() && !bodies.empty())
        info = tr("Picked: %1 faces and %2 bodies.").arg(faces.size()).arg(bodies.size());
    else if (!faces.empty())
        info = shown ? tr("Picked: %1 faces, textured. Change the fields or drag the arrow to adjust.").arg(faces.size())
                     : tr("Picked: %1 faces. Click a pattern to texture them.").arg(faces.size());
    else if (!bodies.empty())
        info = tr("Picked: %1 bodies (colours apply to the whole body).").arg(bodies.size());
    texPanel_->setPickInfo(info, !faces.empty());
    texPanel_->showParams(shown);
    updateDepthHandle();
}

void AnalysisTools::updateDepthHandle() {
    Viewport* view = w_->viewport_;
    if (w_->commandActive() || w_->sketchActive()) {
        depthHandle_ = false;  // the command owns the handles now
        return;
    }
    std::optional<Viewport::DragHandle> handle;
    if (texDock_ && texDock_->isVisible()) {
        const auto textures = mesh::readTextures(w_->doc_);
        for (const auto& [b, f] : pickedFaces()) {
            auto t = textures.find(b + "|" + f);
            const kernel::Body* body = w_->model_.body(b);
            if (t == textures.end() || !body) continue;
            const TopoDS_Shape shape = kernel::findByName(*body, f);
            if (shape.IsNull()) continue;
            const TopoDS_Face face = TopoDS::Face(shape);
            GProp_GProps props;
            BRepGProp::SurfaceProperties(face, props);
            gp_Pnt centre = props.CentreOfMass();
            double u0, u1, v0, v1;
            BRepTools::UVBounds(face, u0, u1, v0, v1);
            BRepAdaptor_Surface surf(face);
            BRepLProp_SLProps lp(surf, (u0 + u1) / 2, (v0 + v1) / 2, 1, 1e-6);
            if (!lp.IsNormalDefined()) continue;
            gp_Dir n = lp.Normal();
            if (face.Orientation() == TopAbs_REVERSED) n.Reverse();
            // On a flat face the centre of mass lies on it; on a curved one use the mid point.
            if (surf.GetType() != GeomAbs_Plane) centre = lp.Value();
            Viewport::DragHandle h;
            h.key = "texture-depth";
            h.origin = centre;
            h.direction = n;
            h.value = t->second.depth;
            h.minValue = 0.05;
            h.maxValue = 5.0;
            h.scale = 4.0;  // 4 mm of travel per mm of depth: fine control
            handle = h;
            break;
        }
    }
    if (handle) {
        view->setHandles({*handle});
        depthHandle_ = true;
    } else if (depthHandle_) {
        view->clearHandles();
        depthHandle_ = false;
    }
}

bool AnalysisTools::eventFilter(QObject* watched, QEvent* event) {
    if (watched != w_->viewport_) return QObject::eventFilter(watched, event);
    auto ours = [](const QMimeData* m) {
        return m && (m->hasFormat(TexturePanel::kTextureMime) || m->hasFormat(TexturePanel::kColorMime));
    };
    switch (event->type()) {
        case QEvent::DragEnter: {
            auto* e = static_cast<QDragEnterEvent*>(event);
            if (!ours(e->mimeData())) break;
            e->acceptProposedAction();
            return true;
        }
        case QEvent::DragMove: {
            auto* e = static_cast<QDragMoveEvent*>(event);
            if (!ours(e->mimeData())) break;
            // Accept only over a face, and show which one gets it.
            PickedItem face;
            if (w_->viewport_->faceAt(e->position(), face)) {
                e->acceptProposedAction();
                occ::handle<AIS_Shape> ais = new AIS_Shape(face.shape);
                ais->SetDisplayMode(AIS_Shaded);
                ais->SetColor(occColor(theme::color(theme::Role::Accent)));
                ais->SetTransparency(0.45);
                ais->SetPolygonOffsets(Aspect_POM_Fill, -1.0f, -6.0f);
                w_->viewport_->setOverlay("texture-drop", {ais});
            } else {
                e->ignore();
                w_->viewport_->setOverlay("texture-drop", {});
            }
            return true;
        }
        case QEvent::DragLeave:
            w_->viewport_->setOverlay("texture-drop", {});
            break;
        case QEvent::Drop: {
            auto* e = static_cast<QDropEvent*>(event);
            if (!ours(e->mimeData())) break;
            w_->viewport_->setOverlay("texture-drop", {});
            const QString mime = e->mimeData()->hasFormat(TexturePanel::kTextureMime) ? TexturePanel::kTextureMime
                                                                                      : TexturePanel::kColorMime;
            e->acceptProposedAction();
            dropOn(e->position(), mime, e->mimeData()->data(mime));
            return true;
        }
        default: break;
    }
    return QObject::eventFilter(watched, event);
}

void AnalysisTools::dropOn(const QPointF& pos, const QString& mime, const QByteArray& payload) {
    PickedItem face;
    if (!w_->viewport_->faceAt(pos, face)) return;
    if (w_->commandActive() || w_->sketchActive()) return;
    const std::vector<FaceRef> target{{face.bodyId, face.name}};
    if (mime == TexturePanel::kTextureMime) {
        Json params;
        try {
            params = Json::parse(payload.toStdString());
        } catch (const std::exception&) {
            return;
        }
        applyTexture(target, params);
    } else {
        applyColor(target, {}, QColor(QString::fromUtf8(payload)));
    }
    // The face stays picked: its texture can be adjusted right away.
    if (const kernel::Body* b = w_->model_.body(face.bodyId)) {
        w_->viewport_->setSelectionFilter(SelectionFilter::Auto);
        w_->viewport_->setSelection({PickedItem{face.bodyId, face.name, kernel::findByName(*b, face.name), PickKind::Face}});
    }
}

void AnalysisTools::simulateDrop(const QPointF& pos, const char* mime, const QByteArray& payload) {
    QMimeData data;
    data.setData(mime, payload);
    QDragEnterEvent enter(pos, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(w_->viewport_, &enter);
    QDragMoveEvent move(pos, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(w_->viewport_, &move);
    QDropEvent drop(pos, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(w_->viewport_, &drop);
}

void AnalysisTools::viewportMenu(QMenu& menu) {
    const auto faces = pickedFaces();
    const auto bodies = pickedBodies();
    if (faces.empty() && bodies.empty()) return;
    menu.addAction(colorIcon(), faces.empty() ? tr("Body Colour...") : tr("Face Colour..."), this, [this, faces, bodies] {
        const QColor c = QColorDialog::getColor(QColor("#e07a1f"), w_, tr("Colour"));
        if (c.isValid()) applyColor(faces, bodies, c);
    });
    const Json colors = w_->doc_.extra(mesh::kColorsExtra);
    const Json textures = w_->doc_.extra(mesh::kTexturesExtra);
    bool colored = false, textured = false;
    for (const auto& [b, f] : faces) {
        colored = colored || (colors.is_object() && colors.contains(b + "|" + f));
        textured = textured || (textures.is_object() && textures.contains(b + "|" + f));
    }
    for (const auto& b : bodies) colored = colored || (colors.is_object() && colors.contains(b));
    if (colored)
        menu.addAction(tr("Clear Colour"), this, [this, faces, bodies] { applyColor(faces, bodies, QColor()); });
    if (!faces.empty()) menu.addAction(textureIcon(), tr("Texture..."), this, [this] { showTextures(); });
    if (textured) menu.addAction(tr("Remove Texture"), this, [this, faces] { clearTexture(faces); });
    menu.addSeparator();
}

// ----- Customize -----

std::set<std::string> AnalysisTools::customizable() const {
    std::set<std::string> out;
    const Json c = w_->doc_.extra("customize");
    if (c.is_object())
        for (auto it = c.begin(); it != c.end(); ++it)
            if (w_->doc_.parameters().find(it.key())) out.insert(it.key());
    return out;
}

void AnalysisTools::storeCustomizable(const std::set<std::string>& names) {
    const Json old = w_->doc_.extra("customize");
    Json next = Json::object();
    for (const auto& n : names) next[n] = old.is_object() && old.contains(n) ? old[n] : Json::object();
    w_->doc_.setExtra("customize", next.empty() ? Json() : next);
}

void AnalysisTools::fitCustomizeView() {
    if (!customize_ || !customize_->view()) return;
    // The bodies only (a plain fit also takes in the grid and axes).
    bool any = false;
    kernel::Vec3 lo{}, hi{};
    for (const auto& b : w_->model_.bodies()) {
        const auto [l, h] = kernel::boundingBox(b);
        if (!any) {
            lo = l;
            hi = h;
            any = true;
            continue;
        }
        lo = {std::min(lo.x, l.x), std::min(lo.y, l.y), std::min(lo.z, l.z)};
        hi = {std::max(hi.x, h.x), std::max(hi.y, h.y), std::max(hi.z, h.z)};
    }
    if (any) customize_->view()->fitBox(gp_Pnt(lo.x, lo.y, lo.z), gp_Pnt(hi.x, hi.y, hi.z));
    else customize_->view()->fitAll();
}

CustomizeDialog* AnalysisTools::openCustomize(bool simple) {
    if (!customizeFit_) {
        customizeFit_ = new QTimer(this);
        customizeFit_->setSingleShot(true);
        customizeFit_->setInterval(400);
        connect(customizeFit_, &QTimer::timeout, this, [this] { fitCustomizeView(); });
    }
    if (customize_) {
        customize_->raise();
        customize_->activateWindow();
        return customize_;
    }
    w_->endCommand();
    const core::ParameterTable original = w_->doc_.parameters();
    const auto values = original.evaluate();
    const Json marks = w_->doc_.extra("customize");
    static const QRegularExpression plain(QStringLiteral(R"(^\s*[-+]?(\d+\.?\d*|\.\d+)([eE][-+]?\d+)?\s*(mm|deg)?\s*$)"));
    std::vector<CustomizeDialog::Item> items;
    for (const auto& p : original.all()) {
        if (!marks.is_object() || !marks.contains(p.name)) continue;
        auto v = values.find(p.name);
        if (v == values.end() || !v->second.value) continue;
        CustomizeDialog::Item item;
        item.name = p.name;
        item.kind = p.kind == core::ValueKind::Length  ? CustomizeDialog::Kind::Length
                    : p.kind == core::ValueKind::Angle ? CustomizeDialog::Kind::Angle
                                                       : CustomizeDialog::Kind::Number;
        item.value = v->second.value->value;
        if (p.kind == core::ValueKind::Angle) item.value *= 180.0 / std::numbers::pi;
        item.formula = !plain.match(qs(p.expression)).hasMatch();
        // The designer's range, or one around the value.
        const double a = std::abs(item.value);
        if (item.kind == CustomizeDialog::Kind::Angle) {
            item.min = 0;
            item.max = std::min(360.0, std::max(90.0, 2 * a));
        } else if (a > 0) {
            item.min = item.value > 0 ? item.value / 4 : item.value * 3;
            item.max = item.value > 0 ? item.value * 3 : item.value / 4;
        } else {
            item.min = 0;
            item.max = 10;
        }
        item.step = niceStep(item.max - item.min);
        if (item.kind == CustomizeDialog::Kind::Number && std::abs(item.value - std::round(item.value)) < 1e-9) {
            item.step = 1;
            item.min = std::floor(item.min);
            item.max = std::ceil(item.max);
        }
        const Json& m = marks[p.name];
        if (m.is_object()) {
            if (m.contains("min") && m["min"].is_number()) item.min = m["min"].get<double>();
            if (m.contains("max") && m["max"].is_number()) item.max = m["max"].get<double>();
            if (m.contains("step") && m["step"].is_number() && m["step"].get<double>() > 0) item.step = m["step"].get<double>();
            if (m.contains("label") && m["label"].is_string()) item.label = qs(m["label"].get<std::string>());
        }
        items.push_back(item);
    }
    auto setValues = [this, original](const CustomizeDialog::Values& vals) {
        for (const auto& [name, value] : vals) {
            const core::Parameter* p = original.find(name);
            if (!p) continue;
            core::Parameter next = *p;
            next.expression = expressionFor(value, p->kind);
            const core::Parameter* cur = w_->doc_.parameters().find(name);
            if (cur && cur->expression == next.expression) continue;
            w_->doc_.setParameter(next);
        }
    };
    auto restore = [this, original] {
        for (const auto& p : original.all()) {
            const core::Parameter* cur = w_->doc_.parameters().find(p.name);
            if (cur && cur->expression != p.expression) w_->doc_.setParameter(p);
        }
    };
    CustomizeDialog::Host host;
    std::shared_ptr<CustomizeDialog*> self = std::make_shared<CustomizeDialog*>(nullptr);
    host.preview = [this, setValues, self, simple](const CustomizeDialog::Values& vals) {
        try {
            setValues(vals);
            QApplication::setOverrideCursor(Qt::WaitCursor);
            w_->model_.recompute();
            QApplication::restoreOverrideCursor();
            if (w_->isVisible()) w_->viewport_->setBodies(w_->model_.bodies(), w_->hidden_);
            if (*self && (*self)->view()) (*self)->view()->setBodies(w_->model_.bodies(), w_->hidden_);
            updateLooks();
            if (simple) {
                w_->setModified(true);  // the values are part of the design now
                if (customizeFit_) customizeFit_->start();  // a grown model stays in view
            }
        } catch (const std::exception& e) {
            QApplication::restoreOverrideCursor();
            w_->statusBar()->showMessage(qs(e.what()), 6000);
        }
    };
    host.commit = [this, setValues, restore, simple](const CustomizeDialog::Values& vals) {
        if (simple) return;  // the values are in the design already
        restore();
        w_->runCommand(tr("Customize"), [&] { setValues(vals); });
    };
    host.cancel = [this, restore, simple] {
        if (simple) return;
        restore();
        w_->model_.recompute();
        w_->refresh();
    };
    host.rangeChanged = [this](const CustomizeDialog::Item& item) {
        Json marks = w_->doc_.extra("customize");
        if (!marks.is_object()) marks = Json::object();
        Json m = {{"min", item.min}, {"max", item.max}, {"step", item.step}};
        if (!item.label.isEmpty()) m["label"] = item.label.toStdString();
        marks[item.name] = m;
        w_->doc_.setExtra("customize", marks);
        w_->setModified(true);
    };
    if (simple) {
        host.save = [this] { return w_->saveDocument(); };
        host.exportForPrinting = [this] {
            QString path = QFileDialog::getSaveFileName(w_, tr("Export for Printing"),
                                                        QFileInfo(w_->filePath_).completeBaseName() + ".3mf",
                                                        tr("3MF files (*.3mf)"));
            if (path.isEmpty()) return;
            try {
                const print::PrintPlan plan = print::planDocument(w_->model_, profiles());
                const auto r = print::exportThreeMf(plan, path.toStdWString());
                if (!r.ok()) throw std::runtime_error(r.error);
                QMessageBox::information(w_, tr("Export for Printing"), tr("Saved %1 parts to %2").arg(r.objectCount).arg(path));
            } catch (const std::exception& e) {
                QMessageBox::warning(w_, tr("Export for Printing"), qs(e.what()));
            }
        };
        host.openFull = [this] {
            w_->show();
            w_->refresh();
            if (customize_) customize_->close();
        };
    }
    auto* dlg = new CustomizeDialog(std::move(items), std::move(host), simple, simple ? nullptr : w_);
    *self = dlg;
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    customize_ = dlg;
    if (simple) {
        const QString name = w_->filePath_.isEmpty() ? tr("Design") : QFileInfo(w_->filePath_).completeBaseName();
        dlg->setWindowTitle(tr("%1 — Customize — Niveleer").arg(name));
        dlg->view()->setBodies(w_->model_.bodies(), w_->hidden_);
        connect(dlg, &QDialog::finished, this, [this] {
            if (!w_->isVisible()) {
                if (w_->modified_ && w_->interactive_ &&
                    QMessageBox::question(nullptr, tr("Customize"), tr("Save the changed values in the design?"),
                                          QMessageBox::Save | QMessageBox::Discard) == QMessageBox::Save)
                    w_->saveDocument();
                QCoreApplication::quit();
            }
        });
        dlg->show();
        // Fit once now and once the GL view has its final size (the first resize can come late).
        for (int ms : {0, 250}) QTimer::singleShot(ms, this, [this] { fitCustomizeView(); });
    } else {
        dlg->open();
    }
    return dlg;
}

// ----- Self-test helpers -----

bool AnalysisTools::waitIdle(int timeoutMs) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        if (!debounce_->isActive() && !checker_->busy() && !texturer_->busy() && !editTimer_->isActive()) {
            QCoreApplication::processEvents();
            if (!debounce_->isActive() && !checker_->busy() && !texturer_->busy()) return true;
        }
    }
    return false;
}

// ===== Self-test steps =====

void MainWindow::smokeAnalysis(SmokeKit& kit) {
    AnalysisTools& tools = *analysis_;
    QTextStream& out = *kit.out;
    auto issuesOf = [&](const std::string& check) {
        std::size_t n = 0;
        for (const auto& i : tools.report().issues) n += i.checkId == check ? 1 : 0;
        return n;
    };
    // A picture in the light and in the dark theme.
    auto shotBoth = [&](const char* name) {
        kit.shot(name);
        const bool wasDark = theme::isDark();
        theme::setMode(wasDark ? theme::Mode::Light : theme::Mode::Dark);
        kit.pump();
        kit.shot((std::string(name) + (theme::isDark() ? "-dark" : "-light")).c_str());
        theme::setMode(wasDark ? theme::Mode::Dark : theme::Mode::Light);
        kit.pump();
    };
    auto wait = [&](const char* what, int ms = 120000) {
        if (!tools.waitIdle(ms)) throw std::runtime_error(std::string("timed out waiting for ") + what);
        kit.pump();
    };

    kit.step("print check: thin wall and heat map", [&] {
        modified_ = false;
        newDocument();
        std::string box;
        runCommand("Box", [&] { box = doc_.addFeature("box", {{"width", "30"}, {"depth", "20"}, {"height", "15"}}); });
        std::string top;
        for (const auto& n : kernel::faceNames(model_.bodies().front()))
            if (n.find(":zmax") != std::string::npos) top = n;
        if (top.empty()) throw std::runtime_error("no top face");
        runCommand("Shell", [&] {
            doc_.addFeature("shell", {{"body", model_.bodies().front().id},
                                      {"faces", core::Json::array({top})},
                                      {"thickness", "0.6 mm"}});
        });
        if (model_.hasErrors()) throw std::runtime_error("the shell failed");
        actions_["analysis:check"]->trigger();
        if (!tools.checkDock()->isVisible()) throw std::runtime_error("the check panel did not open");
        wait("the print check");
        if (!tools.hasReport()) throw std::runtime_error("no report");
        out << "     issues: " << tools.report().issues.size() << ", thin walls: " << issuesOf("thin_walls") << "\n";
        if (issuesOf("thin_walls") == 0) throw std::runtime_error("the 0.6 mm wall was not reported");
        int index = -1;
        for (std::size_t i = 0; i < tools.report().issues.size(); ++i)
            if (tools.report().issues[i].checkId == "thin_walls") index = static_cast<int>(i);
        if (!tools.checkPanel()->issueItem(index)) throw std::runtime_error("the issue is not listed");
        tools.highlightIssue(index, true);
        if (viewport_->overlaySize("analysis-focus") == 0) throw std::runtime_error("the issue is not highlighted");
        viewport_->clearSelection();
        tools.highlightIssue(-1, false);
        tools.setHeatMap(true, "thin_walls");
        kit.pump();
        out << "     heat map objects: " << viewport_->bodyDecorationCount("heat") << "\n";
        if (viewport_->bodyDecorationCount("heat") == 0) throw std::runtime_error("no heat map overlay");
        viewport_->setStandardView(V3d_XposYnegZpos);
        shotBoth("analysis-thin-wall");
        {
            // The heat map follows the body onto the print plate and while it is dragged.
            std::map<std::string, gp_Trsf> placement;
            gp_Trsf moved;
            moved.SetTranslation(gp_Vec(60, 0, 0));
            for (const auto& b : model_.bodies()) placement[b.id] = moved;
            viewport_->setPrintView(true, placement);
            viewport_->setBodies(model_.bodies(), hidden_);
            kit.pump();
            if (!viewport_->decorationsPlaced("heat")) throw std::runtime_error("the heat map stayed off the print plate");
            gp_Trsf drag;
            drag.SetTranslation(gp_Vec(0, 25, 0));
            viewport_->setPrintOffset(model_.bodies().front().id, drag);
            if (!viewport_->decorationsPlaced("heat")) throw std::runtime_error("the heat map did not follow the drag");
            viewport_->setPrintOffset(model_.bodies().front().id, gp_Trsf());
            viewport_->setPrintView(false);
            viewport_->setBodies(model_.bodies(), hidden_);
            kit.pump();
            if (!viewport_->decorationsPlaced("heat")) throw std::runtime_error("the heat map did not come back");
            out << "     heat map follows the print layout\n";
        }
        tools.setHeatMap(false, {});
        if (viewport_->bodyDecorationCount("heat") != 0) throw std::runtime_error("the heat map stayed");
        // A threshold override is kept in the design.
        tools.checkPanel()->findChild<QDoubleSpinBox*>("analysisMinWall")->setValue(0.5);
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 2000 && doc_.extra("analysis").is_null()) kit.pump();
        if (doc_.extra("analysis").value("settings", core::Json::object()).value("minWall", 0.0) != 0.5)
            throw std::runtime_error("the wall threshold was not saved in the design");
        wait("the check with the new threshold");
        if (issuesOf("thin_walls") != 0) throw std::runtime_error("a 0.6 mm wall is fine with a 0.5 mm threshold");
    });

    kit.step("print check: Fix gives a hole a teardrop", [&] {
        modified_ = false;
        newDocument();
        runCommand("Block", [&] {
            const std::string box = doc_.addFeature(
                "box", {{"corner", core::Json::array({0, 0, 0})}, {"width", "20"}, {"depth", "20"}, {"height", "20"}});
            const std::string cyl = doc_.addFeature("cylinder", {{"center", core::Json::array({10, -1, 10})},
                                                                 {"axis", core::Json::array({0, 1, 0})},
                                                                 {"radius", "3"},
                                                                 {"height", "22"}});
            doc_.addFeature("combine", {{"target", box}, {"tools", core::Json::array({cyl})}, {"operation", "cut"}});
        });
        wait("the print check");
        int index = -1;
        for (std::size_t i = 0; i < tools.report().issues.size(); ++i)
            if (tools.report().issues[i].checkId == "horizontal_holes") index = static_cast<int>(i);
        if (index < 0) throw std::runtime_error("the horizontal hole was not reported");
        shotBoth("analysis-hole");
        // "Adjust First..." opens the fix in the command panel, filled in; Cancel leaves the design alone.
        {
            auto* item = tools.checkPanel()->issueItem(index);
            auto* fix = item ? qobject_cast<QToolButton*>(tools.checkPanel()->issueTree()->itemWidget(item, 1)) : nullptr;
            QAction* adjust = fix && fix->menu() ? fix->menu()->findChild<QAction*>("analysisAdjust") : nullptr;
            if (!adjust) throw std::runtime_error("no Adjust First in the Fix menu");
            const std::size_t before = doc_.features().size();
            adjust->trigger();
            kit.pump();
            const features::CommandDescriptor* d = activeDescriptor();
            if (!d || d->featureType != "teardrop_hole") throw std::runtime_error("Adjust First did not open the teardrop command");
            core::Json filled;
            QString why;
            if (!panel_->currentParams(filled, why) || filled.value("face", std::string()).empty())
                throw std::runtime_error("the teardrop command was not filled in with the hole");
            kit.shot("analysis-adjust");
            endCommand();
            kit.pump();
            if (doc_.features().size() != before) throw std::runtime_error("cancelling the adjusted fix changed the design");
            wait("the check after cancel");
            index = -1;
            for (std::size_t i = 0; i < tools.report().issues.size(); ++i)
                if (tools.report().issues[i].checkId == "horizontal_holes") index = static_cast<int>(i);
            if (index < 0) throw std::runtime_error("the hole issue went away after cancel");
        }
        auto* item = tools.checkPanel()->issueItem(index);
        auto* fix = item ? qobject_cast<QToolButton*>(tools.checkPanel()->issueTree()->itemWidget(item, 1)) : nullptr;
        if (!fix) throw std::runtime_error("no Fix button");
        const std::size_t before = doc_.features().size();
        fix->click();
        kit.pump();
        if (doc_.features().size() != before + 1 || doc_.features().back().type != "teardrop_hole")
            throw std::runtime_error("Fix did not add a teardrop feature");
        if (model_.hasErrors()) throw std::runtime_error("the teardrop failed");
        wait("the check after the fix");
        out << "     horizontal holes after the fix: " << issuesOf("horizontal_holes") << "\n";
        if (issuesOf("horizontal_holes") != 0) throw std::runtime_error("the hole is still reported");
        if (!undo_.canUndo() || qs(undo_.undoLabel()).startsWith(AnalysisTools::tr("Fix: %1").arg(QString())) == false)
            throw std::runtime_error("the fix is not one undo step");
    });

    kit.step("textures: drag a pattern onto a face", [&] {
        modified_ = false;
        newDocument();
        actions_["analysis:check"]->setChecked(false);
        tools.checkDock()->hide();
        runCommand("Box", [&] { doc_.addFeature("box", {{"width", "30"}, {"depth", "30"}, {"height", "10"}}); });
        actions_["texture:panel"]->trigger();
        if (!tools.textureDock()->isVisible()) throw std::runtime_error("the textures panel did not open");
        viewport_->setStandardView(V3d_XposYnegZpos);
        viewport_->fitAll();
        kit.pump();
        PickedItem face;
        if (!viewport_->faceAt(kit.center(), face)) throw std::runtime_error("no face under the middle of the view");
        Json params = tools.texturePanel()->params("knurl");
        params["scale"] = 3.0;
        tools.simulateDrop(kit.center(), TexturePanel::kTextureMime, QByteArray::fromStdString(params.dump()));
        const auto textures = mesh::readTextures(doc_);
        out << "     textured faces: " << textures.size() << " (" << qs(face.name) << ")\n";
        if (!textures.count(face.bodyId + "|" + face.name)) throw std::runtime_error("the drop did not texture the face");
        wait("the textured preview");
        out << "     preview objects: " << viewport_->bodyDecorationCount("texture") << "\n";
        if (viewport_->bodyDecorationCount("texture") == 0) throw std::runtime_error("no textured preview");
        if (viewport_->handleCount() != 1) throw std::runtime_error("no depth arrow on the textured face");
        // The depth field changes the picked face's texture.
        tools.texturePanel()->findChild<QDoubleSpinBox*>("textureDepth")->setValue(0.9);
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 3000 && std::abs(mesh::readTextures(doc_).begin()->second.depth - 0.9) > 1e-6) kit.pump();
        if (std::abs(mesh::readTextures(doc_).begin()->second.depth - 0.9) > 1e-6)
            throw std::runtime_error("the depth field did not change the texture");
        wait("the preview with the new depth");
        shotBoth("texture-knurl");
        // In the render the textured surface wears the body's material, like the rest of the body.
        enterRender();
        kit.pump();
        if (viewport_->decorationsWithMaterial("texture") == 0)
            throw std::runtime_error("the textured surface did not take the render material");
        {
            Viewport::SurfaceLook gold;
            gold.color[0] = 1.0f, gold.color[1] = 0.71f, gold.color[2] = 0.29f;
            gold.metallic = 1.0f, gold.roughness = 0.3f;
            viewport_->setSurfaceLooks({{face.bodyId, gold}});
            QElapsedTimer settle;
            settle.start();
            while (settle.elapsed() < 2500) kit.pump();
            kit.shot("texture-render");
            viewport_->setSurfaceLooks({});
        }
        leaveRender();
        kit.pump();
        if (viewport_->decorationsWithMaterial("texture") != 0)
            throw std::runtime_error("the textured surface kept the render material");
        out << "     the textured surface takes the render material\n";
        tools.texturePanel()->setShowTextures(false);
        if (viewport_->bodyDecorationCount("texture") != 0) throw std::runtime_error("the preview stayed when hidden");
        tools.texturePanel()->setShowTextures(true);
        wait("the preview back");
    });

    kit.step("colours: a face and a body", [&] {
        const kernel::Body& body = model_.bodies().front();
        std::string side;
        for (const auto& n : kernel::faceNames(body))
            if (n.find(":xmin") != std::string::npos) side = n;
        tools.applyColor({{body.id, side}}, {}, QColor("#d63a3a"));
        const auto c = mesh::faceColor(doc_.extra(mesh::kColorsExtra), body.id, side);
        if (!c || c->r != 0xd6) throw std::runtime_error("the face colour was not stored");
        // Dropping a colour swatch on a face.
        tools.simulateDrop(kit.center(), TexturePanel::kColorMime, "#2f8fd8");
        std::size_t colours = doc_.extra(mesh::kColorsExtra).size();
        out << "     coloured faces: " << colours << "\n";
        if (colours != 2) throw std::runtime_error("the dropped colour was not stored");
        wait("the coloured preview");
        viewport_->setStandardView(V3d_XnegYnegZpos);
        kit.pump();
        shotBoth("texture-colours");
        tools.applyColor({}, {body.id}, QColor("#e8c547"));
        if (!mesh::bodyColor(doc_.extra(mesh::kColorsExtra), body.id)) throw std::runtime_error("no body colour");
        tools.applyColor({{body.id, side}}, {body.id}, QColor());
        if (mesh::bodyColor(doc_.extra(mesh::kColorsExtra), body.id)) throw std::runtime_error("the colour did not clear");
        tools.textureDock()->hide();
        wait("idle");
    });

    kit.step("customize: a slider changes the model", [&] {
        modified_ = false;
        newDocument();
        runCommand("Parameters", [&] {
            doc_.setParameter({"width", "20 mm", core::ValueKind::Length, ""});
            doc_.addFeature("box", {{"width", "width"}, {"depth", "20"}, {"height", "10"}});
        });
        runCommand("Customizable", [&] { storeCustomizable({"width"}); });
        if (customizableNames() != std::set<std::string>{"width"}) throw std::runtime_error("the mark was not kept");
        const double v0 = kernel::massProperties(model_.bodies().front()).volume;
        CustomizeDialog* dlg = tools.openCustomize(false);
        if (!dlg || !dlg->slider("width")) throw std::runtime_error("no slider for the parameter");
        kit.shotWidget(dlg, "customize");
        dlg->setValue("width", 40);
        kit.pump();
        const double v1 = kernel::massProperties(model_.bodies().front()).volume;
        out << "     volume " << v0 << " -> " << v1 << " mm3\n";
        if (std::abs(v1 - 2 * v0) > 1.0) throw std::runtime_error("the slider did not resize the body live");
        kit.shot("customize-live");
        dlg->accept();
        kit.pump();
        if (doc_.parameters().find("width")->expression != "40 mm") throw std::runtime_error("the value was not kept");
        if (undo_.undoLabel() != AnalysisTools::tr("Customize").toStdString()) throw std::runtime_error("not one undo step");
        undoAct_->trigger();
        kit.pump();
        if (doc_.parameters().find("width")->expression != "20 mm") throw std::runtime_error("undo did not restore it");
        // The simple window (`--customize design.mdl`): its own view, Save and Export.
        CustomizeDialog* simple = tools.openCustomize(true);
        if (!simple || !simple->view()) throw std::runtime_error("no simple Customize window");
        QElapsedTimer fitWait;
        fitWait.start();
        while (fitWait.elapsed() < 400) kit.pump();  // let the delayed fit run
        simple->setValue("width", 30);
        kit.pump();
        const double v2 = kernel::massProperties(model_.bodies().front()).volume;
        if (std::abs(v2 - 1.5 * v0) > 1.0) throw std::runtime_error("the simple window did not resize the body");
        if (const QString dir = qEnvironmentVariable("MODELER_SMOKE_SHOTS"); !dir.isEmpty()) {
            fitWait.restart();
            while (fitWait.elapsed() < 700) kit.pump();  // the view refits once the values settle
            saveWindowShot(simple, dir + "/customize-simple.png");  // with its 3D view
        }
        simple->reject();
        kit.pump();
        modified_ = false;
        newDocument();
    });
}

}  // namespace modeler::app
