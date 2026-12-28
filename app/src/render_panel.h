// The render panel: turns the view into a live, photo-like picture (path tracing
// on the graphics card) and sets it up by mouse: material swatches that are
// clicked for the picked bodies or dragged onto a body, light presets, light
// turn and brightness, floor, quality, and saving the picture. A demo scene
// (desk, workbench, kitchen table, walls) shows the part at its true size
// with size references; the model is placed by picking its bottom face and
// dragging it.
// SPDX-License-Identifier: MIT
#pragma once

#include "viewport.h"

#include "modeler/core/document.h"

#include <QColor>
#include <QWidget>

#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

class QButtonGroup;
class QAbstractButton;
class QComboBox;
class QLabel;
class QListWidget;
class QProgressBar;
class QSlider;
class QPushButton;
class QToolButton;

namespace modeler::app {

class RenderPanel final : public QWidget {
    Q_OBJECT
public:
    struct Host {
        std::function<core::Json()> load;  // settings kept with the design
        std::function<void(const core::Json&)> save;
        std::function<std::vector<std::pair<std::string, QString>>()> bodies;  // visible: id, name
        std::function<std::vector<std::string>()> selectedBodies;
        // Picks these bodies in the view (the panel's body list drives the selection).
        std::function<void(const std::vector<std::string>&)> selectBodies;
        std::function<QString()> documentName;
    };
    RenderPanel(Viewport* viewport, Host host, QWidget* parent = nullptr);

    // Reads the design's settings and gives them to the view (on entering render mode).
    void activate();
    void refreshBodies();     // the model changed
    void selectionChanged();  // bodies picked in the view
    // Gives the bodies a material preset ("plastic", "steel", ...); an invalid
    // colour keeps the preset's own. No bodies: the picked ones, or all.
    void applyMaterial(const QString& preset, std::vector<std::string> bodies, const QColor& color = {});
    void setEnvironment(const QString& id);
    void setQuality(int frames);
    // A new colour for the targets, each keeping its own material.
    void applyColour(const QColor& color);
    // Renders the view off screen and returns the picture (also used by --render).
    QImage renderPicture(const QSize& size, int frames);

    // Demo scene: an id from render_scenes.h, or empty for the studio. Also
    // picks the scene's light.
    void setScene(const QString& id);
    QString scene() const { return scene_; }
    void setReferences(bool on);
    // Where the model stands in the scene (kept with the design).
    void setPlacement(const Viewport::ScenePlacement& p);
    const Viewport::ScenePlacement& placement() const { return placement_; }
    // The next click on a flat face of the model chooses its bottom (or back) side.
    void pickSide();
    Viewport* viewport() const { return viewport_; }

    static Viewport::SurfaceLook surface(const QString& preset, const QColor& color);
    static QStringList presets();
    static QString materialName(const QString& preset);
    static QPixmap materialPicture(const QString& preset, const QColor& color, int size);

signals:
    void closeRequested();

private:
    void writeSettings();
    void pushLook();
    void pushSurfaces();
    void updateTarget();
    void savePicture();
    std::vector<std::string> targets() const;
    // The body list: one row per visible body with its material; its
    // selection is the view's selection (several rows: several bodies at once).
    void fillBodies();
    void bodiesPicked();
    QListWidget* bodies_ = nullptr;
    bool syncing_ = false;

    Viewport* viewport_;
    Host host_;
    core::Json settings_ = core::Json::object();
    QLabel* status_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QLabel* target_ = nullptr;
    QButtonGroup* environments_ = nullptr;
    QSlider* turn_ = nullptr;
    QAbstractButton* edges_ = nullptr;
    QSlider* exposure_ = nullptr;
    QAbstractButton* floor_ = nullptr;
    QButtonGroup* quality_ = nullptr;
    QComboBox* size_ = nullptr;
    std::map<QString, QToolButton*> swatches_;
    QButtonGroup* scenes_ = nullptr;
    QAbstractButton* references_ = nullptr;
    QPushButton* pick_ = nullptr;
    QLabel* sceneHint_ = nullptr;
    QSlider* placeTurn_ = nullptr;
    QWidget* placeRow_ = nullptr;
    QString scene_;
    Viewport::ScenePlacement placement_;
    void updateSceneControls();
    bool loading_ = false;
};

}  // namespace modeler::app
