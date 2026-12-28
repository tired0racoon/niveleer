// Self-test of the command table: every command has one place on the toolbar
// and one in the menus, every tab fits the window, every command has an icon
// of the common style (and the contact sheets to look at them).
// SPDX-License-Identifier: MIT
#include <QAction>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QTabWidget>
#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "command_layout.h"
#include "icons.h"
#include "main_window.h"
#include "ribbon.h"
#include "smoke_kit.h"
#include "theme.h"

namespace modeler::app {

namespace {

[[noreturn]] void fail(const QString& what) { throw std::runtime_error(what.toStdString()); }

// Every icon of a tab at 16 and 30 px, and larger to judge the drawing, with
// the name of its command.
class IconSheet : public QWidget {
public:
    explicit IconSheet(const QList<QAction*>& actions) : actions_(actions) {
        setAutoFillBackground(true);
        resize(kColumns * kWidth + 16, (int(actions.size()) + kColumns - 1) / kColumns * kHeight + 16);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        int i = 0;
        for (QAction* a : actions_) {
            const QPoint at(8 + i % kColumns * kWidth, 8 + i / kColumns * kHeight);
            ++i;
            a->icon().paint(&p, QRect(at + QPoint(0, 4), QSize(64, 64)));
            a->icon().paint(&p, QRect(at + QPoint(72, 8), QSize(30, 30)));
            a->icon().paint(&p, QRect(at + QPoint(78, 48), QSize(16, 16)));
            p.setPen(theme::color(theme::Role::Text));
            p.drawText(QRect(at + QPoint(108, 6), QSize(kWidth - 112, 62)),
                       Qt::AlignVCenter | Qt::TextWordWrap,
                       a->iconText() + "\n" + a->objectName().section(':', -1));
        }
    }

private:
    static constexpr int kColumns = 5, kWidth = 232, kHeight = 78;
    QList<QAction*> actions_;
};

}  // namespace

void MainWindow::smokeCommandBars(SmokeKit& kit) {
    QTextStream& out = *kit.out;
    const QSize usual = size();
    auto pageOf = [&](const QString& tab) {
        auto* scroll = qobject_cast<QScrollArea*>(ribbon_->widget(ribbonIndex(tab)));
        auto* page = scroll ? qobject_cast<RibbonPage*>(scroll->widget()) : nullptr;
        if (!page) fail("no tab " + tab);
        return page;
    };

    kit.step("every command stands on exactly one tab, and the menus have all of them", [&] {
        QStringList ids;
        for (int i = 0; i < ribbon_->count(); ++i) ids << ribbon_->widget(i)->property("tabId").toString();
        out << "     tabs: " << ids.join(", ") << "\n";
        if (ids != QStringList{"Model", "Parts", "Sketch", "Print", "Show", "View"})
            fail("the tabs are not in the order of the work");
        if (ribbon_->isTabVisible(ribbonIndex("Sketch"))) fail("the Sketch tab shows without a sketch");

        // Not on the tabs: files, editing, settings (their menus), what stands
        // in the tab row, and the ends of a sketch (Finish and Cancel there).
        const QSet<QString> elsewhere{"new",         "open",          "save",          "saveas",
                                      "new_project", "open_project",  "quit",          "undo",
                                      "redo",        "remove",        "hide-selected", "ai_ask",
                                      "search",      "preferences",   "plugins",       "ai_settings",
                                      "ai_console",  "sketch:finish", "sketch:cancel"};
        QHash<QAction*, int> placed;
        for (const QString& id : ids)
            for (const RibbonGroup* g : pageOf(id)->groups())
                for (QAction* a : g->actions()) ++placed[a];
        QSet<QAction*> inMenus;
        std::function<void(QMenu*)> scan = [&](QMenu* m) {
            for (QAction* a : m->actions()) {
                inMenus << a;
                if (a->menu() && a->menu()->property("commandGroup").isValid()) scan(a->menu());
                if (a->menu() == sketchMenu_ && sketchMenu_) scan(sketchMenu_);
            }
        };
        for (QAction* top : menuBar()->actions()) scan(top->menu());

        QStringList wrong;
        for (const auto& [key, a] : actions_) {
            const int n = placed.value(a);
            if (elsewhere.contains(key)) {
                if (n) wrong << key + " (on a tab too)";
            } else if (n != 1) {
                wrong << QString("%1 (on %2 places)").arg(key).arg(n);
            }
            const bool inTabRow = key == "ai_console" || key == "sketch:finish" || key == "sketch:cancel";
            if (!inMenus.contains(a) && !inTabRow) wrong << key + " (in no menu)";
            if (a->toolTip().isEmpty()) wrong << key + " (no hint)";
            if (a->icon().isNull())
                wrong << key + " (no icon)";
            else if (!key.startsWith("cmd:") && !elsewhere.contains(key) && !icons::has(key) &&
                     !icons::has(key.section(':', -1)))
                wrong << key + " (no drawing)";
        }
        // A name in the table without a command is a slip of the pen.
        for (const CommandTab& t : commandLayout())
            for (const CommandGroup& g : t.groups)
                for (const QString& k : g.keys())
                    if (!actions_.count(k)) wrong << k + " (in the table, no such command)";
        if (!wrong.isEmpty()) fail("misplaced: " + wrong.join(", "));
        out << "     " << placed.size() << " commands on the tabs, " << inMenus.size()
            << " entries in the menus\n";

        // The menus follow the tabs.
        QStringList menus;
        for (QAction* top : menuBar()->actions()) menus << top->menu()->property("menuId").toString();
        if (menus !=
            QStringList{"File", "Edit", "Model", "Parts", "Print", "Show", "View", "Settings", "Help"})
            fail("menus: " + menus.join(", "));
        for (QAction* a : {actions_.at("thicken"), actions_.at("render"), actions_.at("publish")})
            out << "     " << a->text() << ": " << commandPlace(a) << "\n";
        for (QAction* top : menuBar()->actions()) {
            const QString id = top->menu()->property("menuId").toString();
            if (id != "Model" && id != "Parts" && id != "Print" && id != "Edit") continue;
            top->menu()->popup(mapToGlobal(QPoint(300, 200)));
            kit.pump();
            kit.shotWidget(top->menu(), ("menu-" + id.toLower()).toUtf8().constData());
            top->menu()->close();
        }
        if (!commandPlace(actions_.at("render")).startsWith(toolbarTabTitle("Show")))
            fail("the search names the wrong place");
    });

    kit.step("a command that hides takes its button, its group and its tab along", [&] {
        RibbonPage* page = pageOf("Show");
        RibbonGroup* pictures = nullptr;
        for (RibbonGroup* g : page->groups())
            if (g->property("groupId") == "Pictures") pictures = g;
        if (!pictures) fail("no Pictures group");
        QList<QAction*> all;
        for (RibbonGroup* g : page->groups()) all << g->actions();
        actions_.at("render")->setVisible(false);
        kit.pump();
        const bool groupHid = pictures->isHidden();
        for (QAction* a : all) a->setVisible(false);
        kit.pump();
        const bool tabHid = !ribbon_->isTabVisible(ribbonIndex("Show"));
        for (QAction* a : all) a->setVisible(true);
        kit.pump();
        if (!groupHid) fail("a group of hidden commands still shows");
        if (!tabHid) fail("a tab without commands still shows");
        if (!ribbon_->isTabVisible(ribbonIndex("Show")) || pictures->isHidden())
            fail("the tab did not come back");
    });

    kit.step("every tab fits a window of 1400 px, and gives way in one of 1100 px", [&] {
        static const char* const names[] = {"Full", "Rows", "Glyphs", "Menu"};
        ribbon_->setTabVisible(ribbonIndex("Sketch"), true);
        QStringList wrong;
        for (const int w : {1400, 1100}) {
            resize(w, usual.height());
            kit.pump();
            if (width() != w) wrong << QString("the window is %1 px wide, not %2").arg(width()).arg(w);
            for (const char* id : {"Model", "Parts", "Sketch", "Print", "Show", "View"}) {
                showRibbonTab(id);
                kit.pump();
                RibbonPage* page = pageOf(id);
                auto* scroll = static_cast<QScrollArea*>(ribbon_->currentWidget());
                if (scroll->horizontalScrollBar()->maximum() > 0)
                    wrong << QString("%1 scrolls at %2 px").arg(id).arg(w);
                int full = 0, now = 0;
                QStringList steps;
                for (RibbonGroup* g : page->groups()) {
                    if (g->isHidden()) continue;
                    full += g->widthAt(RibbonGroup::Full);
                    now += g->width();
                    if (g->step() != RibbonGroup::Full)
                        steps << g->property("groupId").toString() + " " + names[g->step()];
                    if (w == 1400 && g->step() == RibbonGroup::Menu)
                        wrong << QString("%1: a group is folded at 1400 px").arg(id);
                    for (RibbonButton* b : g->findChildren<RibbonButton*>())
                        if (!b->isHidden() && !g->rect().contains(b->geometry()))
                            wrong << QString("%1: a button is cut").arg(id);
                }
                out << "     " << w << " " << id << ": " << now << " px (all open: " << full << ") "
                    << steps.join(", ") << "\n";
                kit.shot(QString("bar-%1-%2").arg(QString(id).toLower()).arg(w).toUtf8().constData());
            }
        }
        ribbon_->setTabVisible(ribbonIndex("Sketch"), false);
        resize(usual);
        showRibbonTab("Model");
        kit.pump();
        if (!wrong.isEmpty()) fail(wrong.join("; "));
    });

    kit.step("contact sheets of the command icons", [&] {
        QList<CommandTab> tabs = commandLayout();
        for (const CommandTab& t : tabs) {
            QList<QAction*> acts;
            for (const CommandGroup& g : t.groups) acts << layoutActions(g.keys());
            IconSheet sheet(acts);
            sheet.show();
            kit.pump();
            kit.shotWidget(&sheet, ("icons-" + t.id.toLower()).toUtf8().constData());
        }
        IconSheet rest(
            layoutActions({"new", "open", "save", "saveas", "new_project", "open_project", "quit", "undo",
                           "redo", "remove", "hide-selected", "ai_ask", "ai_console", "ai_settings",
                           "preferences", "plugins", "sketch:finish", "sketch:cancel"}));
        rest.show();
        kit.pump();
        kit.shotWidget(&rest, "icons-other");
        // No two commands with the same picture.
        QHash<QByteArray, QString> seen;
        QStringList same;
        for (const CommandTab& t : tabs)
            for (const CommandGroup& g : t.groups)
                for (QAction* a : layoutActions(g.keys())) {
                    const QImage img =
                        a->icon().pixmap(QSize(30, 30), 1.0).toImage().convertToFormat(QImage::Format_ARGB32);
                    const QByteArray bits(reinterpret_cast<const char*>(img.constBits()), img.sizeInBytes());
                    if (seen.contains(bits)) same << a->objectName() + " = " + seen.value(bits);
                    seen.insert(bits, a->objectName());
                }
        if (!same.isEmpty()) fail("the same icon: " + same.join(", "));
    });
}

}  // namespace modeler::app
