// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/document.h"
#include "modeler/features/command_descriptor.h"
#include "modeler/features/model.h"
#include "modeler/pluginhost/plugin_manager.h"

#include <QMainWindow>
#include <QPointer>

#include <gp_Trsf.hxx>
#include <gp_XYZ.hxx>

#include <atomic>
#include <functional>
#include <memory>
#include <map>
#include <optional>
#include <set>

class QAction;
class QActionGroup;
class QTabWidget;
class QDialog;
namespace ads {
class CDockWidget;
}
class QLabel;
class QMenu;

class QStackedWidget;
class QTimer;
class QToolBar;
class QToolButton;
class QTreeWidget;

namespace modeler::assist {
class LiveServer;
class Extension;
}

namespace modeler::app {

class CommandPanel;
struct CommandTab;
class DockLayout;
class TimelineList;
class SketchEditor;
class RenderPanel;
class ProjectPanel;
class SketchPanel;
class Viewport;
struct PickedItem;
struct SmokeKit;
struct PreviewLook;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    // `modeler --render design.mdl picture.png [samples] [preset[:#colour]]`.
    void dressAllBodies(const QString& material);
    int renderToFile(const QString& design, const QString& picture, int samples, const QString& material);
    // `--render-set design outDir [scene] [frames] [material]`: publication pictures (render_set.h).
    int renderSetToFiles(const QString& design, const QString& outDir, const QString& scene, int frames,
                         const QString& material = {}, bool edgeLines = false);
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    bool openFile(const QString& path);

    // Scripted, non-interactive exercise of the UI (modeling commands, selection,
    // navigation, views). Returns the number of failures; used by `--smoke-test`.
    int runSmokeTest();
    // Scripted teapot build recorded to <outDir>/teapot.avi (see demo_teapot.cpp).
    int runTeapotDemo(const QString& outDir);
    // Teapot built with sketches, revolve, sweep, loft and shell (demo_teapot2.cpp).
    int runTeapot2Demo(const QString& outDir);
    int runTeapot3Demo(const QString& outDir);
    int runPrintDemo(const QString& outDir, const QString& designPath = {});  // demo_print.cpp

    QString toolbarTabTitle(const QString& tab) const;  // "Print" -> its name on screen
    const features::CommandRegistry& commands() const { return commands_; }

protected:
    void closeEvent(QCloseEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    QMenu* createPopupMenu() override;  // the panels, never the toolbar

private:
    // UI construction
    void createActions();
    void createToolbar();
    void createDocks();
    // ----- [U1 interface] (private) -----
    void initInterface();               // called once from the constructor, after the docks
    void smokeInterface(SmokeKit& kit);
    void smokePanels(SmokeKit& kit);     // smoke_panels.cpp
    struct Interface;                   // widgets and state of the interface polish (main_window_ui.cpp)
    Interface* ui_ = nullptr;           // a child QObject, made by createToolbar()
    // The toolbar tabs and the menu bar, both made from one table
    // (command_layout.cpp). A command is an action in actions_; its place is
    // in the table, its icon has the same key.
    QList<CommandTab> commandLayout() const;
    QString commandCaption(const QString& key) const;  // a short name for its button, or empty
    void rebuildCommandBars();  // after commands came or went
    void buildMenus(const QList<CommandTab>& tabs);
    void fillTabMenu(QMenu* menu, const CommandTab& tab);
    QList<QAction*> layoutActions(const QStringList& keys) const;  // those that exist
    QString commandPlace(QAction* action) const;                   // "Print › Check"
    int ribbonIndex(const QString& tab) const;                     // -1: no such tab
    void showRibbonTab(const QString& tab);
    void queueRibbonRefresh();
    bool ribbonQueued_ = false;
    QMenu* sketchMenu_ = nullptr;
    void smokeCommandBars(SmokeKit& kit);
    QWidget* createBrowser();   // filter field and tree with an eye on every row
    void applyBrowserFilter();
    void sketchSessionChanged(bool active);
    // Hides groups whose commands are all hidden and tabs left without a
    // group (the Sketch tab shows only while a sketch is edited), and fits
    // the groups into the width.
    void refreshRibbonTabs();
    // Finish and Cancel at the right end of the tab row while a sketch, a
    // command or render mode is active. A panel of a package placed in the
    // right dock gets them too when its page widget has the dynamic
    // properties "modeFinishAction", "modeCancelAction" (QAction*, as
    // QObject*) and "modeTitle".
    void updateModeBar();
    void updateAiButton();  // the button of the assistant's panel, once that exists
    void layoutCorner();    // what stands right of the tabs, for the width of the window
    // ----- end [U1] -----

    // State -> UI
    void refresh();
    void rebuildBrowser();
    void rebuildTimeline();
    void updateActions();
    // ----- [U2 print workspace] (private) -----
    void initPrintWorkspace();
    void smokePrint(SmokeKit& kit);
    // Called by refresh() after the recompute: the print plan follows the
    // design (new bodies get a free spot) and the print view is redrawn.
    void updatePrintPlan();
    class PrintWorkspace* print_ = nullptr;  // print_workspace.cpp: the Print tab, view and panel
    friend class PrintWorkspace;
    // ----- end [U2] -----
    void updateTitle();
    void showSelectionInfo();

    // Commands
    void newDocument();
    void openDocument();
    bool saveDocument();
    bool saveDocumentAs();
    // Projects (main_window_project.cpp): designs with saved versions in a folder.
    void openDesign(const QString& designId, int version);
    void newProjectDesign();
    bool saveProjectVersion();
    bool addToProject();
    void loadDocument(const core::Document& loaded);
    QString currentDesignName() const;
    void exportDocument();
    void showRender();      // render mode on and off (the Render command)
    void enterRender();
    void leaveRender();
    void showPlugins();     // the plugin manager
    void showSettings();    // the application settings dialog
    void pluginsChanged();  // switched, installed or removed: update menus, remember the choice
    static QString userPluginDir();
    void createPrimitive(const std::string& type);
    void createCombine(const std::string& operation);
    void createSplit();
    void createEdgeFeature(const std::string& type);
    // Commands added with sketches and solid features (main_window_sketch.cpp).
    void createFeature(const std::string& type);
    void createSketch();
    void startSketchEditing(const std::string& featureId, const std::string& plane, const core::Json& offset);
    void finishSketch();
    void cancelSketch();
    bool sketchActive() const;
    void renameBody(const std::string& bodyId);
    void setSection(int axis);
    void refreshSceneExtras();  // sketches and construction planes in the view
    QString objectName(const std::string& id) const;  // body, sketch or plane name
    void hideConsumedSketches(const core::Json& params);
    void importDocument();
    bool importFromFile(const QString& path);
    void editFeature(const std::string& featureId);
    void editParameters();
    void showTimelineMenu(const QPoint& pos);
    void showBrowserMenu(const QPoint& pos);
    void showViewportMenu(const QPoint& globalPos);
    void setLanguage(const QString& code);
    void about();

    // The command panel: one create/edit command at a time, with live preview.
    void startCommand(const std::string& type, const core::Json& params, const std::string& featureId);
    void schedulePreview();
    void updatePreview();
    void acceptCommand();
    void endCommand();
    bool commandActive() const;

    struct Trial {
        QString error;
        std::vector<kernel::Body> bodies;
        std::optional<kernel::Frame> plane;  // a plane command: where the plane lands
        std::string featureId;
    };
    // Evaluates `params` for a feature on a scratch copy of the document.
    Trial runTrial(const std::string& featureId, const std::string& type, const core::Json& params) const;
    // Fillet or chamfer too large: the largest size that builds (bisection).
    std::optional<double> largestWorkingSize(const core::Json& params);
    void showTangentChain(const core::Json& params, bool say);  // edges a fillet follows besides the picked ones
    static std::map<std::string, std::vector<std::string>> edgesByBody(const core::Json& params);
    struct {
        std::string key;     // command and parameters other than the size
        double failing = 0;  // the size that failed
        std::optional<double> most;
    } largestCache_;
    // Drag handles in the viewport for the lengths of the active command.
    void updateHandles();
    void showPointMarker(const std::optional<gp_XYZ>& at);  // the point of a point command, while it runs
    // The plane of a plane command, or the one that cuts, while it runs; size 0: about the model's.
    void showPlanePreview(const std::optional<kernel::Frame>& f, double size = 0);
    // main_window_preview.cpp: what a running command shows besides its arrows.
    void showCommandGuides(const core::Json& params);  // cutting and mirror planes, axes
    PreviewLook previewLook(const core::Json& params, const std::string& featureId) const;
    void centreCutOnTarget();        // Split: the plane goes into a body picked later
    bool planeMissesTarget(const core::Json& params) const;
    std::string onlyBody() const;    // the id of the visible body when there is exactly one
    void smokePreviews(SmokeKit& kit);
    std::optional<kernel::Frame> cmdPlane_;
    std::optional<double> evalLength(const std::string& text) const;
    std::optional<double> evalNumber(const std::string& text) const;
    std::optional<double> evalAngleDeg(const std::string& text) const;  // degrees
    // Centre of the bounding box of bodies and half its diagonal.
    std::optional<std::pair<gp_XYZ, double>> bodiesCentre(const std::vector<std::string>& ids,
                                                           const features::ModelState* in = nullptr) const;
    // Move, while it runs (main_window_handles.cpp).
    struct MoveState {
        std::optional<gp_Trsf> previewAt;   // where the bodies of the preview were made
        gp_Trsf sketchesAt;                 // where the shown sketches already are (editing a move)
        std::vector<std::string> sketches;  // the sketches that go along
        std::string bodies;                 // the picked bodies the turn centre was placed for
        core::Json pivot;                   // ... and that centre
        std::string plane;                  // the square, or the plane of a pulled body, while it drags
        std::string turnKey;                // the arc that drags; the turn when it was grabbed, in degrees
        gp_XYZ turnAxis;
        double turnAngle = 0, turnFrom = 0, turnNow = 0;
    } move_;
    std::optional<gp_Trsf> moveTransform(const core::Json& params) const;
    std::vector<std::string> sketchesOfBodies(const std::vector<std::string>& bodies) const;
    void addMovedSketches(core::Json& params);  // fills params["sketches"]
    void centreTurnOnBodies();                  // the turn centre follows bodies picked later
    void movePreviewed(const core::Json& params);
    void dragMove();                            // a step of the mouse: shifts the preview, computes nothing
    void turnBodies(const std::string& key, double degrees);
    void showMovePlane();
    // Writes a dragged handle value into its panel field.
    void applyHandleValue(const std::string& key, double value);
    std::map<std::string, std::function<void(double)>> handleSetters_;

    // The right-hand panel when no command runs: what is selected and the
    // commands that apply to it (several items at once where they can).
    QWidget* createSelectionPanel();
    void updateSelectionPanel();
    void showIdlePanel();
    // The current selection sorted by what each item is, so that every command
    // can take what it needs from it ("everything has context").
    struct SelectionContext {
        std::vector<PickedItem> bodies, faces, edges, profiles, curves, planes, axes, points;
        std::vector<std::string> bodyIds;  // picked bodies, else the bodies of the picked faces and edges
        std::size_t count = 0;
        // Reference strings as features take them: "<owner>|<name>" or an id.
        static std::string ref(const PickedItem& p);
    };
    SelectionContext selectionContext() const;
    // Edges of the picked edges and of the picked faces (all their edges), as references.
    std::vector<std::string> contextEdges(const SelectionContext& c) const;
    // A plane reference from a picked plane or flat face, or empty.
    std::string contextPlane(const SelectionContext& c) const;
    // An axis reference from a picked axis, straight edge or sketch line, or empty.
    std::string contextAxis(const SelectionContext& c) const;
    std::vector<QString> actionsForSelection() const;
    void removeSelectedBodies();
    QWidget* selectionPanel_ = nullptr;
    class SelectionPanel* selectionPage_ = nullptr;  // selection_panel.h, inside selectionPanel_

    bool confirmDiscard();
    void setModified(bool m);
    void runCommand(const QString& label, const std::function<void()>& mutate);

    core::Document doc_;
    core::UndoStack undo_{doc_};
    features::FeatureRegistry registry_ = features::FeatureRegistry::withBuiltins();
    features::Model model_{doc_, registry_};
    // Commands described as data: the built-in printing packages and plugins (SDK v4).
    // Declared before plugins_, which takes its commands back when it is destroyed.
    features::CommandRegistry commands_;
    pluginhost::PluginManager plugins_;
    QTabWidget* ribbon_ = nullptr;
    RenderPanel* renderPanel_ = nullptr;
    std::set<std::string> hidden_;
    QString filePath_;
    ProjectPanel* projectPanel_ = nullptr;
    QString designId_;      // the design of the open project shown in the window; empty: none
    int designVersion_ = 0;  // its version; 0 = not saved yet
    bool modified_ = false;
    bool interactive_ = true;  // false during the smoke test: no message boxes

    struct ActiveCommand {
        std::string type;
        std::string featureId;  // empty when creating
        QString label;
        std::string cutTarget;  // Split: the body the plane was placed for
    } cmd_;
    bool syncingSelection_ = false;
    struct SketchSession {
        bool active = false;
        std::string featureId;  // empty for a new sketch
        std::string plane;
        core::Json offset;
        bool aligned = true;  // axes follow the world (see kernel::alignedFrame)
        QString label;
    } sketchSession_;
    SketchEditor* sketchEditor_ = nullptr;
    SketchPanel* sketchPanel_ = nullptr;
    DockLayout* docks_ = nullptr;        // every panel around the view (dock_layout.h)
    bool layoutReady_ = false;
    QStackedWidget* dockStack_ = nullptr;
    bool sectionFlip_ = false;

    Viewport* viewport_ = nullptr;
    CommandPanel* panel_ = nullptr;
    // ----- [U3a generated commands] (private) -----
    void initGeneratedCommands();
    void generatedCommandsChanged();      // after plugins changed: commands came or went
    void smokeCommands(SmokeKit& kit);
    // The toolbar action of a descriptor command: starts it filled from the selection.
    void runGeneratedCommand(const std::string& id);
    void startGeneratedCommand(const features::CommandDescriptor& d, const core::Json& params,
                               const std::string& featureId);
    // Editing a feature made by a descriptor command: true when handled here
    // (also when it cannot be edited because its plugin is missing).
    bool editGeneratedFeature(const std::string& featureId);
    // Name of a new feature of a descriptor command; empty for other types.
    std::string generatedFeatureName(const std::string& type) const;
    const features::CommandDescriptor* activeDescriptor() const;  // of the running command, or null
    const features::CommandDescriptor* descriptorForType(const std::string& featureType) const;
    void generatedPreviewResult(const Trial& t);  // from updatePreview: what the preview made
    // Where a placed generator sits: the picked flat face, its frame (z = the
    // outward normal, x and y as the generators lay them out, origin = the
    // position or the face centre).
    struct GenPlacement {
        std::string bodyId, faceName, faceKey, pointKey;
        TopoDS_Shape face;
        kernel::Frame frame;
        gp_XYZ centre;  // area centre of the face
    };
    std::optional<GenPlacement> generatedPlacement(const core::Json& params) const;
    void setGeneratedPosition(const gp_XYZ& p, bool snap);  // writes the position field
    template <class AddLength, class AddAngle>  // main_window_handles.cpp, from updateHandles
    void addDescriptorArrows(const features::CommandDescriptor& d, const core::Json& params, AddLength& add,
                             AddAngle& addAngle);
    std::optional<features::CommandDescriptor> genActive_;
    bool genReady_ = false;                // initGeneratedCommands ran
    std::vector<QString> genActionKeys_;   // "cmd:<id>" in actions_
    std::vector<std::string> genHandleKeys_;  // arrows shown for the running command
    bool genCuts_ = false;                 // the running command removes material from the face's body
    std::shared_ptr<class ViewportTool> genTool_;  // clicks and drags on the face (position)
    // ----- end [U3a] -----
    ads::CDockWidget* panelDock_ = nullptr;
    QTimer* previewTimer_ = nullptr;
    QTreeWidget* browser_ = nullptr;
    TimelineList* timeline_ = nullptr;
    QLabel* navHint_ = nullptr;
    QActionGroup* filterGroup_ = nullptr;
    std::map<QString, QAction*> actions_;
    QAction* undoAct_ = nullptr;
    QAction* redoAct_ = nullptr;
    // ----- [U3b analyzer, textures, colours] (private) -----
    void initAnalysisTools();
    void smokeAnalysis(SmokeKit& kit);
    // The print check, textures, colours and Customize (analysis_tools.h).
    class AnalysisTools* analysis_ = nullptr;
    friend class AnalysisTools;
    void analysisRefreshed();                    // end of refresh(): the design may have changed
    void analysisViewportMenu(QWidget* menu);    // entries of the view's context menu (a QMenu)
    std::set<std::string> customizableNames() const;            // parameters marked for Customize
    void storeCustomizable(const std::set<std::string>& names);  // inside the parameters undo step

public:
    // `niveleer --customize design.mdl`: only the Customize window, for people
    // who do not use CAD. Returns false when the design cannot be opened.
    bool runCustomizer(const QString& design);

private:
    // ----- AI assistants (main_window_assistant.cpp) -----
    // The live link: niveleer-cli and MCP clients on this computer work with the
    // open design; their edits are undo steps named "AI: ...".
    void initAssistant();                       // from the constructor
    void setAssistantEnabled(bool on);          // remembered in the settings
    void stopAssistant();
    void showAssistantDialog();
    QDialog* createAssistantDialog();  // smoke test: shown without exec
    std::string assistantRequest(const std::string& line);  // GUI thread
    void smokeAssistant(SmokeKit& kit);
    // The hidden set follows the design's "hidden" extra when it is opened and
    // when an assistant's edit of it is made, undone or redone (called by refresh()).
    void syncHidden();
    // The design as it is saved: with what is hidden now.
    core::Document documentToSave() const;
    int hiddenStep_ = -1;               // HiddenState::step last taken; -1: take it anew
    core::Json renderShown_;            // the "render" extra the render panel last read
    std::unique_ptr<assist::Extension> assistSettings_;  // looks, print, render, publishing for assistants
    std::unique_ptr<assist::LiveServer> live_;
    std::shared_ptr<std::atomic<bool>> liveStopping_ = std::make_shared<std::atomic<bool>>(false);
    QString liveError_;
    QToolButton* liveBadge_ = nullptr;
    std::function<std::string(const std::string&)> makeLiveHandler(bool chat = false);  // requests -> GUI thread
    friend class AssistantWorkspace;

    // ----- AI chat (ai_window.cpp, ai_chat.h) -----
    // A panel where the user's own coding assistant works with this window.
    void initAiChat();                    // from the constructor: the panel and its actions
    void showAiChat();
    QString selectionPromptText() const;  // "Selection: f1.b1|f1:zmax face (plane, +Z, ...). "
    QString chatSelectionLabel() const;   // the same for the user: "Face of Bracket"
    QString chatLiveEndpoint();           // this window's own link for the chat, started on demand
    bool showReference(const QString& ref);  // selects "f1|f1:zmax" or shows the step "f3"; false: not there
    // What an edit did, in words, for its card in the chat.
    struct AiChange describeChange(const core::Document& before, const core::Document& after, const QString& label) const;
    void smokeAiChat(SmokeKit& kit);
    class AiChat* aiChat_ = nullptr;
    ads::CDockWidget* aiChatDock_ = nullptr;
    std::unique_ptr<assist::LiveServer> chatLive_;
    bool chatRequest_ = false;            // the request being served came from the chat
    // ----- end [U3b] -----

    // ----- Publishing (main_window_publish.cpp, publish_panel.cpp) -----
    void initPublish();                 // from the constructor: the panel, its dock, menu and toolbar entries
    void showPublishPanel();
    void publishRefreshed();            // end of refresh(): the panel follows the document
    // After an import: "where is this part from?" (skippable, remembered).
    void askProvenance(const QString& path, const std::vector<std::string>& featureIds,
                       const std::vector<std::string>& names);
    void smokePublish(SmokeKit& kit);
    class PublishPanel* publish_ = nullptr;
    ads::CDockWidget* publishDock_ = nullptr;
    friend class PublishPanel;
    // ----- end publishing -----
};

}  // namespace modeler::app
