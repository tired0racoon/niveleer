// The print check panel: what the analyzer found, grouped by check, with a
// Fix button per issue, the checks switched on and off, the thresholds from
// the printer profile (with overrides), and the heat map switch and legend.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/analysis/analysis.h"

#include <QIcon>
#include <QWidget>

#include <functional>
#include <map>
#include <set>
#include <optional>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace modeler::app {

class HeatLegend;

class AnalysisPanel : public QWidget {
    Q_OBJECT
public:
    struct CheckInfo {
        std::string id;
        bool enabled = true;
    };
    // The values the checks use and where they come from.
    struct Thresholds {
        QString printer;  // profile name
        double nozzle = 0.4, overhang = 45, minWall = 0.8;                       // in effect
        double profileNozzle = 0.4, profileOverhang = 45, profileMinWall = 0.8;  // from the profile
        bool nozzleSet = false, overhangSet = false, minWallSet = false;         // overridden in the design
    };

    explicit AnalysisPanel(QWidget* parent = nullptr);

    void setChecks(const std::vector<CheckInfo>& checks);
    void setThresholds(const Thresholds& t);
    void setBusy(bool busy, qint64 elapsedMs);
    void setStale();  // the design changed; a new check is on its way
    // Shows a report; `bodyName` gives the names of bodies by id.
    void setReport(const analysis::Report& report, const std::function<QString(const std::string&)>& bodyName);
    void setError(const QString& text);
    // Which fixes can open in the command panel to be adjusted before they are
    // made (a plugin command takes them); those get "Adjust first..." in their menu.
    void setAdjustable(std::function<bool(const analysis::Fix&)> can) { adjustable_ = std::move(can); }
    // Heat map: which checks have one, which is shown, and its legend.
    void setHeatChecks(const std::vector<std::string>& ids);
    void setHeatMap(bool on, const std::string& checkId);
    void setLegend(const QString& hot, const QString& fine);
    std::string heatCheck() const;
    bool heatMapOn() const;

    QTreeWidget* issueTree() const { return tree_; }
    // The tree item of an issue (index into the report's issues), or null.
    QTreeWidgetItem* issueItem(int index) const;
    QPushButton* runButton() const { return run_; }

    // User-facing texts for the analyzer's ids (translated).
    static QString checkName(const std::string& id);
    static QString checkDescription(const std::string& id);
    static QString issueText(const analysis::Issue& issue);
    static QString fixText(const analysis::Fix& fix);
    static QIcon severityIcon(analysis::Severity s);
    static QIcon okIcon();

signals:
    void runRequested();
    void checkToggled(const std::string& id, bool on);
    // nullopt: back to the printer profile's value.
    void thresholdsEdited(std::optional<double> nozzle, std::optional<double> overhang, std::optional<double> minWall);
    void issueHovered(int index);  // -1: none
    void issueActivated(int index);
    // alternative -1: the main fix; -2: the main fix opened in the command panel to adjust first
    void fixRequested(int index, int alternative);
    void heatMapChanged(bool on, const std::string& checkId);
    void closeRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void rebuild();
    void emitThresholds();

    std::function<bool(const analysis::Fix&)> adjustable_;
    QLabel* status_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* run_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QCheckBox* heatOn_ = nullptr;
    QComboBox* heatCheck_ = nullptr;
    HeatLegend* legend_ = nullptr;
    QLabel* printer_ = nullptr;
    QDoubleSpinBox* nozzle_ = nullptr;
    QDoubleSpinBox* overhang_ = nullptr;
    QDoubleSpinBox* minWall_ = nullptr;
    QToolButton* resetNozzle_ = nullptr;
    QToolButton* resetOverhang_ = nullptr;
    QToolButton* resetMinWall_ = nullptr;
    bool syncing_ = false;
    Thresholds thresholds_;
    std::vector<CheckInfo> checks_;
    struct Row {
        analysis::Issue issue;
        QString body;
    };
    std::vector<Row> rows_;  // in report order
    std::vector<std::string> ran_;
    std::map<std::string, std::string> failures_;
    bool haveReport_ = false;
    int hovered_ = -1;
    std::set<std::string> collapsed_;  // checks the user folded
};

}  // namespace modeler::app
