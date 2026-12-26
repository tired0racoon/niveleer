// Docked, non-modal editor for the command being created or edited. The form
// is built from the feature's JSON parameters, so plugin features get a panel
// without extra UI code. Fields that reference geometry (bodies, edges) are
// filled by clicking in the viewport; the owner shows a live preview whenever
// paramsChanged() fires.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/document.h"
#include "viewport.h"

#include <QWidget>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

class QFormLayout;
class QScrollArea;
class QLabel;
class QLineEdit;
class QSlider;
class QToolButton;

namespace modeler::app {

class CommandPanel : public QWidget {
    Q_OBJECT
public:
    // What a geometry field accepts from the viewport.
    enum class Pick { None, Body, Bodies, Edges, Faces, Profiles, Curves, Axis, Plane, Target, Point };

    // Buttons for a choice parameter (e.g. operation: new / join / cut).
    struct Choice {
        std::string value;
        QString label;
        QString icon;
    };
    void setChoices(std::map<std::string, std::vector<Choice>> choices) { choices_ = std::move(choices); }

    explicit CommandPanel(QWidget* parent = nullptr);

    // Maps body ids to user-visible names for the pick fields.
    void setBodyNamer(std::function<QString(const std::string&)> namer) { bodyName_ = std::move(namer); }

    void start(const QString& title, const QIcon& icon, const QString& hint, const core::Json& params);
    void stop();
    bool isActive() const { return active_; }

    // The edited parameters; on a malformed entry returns false and sets `error`.
    bool currentParams(core::Json& out, QString& error) const;

    // Result of the latest preview: empty for success, otherwise the reason.
    QString statusText() const;
    // Label of the first geometry field that still needs a pick, or empty.
    QString missingPick() const;
    void setStatus(const QString& error, bool isError = true);

    // Geometry picking. The active field receives viewport selections.
    Pick activePick() const;
    void applySelection(const std::vector<PickedItem>& selection);
    std::vector<PickedItem> selectionForActiveField() const;

    static QString labelFor(const std::string& key);
    // Numeric value of an expression in mm, or nullopt when it does not
    // evaluate (used by sliders, +/- buttons and the viewport handles).
    void setEvaluator(std::function<std::optional<double>(const QString&)> eval) { evaluate_ = std::move(eval); }
    // Length fields (width, height, radius, ...): read and set in mm.
    bool hasLength(const std::string& key) const { return lengths_.count(key) != 0; }
    std::optional<double> lengthValue(const std::string& key) const;
    void setLengthValue(const std::string& key, double mm);
    // Plain text entry, as if typed (demos and tests). Vector fields take a
    // component index 0..2.
    bool setFieldText(const std::string& key, const QString& text, bool focus = true);
    // True when the field being picked takes several items.
    bool activePickIsMulti() const;
    bool setVectorText(const std::string& key, int component, const QString& text);

private slots:
    void updateRowVisibility();

signals:
    void paramsChanged();
    void pickFieldActivated(modeler::app::CommandPanel::Pick kind);
    void accepted();
    void cancelled();

public slots:
    void acceptCommand();
    void cancelCommand();

private:
    struct PickField {
        std::string key;
        Pick kind = Pick::None;
        QToolButton* button = nullptr;
        core::Json value;  // string (body id) or array of strings
    };

    void clearForm();
    struct LengthField {
        QLineEdit* edit = nullptr;
        QSlider* slider = nullptr;
        double max = 100.0;  // slider range in mm
    };
    QWidget* makeLengthEditor(const std::string& key, const QString& text);
    void stepLength(const std::string& key, int direction);
    void syncSlider(const std::string& key);
    bool eventFilter(QObject* watched, QEvent* event) override;

    bool isOptionalPick(const std::string& key) const;
    void elidePickText(QToolButton* b);
    void activatePickField(int index);
    void refreshPickButton(PickField& f);
    void advanceToEmptyPickField();
    void setPickValue(int index, const core::Json& value);

    QLabel* title_ = nullptr;
    QLabel* iconLabel_ = nullptr;
    QLabel* hint_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    QWidget* formHost_ = nullptr;
    QFormLayout* form_ = nullptr;
    QLabel* status_ = nullptr;

    bool active_ = false;
    core::Json original_;
    std::map<std::string, QWidget*> editors_;            // plain values
    std::map<std::string, std::vector<QLineEdit*>> vectors_;  // [x, y, z]
    std::vector<PickField> picks_;
    int activePick_ = -1;
    std::string edgeBody_;  // body the picked edges or faces belong to
    std::map<std::string, std::vector<Choice>> choices_;
    std::function<QString(const std::string&)> bodyName_;
    std::function<std::optional<double>(const QString&)> evaluate_;
    std::map<std::string, LengthField> lengths_;
    bool syncing_ = false;
};

}  // namespace modeler::app
