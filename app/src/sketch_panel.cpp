// SPDX-License-Identifier: MIT
#include "sketch_panel.h"
#include "theme.h"

#include "icons.h"
#include "interface_icons.h"
#include "panel_kit.h"
#include "param_diagram_ctx.h"

#include <QAction>
#include <QActionGroup>
#include <QLayout>
#include <QResizeEvent>
#include <QTimer>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

namespace modeler::app {

namespace {

using Tool = SketchEditor::Tool;

// What to click, in order: the shape in grey, the clicks as numbered dots, the
// result in the accent colour.
void paintTool(QPainter& p, const QRectF& r, Tool tool) {
    static const std::string none;
    diagrams::onSheet(p, r, none, {}, [&](diagrams::Ctx& c) {
        using diagrams::Ctx;
        auto pen = [&](bool accent, double w = 1.8) {
            c.p.setPen(Ctx::pen(accent ? c.accent : c.outline, w));
            c.p.setBrush(Qt::NoBrush);
        };
        auto line = [&](QPointF a, QPointF b, bool accent = true, double w = 1.8) {
            pen(accent, w);
            c.p.drawLine(a, b);
        };
        auto click = [&](int n, QPointF at) {
            c.p.setPen(Qt::NoPen);
            c.p.setBrush(c.accent);
            c.p.drawEllipse(at, 6, 6);
            QFont f = QApplication::font();
            f.setPointSizeF(6.5);
            f.setBold(true);
            const QPointF q = c.p.transform().map(at);
            c.p.save();
            c.p.resetTransform();
            f.setPixelSize(10);
            c.p.setFont(f);
            c.p.setPen(theme::color(theme::Role::Base));
            c.p.drawText(QRectF(q.x() - 8, q.y() - 8, 16, 16), Qt::AlignCenter, QString::number(n));
            c.p.restore();
        };
        auto drag = [&](QPointF a, QPointF b) {
            line(a, b, true, 1.4);
            c.arrow(b, b - a, c.accent);
        };
        QPainterPath path;
        switch (tool) {
            case Tool::Select:
                line({14, 50}, {56, 14}, false);
                c.p.setBrush(theme::color(theme::Role::Base));
                c.p.setPen(Ctx::pen(c.accent, 1.8));
                c.p.drawEllipse(QPointF(56, 14), 4, 4);
                drag({62, 20}, {84, 42});
                break;
            case Tool::Line:
                line({14, 50}, {44, 14}), line({44, 14}, {86, 30});
                click(1, {14, 50}), click(2, {44, 14}), click(3, {86, 30});
                break;
            case Tool::Rectangle:
                pen(true);
                c.p.drawRect(QRectF(16, 12, 68, 40));
                click(1, {16, 52}), click(2, {84, 12});
                break;
            case Tool::Circle:
                pen(true);
                c.p.drawEllipse(QPointF(46, 32), 25, 25);
                c.dashed({46, 32}, {71, 32});
                click(1, {46, 32}), click(2, {71, 32});
                break;
            case Tool::Arc:
                path.moveTo(14, 48);
                path.quadTo(50, -16, 86, 48);
                pen(true);
                c.p.drawPath(path);
                click(1, {14, 48}), click(2, {86, 48}), click(3, {50, 16});
                break;
            case Tool::Spline:
                path.moveTo(10, 46);
                path.cubicTo(24, -4, 36, 10, 46, 32);
                path.cubicTo(56, 58, 70, 62, 90, 18);
                pen(true);
                c.p.drawPath(path);
                click(1, {10, 46}), click(2, {46, 32}), click(3, {90, 18});
                break;
            case Tool::Point: click(1, {30, 40}), click(2, {64, 22}); break;
            case Tool::Dimension: {
                line({16, 46}, {84, 46}, false, 2.2);
                const std::string key = "length";
                Ctx d{c.p, key, c.values, {}, c.fill, c.fill2, c.outline, c.faint, c.accent};
                d.linear("length", {16, 46}, {84, 46}, {0, -20});
                d.flush();
                click(1, {50, 46});
                break;
            }
            case Tool::Trim:
                line({34, 6}, {34, 58}, false), line({66, 6}, {66, 58}, false);
                line({8, 32}, {34, 32}, false), line({66, 32}, {92, 32}, false);
                c.dashed({34, 32}, {66, 32}, true);
                click(1, {50, 32});
                break;
            case Tool::Extend:
                line({78, 6}, {78, 58}, false), line({8, 32}, {44, 32}, false);
                drag({44, 32}, {76, 32});
                click(1, {38, 32});
                break;
            case Tool::Offset:
                pen(false);
                c.p.drawRoundedRect(QRectF(26, 18, 48, 28), 5, 5);
                pen(true);
                c.p.drawRoundedRect(QRectF(16, 8, 68, 48), 12, 12);
                click(1, {26, 32});
                break;
            case Tool::Project:
                c.body(QPolygonF{{26, 4}, {58, 4}, {66, 16}, {34, 16}}, true);
                c.body(QPolygonF{{34, 16}, {66, 16}, {66, 30}, {34, 30}});
                c.dashed({34, 30}, {34, 56}, true), c.dashed({66, 30}, {66, 56}, true);
                line({34, 56}, {66, 56}, true, 2.4);
                line({8, 56}, {92, 56}, false, 0.8);
                click(1, {50, 23});
                break;
            case Tool::Fillet:
                line({16, 54}, {16, 34}, false), line({44, 10}, {86, 10}, false);
                c.dashed({16, 34}, {16, 10}), c.dashed({16, 10}, {44, 10});
                path.moveTo(16, 36);
                path.quadTo(16, 10, 44, 10);
                pen(true, 2.2);
                c.p.drawPath(path);
                drag({17, 11}, {40, 34});
                break;
        }
    });
}

ui::Figure snapFigure() {
    return [](QPainter& p, const QRectF& r, bool) {
        static const std::string none;
        diagrams::onSheet(p, r, none, {}, [](diagrams::Ctx& c) {
            for (double x = 20; x <= 80; x += 15) c.p.setPen(diagrams::Ctx::pen(c.faint, 1.0)), c.p.drawLine(QPointF(x, 6), QPointF(x, 58));
            for (double y = 9; y <= 56; y += 15) c.p.setPen(diagrams::Ctx::pen(c.faint, 1.0)), c.p.drawLine(QPointF(14, y), QPointF(86, y));
            c.p.setPen(diagrams::Ctx::pen(c.accent, 2.0));
            c.p.drawLine(QPointF(74, 58), QPointF(54, 30));
            c.arrow({52, 27}, {-20, -28}, c.accent);
            c.p.setBrush(theme::color(theme::Role::Base));
            c.p.drawEllipse(QPointF(50, 24), 4.5, 4.5);
        });
    };
}

ui::Figure constructionFigure() {
    return [](QPainter& p, const QRectF& r, bool) {
        static const std::string none;
        diagrams::onSheet(p, r, none, {}, [](diagrams::Ctx& c) {
            c.body(QPolygonF{{16, 14}, {84, 14}, {84, 50}, {16, 50}});
            c.dashed({8, 56}, {92, 8}, true), c.dashed({8, 8}, {92, 56}, true);
        });
    };
}

// Names of the constraint types (context "SketchPanel").
const char* constraintSource(const std::string& type) {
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
    auto it = names.find(type);
    return it == names.end() ? nullptr : it->second;
}

// Settings keys of the remembered options.
const char* settingsKey(const QString& option) {
    if (option == "constraints") return "sketch/showConstraints";
    if (option == "dimensions") return "sketch/showDimensions";
    if (option == "points") return "sketch/showPoints";
    if (option == "snap") return "sketch/snap";
    return nullptr;
}

}  // namespace

QString SketchPanel::constraintText(const sketch::Constraint& k, bool items) {
    const char* source = constraintSource(k.type);
    QString text = source ? QCoreApplication::translate("SketchPanel", source) : QString::fromStdString(k.type);
    QStringList refs;
    for (const auto& r : k.refs) refs << QString::fromStdString(r);
    if (items) text += " (" + refs.join(", ") + ")";
    if (k.isDimension()) text += " = " + QString::fromStdString(k.value);
    return text;
}

void SketchPanel::createActions() {
    // `english` is the untranslated text, for the command search in both languages.
    auto make = [this](const QIcon& icon, const char* text, const QString& tip) {
        auto* a = new QAction(icon, tr(text), this);
        a->setProperty("englishText", QString::fromUtf8(text));
        a->setToolTip(tip);
        a->setStatusTip(tip);
        a->setEnabled(false);  // until a sketch is edited
        return a;
    };

    toolGroup_ = new QActionGroup(this);
    toolGroup_->setExclusive(true);
    const struct {
        SketchEditor::Tool tool;
        const char* icon;
        const char* text;
        QString tip;
    } tools[] = {
        {SketchEditor::Tool::Select, "select-tool", QT_TR_NOOP("Select"), tr("Select and drag points and curves (Esc)")},
        {SketchEditor::Tool::Line, "line", QT_TR_NOOP("Line"), tr("Click points one after another; double-click or Esc ends (L)")},
        {SketchEditor::Tool::Rectangle, "rectangle", QT_TR_NOOP("Rectangle"), tr("Click two opposite corners (R)")},
        {SketchEditor::Tool::Circle, "circle", QT_TR_NOOP("Circle"), tr("Click the centre, then a point on the circle (C)")},
        {SketchEditor::Tool::Arc, "arc", QT_TR_NOOP("Arc"), tr("Click the start, the end, then a point the arc passes through (A)")},
        {SketchEditor::Tool::Spline, "spline", QT_TR_NOOP("Spline"), tr("Click the points of a smooth curve; double-click ends (S)")},
        {SketchEditor::Tool::Point, "point", QT_TR_NOOP("Point"), tr("Click to place a point (P)")},
        {SketchEditor::Tool::Dimension, "dimension", QT_TR_NOOP("Dimension"),
         tr("Click a line, circle or arc, or two points, then type the value (D)")},
        {SketchEditor::Tool::Trim, "trim", QT_TR_NOOP("Trim"), tr("Click the piece of a curve to cut away up to the curves crossing it (T)")},
        {SketchEditor::Tool::Extend, "extend", QT_TR_NOOP("Extend"),
         tr("Click near the end of a line or arc to lengthen it to the next curve (Shift+T)")},
        {SketchEditor::Tool::Offset, "offset", QT_TR_NOOP("Offset"),
         tr("Click a curve (its connected chain, or the selection), move the mouse and click, or type the distance (O)")},
        {SketchEditor::Tool::Project, "project", QT_TR_NOOP("Project"),
         tr("Click edges or faces of bodies to copy their outline into the sketch (J)")},
        {SketchEditor::Tool::Fillet, "sketch-fillet", QT_TR_NOOP("Fillet"),
         tr("Drag a corner where two lines meet, or click two lines, to round it (Shift+F)")},
    };
    for (const auto& t : tools) {
        QAction* a = make(icons::icon(t.icon), t.text, t.tip);
        a->setObjectName(QString("sketch:") + t.icon);
        a->setCheckable(true);
        toolGroup_->addAction(a);
        toolActs_[t.tool] = a;
        connect(a, &QAction::triggered, this, [this, tool = t.tool] {
            // Dimension with a selection applies at once.
            if (tool == SketchEditor::Tool::Dimension && !editor_->selection().empty() &&
                editor_->tool() == SketchEditor::Tool::Select) {
                const QString err = editor_->dimensionSelection();
                if (!err.isEmpty()) showMessage(err, true);
                refresh();
                syncOptions();  // the tool stays Select
                return;
            }
            editor_->setTool(tool);
        });
    }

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
    for (const auto& c : cs) {
        const char* source = constraintSource(c.type);
        auto* a = new QAction(icons::icon(QString("c-") + c.type), QCoreApplication::translate("SketchPanel", source), this);
        a->setProperty("englishText", QString::fromUtf8(source));
        a->setObjectName(QString("sketch:c-") + c.type);
        a->setToolTip(c.tip + " — " + tr("select items first"));
        a->setStatusTip(c.tip);
        a->setEnabled(false);
        constraintActs_.emplace_back(c.type, a);
        connect(a, &QAction::triggered, this, [this, type = std::string(c.type)] {
            const QString err = editor_->applyConstraint(type);
            if (!err.isEmpty()) showMessage(err, true);
            refresh();
        });
    }

    // Options.
    auto option = [&](const QString& key, const QIcon& icon, const char* text, const QString& tip, bool checkable) {
        QAction* a = make(icon, text, tip);
        a->setObjectName("sketch:" + key);
        a->setCheckable(checkable);
        if (const char* s = settingsKey(key)) a->setChecked(QSettings().value(s, true).toBool());
        optionActs_.emplace_back(key, a);
        return a;
    };
    QAction* showCons = option("constraints", uiIcon("show-constraints"), QT_TR_NOOP("Show Constraints"),
                               tr("Show the signs of the constraints (H, V, =, ...) on the sketch"), true);
    QAction* showDims = option("dimensions", uiIcon("show-dimensions"), QT_TR_NOOP("Show Dimensions"),
                               tr("Show the dimension values on the sketch"), true);
    QAction* showPts = option("points", uiIcon("show-points"), QT_TR_NOOP("Show Points"),
                              tr("Show the points of the sketch; when off, only picked points and the one under the cursor are drawn"),
                              true);
    QAction* snap = option("snap", uiIcon("snap"), QT_TR_NOOP("Snap"),
                           tr("New points snap to the grid, to points, to curves and line up with other points; Ctrl places freely"),
                           true);
    QAction* constr = option("construction", icons::icon("construction"), QT_TR_NOOP("Construction Mode"),
                             tr("Helper geometry: not part of profiles. Toggles the selected curves, or the mode for new "
                                "curves (X)"),
                             true);
    constr->setIconText(tr("Construction"));
    showCons->setIconText(tr("Constraints"));
    showDims->setIconText(tr("Dimensions"));
    showPts->setIconText(tr("Points"));
    QAction* look = option("look-at", uiIcon("look-at"), QT_TR_NOOP("Look At"),
                           tr("Turn the camera to look straight at the sketch plane"), false);
    QAction* section = option("section", uiIcon("section-plane"), QT_TR_NOOP("Section"),
                              tr("Cut the model at the sketch plane to see what is behind it; off again when the sketch ends"),
                              true);
    auto remember = [](const QString& key) {
        return [key](bool on) {
            if (const char* s = settingsKey(key)) QSettings().setValue(s, on);
        };
    };
    connect(showCons, &QAction::toggled, editor_, &SketchEditor::setShowConstraints);
    connect(showDims, &QAction::toggled, editor_, &SketchEditor::setShowDimensions);
    connect(showPts, &QAction::toggled, editor_, &SketchEditor::setShowPoints);
    connect(snap, &QAction::toggled, editor_, &SketchEditor::setSnap);
    connect(showCons, &QAction::toggled, this, remember("constraints"));
    connect(showDims, &QAction::toggled, this, remember("dimensions"));
    connect(showPts, &QAction::toggled, this, remember("points"));
    connect(snap, &QAction::toggled, this, remember("snap"));
    editor_->setShowConstraints(showCons->isChecked());
    editor_->setShowDimensions(showDims->isChecked());
    editor_->setShowPoints(showPts->isChecked());
    editor_->setSnap(snap->isChecked());
    connect(constr, &QAction::triggered, this, [this] {
        editor_->toggleConstruction();
        refresh();
        syncOptions();
    });
    connect(look, &QAction::triggered, this, [this] {
        if (editor_->isActive()) editor_->viewport()->lookAlong(editor_->frame(), true);
    });
    connect(section, &QAction::toggled, this, &SketchPanel::setSection);

    finishAct_ = make(icons::icon("finish-sketch"), QT_TR_NOOP("Finish Sketch"), tr("Store the sketch in the timeline (Enter)"));
    finishAct_->setObjectName("sketch:finish");
    finishAct_->setIconText(tr("Finish"));
    cancelAct_ = make(uiIcon("cancel"), QT_TR_NOOP("Cancel Sketch"), tr("Leave the sketch without keeping the changes"));
    cancelAct_->setObjectName("sketch:cancel");
    cancelAct_->setIconText(tr("Cancel"));
    connect(finishAct_, &QAction::triggered, this, &SketchPanel::finished);
    connect(cancelAct_, &QAction::triggered, this, &SketchPanel::cancelled);
}

SketchPanel::SketchPanel(SketchEditor* editor, QWidget* parent) : QWidget(parent), editor_(editor) {
    createActions();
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
    // Finish and Cancel are at the right end of the toolbar, like for every mode.

    state_ = new ui::StatusCard(icons::icon("finish-sketch"), {}, this);
    layout->addWidget(state_);
    message_ = new QLabel(this);
    message_->setWordWrap(true);
    message_->hide();
    layout->addWidget(message_);

    // The tool in use: its name, what to click, the rest behind "?".
    toolName_ = ui::sectionTitle({}, this);
    layout->addWidget(toolName_);
    auto* toolRow = new QHBoxLayout();
    toolRow->setSpacing(10);
    toolPicture_ = new ui::FigureView({}, nullptr, this, QSize(116, 74));
    toolRow->addWidget(toolPicture_, 0, Qt::AlignTop);
    hint_ = new ui::HelpText(this);
    toolRow->addWidget(hint_, 1);
    layout->addLayout(toolRow);

    // How the tool draws. What is shown is switched on the toolbar.
    auto* cards = new QHBoxLayout();
    cards->setSpacing(ui::kGap);
    for (const auto& [key, figure] : {std::pair{"snap", snapFigure()}, std::pair{"construction", constructionFigure()}}) {
        QAction* a = optionAction(key);
        auto* card = new ui::ChoiceCard(a->iconText(), figure, this);
        card->setCompact(true);
        card->setMaximumWidth(120);
        card->setToolTip(a->toolTip());
        card->setChecked(a->isChecked());
        cards->addWidget(card, 1);
        optionBoxes_[key] = card;
        connect(card, &QAbstractButton::clicked, a, [a, card] {
            if (a->isChecked() != card->isChecked()) a->trigger();
        });
        connect(a, &QAction::toggled, card, [card](bool on) { card->setChecked(on); });
        connect(a, &QAction::changed, card, [a, card] { card->setEnabled(a->isEnabled()); });
    }
    cards->addStretch(1);
    layout->addLayout(cards);

    auto* listRow = new QHBoxLayout();
    listTitle_ = ui::sectionTitle(tr("Dimensions and constraints"), this);
    listTitle_->setToolTip(tr("Double-click a dimension to change it"));
    listRow->addWidget(listTitle_, 1);
    layout->addLayout(listRow);
    list_ = new QListWidget(this);
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->setIconSize({20, 20});
    list_->setMinimumHeight(70);
    list_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    layout->addWidget(list_, 1);
    empty_ = ui::note(tr("Nothing yet. Click Dimension on the toolbar, then a line, to give it a size."), this);
    layout->addWidget(empty_);
    layout->addStretch(0);
    connect(list_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        const std::string id = item->data(Qt::UserRole).toString().toStdString();
        for (const auto& k : editor_->sketch().constraints) {
            if (k.id != id || !k.isDimension()) continue;
            bool ok = false;
            const QString v = QInputDialog::getText(this, tr("Dimension"), constraintText(k, false), QLineEdit::Normal,
                                                    QString::fromStdString(k.value), &ok);
            if (ok && !v.trimmed().isEmpty()) editor_->setDimensionValue(id, v.trimmed());
            refresh();
            return;
        }
    });
    del_ = ui::iconButton(icons::icon("delete"), tr("Delete the selected constraints"), this);
    connect(del_, &QToolButton::clicked, this, [this] {
        for (auto* item : list_->selectedItems()) editor_->removeConstraint(item->data(Qt::UserRole).toString().toStdString());
        refresh();
    });
    connect(list_, &QListWidget::itemSelectionChanged, this, [this] { del_->setEnabled(!list_->selectedItems().isEmpty()); });
    del_->setEnabled(false);
    listRow->addWidget(del_);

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
    shortcut(Qt::Key_X, [this] { optionAction("construction")->trigger(); });
    // Delete is the main window's "remove" key; it deletes sketch items while sketching.

    connect(editor_, &SketchEditor::changed, this, &SketchPanel::refresh);
    connect(editor_, &SketchEditor::toolChanged, this, [this] {
        syncOptions();
        updateHint();
    });
    connect(editor_, &SketchEditor::activeChanged, this, &SketchPanel::sessionChanged);
    connect(editor_, &SketchEditor::message, this,
            [this](const QString& m) { showMessage(m, false); });
    setMinimumWidth(280);
}

QAction* SketchPanel::toolAction(SketchEditor::Tool tool) const {
    auto it = toolActs_.find(tool);
    return it == toolActs_.end() ? nullptr : it->second;
}

QAction* SketchPanel::constraintAction(const std::string& type) const {
    for (const auto& [t, a] : constraintActs_)
        if (t == type) return a;
    return nullptr;
}

QAction* SketchPanel::optionAction(const QString& name) const {
    for (const auto& [k, a] : optionActs_)
        if (k == name) return a;
    return nullptr;
}

QAbstractButton* SketchPanel::optionBox(const QString& name) const {
    auto it = optionBoxes_.find(name);
    return it == optionBoxes_.end() ? nullptr : it->second;
}

void SketchPanel::showMessage(const QString& text, bool error) {
    theme::style(message_, error ? "color: {error};" : "color: {warning};");
    message_->setText(text);
    message_->setVisible(!text.isEmpty());
    QTimer::singleShot(0, this, &SketchPanel::fitHeight);
}

std::vector<std::pair<QString, QAction*>> SketchPanel::actions() const {
    std::vector<std::pair<QString, QAction*>> out;
    for (QAction* a : toolGroup_->actions()) out.emplace_back(a->objectName().mid(7), a);
    for (const auto& [t, a] : constraintActs_) out.emplace_back("c-" + QString::fromStdString(t), a);
    for (const auto& [k, a] : optionActs_) out.emplace_back(k == "constraints" || k == "dimensions" || k == "points" ? "show-" + k : k, a);
    out.emplace_back("finish", finishAct_);
    out.emplace_back("cancel", cancelAct_);
    return out;
}

void SketchPanel::syncOptions() {
    for (auto& [tool, a] : toolActs_) a->setChecked(tool == editor_->tool());
    if (QAction* c = optionAction("construction")) {
        QSignalBlocker b(c);
        c->setChecked(editor_->constructionMode());
        if (QAbstractButton* box = optionBox("construction")) box->setChecked(editor_->constructionMode());
    }
}

void SketchPanel::sessionChanged(bool active) {
    for (const auto& [key, a] : actions()) a->setEnabled(active);
    if (!active) {
        if (QAction* s = optionAction("section"); s && s->isChecked()) s->setChecked(false);  // the cut ends with the sketch
        editor_->viewport()->setSectionPlane(nullptr);
    }
}

void SketchPanel::setSection(bool on) {
    Viewport* v = editor_->viewport();
    if (on && editor_->isActive()) {
        const kernel::Frame f = editor_->frame();
        v->setSectionPlane(&f);
    } else {
        v->setSectionPlane(nullptr);
    }
}

void SketchPanel::start(const QString& title) {
    title_->setText(title);
    syncOptions();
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
        h += " " + tr("Points snap to points, the middles of lines (star), curves (cross), lines up with other points (dotted guide) and the grid; Ctrl: free.");
    hint_->setText(h);
    if (QAction* a = toolAction(t)) toolName_->setText(a->text());
    toolPicture_->setFigure([t](QPainter& p, const QRectF& r, bool) { paintTool(p, r, t); });
    showMessage({}, false);
    QTimer::singleShot(0, this, &SketchPanel::fitHeight);
}

void SketchPanel::refresh() {
    QTimer::singleShot(0, this, &SketchPanel::fitHeight);
    const auto& r = editor_->solveResult();
    const int profiles = static_cast<int>(sketch::buildShapes(editor_->sketch(), editor_->frame()).profiles.size());
    using State = ui::StatusCard::State;
    if (!editor_->lastError().isEmpty()) {
        state_->setTitle(tr("The constraints contradict each other"));
        state_->setState(State::Problem, editor_->lastError());
    } else if (editor_->sketch().curves.empty()) {
        state_->setTitle(tr("An empty sketch"));
        state_->setState(State::Off, tr("Pick a tool on the toolbar and draw in the view"));
    } else {
        const bool fixed = r.degreesOfFreedom == 0;
        state_->setTitle(fixed ? tr("The shape is fixed") : tr("Can still move: %1").arg(r.degreesOfFreedom));
        state_->setState(fixed ? State::Ready : State::Busy, tr("Closed profiles: %1").arg(profiles));
        state_->setToolTip(fixed ? tr("Fully constrained: the sketch keeps its shape")
                                 : tr("Free to move: %1 degrees of freedom (blue items). Add dimensions or constraints to fix them.")
                                       .arg(r.degreesOfFreedom));
    }

    list_->clear();
    for (bool dimensions : {true, false})  // the sizes first
        for (const auto& k : editor_->sketch().constraints) {
            if (k.isDimension() != dimensions) continue;
            if (k.type == "fix" && !editor_->sketch().points.empty() && k.refs.front() == editor_->sketch().points.front().id)
                continue;  // the origin
            auto* item = new QListWidgetItem(constraintText(k, false), list_);
            item->setToolTip(constraintText(k));
            item->setData(Qt::UserRole, QString::fromStdString(k.id));
            item->setIcon(icons::icon(k.isDimension() ? "dimension" : "c-" + QString::fromStdString(k.type)));
            if (std::find(r.failing.begin(), r.failing.end(), k.id) != r.failing.end())
                item->setForeground(theme::color(theme::Role::Error));
        }
    list_->setVisible(list_->count() > 0);
    del_->setVisible(list_->count() > 0);
    empty_->setVisible(list_->count() == 0);
    syncOptions();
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
