// SPDX-License-Identifier: MIT
#include "texture_panel.h"

#include "icons.h"
#include "panel_figures.h"
#include "param_diagram.h"
#include "theme.h"

#include "modeler/mesh/heightmap.h"
#include "modeler/mesh/texture.h"

#include <QApplication>
#include <QColorDialog>
#include <QDoubleSpinBox>
#include <QDrag>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

namespace modeler::app {

namespace {

constexpr int kBodyRole = Qt::UserRole + 1;
constexpr int kFaceRole = Qt::UserRole + 2;

// A swatch that is also a drag source: drop it onto a face in the view.
class DragSwatch final : public QToolButton {
public:
    DragSwatch(const char* mime, std::function<QByteArray()> payload, QWidget* parent)
        : QToolButton(parent), mime_(mime), payload_(std::move(payload)) {}

protected:
    void mousePressEvent(QMouseEvent* e) override {
        press_ = e->position().toPoint();
        QToolButton::mousePressEvent(e);
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if ((e->buttons() & Qt::LeftButton) &&
            (e->position().toPoint() - press_).manhattanLength() >= QApplication::startDragDistance()) {
            setDown(false);
            auto* drag = new QDrag(this);
            auto* mime = new QMimeData;
            mime->setData(mime_, payload_());
            drag->setMimeData(mime);
            drag->setPixmap(icon().pixmap(iconSize()));
            drag->setHotSpot(QPoint(iconSize().width() / 2, iconSize().height() / 2));
            drag->exec(Qt::CopyAction);
            return;
        }
        QToolButton::mouseMoveEvent(e);
    }

private:
    const char* mime_;
    std::function<QByteArray()> payload_;
    QPoint press_;
};

QPixmap colorPixmap(const QColor& c, int size) {
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(0, 0, 0, 60), 1));
    p.setBrush(c);
    p.drawEllipse(QRectF(2.5, 2.5, size - 5, size - 5));
    return pm;
}

}  // namespace

QString TexturePanel::patternName(const std::string& pattern) {
    if (pattern == "knurl") return tr("Knurl");
    if (pattern == "leather") return tr("Leather");
    if (pattern == "wood") return tr("Wood");
    if (pattern == "honeycomb") return tr("Honeycomb");
    if (pattern == "voronoi") return tr("Voronoi");
    if (pattern == "fabric") return tr("Fabric");
    if (pattern == "stone") return tr("Stone");
    if (pattern == "hammered") return tr("Hammered");
    if (pattern == "image") return tr("Image");
    return QString::fromStdString(pattern);
}

std::vector<QColor> TexturePanel::paletteColors() {
    return {QColor("#e07a1f"), QColor("#d63a3a"), QColor("#e8c547"), QColor("#4caf50"), QColor("#2f8fd8"),
            QColor("#6a4fc4"), QColor("#d65fa8"), QColor("#8d6e52"), QColor("#f4f4f4"), QColor("#9aa1a8"),
            QColor("#3c4248"), QColor("#151515")};
}

QPixmap TexturePanel::patternPixmap(const std::string& pattern, int size, const QColor& tint) {
    QImage img(size, size, QImage::Format_ARGB32_Premultiplied);
    mesh::Pattern p = mesh::Pattern::Knurl;
    try {
        p = mesh::patternFromString(pattern);
    } catch (...) {
    }
    const QColor base = tint.isValid() ? tint : QColor(190, 196, 204);
    // About two and a half features across the swatch, so its shape reads at a glance.
    const double span = 2.5;
    std::vector<double> h(static_cast<std::size_t>(size + 2) * static_cast<std::size_t>(size + 2));
    for (int y = -1; y <= size; ++y)
        for (int x = -1; x <= size; ++x)
            h[static_cast<std::size_t>(y + 1) * static_cast<std::size_t>(size + 2) + static_cast<std::size_t>(x + 1)] =
                p == mesh::Pattern::Image ? 0.5 + 0.5 * std::sin(x * 0.4) * std::cos(y * 0.4)
                                          : mesh::evaluatePattern(p, x * span / size, y * span / size, 1);
    auto at = [&](int x, int y) {
        return h[static_cast<std::size_t>(y + 1) * static_cast<std::size_t>(size + 2) + static_cast<std::size_t>(x + 1)];
    };
    for (int y = 0; y < size; ++y) {
        auto* line = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < size; ++x) {
            // Light from the top left: slopes facing it are brighter, valleys darker.
            const double gx = at(x + 1, y) - at(x - 1, y);
            const double gy = at(x, y + 1) - at(x, y - 1);
            const double shade = std::clamp(0.62 + 0.32 * at(x, y) - 1.6 * (gx + gy), 0.15, 1.15);
            auto ch = [shade](int c) { return std::clamp(static_cast<int>(c * shade), 0, 255); };
            line[x] = qRgb(ch(base.red()), ch(base.green()), ch(base.blue()));
        }
    }
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter painter(&pm);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(0.5, 0.5, size - 1, size - 1), 5, 5);
    painter.setClipPath(clip);
    painter.drawImage(0, 0, img);
    painter.setClipping(false);
    painter.setPen(QPen(QColor(0, 0, 0, 60), 1));
    painter.drawPath(clip);
    return pm;
}

TexturePanel::TexturePanel(QWidget* parent) : QWidget(parent) {
    setObjectName("texturePanel");
    auto* lay = ui::column(this);
    lay->addLayout(ui::panelHeader(QIcon(patternPixmap("knurl", 56)), tr("Textures and Colours"), this));
    pick_ = new QLabel(this);
    pick_->setWordWrap(true);
    theme::style(pick_, "color: {muted};");
    lay->addWidget(pick_);

    // Patterns.
    lay->addWidget(ui::sectionTitle(tr("Patterns"), this));
    lay->addWidget(ui::note(tr("Drag one onto a face, or pick faces and click it."), this));
    auto* patterns = new QWidget(this);
    auto* grid = ui::wrapping(patterns, 76);
    lay->addWidget(patterns);
    for (mesh::Pattern p : mesh::allPatterns()) {
        if (p == mesh::Pattern::Image) continue;
        const std::string id = mesh::toString(p);
        auto* b = new DragSwatch(
            kTextureMime, [this, id] { return QByteArray::fromStdString(params(id).dump()); }, this);
        b->setObjectName(QString::fromStdString("swatch-" + id));
        b->setIcon(QIcon(patternPixmap(id, 46)));
        b->setText(patternName(id));
        ui::makeTile(b, {46, 46});
        b->setToolTip(tr("%1: drag onto a face, or click to put it on the picked faces").arg(b->text()));
        ui::setTileText(b, b->text());
        connect(b, &QToolButton::clicked, this, [this, id] {
            pattern_ = id;
            for (auto& [k, s] : swatches_) s->setChecked(k == id);
            emit applyRequested(params().dump());
        });
        swatches_[id] = b;
        grid->addWidget(b);
    }
    {
        auto* b = new DragSwatch(
            kTextureMime, [this] { return QByteArray::fromStdString(params("image").dump()); }, this);
        b->setObjectName("swatch-image");
        b->setIcon(QIcon(patternPixmap("image", 46)));
        b->setText(tr("Image…"));
        ui::makeTile(b, {46, 46});
        b->setToolTip(tr("A grey picture as height map: light parts stay, dark parts go in"));
        ui::setTileText(b, b->text());
        connect(b, &QToolButton::clicked, this, &TexturePanel::chooseImage);
        swatches_["image"] = b;
        grid->addWidget(b);
    }

    // Size, depth, turn.
    diagrams::Values read;
    read.number = [this](const std::string& key) -> std::optional<double> {
        if (key == "seed") return seed_ ? std::optional<double>(seed_->value()) : std::nullopt;
        const QDoubleSpinBox* s = key == "scale" ? scale_ : key == "depth" ? depth_ : key == "rotation" ? rotation_ : nullptr;
        return s ? std::optional<double>(s->value()) : std::nullopt;
    };
    auto spin = [this](double lo, double hi, double step, double value, const QString& suffix, const char* name) {
        auto* s = new QDoubleSpinBox(this);
        s->setObjectName(name);
        s->setRange(lo, hi);
        s->setSingleStep(step);
        s->setDecimals(2);
        s->setValue(value);
        s->setSuffix(suffix);
        s->setKeyboardTracking(false);
        s->setAccelerated(true);
        connect(s, &QDoubleSpinBox::valueChanged, this, &TexturePanel::emitEdited);
        return s;
    };
    scale_ = spin(0.2, 100, 0.25, 2.0, tr(" mm"), "textureScale");
    scale_->setToolTip(tr("Size of one feature of the pattern"));
    depth_ = spin(0.05, 5, 0.05, 0.6, tr(" mm"), "textureDepth");
    depth_->setToolTip(tr("How deep the pattern goes into the face; drag the arrow on the face to change it"));
    rotation_ = spin(-360, 360, 5, 0, QStringLiteral("°"), "textureRotation");
    rotation_->setToolTip(tr("Turns the pattern on the face"));
    seed_ = new QSpinBox(this);
    seed_->setRange(0, 9999);
    seed_->setValue(1);
    seed_->setToolTip(tr("Another random variation of the pattern"));
    connect(seed_, &QSpinBox::valueChanged, this, &TexturePanel::emitEdited);
    // Each value beside the drawing of what it changes, two in a row where they fit.
    lay->addWidget(ui::sectionTitle(tr("Size and depth"), this));
    auto* values = new QWidget(this);
    auto* fields = ui::wrapping(values, 226);
    lay->addWidget(values);
    auto field = [&](const QString& caption, const char* key, QAbstractSpinBox* box) {
        auto* f = new ui::FigureField(caption, [read, key](QPainter& p, const QRectF& r, bool) { diagrams::paint(p, r, "texture", key, read); },
                                      ui::number(box), values);
        f->setMinimumWidth(222);
        connect(this, &TexturePanel::valuesChanged, f->figure(), qOverload<>(&QWidget::update));
        fields->addWidget(f);
    };
    field(tr("Size"), "scale", scale_);
    field(tr("Depth"), "depth", depth_);
    field(tr("Turn"), "rotation", rotation_);
    field(tr("Variation"), "seed", seed_);
    auto* options = new ui::ChoiceCards(this);
    options->setExclusive(false);
    invert_ = options->add("invert", tr("Swap raised and sunk"), ui::figures::picture("invert"));
    connect(invert_, &QAbstractButton::toggled, this, &TexturePanel::emitEdited);
    show_ = options->add("textureShow", tr("Show textures"), [](QPainter& p, const QRectF& r, bool) {
        const double s = std::min(r.width(), r.height());
        p.drawPixmap(QRectF(r.center().x() - s / 2, r.center().y() - s / 2, s, s), patternPixmap("knurl", 80), QRectF(0, 0, 80, 80));
    });
    show_->setChecked(true);
    show_->setToolTip(tr("Show the textured surface in the view (the model itself stays smooth and exact)"));
    connect(show_, &QAbstractButton::toggled, this, &TexturePanel::showTexturesToggled);
    options->setCompact(true);
    lay->addWidget(options);

    auto* row = new QHBoxLayout;
    clear_ = new QPushButton(icons::icon("delete"), tr("Remove Texture"), this);
    clear_->setToolTip(tr("Make the picked faces smooth again"));
    connect(clear_, &QPushButton::clicked, this, &TexturePanel::clearRequested);
    row->addWidget(clear_);
    row->addStretch(1);
    lay->addLayout(row);
    preview_ = new QLabel(this);
    preview_->setWordWrap(true);
    theme::style(preview_, "color: {muted};");
    busy_ = new QProgressBar(this);
    busy_->setRange(0, 0);
    busy_->setTextVisible(false);
    busy_->setMaximumHeight(4);
    busy_->hide();
    lay->addWidget(preview_);
    lay->addWidget(busy_);

    lay->addWidget(listTitle_ = ui::sectionTitle(tr("Textured faces"), this));
    list_ = new QListWidget(this);
    list_->setObjectName("texturedFaces");
    list_->setMaximumHeight(110);
    list_->setIconSize({28, 28});
    list_->setToolTip(tr("Click one to pick it"));
    ui::makePictureList(list_);
    connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        emit faceActivated(item->data(kBodyRole).toString().toStdString(), item->data(kFaceRole).toString().toStdString());
    });
    lay->addWidget(list_);

    // Colours.
    lay->addWidget(ui::sectionTitle(tr("Colours"), this));
    lay->addWidget(ui::note(tr("Drag one onto a face, or click it for the picked faces or bodies."), this));
    auto* palette = new QWidget(this);
    auto* colors = ui::wrapping(palette);
    lay->addWidget(palette);
    for (const QColor& color : paletteColors()) {
        const QString hex = color.name();
        auto* b = new DragSwatch(kColorMime, [hex] { return hex.toUtf8(); }, this);
        b->setObjectName("color-" + hex.mid(1));
        b->setIcon(QIcon(colorPixmap(color, 24)));
        b->setIconSize(QSize(24, 24));
        b->setAutoRaise(true);
        b->setToolTip(tr("%1: drag onto a face, or click to colour the picked faces or bodies").arg(hex));
        connect(b, &QToolButton::clicked, this, [this, color] { emit colorRequested(color); });
        colors->addWidget(b);
    }
    auto* colorRow = new QHBoxLayout;
    auto* more = new QPushButton(tr("Colour…"), this);
    more->setToolTip(tr("Any colour for the picked faces or bodies"));
    connect(more, &QPushButton::clicked, this, [this] {
        const QColor col = QColorDialog::getColor(QColor("#e07a1f"), this, tr("Colour"));
        if (col.isValid()) emit colorRequested(col);
    });
    auto* noColor = new QPushButton(tr("Clear Colour"), this);
    noColor->setToolTip(tr("The picked faces or bodies get their usual look back"));
    connect(noColor, &QPushButton::clicked, this, &TexturePanel::clearColorRequested);
    colorRow->addWidget(more);
    colorRow->addWidget(noColor);
    colorRow->addStretch(1);
    lay->addLayout(colorRow);
    lay->addWidget(ui::note(tr("Textures and colours go into the printed mesh (3MF, STL); the model stays exact."), this));
    lay->addStretch(1);

    auto* close = new QPushButton(tr("Close"), this);
    connect(close, &QPushButton::clicked, this, &TexturePanel::closeRequested);
    auto* bottom = new QHBoxLayout;
    bottom->addStretch(1);
    bottom->addWidget(close);
    lay->addLayout(bottom);
    swatches_[pattern_]->setChecked(true);
    setPickInfo({}, false);
}

nlohmann::json TexturePanel::params(const std::string& pattern) const {
    nlohmann::json j = {{"pattern", pattern.empty() ? pattern_ : pattern},
                        {"scale", scale_->value()},
                        {"depth", depth_->value()},
                        {"rotation", rotation_->value()},
                        {"seed", seed_->value()},
                        {"invert", invert_->isChecked()}};
    if (j["pattern"] == "image" && image_.is_object())
        for (auto it = image_.begin(); it != image_.end(); ++it) j[it.key()] = it.value();
    return j;
}

void TexturePanel::showParams(const std::optional<nlohmann::json>& p) {
    clear_->setEnabled(p.has_value());
    if (!p || !p->is_object()) return;
    syncing_ = true;
    const std::string pattern = p->value("pattern", std::string("knurl"));
    if (swatches_.count(pattern)) {
        pattern_ = pattern;
        for (auto& [k, s] : swatches_) s->setChecked(k == pattern);
    }
    auto number = [&](const char* key, double fallback) {
        const auto it = p->find(key);
        return it != p->end() && it->is_number() ? it->get<double>() : fallback;
    };
    scale_->setValue(number("scale", scale_->value()));
    depth_->setValue(number("depth", depth_->value()));
    rotation_->setValue(number("rotation", rotation_->value()));
    seed_->setValue(static_cast<int>(number("seed", seed_->value())));
    invert_->setChecked(p->value("invert", false));
    if (pattern == "image" && p->contains("image") && (*p)["image"].is_object()) {
        const auto& im = (*p)["image"];
        image_ = {{"imageData", im.value("data", std::string())},
                  {"imageWidth", im.value("width", 0)},
                  {"imageHeight", im.value("height", 0)}};
    }
    syncing_ = false;
}

void TexturePanel::setTexturedFaces(const std::vector<Entry>& entries) {
    list_->clear();
    for (const auto& e : entries) {
        auto* item = new QListWidgetItem(e.text, list_);
        item->setIcon(ui::pictureIcon(patternPixmap(e.pattern, 28)));
        item->setData(kBodyRole, QString::fromStdString(e.bodyId));
        item->setData(kFaceRole, QString::fromStdString(e.face));
    }
    listTitle_->setVisible(!entries.empty());
    list_->setVisible(!entries.empty());
}

void TexturePanel::setPickInfo(const QString& text, bool havePicked) {
    pick_->setText(text.isEmpty() ? tr("Pick faces in the view, or drag a pattern or colour onto a face.") : text);
    if (!havePicked) clear_->setEnabled(false);
}

void TexturePanel::setPreviewStatus(const QString& text, bool busy) {
    preview_->setText(text);
    busy_->setVisible(busy);
}

void TexturePanel::setDepth(double mm) {
    syncing_ = true;
    depth_->setValue(mm);
    syncing_ = false;
    emit valuesChanged();
}

double TexturePanel::depth() const { return depth_->value(); }
bool TexturePanel::showTextures() const { return show_->isChecked(); }
void TexturePanel::setShowTextures(bool on) { show_->setChecked(on); }

void TexturePanel::emitEdited() {
    emit valuesChanged();
    if (syncing_) return;
    emit paramsEdited(params().dump());
}

void TexturePanel::chooseImage() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Texture Image"), {},
                                                      tr("Images (*.png *.jpg *.jpeg *.bmp *.pgm)"));
    if (path.isEmpty()) {
        swatches_["image"]->setChecked(pattern_ == "image");
        return;
    }
    QImage img(path);
    if (img.isNull()) {
        QMessageBox::warning(this, tr("Texture Image"), tr("This file could not be read as an image."));
        return;
    }
    // Large pictures are scaled down: the texture needs shape, not pixels.
    if (img.width() > 512 || img.height() > 512) img = img.scaled(512, 512, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    img = img.convertToFormat(QImage::Format_Grayscale8);
    std::vector<std::uint8_t> grey(static_cast<std::size_t>(img.width()) * static_cast<std::size_t>(img.height()));
    for (int y = 0; y < img.height(); ++y)
        std::copy_n(img.constScanLine(y), img.width(), grey.begin() + static_cast<std::ptrdiff_t>(y) * img.width());
    image_ = {{"imageData", mesh::encodeBase64(grey)}, {"imageWidth", img.width()}, {"imageHeight", img.height()}};
    pattern_ = "image";
    for (auto& [k, s] : swatches_) s->setChecked(k == "image");
    emit applyRequested(params().dump());
}

}  // namespace modeler::app
