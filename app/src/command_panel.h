// Docked, non-modal editor for the command being created or edited. The form
// is built from the feature's JSON parameters, so plugin features get a panel
// without extra UI code. Fields that reference geometry (bodies, edges) are
// filled by clicking in the viewport; the owner shows a live preview whenever
// paramsChanged() fires.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/document.h"
#include "param_diagram.h"
#include "viewport.h"

#include <QWidget>

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

class QAbstractSpinBox;
class QScrollArea;
class QVBoxLayout;
class QLabel;
class QLineEdit;
class QSlider;
class QToolButton;

namespace modeler::app {

namespace ui {
class FoldSection;
class HelpText;
}  // namespace ui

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
    // The feature type of the next start(): chooses the drawings beside the fields.
    void setCommandType(std::string type) { commandType_ = std::move(type); }
    // The keys whose fields show a drawing (tests).
    std::vector<std::string> diagramKeys() const;
    // Numbers, points and short choices of the form without a picture of their
    // own (tests): every built-in field has one.
    std::vector<std::string> keysWithoutDrawing() const;
    int formMinimumWidth() const;  // of the rows; a panel is at least 300 px wide
    static constexpr int kMaxCards = 6;  // a choice of more options is a list

    // Generic mode: a field described as data (features::CommandInput of a
    // command descriptor) instead of guessed from its key. Texts are already
    // translated.
    struct FieldSpec {
        enum class Kind { Length, Angle, Integer, Number, Choice, Flag, Text, Face, Edge, Body, Point, Plane };
        std::string key;
        Kind kind = Kind::Length;
        QString label, tooltip;
        std::optional<double> min, max;
        std::vector<Choice> choices;  // Choice only
        bool multiple = false;        // Face, Edge, Body, Point: several items
        bool optional = false;        // may stay empty (the feature uses its default)
        std::string visibleKey, visibleValue;  // shown only while another field has this value
    };
    // The next start() builds the form from these fields, in this order. Params
    // the fields do not cover are kept as they are (fixed params).
    void setFieldSpecs(std::vector<FieldSpec> specs) { pendingSpecs_ = std::move(specs); }
    bool genericMode() const { return !specs_.empty(); }
    const FieldSpec* fieldSpec(const std::string& key) const;
    // Replaces the title, icon and hint of the running command.
    void setHeader(const QString& title, const QIcon& icon, const QString& hint);
    // Point fields of the generic mode ([x, y, z] in mm): read, set and, for
    // fields of several points, add and clear.
    std::optional<std::array<double, 3>> pointValue(const std::string& key) const;
    void setPointValue(const std::string& key, const std::array<double, 3>& mm);
    void clearPointValue(const std::string& key);
    bool pointListAdding(const std::string& key) const;  // the "add with clicks" button is down
    void addPointToList(const std::string& key, const std::array<double, 3>& mm);
    int pointListSize(const std::string& key) const;
    // Angle fields (degrees): the evaluator gives degrees for an expression.
    void setAngleEvaluator(std::function<std::optional<double>(const QString&)> eval) { evaluateAngle_ = std::move(eval); }
    bool hasAngle(const std::string& key) const;
    // Integer and Number fields: set as if typed.
    bool setNumberValue(const std::string& key, double value);
    bool setChoiceValue(const std::string& key, const std::string& value);
    bool setFlagValue(const std::string& key, bool on);
    // The text of a pick field's button (tests).
    QString pickText(const std::string& key) const;
    // Whether the row of a field is shown (generic mode: visibleWhen).
    bool isFieldVisible(const std::string& key) const;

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
    void stopped();  // the form was cleared: the command ended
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
        bool single = false;  // generic mode: one face or edge, kept as a string
    };

    void clearForm();
    struct LengthField {
        QLineEdit* edit = nullptr;
        QSlider* slider = nullptr;
        double max = 100.0;  // slider range in mm (degrees for angles)
        double lo = 0.0;     // slider start
        bool angle = false;  // degrees instead of millimetres
        bool fixedRange = false;  // the range comes from the descriptor
        bool plain = false;       // a number without a unit
        bool whole = false;       // a count
        bool bothWays = false;    // below zero too (an offset)
        std::optional<double> ceiling;  // the slider never goes further
    };
    static const LengthField* numberKind(const std::string& key, const core::Json& value);
    static QString formatValue(const LengthField& f, double v);

    // The form (command_panel_form.cpp): one row per field.
    enum class RowKind { Plain, Length, Angle, Count, Point };  // the ones with a drawing after Plain
    struct Row {
        std::string key;
        QWidget* widget = nullptr;
        bool more = false;      // under "More"
        bool measured = false;  // a number or a point: shows a drawing
    };
    void addRow(const std::string& key, const QString& caption, const QString& tooltip, QWidget* editor,
                RowKind kind = RowKind::Plain);
    void showRows(const std::function<bool(const std::string&)>& visible);
    QWidget* makeChoiceEditor(const std::string& key, const std::vector<Choice>& options, const std::string& current,
                              const QString& tooltip);
    QWidget* makeVectorEditor(const std::string& key, const std::array<QString, 3>& values, const QString& tooltip, bool optional);
    QWidget* makeLengthEditor(const std::string& key, const QString& text, const LengthField& kind);
    QWidget* makeSpinEditor(QAbstractSpinBox* box);
    static QToolButton* stepButton(QWidget* host, bool up);
    void setHint(const QString& hint);
    // Generic mode (command_panel_generic.cpp).
    void buildGenericForm(const core::Json& params);
    QWidget* makePickButton(PickField& pf);
    bool currentGenericParams(core::Json& out, QString& error) const;
    void updateGenericVisibility();
    std::string fieldText(const std::string& key) const;  // the value as visibleWhen compares it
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
    ui::HelpText* hint_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    QWidget* formHost_ = nullptr;
    QVBoxLayout* form_ = nullptr;
    ui::FoldSection* more_ = nullptr;
    std::vector<Row> rows_;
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
    std::string commandType_;
    diagrams::Values diagramValues_;
    // Generic mode
    std::vector<FieldSpec> pendingSpecs_, specs_;
    std::function<std::optional<double>(const QString&)> evaluateAngle_;
    struct PointList {
        QLabel* label = nullptr;
        QToolButton* add = nullptr;
        core::Json points = core::Json::array();
    };
    std::map<std::string, PointList> pointLists_;
    void refreshPointList(const std::string& key);
};

}  // namespace modeler::app
