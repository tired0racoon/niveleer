#pragma once

#include <QDialog>

class QAction;
class QLabel;
class QSlider;
class QComboBox;

namespace modeler::app {

class Viewport;
namespace ui {
class ChoiceCard;
class ChoiceCards;
class FigureField;
}  // namespace ui

// Application-wide settings (stored in QSettings, not in the document): view
// projection and field of view, mouse feel, interface language. Every control
// applies at once, so the effect is visible in the view behind the dialog.
class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    // `perspective`, `freeOrbit` and `grid` are the main window's checkable
    // view actions: the dialog drives them so menus stay in step.
    SettingsDialog(Viewport* viewport, QAction* perspective, QAction* freeOrbit, QAction* grid,
                   QWidget* parent = nullptr);

    // Applies the stored view and mouse settings to a viewport (at start-up).
    static void applyStored(Viewport* viewport);
    // Stored field of view in degrees.
    static double storedFieldOfView();

    // For tests: set the field of view as a drag of the slider would.
    void setFieldOfView(int degrees);

private:
    void load();
    void applyMouse();
    void updateFovLabel();
    void restoreDefaults();
    QWidget* createViewPage();
    QWidget* createMousePage();
    QWidget* createInterfacePage();

    Viewport* viewport_;
    QAction* perspective_;
    QAction* freeOrbit_;
    QAction* grid_;
    ui::ChoiceCards* projection_ = nullptr;
    ui::FigureField* fovField_ = nullptr;
    QSlider* fov_ = nullptr;
    QLabel* fovLabel_ = nullptr;
    ui::ChoiceCards* orbit_ = nullptr;
    ui::ChoiceCard* gridBox_ = nullptr;
    QSlider* zoomSpeed_ = nullptr;
    QLabel* zoomLabel_ = nullptr;
    ui::ChoiceCards* wheel_ = nullptr;       // roll forward: in or out
    ui::ChoiceCards* zoomTarget_ = nullptr;  // towards the cursor or the centre
    QSlider* orbitSpeed_ = nullptr;
    QLabel* orbitLabel_ = nullptr;
    QComboBox* language_ = nullptr;
    QLabel* languageNote_ = nullptr;
    ui::ChoiceCard* splash_ = nullptr;
    ui::ChoiceCards* theme_ = nullptr;
    bool loading_ = false;
};

}  // namespace modeler::app
