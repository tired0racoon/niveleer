#pragma once

#include <QDialog>

class QAction;
class QLabel;
class QSlider;
class QCheckBox;
class QComboBox;
class QRadioButton;

namespace modeler::app {

class Viewport;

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

    Viewport* viewport_;
    QAction* perspective_;
    QAction* freeOrbit_;
    QAction* grid_;
    QRadioButton* persp_ = nullptr;
    QRadioButton* parallel_ = nullptr;
    QSlider* fov_ = nullptr;
    QLabel* fovLabel_ = nullptr;
    QRadioButton* turntable_ = nullptr;
    QRadioButton* free_ = nullptr;
    QCheckBox* gridBox_ = nullptr;
    QSlider* zoomSpeed_ = nullptr;
    QLabel* zoomLabel_ = nullptr;
    QCheckBox* invertZoom_ = nullptr;
    QCheckBox* zoomAtCursor_ = nullptr;
    QSlider* orbitSpeed_ = nullptr;
    QLabel* orbitLabel_ = nullptr;
    QComboBox* language_ = nullptr;
    QLabel* languageNote_ = nullptr;
    QCheckBox* splash_ = nullptr;
    QComboBox* theme_ = nullptr;
    bool loading_ = false;
};

}  // namespace modeler::app
