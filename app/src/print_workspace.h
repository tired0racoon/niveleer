// The print workspace (roadmap stage A): the Print tab of the toolbar, the
// print view in the main viewport (beds drawn to scale, bodies lying where
// they will be printed), the print panel on the right (profiles, plates,
// parts, filament estimate), exports, opening a plate in a slicer and the fit
// calibration. The layout itself is document data (extras key "print", see
// modeler/print/layout.h); everything here edits it through undo steps.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/print/print.h"

#include <QObject>
#include <QPointer>
#include <QString>

#include <gp_Trsf.hxx>

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

class QAction;
class QComboBox;
class QLabel;
class QMenu;
class QPushButton;
class QToolButton;
class QTreeWidget;
class QVariantAnimation;
class QWidget;

namespace modeler::app {

namespace ui {
class ChoiceCards;
class FigureView;
}  // namespace ui

class MainWindow;
struct SmokeKit;

class PrintWorkspace : public QObject {
    Q_OBJECT
public:
    explicit PrintWorkspace(MainWindow* window);
    ~PrintWorkspace() override;

    // ----- The print view -----
    bool active() const { return active_; }
    void setActive(bool on);
    // After every recompute (MainWindow::refresh): the plan follows the design.
    void designChanged();
    // The plan for the current design and layout (computed when needed).
    const print::PrintPlan& plan();
    int currentPlate() const { return plate_; }
    void setCurrentPlate(int plate);
    bool sideBySide() const { return sideBySide_; }
    void setSideBySide(bool on);

    // ----- Layout edits (each one undo step) -----
    void layFlatOnFace(const std::string& bodyId, const std::string& faceName);
    void setRestMode(const std::vector<std::string>& bodyIds, print::RestMode mode);
    void rotateBy(const std::vector<std::string>& bodyIds, double degrees);
    void setRotation(const std::string& bodyId, double degrees);
    void moveBy(const std::string& bodyId, double dx, double dy);  // view coordinates; pins the body
    void setExcluded(const std::vector<std::string>& bodyIds, bool excluded);
    void setPinned(const std::vector<std::string>& bodyIds, bool pinned);
    void moveToPlate(const std::vector<std::string>& bodyIds, int plate);
    void arrange(bool unpinAll);
    void setProfiles(const std::string& printerId, const std::string& materialId, const std::string& processId);
    void setLayFlatMode(bool on);
    bool layFlatMode() const { return layFlat_; }

    // ----- Profiles -----
    const print::ProfileLibrary& profiles() const { return profiles_; }
    void reloadProfiles();
    static QString userProfileDir();
    void showProfilesDialog();

    // ----- Export and slicers (print_export.cpp) -----
    struct ExportRequest {
        int plate = -1;           // -1: all plates
        bool separateFiles = false;
    };
    // Builds the export plan (fine mesh, face colours and textures) and writes
    // the files. Returns an error text, empty on success.
    QString exportThreeMf(const QString& path, const ExportRequest& r, std::vector<QString>* files = nullptr);
    QString exportStlZip(const QString& path, const ExportRequest& r);
    void exportThreeMfInteractive(const ExportRequest& r);
    void exportStlZipInteractive();
    // Writes the current plate to a temporary 3MF and opens it in a slicer
    // (the last used one when `slicerId` is empty). Returns the file written.
    QString openInSlicer(const QString& slicerId = {});
    void browseForSlicer();
    void updateSlicerActions();

    // ----- Fit calibration (print_export.cpp) -----
    void addCalibrationPiece();
    void askCalibrationResult();
    void applyFitClearance(double clearance);
    // The test piece's clearances in the current design (defaults without one).
    std::vector<double> calibrationClearances() const;

    void smoke(SmokeKit& kit);

private:
    friend class MainWindow;
    void createActions();
    void createToolbar();
    QWidget* createPanel();
    void updatePanel();
    void syncPartsSelection();  // the view's selection -> the parts list
    void updateActions();
    void pushView();               // placement, tints, beds and handles to the viewport
    void showBeds();
    void fitBeds();                // the camera on all beds shown
    void updateRotateHandle();
    void showContextMenu(const QPoint& globalPos);
    void selectionChanged();
    // Layout to edit: the plan's synced layout with the places filled in.
    print::PrintLayout editableLayout();
    void commit(const QString& label, const print::PrintLayout& layout);
    std::vector<std::string> selectedBodies() const;   // placed bodies of the selection
    std::vector<std::string> targetBodies() const;      // the selection, else every printable body
    gp_Trsf viewTransform(const print::PlannedBody& b) const;  // design -> view (plate offset included)
    double platePitch() const;     // distance between the beds side by side
    bool plateShown(int plate) const;
    std::set<std::string> overlapping() const;
    bool hasWarning(const print::PlannedBody& b) const;
    QStringList bodyWarnings(const print::PlannedBody& b) const;
    std::vector<kernel::Body> planBodies();  // detached copies of the design's bodies (cached)
    print::PrintPlan buildPlan(const print::PrintLayout& layout, double tessellation, bool rearrange);
    std::string planKey() const;
    void animateTo(const std::string& bodyId, const gp_Trsf& from);
    void dragPreview(const std::string& bodyId, double dx, double dy, bool finished);
    // A free spot for a body on a plate (the arrangement with the other parts fixed).
    std::optional<std::pair<int, print::Vec2>> freeSpot(const print::PrintLayout& layout, const std::string& bodyId,
                                                         int plate);
    void applyNewDocumentClearance();
    QString formatEstimate(const print::Estimate& e, bool withVolume) const;

    MainWindow* w_;
    print::ProfileLibrary profiles_;
    int profilesRevision_ = 0;
    print::PrintPlan plan_;
    std::string planKey_;
    bool planValid_ = false;
    struct CachedBody {
        const void* tshape = nullptr;
        TopLoc_Location location;
        kernel::Body copy;
    };
    std::map<std::string, CachedBody> detached_;
    bool active_ = false;
    bool sideBySide_ = true;
    int plate_ = 0;
    bool layFlat_ = false;
    int savedFilter_ = -1;
    std::string rotating_;  // body whose ring handle is being turned
    double rotateStart_ = 0;
    double lastRotateValue_ = 0;
    QPointer<QVariantAnimation> animation_;
    bool updatingPanel_ = false;
    std::string fitKey_;  // printer and plates the camera was fitted to
    std::uint64_t seenRevision_ = ~0ull;

    QWidget* panel_ = nullptr;
    QComboBox* printerBox_ = nullptr;
    QComboBox* materialBox_ = nullptr;
    QComboBox* processBox_ = nullptr;
    QLabel* plateLabel_ = nullptr;
    QToolButton* platePrev_ = nullptr;
    QToolButton* plateNext_ = nullptr;
    ui::ChoiceCards* plateView_ = nullptr;
    std::vector<ui::FigureView*> profilePictures_;
    QLabel* totals_[3] = {nullptr, nullptr, nullptr};  // mass, length, cost, each under its picture
    QTreeWidget* parts_ = nullptr;
    QLabel* estimate_ = nullptr;
    QLabel* warnings_ = nullptr;
    QLabel* hint_ = nullptr;
    QPushButton* slicerButton_ = nullptr;
    QMenu* slicerMenu_ = nullptr;
    QMenu* printerMenu_ = nullptr;
    QMenu* materialMenu_ = nullptr;
    QMenu* processMenu_ = nullptr;
    QMenu* platesMenu_ = nullptr;
};

}  // namespace modeler::app
