// SPDX-License-Identifier: MIT
#include "selection_panel.h"

#include "icons.h"
#include "panel_figures.h"
#include "param_diagram.h"
#include "render_panel.h"
#include "texture_panel.h"
#include "theme.h"

#include <QAction>
#include <QColorDialog>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>

namespace modeler::app {

namespace {

QIcon colorIcon(const QColor& color) {
    QPixmap pm(44, 44);
    pm.setDevicePixelRatio(2);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r(2, 2, 18, 18);
    if (color.isValid()) {
        p.setPen(QPen(theme::color(theme::Role::Border), 1));
        p.setBrush(color);
        p.drawEllipse(r);
    } else {  // no colour of its own
        p.setPen(QPen(theme::color(theme::Role::Muted), 1.2));
        p.setBrush(theme::color(theme::Role::Base));
        p.drawEllipse(r);
        p.setPen(QPen(theme::color(theme::Role::Error), 1.6));
        p.drawLine(QPointF(5.5, 16.5), QPointF(16.5, 5.5));
    }
    return QIcon(pm);
}

// Every colour there is: for the button that opens the picker.
QIcon rainbowIcon() {
    QPixmap pm(44, 44);
    pm.setDevicePixelRatio(2);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QConicalGradient g(QPointF(11, 11), 0);
    for (int i = 0; i <= 6; ++i) g.setColorAt(i / 6.0, QColor::fromHsv((i * 60) % 360, 190, 235));
    p.setPen(QPen(theme::color(theme::Role::Border), 1));
    p.setBrush(g);
    p.drawEllipse(QRectF(2, 2, 18, 18));
    return QIcon(pm);
}

void clear(QLayout* layout) {
    while (QLayoutItem* item = layout->takeAt(0)) {
        delete item->widget();
        delete item;
    }
}

}  // namespace

SelectionPanel::SelectionPanel(QWidget* parent) : QWidget(parent) {
    setObjectName("selectionPanel");
    auto* v = ui::column(this);

    // What it is.
    auto* head = new QHBoxLayout;
    head->setSpacing(ui::kGap + 4);
    figure_ = new ui::FigureView({}, nullptr, this, QSize(108, 76));
    head->addWidget(figure_, 0, Qt::AlignTop);
    auto* about = new QVBoxLayout;
    about->setSpacing(3);
    title_ = new QLabel(this);
    title_->setWordWrap(true);
    QFont f = title_->font();
    f.setPointSizeF(f.pointSizeF() * 1.15);
    f.setBold(true);
    title_->setFont(f);
    about->addWidget(title_);
    auto* nameRow = new QHBoxLayout;
    nameRow->setSpacing(2);
    name_ = new QLineEdit(this);
    name_->setObjectName("selectionName");
    name_->setFont(f);
    name_->setToolTip(tr("Click to give it another name"));
    theme::style(name_, "QLineEdit { background: transparent; border: 1px solid transparent; border-radius: 4px; padding: 1px 2px; } "
                        "QLineEdit:hover { border-color: {border}; } QLineEdit:focus { background: {base}; border-color: {accent}; }");
    nameRow->addWidget(name_, 1);
    hide_ = ui::iconButton(icons::icon("show"), tr("Hide it; the eye in the browser shows it again"), this);
    hide_->setObjectName("selectionHide");
    about->addLayout(nameRow);
    kind_ = ui::note({}, this);
    about->addWidget(kind_);
    for (QLabel* l : {title_, kind_}) {  // use the whole row, also with nothing beside them
        QSizePolicy sp(QSizePolicy::Expanding, QSizePolicy::Preferred);
        sp.setHeightForWidth(true);
        l->setSizePolicy(sp);
    }
    about->addStretch(1);
    head->addLayout(about, 1);
    head->addWidget(hide_, 0, Qt::AlignTop);
    v->addLayout(head);
    connect(name_, &QLineEdit::editingFinished, this, [this] {
        const QString text = name_->text().trimmed();
        if (text.isEmpty()) {
            name_->setText(name_->property("was").toString());
            return;
        }
        if (text == name_->property("was").toString()) return;
        name_->setProperty("was", text);
        emit renamed(text);
    });
    connect(hide_, &QToolButton::clicked, this, &SelectionPanel::hideRequested);

    facts_ = new QWidget(this);
    auto* grid = new QGridLayout(facts_);
    grid->setContentsMargins(0, 2, 0, 0);
    grid->setHorizontalSpacing(ui::kSectionGap);
    grid->setVerticalSpacing(2);
    grid->setColumnStretch(1, 1);
    v->addWidget(facts_);

    // How it looks.
    look_ = new QWidget(this);
    auto* lv = new QVBoxLayout(look_);
    lv->setContentsMargins(0, 0, 0, 0);
    lv->setSpacing(ui::kGap);
    lv->addWidget(ui::sectionTitle(tr("Colour"), look_));
    auto* swatches = new QWidget(look_);
    auto* flow = ui::wrapping(swatches);
    auto swatch = [&](const QColor& color, const QString& tip) {
        auto* b = new QToolButton(swatches);
        b->setIcon(colorIcon(color));
        b->setIconSize({22, 22});
        b->setAutoRaise(true);
        b->setCheckable(true);
        b->setToolTip(tip);
        b->setProperty("color", color);
        theme::style(b, "QToolButton { border: 2px solid transparent; border-radius: 15px; padding: 1px; } "
                        "QToolButton:hover { border-color: {border}; } QToolButton:checked { border-color: {accent}; }");
        flow->addWidget(b);
        return b;
    };
    QToolButton* none = swatch({}, tr("Its usual look"));
    none->setObjectName("colorNone");
    colors_ << none;
    for (const QColor& c : TexturePanel::paletteColors()) {
        colors_ << swatch(c, c.name());
        colors_.back()->setObjectName("bodyColor-" + c.name().mid(1));
    }
    for (QToolButton* b : colors_)
        connect(b, &QToolButton::clicked, this, [this, b] { emit colorChosen(b->property("color").value<QColor>()); });
    otherColor_ = swatch({}, tr("Any colour..."));
    otherColor_->setIcon(rainbowIcon());
    connect(otherColor_, &QToolButton::clicked, this, [this] {
        const QColor c = QColorDialog::getColor(color_.isValid() ? color_ : QColor("#e07a1f"), this, tr("Colour"));
        if (c.isValid()) emit colorChosen(c);
        else otherColor_->setChecked(false);
    });
    lv->addWidget(swatches);
    lv->addWidget(ui::sectionTitle(tr("Material in pictures"), look_));
    material_ = new QComboBox(look_);
    material_->setObjectName("selectionMaterial");
    material_->setIconSize({22, 22});
    material_->setToolTip(tr("How it looks in Render and on the publication pictures; the plastic it is printed from is chosen on the Print tab"));
    material_->setPlaceholderText(tr("Different"));
    for (const QString& id : RenderPanel::presets())
        material_->addItem(QIcon(RenderPanel::materialPicture(id, {}, 44)), RenderPanel::materialName(id), id);
    lv->addWidget(material_, 0, Qt::AlignLeft);
    connect(material_, &QComboBox::activated, this, [this] { emit materialChosen(material_->currentData().toString()); });
    v->addWidget(look_);

    // What can be done with it.
    actionsTitle_ = ui::sectionTitle(tr("What to do with it"), this);
    v->addWidget(actionsTitle_);
    actions_ = new QWidget(this);
    ui::wrapping(actions_, 104);
    v->addWidget(actions_);

    // How to select, in pictures.
    tips_ = new QWidget(this);
    auto* tv = new QVBoxLayout(tips_);
    tv->setContentsMargins(0, 0, 0, 0);
    tv->setSpacing(ui::kGap);
    tv->addWidget(ui::sectionTitle(tr("How to select"), tips_));
    const std::pair<const char*, QString> ways[] = {
        {"tip-click", tr("Click: a face, an edge, a sketch region")},
        {"tip-double", tr("Double-click: the whole body")},
        {"tip-add", tr("Ctrl+click: add or remove")},
        {"tip-box", tr("Drag on empty space: everything in the box")},
    };
    for (const auto& [figure, text] : ways) {
        auto* row = new QHBoxLayout;
        row->setSpacing(ui::kGap + 4);
        row->addWidget(new ui::FigureView(ui::figures::picture(figure), nullptr, tips_, QSize(84, 54)));
        auto* l = new QLabel(text, tips_);
        l->setWordWrap(true);
        theme::style(l, "color: {strong};");
        row->addWidget(l, 1);
        tv->addLayout(row);
    }
    v->addWidget(tips_);
    v->addStretch(1);
    show({});
}

void SelectionPanel::fillFacts(const QList<std::pair<QString, QString>>& facts) {
    auto* grid = static_cast<QGridLayout*>(facts_->layout());
    clear(grid);
    int row = 0;
    for (const auto& [label, value] : facts) {
        grid->addWidget(ui::note(label, facts_), row, 0);
        auto* l = new QLabel(value, facts_);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        l->setWordWrap(true);
        theme::style(l, "color: {text};");
        grid->addWidget(l, row++, 1);
    }
    facts_->setVisible(!facts.isEmpty());
}

void SelectionPanel::show(const Info& info) {
    if (info.size) {
        const std::array<double, 3> s = *info.size;
        diagrams::Values values;
        values.number = [s](const std::string& key) -> std::optional<double> {
            return key == "width" ? s[0] : key == "depth" ? s[1] : key == "height" ? s[2] : 0;
        };
        figure_->setFigure([values](QPainter& p, const QRectF& r, bool) { diagrams::paint(p, r, "box", "", values); });
    } else {
        figure_->setFigure(ui::figures::picture(info.figure.empty() ? "tip-click" : info.figure));
    }
    figure_->setVisible(info.count > 0);  // with nothing selected the pictures below say it
    title_->setText(info.title);
    title_->setVisible(!info.canRename);
    name_->setVisible(info.canRename);
    if (info.canRename && (!name_->hasFocus() || name_->property("was").toString() != info.title)) {
        name_->setProperty("was", info.title);
        name_->setText(info.title);
        name_->setCursorPosition(0);
    }
    hide_->setVisible(info.isBody);
    kind_->setText(info.kind);
    kind_->setVisible(!info.kind.isEmpty());
    fillFacts(info.facts);

    look_->setVisible(info.isBody);
    if (info.isBody) {
        color_ = info.color;
        bool known = false;
        for (QToolButton* b : colors_) {
            const QColor c = b->property("color").value<QColor>();
            const bool on = c.isValid() == color_.isValid() && (!c.isValid() || c.rgb() == color_.rgb());
            b->setChecked(on);
            known = known || on;
        }
        otherColor_->setChecked(!known);
        material_->setCurrentIndex(material_->findData(info.material));
    }
    tips_->setVisible(info.count == 0);
}

void SelectionPanel::setActions(const QList<QAction*>& actions) {
    clear(actions_->layout());
    for (QAction* a : actions) {
        auto* b = new QToolButton(actions_);
        ui::makeTile(b, {28, 28});
        b->setCheckable(false);
        b->setDefaultAction(a);
        ui::setTileText(b, a->iconText());
        actions_->layout()->addWidget(b);
    }
    actions_->setVisible(!actions.isEmpty());
    actionsTitle_->setVisible(!actions.isEmpty());
}

}  // namespace modeler::app
