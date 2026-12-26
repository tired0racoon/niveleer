// SPDX-License-Identifier: MIT
#include "sketch_panel.h"
#include "theme.h"

#include "icons.h"

#include <QAction>
#include <QLayout>
#include <QResizeEvent>
#include <QTimer>
#include <QButtonGroup>
#include <QCoreApplication>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

namespace modeler::app {

namespace {

QToolButton* makeButton(QWidget* parent, const QString& icon, const QString& text, const QString& tip, bool big) {
    auto* b = new QToolButton(parent);
    b->setIcon(icons::icon(icon));
    b->setText(text);
    b->setToolTip(tip);
    b->setAutoRaise(true);
    if (big) {
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setIconSize(QSize(24, 24));
        b->setMinimumSize(54, 46);
        b->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    } else {
        b->setToolButtonStyle(Qt::ToolButtonIconOnly);
        b->setIconSize(QSize(22, 22));
    }
    return b;
}

}  // namespace

QString SketchPanel::constraintText(const sketch::Constraint& k) {
    static const std::map<std::string, const char*> names = {
        {"coincident", QT_TRANSLATE_NOOP("SketchPanel", "Coincident")},
        {"horizontal", QT_TRANSLATE_NOOP("SketchPanel", "Horizontal")},
        {"vertical", QT_TRANSLATE_NOOP("SketchPanel", "Vertical")},
        {"parallel", QT_TRANSLATE_NOOP("SketchPanel", "Parallel")},
        {"perpendicular", QT_TRANSLATE_NOOP("SketchPanel", "Perpendicular")},
        {"tangent", QT_TRANSLATE_NOOP("SketchPanel", "Tangent")},
        {"equal", QT_TRANSLATE_NOOP("SketchPanel", "Equal")},
        {"concentric", QT_TRANSLATE_NOOP("SketchPanel", "Concentric")},
        {"fix", QT_TRANSLATE_NOOP("SketchPanel", "Fixed")},
        {"midpoint", QT_TRANSLATE_NOOP("SketchPanel", "Midpoint")},
        {"symmetric", QT_TRANSLATE_NOOP("SketchPanel", "Symmetric")},
        {"pointOnCurve", QT_TRANSLATE_NOOP("SketchPanel", "Point on curve")},
        {"distance", QT_TRANSLATE_NOOP("SketchPanel", "Distance")},
        {"hdistance", QT_TRANSLATE_NOOP("SketchPanel", "Horizontal distance")},
        {"vdistance", QT_TRANSLATE_NOOP("SketchPanel", "Vertical distance")},
        {"length", QT_TRANSLATE_NOOP("SketchPanel", "Length")},
        {"radius", QT_TRANSLATE_NOOP("SketchPanel", "Radius")},
        {"diameter", QT_TRANSLATE_NOOP("SketchPanel", "Diameter")},
        {"angle", QT_TRANSLATE_NOOP("SketchPanel", "Angle")},
    };
    auto it = names.find(k.type);
    QString text = it == names.end() ? QString::fromStdString(k.type) : QCoreApplication::translate("SketchPanel", it->second);
    QStringList refs;
    for (const auto& r : k.refs) refs << QString::fromStdString(r);
    text += " (" + refs.join(", ") + ")";
    if (k.isDimension()) text += " = " + QString::fromStdString(k.value);
    return text;
}

SketchPanel::SketchPanel(SketchEditor* editor, QWidget* parent) : QWidget(parent), editor_(editor) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(8);

    auto* header = new QHBoxLayout();
    auto* ic = new QLabel(this);
    ic->setPixmap(icons::icon("sketch").pixmap(32, 32));
    title_ = new QLabel(this);
    QFont f = title_->font();
    f.setPointSizeF(f.pointSizeF() * 1.25);
    f.setBold(true);
    title_->setFont(f);
    header->addWidget(ic);
    header->addWidget(title_, 1);
    layout->addLayout(header);

    hint_ = new QLabel(this);
    hint_->setWordWrap(true);
    hint_->setMinimumHeight(52);
    theme::style(hint_, "color: {strong}; background: {hintBg}; border: 1px solid {hintBorder}; border-radius: 4px; padding: 6px;");
    layout->addWidget(hint_);

    // Drawing tools.
    auto* draw = new QGroupBox(tr("Draw"), this);
    auto* dg = new QGridLayout(draw);
    dg->setSpacing(0);
    auto* group = new QButtonGroup(this);
    const struct {
        SketchEditor::Tool tool;
        const char* icon;
        QString text, tip;
    } tools[] = {
        {SketchEditor::Tool::Select, "select-tool", tr("Select"), tr("Select and drag points and curves (Esc)")},
        {SketchEditor::Tool::Line, "line", tr("Line"), tr("Click points one after another; double-click or Esc ends (L)")},
        {SketchEditor::Tool::Rectangle, "rectangle", tr("Rectangle"), tr("Click two opposite corners (R)")},
        {SketchEditor::Tool::Circle, "circle", tr("Circle"), tr("Click the centre, then a point on the circle (C)")},
        {SketchEditor::Tool::Arc, "arc", tr("Arc"), tr("Click the start, the end, then a point the arc passes through (A)")},
        {SketchEditor::Tool::Spline, "spline", tr("Spline"), tr("Click the points of a smooth curve; double-click ends (S)")},
        {SketchEditor::Tool::Point, "point", tr("Point"), tr("Click to place a point (P)")},
        {SketchEditor::Tool::Dimension, "dimension", tr("Dimension"),
         tr("Click a line, circle or arc, or two points, then type the value (D)")},
    };
    int i = 0;
    for (const auto& t : tools) {
        auto* b = makeButton(draw, t.icon, t.text, t.tip, true);
        b->setCheckable(true);
        group->addButton(b);
        dg->addWidget(b, i / 5, i % 5);
        tools_[t.tool] = b;
        connect(b, &QToolButton::clicked, this, [this, tool = t.tool] {
            // Dimension with a selection applies at once.
            if (tool == SketchEditor::Tool::Dimension && !editor_->selection().empty() &&
                editor_->tool() == SketchEditor::Tool::Select) {
                const QString err = editor_->dimensionSelection();
                if (!err.isEmpty()) hint_->setText("<span style='color:" + theme::hex(theme::Role::Error) + "'>" + err + "</span>");
                refresh();
                return;
            }
            editor_->setTool(tool);
        });
        ++i;
    }
    // Modifying tools share the grid (a separate group pushed Finish off short screens).
    const struct {
        SketchEditor::Tool tool;
        const char* icon;
        QString text, tip;
    } mods[] = {
        {SketchEditor::Tool::Trim, "trim", tr("Trim"), tr("Click the piece of a curve to cut away up to the curves crossing it (T)")},
        {SketchEditor::Tool::Extend, "extend", tr("Extend"), tr("Click near the end of a line or arc to lengthen it to the next curve (Shift+T)")},
        {SketchEditor::Tool::Offset, "offset", tr("Offset"),
         tr("Click a curve (its connected chain, or the selection), move the mouse and click, or type the distance (O)")},
        {SketchEditor::Tool::Project, "project", tr("Project"),
         tr("Click edges or faces of bodies to copy their outline into the sketch (J)")},
        {SketchEditor::Tool::Fillet, "sketch-fillet", tr("Fillet"),
         tr("Drag a corner where two lines meet, or click two lines, to round it (Shift+F)")},
    };
    for (const auto& t : mods) {
        auto* b = makeButton(draw, t.icon, t.text, t.tip, true);
        b->setCheckable(true);
        group->addButton(b);
        dg->addWidget(b, i / 5, i % 5);
        tools_[t.tool] = b;
        connect(b, &QToolButton::clicked, this, [this, tool = t.tool] { editor_->setTool(tool); });
        ++i;
    }
    construction_ = makeButton(draw, "construction", tr("Construction"),
                               tr("Helper geometry: not part of profiles. Toggles the selected curves, or the mode for new "
                                  "curves (X)"),
                               true);
    construction_->setCheckable(true);
    dg->addWidget(construction_, i / 5, i % 5);
    connect(construction_, &QToolButton::clicked, this, [this] {
        editor_->toggleConstruction();
        refresh();
    });
    draw->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    layout->addWidget(draw);


    // Constraints.
    auto* cons = new QGroupBox(tr("Constrain (select items first)"), this);
    auto* cg = new QGridLayout(cons);
    cg->setSpacing(0);
    const struct {
        const char* type;
        QString tip;
    } cs[] = {
        {"coincident", tr("Coincident: two points together, or a point on a curve")},
        {"horizontal", tr("Horizontal")},
        {"vertical", tr("Vertical")},
        {"parallel", tr("Parallel lines")},
        {"perpendicular", tr("Perpendicular lines")},
        {"tangent", tr("Tangent")},
        {"equal", tr("Equal length or radius")},
        {"concentric", tr("Concentric arcs/circles")},
        {"midpoint", tr("Point at the middle of a line")},
        {"symmetric", tr("Two points symmetric about a line")},
        {"fix", tr("Fix in place")},
    };
    i = 0;
    for (const auto& c : cs) {
        auto* b = makeButton(cons, QString("c-") + c.type, QString(), c.tip, false);
        cg->addWidget(b, i / 6, i % 6);
        constraints_[c.type] = b;
        connect(b, &QToolButton::clicked, this, [this, type = std::string(c.type)] {
            const QString err = editor_->applyConstraint(type);
            if (!err.isEmpty()) hint_->setText("<span style='color:" + theme::hex(theme::Role::Error) + "'>" + err + "</span>");
            refresh();
        });
        ++i;
    }
    cons->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    layout->addWidget(cons);

    status_ = new QLabel(this);
    status_->setWordWrap(true);
    layout->addWidget(status_);

    auto* listLabel = new QLabel(tr("Constraints and dimensions:"), this);
    listLabel->setToolTip(tr("Double-click a dimension to change it"));
    listLabel->setWordWrap(true);
    theme::style(listLabel, "color: {muted};");
    layout->addWidget(listLabel);
    list_ = new QListWidget(this);
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->setMinimumHeight(70);  // grows with the dock; Finish stays visible on small screens
    list_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    layout->addWidget(list_, 1);
    connect(list_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        const std::string id = item->data(Qt::UserRole).toString().toStdString();
        for (const auto& k : editor_->sketch().constraints) {
            if (k.id != id || !k.isDimension()) continue;
            bool ok = false;
            const QString v = QInputDialog::getText(this, tr("Dimension"), constraintText(k), QLineEdit::Normal,
                                                    QString::fromStdString(k.value), &ok);
            if (ok && !v.trimmed().isEmpty()) editor_->setDimensionValue(id, v.trimmed());
            refresh();
            return;
        }
    });
    auto* del = new QPushButton(icons::icon("delete"), tr("Delete constraint"), this);
    connect(del, &QPushButton::clicked, this, [this] {
        for (auto* item : list_->selectedItems()) editor_->removeConstraint(item->data(Qt::UserRole).toString().toStdString());
        refresh();
    });
    del->setText(QString());
    del->setToolTip(tr("Delete the selected constraints"));

    auto* buttons = new QHBoxLayout();
    buttons->addWidget(del);
    auto* finish = new QPushButton(icons::icon("finish-sketch"), tr("Finish Sketch"), this);
    finish->setToolTip(tr("Store the sketch in the timeline (Enter)"));
    finish->setDefault(true);
    finish_ = finish;
    auto* cancel = new QPushButton(tr("Cancel"), this);
    buttons->addStretch(1);
    buttons->addWidget(finish);
    buttons->addWidget(cancel);
    layout->addLayout(buttons);
    connect(finish, &QPushButton::clicked, this, &SketchPanel::finished);
    connect(cancel, &QPushButton::clicked, this, &SketchPanel::cancelled);

    // Keyboard shortcuts while sketching.
    auto shortcut = [this](const QKeySequence& key, std::function<void()> fn) {
        auto* a = new QAction(this);
        a->setShortcut(key);
        a->setShortcutContext(Qt::WindowShortcut);
        connect(a, &QAction::triggered, this, [this, fn] {
            if (isVisible() && editor_->isActive()) fn();
        });
        addAction(a);
    };
    shortcut(Qt::Key_L, [this] { editor_->setTool(SketchEditor::Tool::Line); });
    shortcut(Qt::Key_R, [this] { editor_->setTool(SketchEditor::Tool::Rectangle); });
    shortcut(Qt::Key_C, [this] { editor_->setTool(SketchEditor::Tool::Circle); });
    shortcut(Qt::Key_A, [this] { editor_->setTool(SketchEditor::Tool::Arc); });
    shortcut(Qt::Key_S, [this] { editor_->setTool(SketchEditor::Tool::Spline); });
    shortcut(Qt::Key_P, [this] { editor_->setTool(SketchEditor::Tool::Point); });
    shortcut(Qt::Key_D, [this] { editor_->setTool(SketchEditor::Tool::Dimension); });
    shortcut(Qt::Key_T, [this] { editor_->setTool(SketchEditor::Tool::Trim); });
    shortcut(QKeySequence(Qt::SHIFT | Qt::Key_T), [this] { editor_->setTool(SketchEditor::Tool::Extend); });  // E is Extrude
    shortcut(Qt::Key_O, [this] { editor_->setTool(SketchEditor::Tool::Offset); });
    shortcut(QKeySequence(Qt::SHIFT | Qt::Key_F), [this] { editor_->setTool(SketchEditor::Tool::Fillet); });  // F is Fit All
    shortcut(Qt::Key_J, [this] { editor_->setTool(SketchEditor::Tool::Project); });
    shortcut(Qt::Key_X, [this] {
        editor_->toggleConstruction();
        refresh();
    });
    // Delete is the main window's "remove" key; it deletes sketch items while sketching.

    connect(editor_, &SketchEditor::changed, this, &SketchPanel::refresh);
    connect(editor_, &SketchEditor::toolChanged, this, [this] {
        for (auto& [tool, b] : tools_) b->setChecked(tool == editor_->tool());
        construction_->setChecked(editor_->constructionMode());
        updateHint();
    });
    connect(editor_, &SketchEditor::message, this,
            [this](const QString& m) { hint_->setText("<span style='color:" + theme::hex(theme::Role::Warning) + "'>" + m + "</span>"); });
    setMinimumWidth(320);
}

QToolButton* SketchPanel::toolButton(SketchEditor::Tool tool) const {
    auto it = tools_.find(tool);
    return it == tools_.end() ? nullptr : it->second;
}

QToolButton* SketchPanel::constraintButton(const std::string& type) const {
    auto it = constraints_.find(type);
    return it == constraints_.end() ? nullptr : it->second;
}

void SketchPanel::start(const QString& title) {
    title_->setText(title);
    for (auto& [tool, b] : tools_) b->setChecked(tool == editor_->tool());
    construction_->setChecked(editor_->constructionMode());
    updateHint();
    refresh();
}

void SketchPanel::updateHint() {
    QString h;
    switch (editor_->tool()) {
        case SketchEditor::Tool::Select:
            h = tr("Click points or curves to select them (Ctrl adds), drag to move them. Double-click a value to change it.");
            break;
        case SketchEditor::Tool::Line:
            h = tr("Click to place points of connected lines. Lines close to horizontal or vertical snap to it. "
                   "Double-click or Esc ends; clicking the first point closes the shape. Or type the length.");
            break;
        case SketchEditor::Tool::Rectangle: h = tr("Click one corner, then the opposite one, or type the width and height.");
            break;
        case SketchEditor::Tool::Circle: h = tr("Click the centre, then a point on the circle, or type the diameter.");
            break;
        case SketchEditor::Tool::Arc: h = tr("Click the start point, the end point, then a point the arc passes through."); break;
        case SketchEditor::Tool::Spline:
            h = tr("Click the points the curve passes through. Double-click ends; clicking the first point closes it.");
            break;
        case SketchEditor::Tool::Point: h = tr("Click to place points."); break;
        case SketchEditor::Tool::Dimension:
            h = tr("Click a line (length), a circle (diameter) or an arc (radius), or two points (distance), then type "
                   "the value. Values may use parameters, e.g. width / 2.");
            break;
        case SketchEditor::Tool::Trim:
            h = tr("Click the part of a curve to remove. It is cut at the curves crossing it; a curve crossing "
                   "nothing is removed whole.");
            break;
        case SketchEditor::Tool::Extend:
            h = tr("Click a line or an arc near the end to lengthen. It grows until it meets another curve.");
            break;
        case SketchEditor::Tool::Offset:
            h = tr("Click a curve: it and the curves joined to it (or the selected curves) are copied at a distance. "
                   "Move the mouse and click, or type the distance and press Enter. Ctrl: no rounding.");
            break;
        case SketchEditor::Tool::Fillet:
            h = tr("Drag a corner, then its arrow as often as needed, or type the radius; Enter or a click elsewhere "
                   "finishes. Or click two lines: they are rounded where they meet.");
            break;
        case SketchEditor::Tool::Project:
            h = tr("Click edges or faces of bodies, or curves of other sketches: their outline is copied onto the "
                   "sketch plane. With Construction on, the copies are helper geometry.");
            break;
    }
    const auto t = editor_->tool();
    if (t != SketchEditor::Tool::Select && t != SketchEditor::Tool::Dimension && t != SketchEditor::Tool::Trim &&
        t != SketchEditor::Tool::Extend && t != SketchEditor::Tool::Offset && t != SketchEditor::Tool::Project &&
        t != SketchEditor::Tool::Fillet)
        h += "<br><i>" + tr("Points snap to points, the middles of lines (star), curves (cross), lines up with other points (dotted guide) and the grid; Ctrl: free.") + "</i>";
    hint_->setText(h);
    QTimer::singleShot(0, this, &SketchPanel::fitHeight);
}

void SketchPanel::refresh() {
    QTimer::singleShot(0, this, &SketchPanel::fitHeight);
    const auto& r = editor_->solveResult();
    QString text;
    if (!editor_->lastError().isEmpty())
        text = "<span style='color:" + theme::hex(theme::Role::Error) + "'>&#9888; " + editor_->lastError() + "</span>";
    else if (r.degreesOfFreedom == 0)
        text = "<span style='color:" + theme::hex(theme::Role::Success) + "'>&#10004; " + tr("Fully constrained: the sketch keeps its shape") + "</span>";
    else
        text = "<span style='color:" + theme::hex(theme::Role::Info) + "'>" +
               tr("Free to move: %1 degrees of freedom (blue items). Add dimensions or constraints to fix them.")
                   .arg(r.degreesOfFreedom) +
               "</span>";
    text += "<br>" + tr("Closed profiles: %1").arg(sketch::buildShapes(editor_->sketch(), editor_->frame()).profiles.size());
    status_->setText(text);

    list_->clear();
    for (const auto& k : editor_->sketch().constraints) {
        if (k.type == "fix" && !editor_->sketch().points.empty() && k.refs.front() == editor_->sketch().points.front().id)
            continue;  // the origin
        auto* item = new QListWidgetItem(constraintText(k), list_);
        item->setData(Qt::UserRole, QString::fromStdString(k.id));
        QString iconName = k.isDimension() ? "dimension" : "c-" + QString::fromStdString(k.type);
        if (k.type == "pointOnCurve") iconName = "c-pointOnCurve";
        item->setIcon(icons::icon(iconName));
        if (std::find(r.failing.begin(), r.failing.end(), k.id) != r.failing.end()) item->setForeground(theme::color(theme::Role::Error));
    }
    construction_->setChecked(editor_->constructionMode());
}

void SketchPanel::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    fitHeight();
}

void SketchPanel::fitHeight() {
    auto* l = layout();
    if (!l) return;
    // Sum of what each row asks for at this width (the box layout alone
    // under-counts wrapped labels and squeezed the tool grids together).
    const QMargins m = l->contentsMargins();
    const int inner = width() - m.left() - m.right();
    int h = m.top() + m.bottom();
    int rows = 0;
    for (int i = 0; i < l->count(); ++i) {
        QLayoutItem* it = l->itemAt(i);
        if (!it || it->isEmpty()) continue;
        int ih = std::max(it->sizeHint().height(), it->minimumSize().height());
        if (it->widget() && it->widget()->sizePolicy().verticalPolicy() == QSizePolicy::Ignored)
            ih = it->minimumSize().height();
        if (it->hasHeightForWidth())  // the plain hint assumes a narrow width
            ih = std::max(it->minimumSize().height(), it->heightForWidth(inner));
        h += ih;
        ++rows;
    }
    h += std::max(0, rows - 1) * l->spacing();
    if (h > 0 && h != minimumHeight()) setMinimumHeight(h);
}

}  // namespace modeler::app
