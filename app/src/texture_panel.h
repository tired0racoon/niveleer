// Surface textures and colours: pattern swatches to drag onto faces (or to
// click for the picked faces), the size, depth and turn of the texture, the
// list of textured faces, and colour swatches for faces and bodies.
// SPDX-License-Identifier: MIT
#pragma once

#include <nlohmann/json.hpp>

#include <QColor>
#include <QWidget>

#include <map>
#include <optional>
#include <string>
#include <vector>

class QAbstractButton;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QToolButton;

namespace modeler::app {

class TexturePanel : public QWidget {
    Q_OBJECT
public:
    // Mime types of what the swatches drag: texture params as JSON, a colour as "#rrggbb".
    static constexpr const char* kTextureMime = "application/x-niveleer-texture";
    static constexpr const char* kColorMime = "application/x-niveleer-color";

    struct Entry {
        std::string bodyId, face;  // the face
        QString text;              // what the list shows
        std::string pattern = "knurl";
    };

    explicit TexturePanel(QWidget* parent = nullptr);

    // The texture params as applyMeshAction takes them (without "faces"),
    // with the pattern given or the current one.
    nlohmann::json params(const std::string& pattern = {}) const;
    // Shows the params of a picked textured face in the fields (nullopt: none picked).
    void showParams(const std::optional<nlohmann::json>& params);
    void setTexturedFaces(const std::vector<Entry>& entries);
    void setPickInfo(const QString& text, bool havePicked);
    void setPreviewStatus(const QString& text, bool busy);
    void setDepth(double mm);  // from the drag arrow
    bool showTextures() const;
    void setShowTextures(bool on);
    double depth() const;

    // A pattern swatch picture (relief shading of evaluatePattern).
    static QPixmap patternPixmap(const std::string& pattern, int size, const QColor& tint = {});
    static QString patternName(const std::string& pattern);
    static std::vector<QColor> paletteColors();

signals:
    void applyRequested(const std::string& paramsJson);  // to the picked faces (JSON text)
    void paramsEdited(const std::string& paramsJson);    // fields changed: update the picked textured faces
    void clearRequested();
    void colorRequested(const QColor& color);           // to the picked faces or bodies
    void clearColorRequested();
    void showTexturesToggled(bool on);
    void faceActivated(const std::string& bodyId, const std::string& face);
    void closeRequested();
    void valuesChanged();  // the drawings follow

private:
    void emitEdited();
    void chooseImage();

    std::string pattern_ = "knurl";
    QDoubleSpinBox* scale_ = nullptr;
    QDoubleSpinBox* depth_ = nullptr;
    QDoubleSpinBox* rotation_ = nullptr;
    QSpinBox* seed_ = nullptr;
    QAbstractButton* invert_ = nullptr;
    QAbstractButton* show_ = nullptr;
    QLabel* listTitle_ = nullptr;
    QLabel* pick_ = nullptr;
    QLabel* preview_ = nullptr;
    QProgressBar* busy_ = nullptr;
    QListWidget* list_ = nullptr;
    QPushButton* clear_ = nullptr;
    std::map<std::string, QToolButton*> swatches_;
    nlohmann::json image_;  // imageData, imageWidth, imageHeight of the chosen image
    bool syncing_ = false;
};

}  // namespace modeler::app
