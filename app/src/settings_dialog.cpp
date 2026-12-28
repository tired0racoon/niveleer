#include "settings_dialog.h"

#include "panel_figures.h"
#include "theme.h"
#include "viewport.h"

#include <QAction>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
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
    return s;
}

// The drawing beside a slider follows it.
modeler::app::ui::Figure figure(const char* key, const QSlider* slider) {
    return modeler::app::ui::figures::value("view", key, [slider](const std::string&) { return std::optional<double>(slider->value()); });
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
    auto* tabs = new QTabWidget(this);
    tabs->addTab(createViewPage(), tr("View"));
    tabs->addTab(createMousePage(), tr("Mouse"));
    tabs->addTab(createInterfacePage(), tr("Interface"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QPushButton* defaults = buttons->addButton(tr("Restore Defaults"), QDialogButtonBox::ResetRole);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    connect(defaults, &QPushButton::clicked, this, &SettingsDialog::restoreDefaults);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tabs);
    layout->addWidget(buttons);
    load();
    resize(480, sizeHint().height());

    // Menu toggles while the dialog is open keep it in step.
    connect(perspective_, &QAction::toggled, this, [this](bool on) {
        projection_->setCurrent(on ? "perspective" : "parallel");
        fovField_->setEnabled(on);
    });
    connect(freeOrbit_, &QAction::toggled, this, [this](bool on) { orbit_->setCurrent(on ? "free" : "turntable"); });
    connect(grid_, &QAction::toggled, gridBox_, &ui::ChoiceCard::setChecked);
}

QWidget* SettingsDialog::createViewPage() {
    auto* page = new QWidget;
    auto* v = ui::column(page);
    v->addWidget(ui::sectionTitle(tr("Projection")));
    projection_ = new ui::ChoiceCards(page);
    projection_->add("perspective", tr("Perspective"), ui::figures::picture("perspective"), tr("Far things look smaller, as to the eye"));
    projection_->add("parallel", tr("Parallel"), ui::figures::picture("parallel"), tr("Parallel lines stay parallel, as on a drawing"));
    v->addWidget(projection_);
    connect(projection_, &ui::ChoiceCards::chosen, this, [this](const QString& id) { perspective_->setChecked(id == "perspective"); });
    fov_ = makeSlider(8, 60);
    fov_->setObjectName("fieldOfView");
    fov_->setToolTip(tr("A narrow angle looks like a long lens: shapes keep their proportions and the top of "
                        "a part seen from the side stays hidden. A wide angle exaggerates depth."));
    fovLabel_ = new QLabel;
    fovField_ = new ui::FigureField(tr("Field of view"), figure("fov", fov_), ui::sliderRow(fov_, fovLabel_), page);
    v->addWidget(fovField_);
    connect(fov_, &QSlider::valueChanged, this, [this](int value) {
        updateFovLabel();
        fovField_->figure()->update();
        if (loading_) return;
        QSettings().setValue("view/fov", value);
        viewport_->setFieldOfView(value);
    });

    v->addWidget(ui::sectionTitle(tr("Orbit")));
    orbit_ = new ui::ChoiceCards(page);
    orbit_->add("turntable", tr("Turntable"), ui::figures::picture("turntable"), tr("The floor stays level"));
    orbit_->add("free", tr("Free"), ui::figures::picture("free"), tr("Rotate around the screen axes"));
    v->addWidget(orbit_);
    connect(orbit_, &ui::ChoiceCards::chosen, this, [this](const QString& id) { freeOrbit_->setChecked(id == "free"); });

    v->addWidget(ui::sectionTitle(tr("Show")));
    auto* shown = new ui::ChoiceCards(page);
    shown->setExclusive(false);
    gridBox_ = shown->add("grid", tr("Ground grid"), ui::figures::picture("grid"));
    v->addWidget(shown);
    connect(gridBox_, &ui::ChoiceCard::toggled, this, [this](bool on) {
        if (!loading_ && grid_->isChecked() != on) grid_->setChecked(on);
    });
    v->addStretch(1);
    return page;
}

QWidget* SettingsDialog::createMousePage() {
    auto* page = new QWidget;
    auto* v = ui::column(page);
    v->addWidget(ui::sectionTitle(tr("Rolling the wheel forward")));
    wheel_ = new ui::ChoiceCards(page);
    wheel_->add("in", tr("Zooms in"), ui::figures::picture("wheel-in"));
    wheel_->add("out", tr("Zooms out"), ui::figures::picture("wheel-out"));
    v->addWidget(wheel_);
    v->addWidget(ui::sectionTitle(tr("Zoom towards")));
    zoomTarget_ = new ui::ChoiceCards(page);
    zoomTarget_->add("cursor", tr("The cursor"), ui::figures::picture("zoom-cursor"));
    zoomTarget_->add("centre", tr("The middle"), ui::figures::picture("zoom-centre"), tr("The middle of the view"));
    v->addWidget(zoomTarget_);
    for (auto* cards : {wheel_, zoomTarget_}) connect(cards, &ui::ChoiceCards::chosen, this, &SettingsDialog::applyMouse);

    v->addWidget(ui::sectionTitle(tr("Speed")));
    zoomSpeed_ = makeSlider(20, 300);
    zoomLabel_ = new QLabel;
    auto* zoom = new ui::FigureField(tr("Wheel zoom"), figure("zoomSpeed", zoomSpeed_), ui::sliderRow(zoomSpeed_, zoomLabel_), page);
    v->addWidget(zoom);
    orbitSpeed_ = makeSlider(20, 300);
    orbitLabel_ = new QLabel;
    auto* orbit = new ui::FigureField(tr("Orbit"), figure("orbitSpeed", orbitSpeed_), ui::sliderRow(orbitSpeed_, orbitLabel_), page);
    v->addWidget(orbit);
    connect(zoomSpeed_, &QSlider::valueChanged, zoom->figure(), qOverload<>(&QWidget::update));
    connect(orbitSpeed_, &QSlider::valueChanged, orbit->figure(), qOverload<>(&QWidget::update));
    for (QSlider* s : {zoomSpeed_, orbitSpeed_}) connect(s, &QSlider::valueChanged, this, &SettingsDialog::applyMouse);
    v->addWidget(ui::note(tr("Right button or Shift+middle button orbits, middle button pans, the wheel zooms.")));
    v->addStretch(1);
    return page;
}

QWidget* SettingsDialog::createInterfacePage() {
    auto* page = new QWidget;
    auto* v = ui::column(page);
    v->addWidget(ui::sectionTitle(tr("Theme")));
    theme_ = new ui::ChoiceCards(page);
    theme_->setObjectName("theme");
    theme_->add("system", tr("As the system"), ui::figures::picture("theme-system"));
    theme_->add("light", tr("Light"), ui::figures::picture("theme-light"));
    theme_->add("dark", tr("Dark"), ui::figures::picture("theme-dark"));
    v->addWidget(theme_);
    connect(theme_, &ui::ChoiceCards::chosen, this, [](const QString& id) {
        theme::setMode(id == "light" ? theme::Mode::Light : id == "dark" ? theme::Mode::Dark : theme::Mode::System);
    });

    v->addWidget(ui::sectionTitle(tr("Language")));
    language_ = new QComboBox;
    language_->addItem(tr("System default"), "auto");
    language_->addItem("English", "en");
    language_->addItem(QString::fromUtf8("Русский"), "ru");
    v->addWidget(language_, 0, Qt::AlignLeft);
    languageNote_ = ui::note(tr("The language changes after restarting Niveleer."));
    languageNote_->hide();
    v->addWidget(languageNote_);
    connect(language_, &QComboBox::currentIndexChanged, this, [this] {
        if (loading_) return;
        QSettings().setValue("language", language_->currentData().toString());
        languageNote_->show();
    });

    v->addWidget(ui::sectionTitle(tr("At start-up")));
    auto* start = new ui::ChoiceCards(page);
    start->setExclusive(false);
    splash_ = start->add("splash", tr("Splash screen"), ui::figures::picture("splash"));
    v->addWidget(start);
    connect(splash_, &ui::ChoiceCard::toggled, this, [this](bool on) {
        if (!loading_) QSettings().setValue("ui/splash", on);
    });
    v->addStretch(1);
    return page;
}

void SettingsDialog::load() {
    loading_ = true;
    QSettings s;
    projection_->setCurrent(perspective_->isChecked() ? "perspective" : "parallel");
    fovField_->setEnabled(perspective_->isChecked());
    fov_->setValue(int(std::lround(storedFieldOfView())));
    orbit_->setCurrent(freeOrbit_->isChecked() ? "free" : "turntable");
    gridBox_->setChecked(grid_->isChecked());
    zoomSpeed_->setValue(int(std::lround(s.value("mouse/zoomSpeed", 1.0).toDouble() * 100)));
    wheel_->setCurrent(s.value("mouse/invertZoom", false).toBool() ? "out" : "in");
    zoomTarget_->setCurrent(s.value("mouse/zoomAtCursor", true).toBool() ? "cursor" : "centre");
    orbitSpeed_->setValue(int(std::lround(s.value("mouse/orbitSpeed", 1.0).toDouble() * 100)));
    const int lang = language_->findData(s.value("language", "auto").toString());
    language_->setCurrentIndex(lang < 0 ? 0 : lang);
    splash_->setChecked(s.value("ui/splash", true).toBool());
    const theme::Mode mode = theme::storedMode();
    theme_->setCurrent(mode == theme::Mode::Light ? "light" : mode == theme::Mode::Dark ? "dark" : "system");
    updateFovLabel();
    zoomLabel_->setText(QString("%1 %").arg(zoomSpeed_->value()));
    orbitLabel_->setText(QString("%1 %").arg(orbitSpeed_->value()));
    loading_ = false;
}

void SettingsDialog::updateFovLabel() {
    const int v = fov_->value();
    fovLabel_->setText(tr("%1°, a %2 mm lens").arg(v).arg(lensMillimetres(v)));
}

void SettingsDialog::applyMouse() {
    zoomLabel_->setText(QString("%1 %").arg(zoomSpeed_->value()));
    orbitLabel_->setText(QString("%1 %").arg(orbitSpeed_->value()));
    if (loading_) return;
    QSettings s;
    s.setValue("mouse/zoomSpeed", zoomSpeed_->value() / 100.0);
    s.setValue("mouse/invertZoom", wheel_->current() == "out");
    s.setValue("mouse/zoomAtCursor", zoomTarget_->current() == "cursor");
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
