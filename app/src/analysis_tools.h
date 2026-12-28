// The print check, the heat map, surface textures, colours and the
// Customize window, wired into the main window (main_window_analysis.cpp).
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/analysis/analysis.h"
#include "modeler/features/command_descriptor.h"
#include "modeler/print/profiles.h"

#include <AIS_InteractiveObject.hxx>
#include <TopoDS_Shape.hxx>

#include <QColor>
#include <QObject>
#include <QPointer>
#include <QPointF>

#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

class QAction;
namespace ads {
class CDockWidget;
}
class QMenu;
class QTimer;

namespace modeler::app {

class AnalysisPanel;
class BackgroundTask;
class CustomizeDialog;
class MainWindow;
class TexturePanel;

class AnalysisTools : public QObject {
    Q_OBJECT
public:
    using FaceRef = std::pair<std::string, std::string>;  // body id, face name

    explicit AnalysisTools(MainWindow* window);
    ~AnalysisTools() override;

    void init();
    void refreshed();  // after every MainWindow::refresh()
    void viewportMenu(QMenu& menu);

    // ----- Print check -----
    void showCheck(bool run);
    void runCheckNow();
    const analysis::Report& report() const { return report_; }
    bool hasReport() const { return haveReport_ && !reportStale_; }
    void applyFix(int issue, int alternative);  // alternative -2: open the main fix in the command panel
    // The plugin command that makes a feature fix in the command panel, or null.
    const features::CommandDescriptor* fixCommand(const analysis::Fix& fix) const;
    void setHeatMap(bool on, const std::string& checkId);
    void highlightIssue(int issue, bool go);
    AnalysisPanel* checkPanel() const { return panel_; }
    ads::CDockWidget* checkDock() const { return checkDock_; }

    // ----- Textures and colours -----
    void showTextures();
    void applyTexture(const std::vector<FaceRef>& faces, const nlohmann::json& params);
    void clearTexture(const std::vector<FaceRef>& faces);
    // An invalid colour removes the colour.
    void applyColor(const std::vector<FaceRef>& faces, const std::vector<std::string>& bodies, const QColor& color);
    TexturePanel* texturePanel() const { return texPanel_; }
    ads::CDockWidget* textureDock() const { return texDock_; }

    // ----- Customize -----
    CustomizeDialog* openCustomize(bool simple);
    CustomizeDialog* customizeDialog() const { return customize_; }
    std::set<std::string> customizable() const;
    void storeCustomizable(const std::set<std::string>& names);

    // Self-test helpers: waits until no check and no preview runs; false on timeout.
    bool waitIdle(int timeoutMs);
    // Sends a drag and drop of `payload` onto a point of the view.
    void simulateDrop(const QPointF& pos, const char* mime, const QByteArray& payload);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Effective {
        analysis::PrintSettings settings;
        QString printer;
        double profileNozzle = 0.4, profileOverhang = 45, profileMinWall = 0.8;
        bool nozzleSet = false, overhangSet = false, minWallSet = false;
    };
    Effective effectiveSettings() const;
    nlohmann::json analysisExtra() const;
    void writeAnalysisExtra(const nlohmann::json& extra, const QString& label);
    void scheduleCheck(int delayMs);
    bool checkWanted() const;
    void reportArrived(analysis::Report report);
    void updateCheckPanel();
    void rebuildHeat();
    void clearFocus();
    QString bodyName(const std::string& id) const;
    std::optional<std::string> restFaceFor(const std::string& bodyId, const analysis::Vec3& up) const;

    std::vector<FaceRef> pickedFaces() const;
    std::vector<std::string> pickedBodies() const;  // whole bodies picked
    void selectionChanged();
    void updateLooks();
    void updateTexturePreview();
    void updateTextureList();
    void updateDepthHandle();
    void textureParamsEdited(const nlohmann::json& params);
    void dropOn(const QPointF& pos, const QString& mime, const QByteArray& payload);
    void refreshIcons();

    MainWindow* w_;
    print::ProfileLibrary profiles_;  // until the Print tab has its own
    const print::ProfileLibrary& profiles() const;  // the Print tab's, so edits there count here

    // Print check.
    AnalysisPanel* panel_ = nullptr;
    ads::CDockWidget* checkDock_ = nullptr;
    BackgroundTask* checker_ = nullptr;
    QTimer* debounce_ = nullptr;
    QTimer* busyTick_ = nullptr;
    analysis::Report report_;
    bool haveReport_ = false;
    bool reportStale_ = true;
    std::string stateKey_;  // the design state the report belongs to
    std::string checkedKey_;
    bool heatOn_ = false;
    std::string heatCheck_;
    QString checkError_;

    // Textures and colours.
    TexturePanel* texPanel_ = nullptr;
    ads::CDockWidget* texDock_ = nullptr;
    BackgroundTask* texturer_ = nullptr;
    struct TexturedBody {
        TopoDS_Shape shape;
        std::string key;
        occ::handle<AIS_InteractiveObject> overlay;
        std::set<std::string> faces;  // hidden on the B-rep while the overlay draws them
        std::size_t triangles = 0;
    };
    std::map<std::string, TexturedBody> textured_;
    bool showTextures_ = true;
    QString textureWarnings_;
    QTimer* editTimer_ = nullptr;
    nlohmann::json editedParams_;
    bool depthHandle_ = false;
    std::string imageDir_;

    // Customize.
    QPointer<CustomizeDialog> customize_;
    QTimer* customizeFit_ = nullptr;  // the simple window refits its view when the values settle
    void fitCustomizeView();

    std::map<QString, QAction*> actions_;
};

}  // namespace modeler::app
