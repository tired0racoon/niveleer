// SPDX-License-Identifier: MIT
#include "render_panel.h"
#include "render_scenes.h"
#include "theme.h"

#include "icons.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QDrag>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QProgressDialog>
#include <QPushButton>
#include <QSlider>
#include <QStandardPaths>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace modeler::app {

namespace {

// A top view of the light: the model in the middle, the camera below, the sun
// on a ring around them. Dragging the sun turns the light (the Turn slider).
// Turn 0 puts the sun to the camera's left, 43 degrees round (viewport_render.cpp).
class LightDial : public QWidget {
public:
    LightDial(QSlider* turn, QWidget* parent) : QWidget(parent), turn_(turn) {
        setFixedSize(96, 96);
        setCursor(Qt::OpenHandCursor);
        setToolTip(QCoreApplication::translate("RenderPanel", "Drag the sun around the model to turn the light; the camera looks from below"));
        connect(turn, &QSlider::valueChanged, this, qOverload<>(&QWidget::update));
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QPointF c(width() / 2.0, height() / 2.0);
        const double r = width() / 2.0 - 12;
        const QColor line = theme::color(theme::Role::Muted), accent = theme::color(theme::Role::Accent);
        p.setPen(QPen(theme::color(theme::Role::Border), 1, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c, r, r);
        const QPointF sun = sunAt();
        // The shadow falls away from the sun.
        const QPointF away = c + (c - sun) * 0.55;
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, theme::isDark() ? 110 : 45));
        QPolygonF shadow;
        const QPointF n(-(away - c).y(), (away - c).x());
        const double nl = std::hypot(n.x(), n.y());
        const QPointF side = nl > 0 ? n / nl * 9.0 : QPointF();
        shadow << c + side << c - side << away - side * 0.6 << away + side * 0.6;
        p.drawPolygon(shadow);
        // The model.
        p.setPen(QPen(theme::color(theme::Role::Text), 1.2));
        p.setBrush(theme::color(theme::Role::Panel));
        p.drawRoundedRect(QRectF(c.x() - 9, c.y() - 9, 18, 18), 2, 2);
        // The camera, below, looking up.
        p.setBrush(line);
        p.setPen(Qt::NoPen);
        const QPointF cam(c.x(), height() - 6.0);
        p.drawRect(QRectF(cam.x() - 6, cam.y() - 4, 12, 8));
        p.drawPolygon(QPolygonF{QPointF(cam.x() - 4, cam.y() - 4), QPointF(cam.x() + 4, cam.y() - 4), QPointF(cam.x() + 7, cam.y() - 9), QPointF(cam.x() - 7, cam.y() - 9)});
        // Light rays to the model and the sun.
        p.setPen(QPen(accent, 1.2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(sun + (c - sun) * 0.25, c + (sun - c) * 0.35);
        p.setBrush(QColor(255, 196, 40));
        p.setPen(QPen(QColor(200, 140, 0), 1));
        p.drawEllipse(sun, 6, 6);
        for (int i = 0; i < 8; ++i) {
            const double a = i * 3.14159265 / 4;
            p.drawLine(sun + QPointF(std::cos(a), std::sin(a)) * 8, sun + QPointF(std::cos(a), std::sin(a)) * 10.5);
        }
    }
    void mousePressEvent(QMouseEvent* e) override {
        setCursor(Qt::ClosedHandCursor);
        turnTo(e->position());
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (e->buttons() & Qt::LeftButton) turnTo(e->position());
    }
    void mouseReleaseEvent(QMouseEvent*) override { setCursor(Qt::OpenHandCursor); }

private:
    // Screen angle of the sun, counter-clockwise with y up: the camera is at -90.
    QPointF sunAt() const {
        const double a = (-90.0 - 43.0 + turn_->value()) * 3.14159265 / 180;
        const QPointF c(width() / 2.0, height() / 2.0);
        const double r = width() / 2.0 - 12;
        return c + QPointF(std::cos(a) * r, -std::sin(a) * r);
    }
    void turnTo(const QPointF& pos) {
        const QPointF d = pos - QPointF(width() / 2.0, height() / 2.0);
        if (std::hypot(d.x(), d.y()) < 4) return;
        double t = std::atan2(-d.y(), d.x()) * 180 / 3.14159265 + 90.0 + 43.0;
        while (t > 180) t -= 360;
        while (t < -180) t += 360;
        turn_->setValue(int(std::lround(t)));
    }
    QSlider* turn_;
};

QString qs(const std::string& s) { return QString::fromUtf8(s.data(), qsizetype(s.size())); }

// Material presets: physically based values and a default colour. Colourable
// presets take the colour picked for the body.
struct Preset {
    const char* id;
    const char* label;
    const char* color;
    float metallic, roughness, transmission, clearcoat;
};

const Preset kPresets[] = {
    {"plastic", QT_TRANSLATE_NOOP("RenderPanel", "Plastic"), "#d8d8d8", 0, 0.35f, 0, 0},
    {"matte", QT_TRANSLATE_NOOP("RenderPanel", "Matte plastic"), "#cfcfcf", 0, 0.8f, 0, 0},
    {"paint", QT_TRANSLATE_NOOP("RenderPanel", "Glossy paint"), "#b5121b", 0, 0.4f, 0, 1},
    {"ceramic", QT_TRANSLATE_NOOP("RenderPanel", "Glazed ceramic"), "#f2f0ea", 0, 0.25f, 0, 1},
    {"rubber", QT_TRANSLATE_NOOP("RenderPanel", "Rubber"), "#1c1c1c", 0, 0.9f, 0, 0},
    {"steel", QT_TRANSLATE_NOOP("RenderPanel", "Brushed steel"), "#c4c6c8", 1, 0.32f, 0, 0},
    {"aluminium", QT_TRANSLATE_NOOP("RenderPanel", "Aluminium"), "#e6e8ea", 1, 0.22f, 0, 0},
    {"chrome", QT_TRANSLATE_NOOP("RenderPanel", "Chrome"), "#d0d2d3", 1, 0.04f, 0, 0},
    {"brass", QT_TRANSLATE_NOOP("RenderPanel", "Brass"), "#e8c77a", 1, 0.25f, 0, 0},
    {"copper", QT_TRANSLATE_NOOP("RenderPanel", "Copper"), "#f2a68a", 1, 0.25f, 0, 0},
    {"gold", QT_TRANSLATE_NOOP("RenderPanel", "Gold"), "#ffd27a", 1, 0.15f, 0, 0},
    {"glass", QT_TRANSLATE_NOOP("RenderPanel", "Glass"), "#ffffff", 0, 0.0f, 1, 0},
};

const Preset& preset(const QString& id) {
    for (const auto& p : kPresets)
        if (id == p.id) return p;
    return kPresets[0];
}

float toLinear(double c) { return float(c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4)); }

const struct {
    const char* id;
    const char* label;
    const char* top;
    const char* bottom;
} kEnvironments[] = {
    {"studio", QT_TRANSLATE_NOOP("RenderPanel", "Studio"), "#f2f2f3", "#b9b9bb"},
    {"soft", QT_TRANSLATE_NOOP("RenderPanel", "Soft"), "#ffffff", "#dcdde0"},
    {"contrast", QT_TRANSLATE_NOOP("RenderPanel", "Contrast"), "#3a3b40", "#08080a"},
    {"sunset", QT_TRANSLATE_NOOP("RenderPanel", "Sunset"), "#7f9bd0", "#f6b27a"},
};

const struct {
    int frames;
    const char* label;
} kQualities[] = {
    {128, QT_TRANSLATE_NOOP("RenderPanel", "Draft")},
    {1024, QT_TRANSLATE_NOOP("RenderPanel", "Good")},
    {4096, QT_TRANSLATE_NOOP("RenderPanel", "Best")},
};

// A small shaded ball in the material's look.
QPixmap swatchPixmap(const Preset& p, const QColor& tint, int size) {
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter g(&pm);
    g.setRenderHint(QPainter::Antialiasing);
    const QColor c = tint.isValid() ? tint : QColor(p.color);
    const QRectF r(3, 3, size - 6, size - 6);
    const QPointF centre = r.center();
    if (p.transmission > 0.5f) {
        QRadialGradient glass(centre, r.width() / 2);
        glass.setColorAt(0.0, QColor(235, 245, 255, 40));
        glass.setColorAt(0.85, QColor(170, 200, 230, 90));
        glass.setColorAt(1.0, QColor(90, 120, 150, 200));
        g.setPen(Qt::NoPen);
        g.setBrush(glass);
        g.drawEllipse(r);
    } else if (p.metallic > 0.5f) {
        // A studio reflected in the ball: bright above, dark band, light horizon.
        QLinearGradient band(r.topLeft(), r.bottomLeft());
        band.setColorAt(0.0, c.lighter(150));
        band.setColorAt(0.42, c.lighter(115));
        band.setColorAt(0.5, c.darker(260));
        band.setColorAt(0.62, c.darker(170));
        band.setColorAt(1.0, c.lighter(110));
        g.setPen(Qt::NoPen);
        g.setBrush(band);
        g.drawEllipse(r);
        QRadialGradient rim(centre, r.width() / 2);
        rim.setColorAt(0.75, QColor(0, 0, 0, 0));
        rim.setColorAt(1.0, QColor(0, 0, 0, 90));
        g.setBrush(rim);
        g.drawEllipse(r);
    } else {
        QRadialGradient body(centre - QPointF(r.width() * 0.18, r.height() * 0.2), r.width() * 0.75);
        body.setColorAt(0.0, c.lighter(125));
        body.setColorAt(0.7, c);
        body.setColorAt(1.0, c.darker(p.roughness > 0.6f ? 170 : 220));
        g.setPen(Qt::NoPen);
        g.setBrush(body);
        g.drawEllipse(r);
    }
    // Highlight: sharp for glossy, broad and faint for matte.
    const double sharp = 1.0 - p.roughness;
    const QPointF hp = centre - QPointF(r.width() * 0.2, r.height() * 0.24);
    const double hr = r.width() * (0.10 + 0.25 * p.roughness);
    QRadialGradient hi(hp, hr);
    hi.setColorAt(0.0, QColor(255, 255, 255, int(110 + 140 * sharp * sharp)));
    hi.setColorAt(1.0, QColor(255, 255, 255, 0));
    g.setBrush(hi);
    g.drawEllipse(hp, hr, hr);
    g.setPen(QPen(QColor(0, 0, 0, 45), 1));
    g.setBrush(Qt::NoBrush);
    g.drawEllipse(r);
    return pm;
}

QIcon environmentIcon(const char* top, const char* bottom) {
    QPixmap pm(40, 26);
    pm.fill(Qt::transparent);
    QPainter g(&pm);
    g.setRenderHint(QPainter::Antialiasing);
    QLinearGradient bg(0, 0, 0, 26);
    bg.setColorAt(0.0, QColor(top));
    bg.setColorAt(1.0, QColor(bottom));
    QPainterPath clip;
    clip.addRoundedRect(QRectF(0.5, 0.5, 39, 25), 4, 4);
    g.fillPath(clip, bg);
    g.setPen(QPen(QColor(0, 0, 0, 50), 1));
    g.drawPath(clip);
    return QIcon(pm);
}

// A swatch button that is also a drag source: drop it onto a body in the view.
class SwatchButton final : public QToolButton {
public:
    SwatchButton(QString presetId, QWidget* parent) : QToolButton(parent), id_(std::move(presetId)) {}

protected:
    void mousePressEvent(QMouseEvent* e) override {
        press_ = e->position().toPoint();
        QToolButton::mousePressEvent(e);
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if ((e->buttons() & Qt::LeftButton) &&
            (e->position().toPoint() - press_).manhattanLength() >= QApplication::startDragDistance()) {
            setDown(false);
            auto* drag = new QDrag(this);
            auto* mime = new QMimeData;
            mime->setData("application/x-niveleer-surface", id_.toUtf8());
            drag->setMimeData(mime);
            drag->setPixmap(icon().pixmap(iconSize()));
            drag->setHotSpot(QPoint(iconSize().width() / 2, iconSize().height() / 2));
            drag->exec(Qt::CopyAction);
            return;
        }
        QToolButton::mouseMoveEvent(e);
    }

private:
    QString id_;
    QPoint press_;
};

QLabel* caption(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    theme::style(l, "color: {muted}; font-size: 8pt; border-top: 1px solid {border}; padding-top: 4px; margin-top: 4px;");
    return l;
}

}  // namespace

QStringList RenderPanel::presets() {
    QStringList out;
    for (const auto& p : kPresets) out << p.id;
    return out;
}

Viewport::SurfaceLook RenderPanel::surface(const QString& presetId, const QColor& color) {
    const Preset& p = preset(presetId);
    const QColor c = color.isValid() ? color : QColor(p.color);
    Viewport::SurfaceLook s;
    s.color[0] = toLinear(c.redF());
    s.color[1] = toLinear(c.greenF());
    s.color[2] = toLinear(c.blueF());
    s.metallic = p.metallic;
    s.roughness = p.roughness;
    s.transmission = p.transmission;
    s.clearcoat = p.clearcoat;
    return s;
}

RenderPanel::RenderPanel(Viewport* viewport, Host host, QWidget* parent)
    : QWidget(parent), viewport_(viewport), host_(std::move(host)) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(8, 8, 8, 8);
    lay->setSpacing(6);

    auto* title = new QLabel(tr("Render"), this);
    QFont tf = title->font();
    tf.setPointSizeF(tf.pointSizeF() + 2);
    tf.setBold(true);
    title->setFont(tf);
    auto* done = new QPushButton(tr("Done"), this);
    done->setToolTip(tr("Back to modelling (Esc)"));
    connect(done, &QPushButton::clicked, this, &RenderPanel::closeRequested);
    auto* top = new QHBoxLayout;
    top->addWidget(title);
    top->addStretch(1);
    top->addWidget(done);
    lay->addLayout(top);

    status_ = new QLabel(this);
    theme::style(status_, "color: {muted};");
    progress_ = new QProgressBar(this);
    progress_->setTextVisible(false);
    progress_->setMaximumHeight(6);
    lay->addWidget(status_);
    lay->addWidget(progress_);
    connect(viewport_, &Viewport::renderProgress, this, [this](int frames, int maxFrames) {
        progress_->setRange(0, maxFrames);
        progress_->setValue(frames);
        status_->setText(frames >= maxFrames ? tr("Done: %1 passes. Orbit or change anything to refine again.").arg(frames)
                                             : tr("Graphics card, pass %1 of %2").arg(frames).arg(maxFrames));
    });

    // Bodies: one or several picked here (or in the view) get the material.
    lay->addWidget(caption(tr("Bodies: Ctrl+click or Shift+click picks several"), this));
    bodies_ = new QListWidget(this);
    bodies_->setObjectName("renderBodies");
    bodies_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    bodies_->setIconSize(QSize(24, 24));
    bodies_->setMaximumHeight(150);
    bodies_->setToolTip(tr("Pick the bodies to dress, then click a material or a colour. "
                           "Nothing picked: the material goes to every body."));
    connect(bodies_, &QListWidget::itemSelectionChanged, this, &RenderPanel::bodiesPicked);
    lay->addWidget(bodies_);
    {
        auto* row = new QHBoxLayout;
        auto* all = new QPushButton(tr("Pick All"), this);
        auto* none = new QPushButton(tr("Pick None"), this);
        connect(all, &QPushButton::clicked, bodies_, &QListWidget::selectAll);
        connect(none, &QPushButton::clicked, bodies_, &QListWidget::clearSelection);
        row->addWidget(all);
        row->addWidget(none);
        row->addStretch(1);
        lay->addLayout(row);
    }

    // Materials.
    lay->addWidget(caption(tr("Materials: click for the picked bodies, or drag onto a body"), this));
    auto* grid = new QGridLayout;
    grid->setSpacing(2);
    int i = 0;
    for (const auto& p : kPresets) {
        auto* b = new SwatchButton(p.id, this);
        b->setIcon(QIcon(swatchPixmap(p, {}, 40)));
        b->setIconSize(QSize(40, 40));
        b->setText(QCoreApplication::translate("RenderPanel", p.label));
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setAutoRaise(true);
        b->setCheckable(true);
        b->setMinimumWidth(66);
        theme::style(b, "QToolButton { font-size: 7.5pt; } QToolButton:checked { background: {accentSoft}; border-radius: 4px; }");
        b->setToolTip(tr("%1: click to apply to the picked bodies (all bodies when none is picked), "
                         "or drag it onto a body")
                          .arg(b->text()));
        const QString id = p.id;
        connect(b, &QToolButton::clicked, this, [this, id] { applyMaterial(id, {}); });
        swatches_[id] = b;
        grid->addWidget(b, i / 4, i % 4);
        ++i;
    }
    lay->addLayout(grid);
    target_ = new QLabel(this);
    target_->setWordWrap(true);
    theme::style(target_, "color: {muted};");
    auto* colour = new QPushButton(tr("Colour..."), this);
    colour->setToolTip(tr("Pick a colour for the material of the picked bodies"));
    connect(colour, &QPushButton::clicked, this, [this] {
        const auto ids = targets();
        if (ids.empty()) return;
        const core::Json m = settings_.contains("materials") ? settings_["materials"].value(ids.front(), core::Json::object()) : core::Json::object();
        const QString presetId = m.is_object() ? qs(m.value("preset", std::string("plastic"))) : QStringLiteral("plastic");
        const QColor now(m.is_object() ? qs(m.value("color", std::string(preset(presetId).color))) : QString(preset(presetId).color));
        const QColor c = QColorDialog::getColor(now, this, tr("Material Colour"));
        if (c.isValid()) applyColour(c);
    });
    auto* targetRow = new QHBoxLayout;
    targetRow->addWidget(target_, 1);
    targetRow->addWidget(colour);
    lay->addLayout(targetRow);

    // Scene: the part at its true size on a table or a wall.
    lay->addWidget(caption(tr("Scene: the part at its true size"), this));
    scenes_ = new QButtonGroup(this);
    {
        auto* sceneGrid = new QGridLayout;
        sceneGrid->setSpacing(2);
        QStringList ids{QString()};
        for (const auto& s : scenes::all()) ids << s.id;
        int k = 0;
        for (const QString& id : ids) {
            const scenes::Info* info = scenes::find(id);
            auto* b = new QToolButton(this);
            b->setIcon(QIcon(scenes::thumbnail(id, QSize(56, 40))));
            b->setIconSize(QSize(56, 40));
            b->setText(info ? scenes::label(*info) : tr("Studio"));
            b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
            b->setCheckable(true);
            b->setAutoRaise(true);
            b->setMinimumWidth(84);
            b->setProperty("scene", id);
            b->setObjectName(QStringLiteral("scene-%1").arg(id.isEmpty() ? QStringLiteral("studio") : id));
            theme::style(b, "QToolButton { font-size: 7.5pt; } QToolButton:checked { background: {accentSoft}; border-radius: 4px; }");
            if (!info) b->setToolTip(tr("Studio: the model alone on a soft floor"));
            else if (info->wall)
                b->setToolTip(tr("%1: the model hangs on the wall %2 mm above the floor, pressed with its back face to the wall")
                                  .arg(b->text())
                                  .arg(info->mountZ));
            else
                b->setToolTip(tr("%1: the model stands on a table top %2 mm above the floor, at its true size")
                                  .arg(b->text())
                                  .arg(info->surfaceZ));
            scenes_->addButton(b);
            sceneGrid->addWidget(b, k / 3, k % 3);
            ++k;
        }
        lay->addLayout(sceneGrid);
    }
    connect(scenes_, &QButtonGroup::buttonClicked, this, [this](QAbstractButton* b) { setScene(b->property("scene").toString()); });
    references_ = new QCheckBox(tr("Size references"), this);
    references_->setToolTip(tr("A pencil, a mug, a ruler, a screwdriver or a wall switch at their true size beside the model, so the picture shows how big it is"));
    connect(references_, &QCheckBox::toggled, this, [this] {
        if (loading_) return;
        pushLook();
        writeSettings();
    });
    lay->addWidget(references_);
    placeRow_ = new QWidget(this);
    {
        auto* pl = new QVBoxLayout(placeRow_);
        pl->setContentsMargins(0, 0, 0, 0);
        pl->setSpacing(4);
        pick_ = new QPushButton(placeRow_);
        pick_->setObjectName("scenePickSide");
        pick_->setCheckable(true);
        connect(pick_, &QPushButton::clicked, this, [this](bool on) {
            if (on) pickSide();
            else viewport_->startScenePick(false);
        });
        auto* reset = new QPushButton(tr("Reset"), placeRow_);
        reset->setToolTip(tr("Back to the side the model stands on by itself, not turned, in the middle"));
        connect(reset, &QPushButton::clicked, this, [this] { setPlacement(Viewport::ScenePlacement{}); });
        auto* row = new QHBoxLayout;
        row->addWidget(pick_, 1);
        row->addWidget(reset);
        pl->addLayout(row);
        sceneHint_ = new QLabel(placeRow_);
        sceneHint_->setWordWrap(true);
        theme::style(sceneHint_, "color: {muted};");
        pl->addWidget(sceneHint_);
        placeTurn_ = new QSlider(Qt::Horizontal, placeRow_);
        placeTurn_->setRange(-180, 180);
        placeTurn_->setToolTip(tr("Turn the model where it stands (Shift+drag the model in the view does the same)"));
        connect(placeTurn_, &QSlider::valueChanged, this, [this](int v) {
            if (loading_) return;
            placement_.turn = v;
            pushLook();
            writeSettings();
        });
        auto* turnRow = new QHBoxLayout;
        turnRow->addWidget(new QLabel(tr("Turn model"), placeRow_));
        turnRow->addWidget(placeTurn_, 1);
        pl->addLayout(turnRow);
    }
    lay->addWidget(placeRow_);
    viewport_->scenePlacementEdited = [this](const Viewport::ScenePlacement& p, bool finished) {
        placement_ = p;
        loading_ = true;
        placeTurn_->setValue(int(std::lround(p.turn)));
        loading_ = false;
        pick_->setChecked(viewport_->scenePicking());
        if (finished) writeSettings();
    };

    // Light.
    lay->addWidget(caption(tr("Light"), this));
    environments_ = new QButtonGroup(this);
    auto* envRow = new QHBoxLayout;
    envRow->setSpacing(2);
    for (const auto& e : kEnvironments) {
        auto* b = new QToolButton(this);
        b->setIcon(environmentIcon(e.top, e.bottom));
        b->setIconSize(QSize(40, 26));
        b->setText(QCoreApplication::translate("RenderPanel", e.label));
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setCheckable(true);
        b->setAutoRaise(true);
        b->setProperty("env", QString(e.id));
        theme::style(b, "QToolButton { font-size: 7.5pt; } QToolButton:checked { background: {accentSoft}; border-radius: 4px; }");
        environments_->addButton(b);
        envRow->addWidget(b);
    }
    connect(environments_, &QButtonGroup::buttonClicked, this, [this](QAbstractButton* b) {
        setEnvironment(b->property("env").toString());
    });
    lay->addLayout(envRow);
    auto slider = [this](int lo, int hi, const QString& tip) {
        auto* s = new QSlider(Qt::Horizontal, this);
        s->setRange(lo, hi);
        s->setToolTip(tip);
        return s;
    };
    turn_ = slider(-180, 180, tr("Turn the light around the model"));
    exposure_ = slider(-30, 30, tr("Brighter or darker (exposure)"));
    auto* form = new QGridLayout;
    form->addWidget(new QLabel(tr("Turn"), this), 0, 0);
    form->addWidget(turn_, 0, 1);
    form->addWidget(new QLabel(tr("Brightness"), this), 1, 0);
    form->addWidget(exposure_, 1, 1);
    auto* lightRow = new QHBoxLayout;
    lightRow->addWidget(new LightDial(turn_, this));
    auto* lightHint = new QLabel(tr("Drag the sun around the model, or use the Turn slider. Seen from above: the camera is at the bottom, the shadow falls away from the sun."), this);
    lightHint->setWordWrap(true);
    theme::style(lightHint, "color: {muted};");
    lightRow->addWidget(lightHint, 1);
    lay->addLayout(lightRow);
    lay->addLayout(form);
    for (QSlider* s : {turn_, exposure_})
        connect(s, &QSlider::valueChanged, this, [this] {
            if (loading_) return;
            pushLook();
            writeSettings();
        });
    floor_ = new QCheckBox(tr("Floor with shadows"), this);
    connect(floor_, &QCheckBox::toggled, this, [this] {
        if (loading_) return;
        pushLook();
        writeSettings();
    });
    lay->addWidget(floor_);
    edges_ = new QCheckBox(tr("Edge lines in studio views"), this);
    edges_->setToolTip(tr("Render sets: thin dark outlines and sharp edges over the iso, front, top and back views, for an engineering look"));
    connect(edges_, &QCheckBox::toggled, this, [this] {
        if (loading_) return;
        pushLook();
        writeSettings();
    });
    lay->addWidget(edges_);

    // Quality and picture.
    lay->addWidget(caption(tr("Quality and picture"), this));
    quality_ = new QButtonGroup(this);
    auto* qRow = new QHBoxLayout;
    qRow->setSpacing(2);
    for (const auto& q : kQualities) {
        auto* b = new QPushButton(QCoreApplication::translate("RenderPanel", q.label), this);
        b->setCheckable(true);
        b->setToolTip(tr("%1 passes").arg(q.frames));
        quality_->addButton(b, q.frames);
        qRow->addWidget(b);
    }
    connect(quality_, &QButtonGroup::idClicked, this, [this](int frames) { setQuality(frames); });
    lay->addLayout(qRow);
    size_ = new QComboBox(this);
    size_->addItem(tr("Size of the view"), QSize());
    size_->addItem("1280 × 720", QSize(1280, 720));
    size_->addItem("1920 × 1080", QSize(1920, 1080));
    size_->addItem("2560 × 1440", QSize(2560, 1440));
    size_->addItem("3840 × 2160", QSize(3840, 2160));
    size_->addItem("2000 × 2000", QSize(2000, 2000));
    auto* save = new QPushButton(icons::icon("save"), tr("Save Picture..."), this);
    connect(save, &QPushButton::clicked, this, &RenderPanel::savePicture);
    auto* saveRow = new QHBoxLayout;
    saveRow->addWidget(size_, 1);
    saveRow->addWidget(save);
    lay->addLayout(saveRow);
    lay->addStretch(1);
}

void RenderPanel::activate() {
    loading_ = true;
    settings_ = host_.load ? host_.load() : core::Json::object();
    if (!settings_.is_object()) settings_ = core::Json::object();
    if (!settings_.contains("materials") || !settings_["materials"].is_object())
        settings_["materials"] = core::Json::object();
    // Older designs wrote some values as text ("quality": "96"): read numbers either way.
    auto number = [this](const char* key, double fallback) {
        const core::Json v = settings_.value(key, core::Json());
        if (v.is_number()) return v.get<double>();
        if (v.is_string()) {
            bool ok = false;
            const double d = qs(v.get<std::string>()).toDouble(&ok);
            if (ok) return d;
        }
        return fallback;
    };
    const core::Json fl = settings_.value("floor", core::Json());
    const core::Json en = settings_.value("environment", core::Json());
    const QString env = en.is_string() ? qs(en.get<std::string>()) : QStringLiteral("studio");
    for (QAbstractButton* b : environments_->buttons()) b->setChecked(b->property("env").toString() == env);
    turn_->setValue(int(number("lightTurn", 0)));
    exposure_->setValue(int(std::lround(number("exposure", 0) * 10)));
    floor_->setChecked(fl.is_boolean() ? fl.get<bool>() : true);
    const core::Json sc = settings_.value("scene", core::Json());
    scene_ = sc.is_string() ? qs(sc.get<std::string>()) : QString();
    if (!scenes::find(scene_)) scene_.clear();
    for (QAbstractButton* b : scenes_->buttons()) b->setChecked(b->property("scene").toString() == scene_);
    const core::Json rf = settings_.value("references", core::Json());
    references_->setChecked(rf.is_boolean() ? rf.get<bool>() : true);
    const core::Json ed = settings_.value("edges", core::Json());
    edges_->setChecked(ed.is_boolean() && ed.get<bool>());
    placement_ = Viewport::ScenePlacement{};
    if (const core::Json pl = settings_.value("placement", core::Json()); pl.is_object()) {
        const core::Json side = pl.value("side", core::Json());
        if (side.is_array() && side.size() == 3 && side[0].is_number() && side[1].is_number() && side[2].is_number()) {
            placement_.hasSide = true;
            for (int i = 0; i < 3; ++i) placement_.side[i] = side[i].get<double>();
        }
        if (pl.contains("turn") && pl["turn"].is_number()) placement_.turn = pl["turn"].get<double>();
        const core::Json shift = pl.value("shift", core::Json());
        if (shift.is_array() && shift.size() == 2 && shift[0].is_number() && shift[1].is_number()) {
            placement_.shiftX = shift[0].get<double>();
            placement_.shiftY = shift[1].get<double>();
        }
    }
    placeTurn_->setValue(int(std::lround(placement_.turn)));
    updateSceneControls();
    const int frames = int(number("quality", 1024));
    if (QAbstractButton* b = quality_->button(frames)) b->setChecked(true);
    else quality_->button(1024)->setChecked(true);
    loading_ = false;
    pushLook();
    pushSurfaces();
    updateTarget();
}

void RenderPanel::writeSettings() {
    QString env = "studio";
    for (QAbstractButton* b : environments_->buttons())
        if (b->isChecked()) env = b->property("env").toString();
    settings_["environment"] = env.toStdString();
    settings_["lightTurn"] = turn_->value();
    settings_["exposure"] = exposure_->value() / 10.0;
    settings_["floor"] = floor_->isChecked();
    settings_["quality"] = std::max(1, quality_->checkedId());
    settings_["scene"] = scene_.toStdString();
    settings_["references"] = references_->isChecked();
    settings_["edges"] = edges_->isChecked();
    core::Json pl{{"turn", placement_.turn}, {"shift", {placement_.shiftX, placement_.shiftY}}};
    if (placement_.hasSide) pl["side"] = {placement_.side[0], placement_.side[1], placement_.side[2]};
    settings_["placement"] = pl;
    if (host_.save) host_.save(settings_);
}

void RenderPanel::pushLook() {
    Viewport::RenderLook look;
    for (QAbstractButton* b : environments_->buttons())
        if (b->isChecked()) look.environment = b->property("env").toString();
    look.lightTurn = turn_->value();
    look.exposure = exposure_->value() / 10.0;
    look.floor = floor_->isChecked();
    look.maxFrames = std::max(1, quality_->checkedId());
    look.scene = scene_;
    look.references = references_->isChecked();
    look.edges = edges_->isChecked();
    look.placement = placement_;
    viewport_->setRenderLook(look);
}

void RenderPanel::setScene(const QString& id) {
    const scenes::Info* info = scenes::find(id);
    scene_ = info ? id : QString();
    for (QAbstractButton* b : scenes_->buttons()) b->setChecked(b->property("scene").toString() == scene_);
    // A new table or wall: the model goes back to its middle.
    placement_.shiftX = placement_.shiftY = 0;
    viewport_->startScenePick(false);
    updateSceneControls();
    if (info) setEnvironment(info->environment);  // pushes the look and keeps the settings
    else {
        pushLook();
        writeSettings();
    }
}

void RenderPanel::setReferences(bool on) { references_->setChecked(on); }

void RenderPanel::setPlacement(const Viewport::ScenePlacement& p) {
    placement_ = p;
    loading_ = true;
    placeTurn_->setValue(int(std::lround(p.turn)));
    loading_ = false;
    pushLook();
    writeSettings();
}

void RenderPanel::pickSide() {
    if (scene_.isEmpty()) return;
    viewport_->startScenePick(true);
    pick_->setChecked(true);
    const scenes::Info* info = scenes::find(scene_);
    status_->setText(info && info->wall ? tr("Click the flat face of the model that goes against the wall (Esc cancels)")
                                        : tr("Click the flat face of the model that goes down onto the table (Esc cancels)"));
}

void RenderPanel::updateSceneControls() {
    const scenes::Info* info = scenes::find(scene_);
    placeRow_->setVisible(info != nullptr);
    references_->setEnabled(info != nullptr);
    floor_->setEnabled(info == nullptr);
    if (!info) return;
    pick_->setText(info->wall ? tr("Pick Back Face") : tr("Pick Bottom Face"));
    pick_->setToolTip(info->wall ? tr("Then click the flat face of the model that is pressed against the wall")
                                 : tr("Then click the flat face of the model that stands on the table"));
    sceneHint_->setText(info->wall ? tr("Drag the model to move it on the wall, Shift+drag to turn it.")
                                   : tr("Drag the model to move it on the table, Shift+drag to turn it."));
}

void RenderPanel::pushSurfaces() {
    std::map<std::string, Viewport::SurfaceLook> looks;
    for (const auto& [id, m] : settings_["materials"].items())
        if (m.is_object() && (!m.contains("preset") || m["preset"].is_string()) && (!m.contains("color") || m["color"].is_string()))
            looks[id] = surface(qs(m.value("preset", std::string("plastic"))), QColor(qs(m.value("color", std::string()))));
    viewport_->setSurfaceLooks(looks);
}

std::vector<std::string> RenderPanel::targets() const {
    std::vector<std::string> ids = host_.selectedBodies ? host_.selectedBodies() : std::vector<std::string>{};
    if (ids.empty() && host_.bodies)
        for (const auto& [id, name] : host_.bodies()) ids.push_back(id);
    return ids;
}

void RenderPanel::updateTarget() {
    fillBodies();
    const auto picked = host_.selectedBodies ? host_.selectedBodies() : std::vector<std::string>{};
    const auto all = host_.bodies ? host_.bodies() : std::vector<std::pair<std::string, QString>>{};
    QStringList names;
    for (const auto& id : picked)
        for (const auto& [bid, name] : all)
            if (bid == id) names << name;
    target_->setText(picked.empty() ? tr("For all bodies") : tr("For: %1").arg(names.join(", ")));
    // The swatch of the first target's material is shown pressed.
    const auto ids = targets();
    QString current;
    const core::Json* materials = settings_.contains("materials") && settings_["materials"].is_object() ? &settings_["materials"] : nullptr;
    if (!ids.empty() && materials) {
        const core::Json m = materials->value(ids.front(), core::Json::object());
        const core::Json p = m.is_object() ? m.value("preset", core::Json()) : core::Json();
        current = p.is_string() ? qs(p.get<std::string>()) : QStringLiteral("plastic");
    }
    for (auto& [id, b] : swatches_) b->setChecked(id == current);
}

void RenderPanel::refreshBodies() { updateTarget(); }

void RenderPanel::selectionChanged() { updateTarget(); }

void RenderPanel::fillBodies() {
    if (!bodies_) return;
    const auto all = host_.bodies ? host_.bodies() : std::vector<std::pair<std::string, QString>>{};
    const auto picked = host_.selectedBodies ? host_.selectedBodies() : std::vector<std::string>{};
    const core::Json* materials =
        settings_.contains("materials") && settings_["materials"].is_object() ? &settings_["materials"] : nullptr;
    const bool wasSyncing = syncing_;
    syncing_ = true;
    // Same bodies: update the rows in place, so a Shift+click range keeps its anchor.
    bool same = bodies_->count() == int(all.size());
    for (int i = 0; same && i < bodies_->count(); ++i)
        same = bodies_->item(i)->data(Qt::UserRole).toString() == qs(all[i].first);
    if (!same) bodies_->clear();
    for (int i = 0; i < int(all.size()); ++i) {
        const auto& [id, name] = all[i];
        QString presetId = QStringLiteral("plastic");
        QColor color;
        if (materials) {
            const core::Json m = materials->value(id, core::Json::object());
            if (m.is_object()) {
                if (m.contains("preset") && m["preset"].is_string()) presetId = qs(m["preset"].get<std::string>());
                if (m.contains("color") && m["color"].is_string()) color = QColor(qs(m["color"].get<std::string>()));
            }
        }
        const Preset& p = preset(presetId);
        QListWidgetItem* it = same ? bodies_->item(i) : new QListWidgetItem(bodies_);
        it->setIcon(QIcon(swatchPixmap(p, color, 24)));
        it->setText(QString("%1  ·  %2").arg(name, QCoreApplication::translate("RenderPanel", p.label)));
        it->setData(Qt::UserRole, qs(id));
        const bool sel = std::find(picked.begin(), picked.end(), id) != picked.end();
        if (it->isSelected() != sel) it->setSelected(sel);
    }
    syncing_ = wasSyncing;
}

void RenderPanel::bodiesPicked() {
    if (syncing_) return;
    std::vector<std::string> ids;
    for (int i = 0; i < bodies_->count(); ++i)
        if (bodies_->item(i)->isSelected()) ids.push_back(bodies_->item(i)->data(Qt::UserRole).toString().toStdString());
    syncing_ = true;
    if (host_.selectBodies) host_.selectBodies(ids);
    syncing_ = false;
    updateTarget();
}

void RenderPanel::applyColour(const QColor& color) {
    const auto ids = targets();
    for (const auto& id : ids) {
        const core::Json old = settings_["materials"].value(id, core::Json::object());
        std::string presetId = "plastic";
        if (old.is_object() && old.contains("preset") && old["preset"].is_string()) presetId = old["preset"].get<std::string>();
        settings_["materials"][id] = core::Json{{"preset", presetId}, {"color", color.name().toStdString()}};
    }
    pushSurfaces();
    writeSettings();
    updateTarget();
}

void RenderPanel::applyMaterial(const QString& presetId, std::vector<std::string> bodies, const QColor& color) {
    if (bodies.empty()) bodies = targets();
    for (const auto& id : bodies) {
        core::Json m{{"preset", presetId.toStdString()}};
        if (color.isValid()) m["color"] = color.name().toStdString();
        settings_["materials"][id] = m;
    }
    // Swatch icons follow the picked colour, so the panel shows what is applied.
    if (color.isValid())
        if (auto it = swatches_.find(presetId); it != swatches_.end())
            it->second->setIcon(QIcon(swatchPixmap(preset(presetId), color, 40)));
    pushSurfaces();
    writeSettings();
    updateTarget();
}

void RenderPanel::setEnvironment(const QString& id) {
    for (QAbstractButton* b : environments_->buttons()) b->setChecked(b->property("env").toString() == id);
    pushLook();
    writeSettings();
}

void RenderPanel::setQuality(int frames) {
    if (QAbstractButton* b = quality_->button(frames)) b->setChecked(true);
    pushLook();
    if (!loading_) writeSettings();
}

QImage RenderPanel::renderPicture(const QSize& size, int frames) {
    return viewport_->renderImage(size.width(), size.height(), frames);
}

void RenderPanel::savePicture() {
    QSize size = size_->currentData().toSize();
    if (!size.isValid()) size = viewport_->size() * viewport_->devicePixelRatioF();
    const QString name = host_.documentName ? host_.documentName() : tr("render");
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    QString path = QFileDialog::getSaveFileName(this, tr("Save Picture"), dir + "/" + name + ".png",
                                                tr("Pictures (*.png *.jpg)"));
    if (path.isEmpty()) return;
    const int frames = std::max(64, quality_->checkedId());
    QProgressDialog dlg(tr("Rendering %1 × %2...").arg(size.width()).arg(size.height()), tr("Stop"), 0, frames, this);
    dlg.setWindowModality(Qt::WindowModal);
    dlg.setMinimumDuration(0);
    QElapsedTimer t;
    t.start();
    const QImage img = viewport_->renderImage(size.width(), size.height(), frames, [&](int done) {
        if (done % 4 == 0) {
            dlg.setValue(done);
            QCoreApplication::processEvents();
        }
        return !dlg.wasCanceled();
    });
    dlg.close();
    if (img.isNull() || !img.save(path)) {
        QMessageBox::warning(this, tr("Save Picture"), tr("The picture could not be made or saved."));
        return;
    }
    status_->setText(tr("Saved %1 (%2 s)").arg(QDir::toNativeSeparators(path)).arg(t.elapsed() / 1000.0, 0, 'f', 1));
}

}  // namespace modeler::app
