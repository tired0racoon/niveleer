#include "settings_dialog.h"
#include "theme.h"

#include "viewport.h"

#include <QAction>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSlider>
#include <QTabWidget>
#include <QVBoxLayout>

#include <cmath>
#include <numbers>

namespace {

constexpr double kDefaultFov = 20.0;

// Focal length of a full-frame (24 mm high) camera lens with this vertical
// field of view: a familiar way to say how strong the perspective is.
int lensMillimetres(double fovDeg) {
    return int(std::lround(12.0 / std::tan(fovDeg * std::numbers::pi / 360.0)));
}

QSlider* makeSlider(int min, int max) {
    auto* s = new QSlider(Qt::Horizontal);
    s->setRange(min, max);
    s->setMinimumWidth(220);
    return s;
}

QWidget* row(QWidget* a, QWidget* b) {
    auto* w = new QWidget;
    auto* l = new QHBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);
    l->addWidget(a, 1);
    l->addWidget(b);
    return w;
}

QLabel* hint(const QString& text) {
    auto* l = new QLabel(text);
    l->setWordWrap(true);
    modeler::app::theme::style(l, "color: {muted};");
    return l;
}

}  // namespace

namespace modeler::app {

double SettingsDialog::storedFieldOfView() { return QSettings().value("view/fov", kDefaultFov).toDouble(); }

void SettingsDialog::applyStored(Viewport* viewport) {
    QSettings s;
    viewport->setFieldOfView(storedFieldOfView());
    viewport->setNavigationFeel(s.value("mouse/zoomSpeed", 1.0).toDouble(), s.value("mouse/invertZoom", false).toBool(),
                                s.value("mouse/zoomAtCursor", true).toBool(), s.value("mouse/orbitSpeed", 1.0).toDouble());
}

SettingsDialog::SettingsDialog(Viewport* viewport, QAction* perspective, QAction* freeOrbit, QAction* grid,
                               QWidget* parent)
    : QDialog(parent), viewport_(viewport), perspective_(perspective), freeOrbit_(freeOrbit), grid_(grid) {
    setWindowTitle(tr("Settings"));
    setObjectName("settingsDialog");
    auto* tabs = new QTabWidget;

    // ----- View -----
    auto* view = new QWidget;
    auto* viewLayout = new QVBoxLayout(view);

    auto* projBox = new QGroupBox(tr("Projection"));
    auto* projForm = new QFormLayout(projBox);
    persp_ = new QRadioButton(tr("Perspective"));
    parallel_ = new QRadioButton(tr("Parallel (orthographic)"));
    auto* projGroup = new QButtonGroup(this);
    projGroup->addButton(persp_);
    projGroup->addButton(parallel_);
    auto* projRow = new QWidget;
    auto* projRowLayout = new QHBoxLayout(projRow);
    projRowLayout->setContentsMargins(0, 0, 0, 0);
    projRowLayout->addWidget(persp_);
    projRowLayout->addWidget(parallel_);
    projRowLayout->addStretch();
    projForm->addRow(projRow);
    fov_ = makeSlider(8, 60);
    fov_->setObjectName("fieldOfView");
    fovLabel_ = new QLabel;
    fovLabel_->setMinimumWidth(150);
    projForm->addRow(tr("Field of view:"), row(fov_, fovLabel_));
    projForm->addRow(hint(tr("A narrow angle looks like a long lens: shapes keep their proportions and the top of "
                             "a part seen from the side stays hidden. A wide angle exaggerates depth.")));
    viewLayout->addWidget(projBox);

    auto* orbitBox = new QGroupBox(tr("Orbit"));
    auto* orbitLayout = new QVBoxLayout(orbitBox);
    turntable_ = new QRadioButton(tr("Turntable: the floor stays level"));
    free_ = new QRadioButton(tr("Free: rotate around the screen axes"));
    auto* orbitGroup = new QButtonGroup(this);
    orbitGroup->addButton(turntable_);
    orbitGroup->addButton(free_);
    orbitLayout->addWidget(turntable_);
    orbitLayout->addWidget(free_);
    viewLayout->addWidget(orbitBox);

    gridBox_ = new QCheckBox(tr("Show the ground grid"));
    viewLayout->addWidget(gridBox_);
    viewLayout->addStretch();
    tabs->addTab(view, tr("View"));

    // ----- Mouse -----
    auto* mouse = new QWidget;
    auto* mouseForm = new QFormLayout(mouse);
    zoomSpeed_ = makeSlider(20, 300);
    zoomLabel_ = new QLabel;
    zoomLabel_->setMinimumWidth(50);
    mouseForm->addRow(tr("Wheel zoom speed:"), row(zoomSpeed_, zoomLabel_));
    invertZoom_ = new QCheckBox(tr("Invert the wheel: roll forward to zoom out"));
    mouseForm->addRow(invertZoom_);
    zoomAtCursor_ = new QCheckBox(tr("Zoom towards the cursor (otherwise towards the view centre)"));
    mouseForm->addRow(zoomAtCursor_);
    orbitSpeed_ = makeSlider(20, 300);
    orbitLabel_ = new QLabel;
    orbitLabel_->setMinimumWidth(50);
    mouseForm->addRow(tr("Orbit speed:"), row(orbitSpeed_, orbitLabel_));
    mouseForm->addRow(hint(tr("Right button or Shift+middle button orbits, middle button pans, the wheel zooms.")));
    tabs->addTab(mouse, tr("Mouse"));

    // ----- Interface -----
    auto* ui = new QWidget;
    auto* uiForm = new QFormLayout(ui);
    language_ = new QComboBox;
    language_->addItem(tr("System default"), "auto");
    language_->addItem("English", "en");
    language_->addItem(QString::fromUtf8("Русский"), "ru");
    uiForm->addRow(tr("Language:"), language_);
    languageNote_ = hint(tr("The language changes after restarting Niveleer."));
    languageNote_->hide();
    uiForm->addRow(languageNote_);
    theme_ = new QComboBox;
    theme_->setObjectName("theme");
    theme_->addItem(tr("Same as the system"), "system");
    theme_->addItem(tr("Light"), "light");
    theme_->addItem(tr("Dark"), "dark");
    uiForm->addRow(tr("Theme:"), theme_);
    splash_ = new QCheckBox(tr("Show the splash screen at start-up"));
    uiForm->addRow(splash_);
    tabs->addTab(ui, tr("Interface"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QPushButton* defaults = buttons->addButton(tr("Restore Defaults"), QDialogButtonBox::ResetRole);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    connect(defaults, &QPushButton::clicked, this, &SettingsDialog::restoreDefaults);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tabs);
    layout->addWidget(buttons);

    load();

    connect(persp_, &QRadioButton::toggled, this, [this](bool on) {
        fov_->setEnabled(on);
        if (!loading_ && perspective_->isChecked() != on) perspective_->setChecked(on);
    });
    connect(fov_, &QSlider::valueChanged, this, [this](int v) {
        updateFovLabel();
        if (loading_) return;
        QSettings().setValue("view/fov", v);
        viewport_->setFieldOfView(v);
    });
    connect(turntable_, &QRadioButton::toggled, this, [this](bool on) {
        if (!loading_ && freeOrbit_->isChecked() == on) freeOrbit_->setChecked(!on);
    });
    connect(gridBox_, &QCheckBox::toggled, this, [this](bool on) {
        if (!loading_ && grid_->isChecked() != on) grid_->setChecked(on);
    });
    for (QSlider* s : {zoomSpeed_, orbitSpeed_}) connect(s, &QSlider::valueChanged, this, &SettingsDialog::applyMouse);
    for (QCheckBox* c : {invertZoom_, zoomAtCursor_}) connect(c, &QCheckBox::toggled, this, &SettingsDialog::applyMouse);
    connect(language_, &QComboBox::currentIndexChanged, this, [this] {
        if (loading_) return;
        QSettings().setValue("language", language_->currentData().toString());
        languageNote_->show();
    });
    connect(theme_, &QComboBox::currentIndexChanged, this, [this] {
        if (loading_) return;
        const QString v = theme_->currentData().toString();
        theme::setMode(v == "light" ? theme::Mode::Light : v == "dark" ? theme::Mode::Dark : theme::Mode::System);
    });
    connect(splash_, &QCheckBox::toggled, this, [this](bool on) {
        if (!loading_) QSettings().setValue("ui/splash", on);
    });
    // Menu toggles while the dialog is open keep it in step.
    connect(perspective_, &QAction::toggled, this, [this](bool on) { (on ? persp_ : parallel_)->setChecked(true); });
    connect(freeOrbit_, &QAction::toggled, this, [this](bool on) { (on ? free_ : turntable_)->setChecked(true); });
    connect(grid_, &QAction::toggled, gridBox_, &QCheckBox::setChecked);
}

void SettingsDialog::load() {
    loading_ = true;
    QSettings s;
    (perspective_->isChecked() ? persp_ : parallel_)->setChecked(true);
    fov_->setEnabled(perspective_->isChecked());
    fov_->setValue(int(std::lround(storedFieldOfView())));
    (freeOrbit_->isChecked() ? free_ : turntable_)->setChecked(true);
    gridBox_->setChecked(grid_->isChecked());
    zoomSpeed_->setValue(int(std::lround(s.value("mouse/zoomSpeed", 1.0).toDouble() * 100)));
    invertZoom_->setChecked(s.value("mouse/invertZoom", false).toBool());
    zoomAtCursor_->setChecked(s.value("mouse/zoomAtCursor", true).toBool());
    orbitSpeed_->setValue(int(std::lround(s.value("mouse/orbitSpeed", 1.0).toDouble() * 100)));
    const int lang = language_->findData(s.value("language", "auto").toString());
    language_->setCurrentIndex(lang < 0 ? 0 : lang);
    splash_->setChecked(s.value("ui/splash", true).toBool());
    const theme::Mode mode = theme::storedMode();
    theme_->setCurrentIndex(mode == theme::Mode::Light ? 1 : mode == theme::Mode::Dark ? 2 : 0);
    updateFovLabel();
    zoomLabel_->setText(QString("%1%").arg(zoomSpeed_->value()));
    orbitLabel_->setText(QString("%1%").arg(orbitSpeed_->value()));
    loading_ = false;
}

void SettingsDialog::updateFovLabel() {
    const int v = fov_->value();
    fovLabel_->setText(tr("%1° (like a %2 mm lens)").arg(v).arg(lensMillimetres(v)));
}

void SettingsDialog::applyMouse() {
    zoomLabel_->setText(QString("%1%").arg(zoomSpeed_->value()));
    orbitLabel_->setText(QString("%1%").arg(orbitSpeed_->value()));
    if (loading_) return;
    QSettings s;
    s.setValue("mouse/zoomSpeed", zoomSpeed_->value() / 100.0);
    s.setValue("mouse/invertZoom", invertZoom_->isChecked());
    s.setValue("mouse/zoomAtCursor", zoomAtCursor_->isChecked());
    s.setValue("mouse/orbitSpeed", orbitSpeed_->value() / 100.0);
    applyStored(viewport_);
}

void SettingsDialog::setFieldOfView(int degrees) { fov_->setValue(degrees); }

void SettingsDialog::restoreDefaults() {
    QSettings s;
    for (const char* key : {"view/fov", "mouse/zoomSpeed", "mouse/invertZoom", "mouse/zoomAtCursor", "mouse/orbitSpeed",
                            "ui/splash"})
        s.remove(key);
    theme::setMode(theme::Mode::System);
    perspective_->setChecked(true);
    freeOrbit_->setChecked(false);
    grid_->setChecked(true);
    applyStored(viewport_);
    load();
}

}  // namespace modeler::app
