// The Customize window: the parameters a designer marked as customizable,
// as labelled sliders. Moving a slider changes the model live; OK keeps the
// values as one undo step. In the simple mode (`niveleer --customize
// design.mdl`) it is the whole program for people who do not use CAD: a
// view of the model, the sliders, Save and Export for printing.
// SPDX-License-Identifier: MIT
#pragma once

#include <QDialog>

#include <functional>
#include <map>
#include <string>
#include <vector>

class QCheckBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QSlider;

namespace modeler::app {

class Viewport;
namespace ui {
class FigureField;
}

class CustomizeDialog : public QDialog {
    Q_OBJECT
public:
    enum class Kind { Number, Length, Angle };
    struct Item {
        std::string name;
        QString label;    // shown instead of the name when set
        Kind kind = Kind::Length;
        double value = 0;  // mm, degrees or plain
        double min = 0, max = 100, step = 1;
        bool formula = false;  // the expression is not a plain value (the slider replaces it)
    };
    using Values = std::map<std::string, double>;
    struct Host {
        std::function<void(const Values&)> preview;  // live, while sliding
        std::function<void(const Values&)> commit;   // OK
        std::function<void()> cancel;
        // The designer changed a slider's range or label.
        std::function<void(const Item&)> rangeChanged;
        // Simple mode.
        std::function<bool()> save;
        std::function<void()> exportForPrinting;
        std::function<void()> openFull;
    };

    CustomizeDialog(std::vector<Item> items, Host host, bool simple, QWidget* parent = nullptr);

    Viewport* view() const { return view_; }  // simple mode only
    Values values() const;
    // Moves a slider as if dragged (self-test).
    void setValue(const std::string& name, double value);
    QSlider* slider(const std::string& name) const;

protected:
    void done(int r) override;

private:
    void build();
    void changed(const std::string& name, double value, bool fromSlider);
    void flushPreview();
    static QString unit(Kind kind);
    int toTicks(const Item& item, double value) const;
    double fromTicks(const Item& item, int ticks) const;

    std::vector<Item> items_;
    Host host_;
    bool simple_ = false;
    Viewport* view_ = nullptr;
    QCheckBox* ranges_ = nullptr;
    struct Row {
        ui::FigureField* field = nullptr;
        QSlider* slider = nullptr;
        QDoubleSpinBox* spin = nullptr;
        QLineEdit* labelEdit = nullptr;
        QDoubleSpinBox *min = nullptr, *max = nullptr, *step = nullptr;
    };
    std::map<std::string, Row> rows_;
    Values values_;
    bool previewPending_ = false;
    bool syncing_ = false;
    bool committed_ = false;
};

}  // namespace modeler::app
