// Publishing a design on 3D model catalogues from the window (libs/publish):
//
//  - PublishPanel: the publication panel (File > Publish...). The site, the
//    listing fields, the pictures (renders in a demo scene and photos of the
//    print), where the imported parts come from, the live check and the
//    package build.
//  - UploadHelper: after a build, the site's upload page, every field with a
//    Copy button in the site's order and the files to drag onto the form.
//  - ProvenanceDialog: "Where is this part from?" after an import, and for
//    editing a part's source later.
//
// Nothing is uploaded from here: the user fills the site's form in the browser.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/publish/publish.h"

#include "panel_kit.h"

#include <QDialog>
#include <QListWidget>
#include <QPointer>
#include <QWidget>

#include <atomic>
#include <memory>
#include <optional>
#include <vector>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTabWidget;
class QTimer;
class QTreeWidget;
class QVBoxLayout;

namespace modeler::app {

class BackgroundTask;

// Fills a host made with ui::wrapping() with what a licence allows, picture and words.
void showRights(QWidget* host, const QList<std::pair<ui::Figure, QString>>& rights);

// A site text from its target file in the language of the interface: the
// target's "i18n" entry for that language ("ru"), else the English text.
// key: "notes", "rules" (with index), "licenseNote", "paidNote", "filesNote",
// "maxFileNote", "fields.<field>".
QString publishSiteText(const publish::Target& target, const char* key, const std::string& english, int index = -1);
// A finding of the check in plain words of the interface language: the
// headline and the sentence with its values (from Issue::args).
QString publishIssueHeadline(const publish::Issue& issue);
QString publishIssueText(const publish::Issue& issue);
// The site form's field in the interface language ("title" -> "Title").
QString publishFieldName(const std::string& key);
// A step of the package build ("stl", "variant", ...), for the progress bar.
QString publishStepText(const std::string& step, const std::string& detail);

// A known source in a few words for lists ("Own work", "Catalogue remix"), translated where generic.
QString publishSourceShortName(const publish::KnownSource& source);
class MainWindow;

// "Where is this part from?": source, address, author, licence and how the
// design uses the part. One dialog fills one or more provenance entries (the
// bodies of one imported file share their source).
class ProvenanceDialog final : public QDialog {
    Q_OBJECT
public:
    // `onImport`: worded for a fresh import, with Skip and "don't ask again".
    ProvenanceDialog(const publish::ProvenanceEntry& entry, bool onImport, QWidget* parent = nullptr);
    publish::ProvenanceEntry entry() const;  // the entry as filled in (ids kept from the one given)
    bool dontAskAgain() const;
    // For the self-test: choose a source and licence as a click would.
    void setSource(const QString& id);
    void setLicense(const QString& id);
    void setUrl(const QString& url);
    void setAuthor(const QString& author);
    void setUsage(const QString& usage);

private:
    void updateTerms();
    publish::ProvenanceEntry base_;
    QComboBox* source_ = nullptr;
    QLineEdit* other_ = nullptr;
    QLineEdit* title_ = nullptr;
    QLineEdit* url_ = nullptr;
    QLineEdit* author_ = nullptr;
    QComboBox* license_ = nullptr;
    QLabel* terms_ = nullptr;
    ui::ChoiceCards* usage_ = nullptr;
    QWidget* rights_ = nullptr;
    QCheckBox* dontAsk_ = nullptr;
};

// A list whose rows can be dragged out of the program as files (onto a
// browser's upload form).
class FileDragList final : public QListWidget {
    Q_OBJECT
public:
    explicit FileDragList(QWidget* parent = nullptr);
    static constexpr int PathRole = Qt::UserRole + 1;

protected:
    QMimeData* mimeData(const QList<QListWidgetItem*>& items) const override;
    QStringList mimeTypes() const override;
};

class UploadHelper final : public QDialog {
    Q_OBJECT
public:
    UploadHelper(const publish::Target& target, const publish::PackageResult& result, QWidget* parent = nullptr);
    int fieldCount() const { return fields_; }
    int fileCount() const;
    FileDragList* files() const { return files_; }

private:
    FileDragList* files_ = nullptr;
    int fields_ = 0;
};

class PublishPanel final : public QWidget {
    Q_OBJECT
public:
    explicit PublishPanel(MainWindow* w, QWidget* parent = nullptr);
    ~PublishPanel() override;

    // The document changed (refresh, undo, another design): reload unless the
    // change was this panel's own edit.
    void documentChanged();
    // Shown: read the document; hidden: write pending edits.
    void activate();
    void flush();  // writes pending edits into the document now

    // Tabs: "listing", "pictures", "sources", "check".
    void showTab(const QString& id);
    QString currentTab() const;

    // ----- for the self-test and the other commands -----
    QString targetId() const { return target_; }
    void setTarget(const QString& id);
    // title, summary, description, tags, author, assembly, category, license
    void setFieldText(const QString& key, const QString& value);
    void draftDescription();
    void addVariant(const QString& name, const QString& parameter, const QString& value);
    struct RenderOptions {
        QString scene;   // a scene id or "studio"
        QSize size{1920, 1440};
        int passes = 256;
        bool turntable = false;
        int turntableFrames = 48;
        int turntableSamples = 24;
        QSize turntableSize{960, 720};
    };
    // Renders the set (blocking, with progress in the panel); false when it failed or was stopped.
    bool makeRenders(const RenderOptions& options);
    void addPhotos(const QStringList& files);
    int imageCount(const QString& kind = {}) const;
    void setCover(int row);
    publish::CheckReport check();         // runs the check now
    void startBuild(const QString& outDir, bool zip);
    bool building() const;
    void stopBuild();  // the Stop button: the build ends after its current step
    int mediaCount() const { return int(media_.size()); }
    const std::optional<publish::PackageResult>& lastResult() const { return result_; }
    UploadHelper* createUploadHelper();  // null before a successful build
    void showUploadHelper();
    // Asks where an imported part is from (the import dialog's later twin).
    bool editSource(int index);

signals:
    void built(bool ok);

private:
    struct Image {
        QString path;
        QString kind;  // cover, view, orientation, photo, turntable
        QString caption;
    };

    // Document <-> panel
    void load();                       // reads the listing and the panel's state
    void fill();                       // puts listing_ into the widgets
    void scheduleCommit();             // an edit: write it after a pause
    void commit();                     // writes the listing and the panel's state, one undo step
    void readWidgets();                // widgets -> listing_
    publish::Json appState() const;    // target, images, output folder
    QString documentPath() const;
    QString baseFolder() const;        // where renders and packages go by default
    const publish::Target* target() const;

    // Sections
    QWidget* createListingPage();
    QWidget* createPicturesPage();
    QWidget* createSourcesPage();
    QWidget* createCheckPage();
    void updateRules();       // the site's rules summary
    void updateLicenseText();
    void updateCounters();
    void updateTagSuggestions();
    void fillVariants();
    void showVariant(int row);
    void fillImages();
    void imagesReordered();
    void updateImageRules();
    void fillSources();
    void scheduleCheck();
    void showReport(const publish::CheckReport& report);
    void fixIssue(const publish::Issue& issue);
    std::vector<publish::ImageInput> imageInputs() const;
    void browseOutput();
    void buildFinished(std::shared_ptr<publish::PackageResult> result);
    void setSources(const std::vector<publish::ProvenanceEntry>& entries, const QString& label);

    MainWindow* w_;
    publish::Listing listing_;
    std::vector<Image> images_;
    std::vector<Image> media_;  // the turntable video and GIF (kinds turntable-video, turntable-gif)
    void updateMedia();
    QLabel* mediaLabel_ = nullptr;
    QPushButton* cancelBuild_ = nullptr;
    std::shared_ptr<std::atomic<bool>> stopBuild_;
    QString target_ = QStringLiteral("printables");
    QString outDir_;
    bool zip_ = true;
    bool loading_ = false;
    bool writing_ = false;
    bool dirty_ = false;
    bool loaded_ = false;
    bool stopRender_ = false;
    bool rendering_ = false;

    QTimer* commitTimer_ = nullptr;
    QTimer* checkTimer_ = nullptr;
    QTabWidget* tabs_ = nullptr;
    QComboBox* targetBox_ = nullptr;
    QLabel* rules_ = nullptr;
    QPushButton* status_ = nullptr;

    // Listing
    QLineEdit* title_ = nullptr;
    QLabel* titleCount_ = nullptr;
    QPlainTextEdit* summary_ = nullptr;
    QLabel* summaryCount_ = nullptr;
    QPlainTextEdit* description_ = nullptr;
    QLineEdit* tags_ = nullptr;
    QWidget* tagSuggestions_ = nullptr;
    QComboBox* category_ = nullptr;
    QLineEdit* siteCategory_ = nullptr;
    QComboBox* license_ = nullptr;
    QWidget* licenseRights_ = nullptr;
    QLabel* licenseText_ = nullptr;
    QLineEdit* author_ = nullptr;
    QComboBox* material_ = nullptr;
    QDoubleSpinBox* layer_ = nullptr;
    QSpinBox* perimeters_ = nullptr;
    QSpinBox* infill_ = nullptr;
    QAbstractButton* supports_ = nullptr;
    QLineEdit* supportsWhere_ = nullptr;
    QDoubleSpinBox* nozzle_ = nullptr;
    QLineEdit* printer_ = nullptr;
    QLineEdit* orientation_ = nullptr;
    QListWidget* variants_ = nullptr;
    QWidget* variantEditor_ = nullptr;
    QLineEdit* variantName_ = nullptr;
    QVBoxLayout* variantRows_ = nullptr;
    QPlainTextEdit* assembly_ = nullptr;
    QCheckBox* ai_ = nullptr;
    QCheckBox* paid_ = nullptr;
    QDoubleSpinBox* price_ = nullptr;
    QLineEdit* currency_ = nullptr;

    // Pictures
    QButtonGroup* scenes_ = nullptr;
    QComboBox* sizeBox_ = nullptr;
    ui::ChoiceCards* quality_ = nullptr;
    QAbstractButton* turntable_ = nullptr;
    QPushButton* renderButton_ = nullptr;
    QPushButton* stopButton_ = nullptr;
    QProgressBar* renderProgress_ = nullptr;
    QListWidget* images_w_ = nullptr;
    QLabel* imageRules_ = nullptr;

    // Sources
    QTreeWidget* sources_ = nullptr;

    // Check and build
    QWidget* issues_ = nullptr;
    QVBoxLayout* issuesLayout_ = nullptr;
    QLineEdit* outEdit_ = nullptr;
    QCheckBox* zipBox_ = nullptr;
    QPushButton* buildButton_ = nullptr;
    QProgressBar* buildProgress_ = nullptr;
    QLabel* buildResult_ = nullptr;
    QPushButton* openFolder_ = nullptr;
    QPushButton* uploadButton_ = nullptr;

    BackgroundTask* builder_ = nullptr;
    std::optional<publish::PackageResult> result_;
    QPointer<UploadHelper> helper_;
};

}  // namespace modeler::app
