// Small schematic drawings beside the size fields of a command: what the
// value measures (a hole's depth, a counterbore's diameter, a taper angle).
// The drawing follows the current values, so its proportions change while
// the user types or drags; the field's own dimension is drawn in the accent
// colour, the other dimensions of the command faintly for context.
// SPDX-License-Identifier: MIT
#pragma once

#include <QWidget>

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class QPainter;

namespace modeler::app {

namespace diagrams {

// The command's current values, as the panel reads them.
struct Values {
    std::function<std::optional<double>(const std::string&)> number;  // mm, degrees or a count
    std::function<std::string(const std::string&)> text;               // choices and flags
    std::function<int()> axis;  // which of X, Y, Z (0..2) is being typed in a point field, or -1
};

// The feature type of the drawings that only show the kind of a value ("length",
// "angle", "count", "point"): for the fields of plugins without their own.
inline constexpr const char* kGeneral = "(general)";
// Whether a drawing exists for this parameter of this feature type.
bool has(const std::string& featureType, const std::string& key);
// The picture of one option of a choice ("operation" = "cut"), for its card.
bool hasChoice(const std::string& featureType, const std::string& key, const std::string& value);
void paintChoice(QPainter& p, const QRectF& rect, const std::string& featureType, const std::string& key, const std::string& value);
// Every option with a picture, as {type, key, value} (tests).
std::vector<std::array<std::string, 3>> allChoices();
// Every (feature type, key) with a drawing (tests).
std::vector<std::pair<std::string, std::string>> all();
// Draws the schematic of `featureType` with `key` highlighted, fitted into `rect`.
void paint(QPainter& p, const QRectF& rect, const std::string& featureType, const std::string& key, const Values& values);

}  // namespace diagrams

// The widget shown at the left of a field: repaints when the values or the
// theme change, and gets an accent frame while its field has the focus.
class ParamDiagram : public QWidget {
    Q_OBJECT
public:
    ParamDiagram(std::string featureType, std::string key, const diagrams::Values* values, QWidget* field,
                 QWidget* parent = nullptr);
    QSize sizeHint() const override { return {92, 58}; }
    const std::string& key() const { return key_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    std::string type_, key_;
    const diagrams::Values* values_;
    QWidget* field_;
    bool focused_ = false;
};

}  // namespace modeler::app
