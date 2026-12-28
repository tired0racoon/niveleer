// Self-test steps of the forms, panels and dialogs: every value has a picture,
// nothing is cut off at any width a panel can have.
// SPDX-License-Identifier: MIT
#include "main_window.h"

#include "command_panel.h"
#include "dock_layout.h"
#include "panel_figures.h"
#include "parameters_dialog.h"
#include "plugin_dialog.h"
#include "print_workspace.h"
#include "printer_dialog.h"
#include "selection_panel.h"
#include "settings_dialog.h"
#include "smoke_kit.h"
#include "theme.h"
#include "viewport.h"

#include "modeler/features/command_descriptor.h"

#include <DockManager.h>

#include <QAbstractButton>
#include <QAction>
#include <QComboBox>
#include <QCoreApplication>
#include <QLineEdit>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QImage>
#include <QPainter>

#include <map>
#include <set>
#include <stdexcept>

namespace modeler::app {

void MainWindow::smokePanels(SmokeKit& kit) {
    auto& out = *kit.out;

    kit.step("drawings of the panels and dialogs", [&] {
        std::vector<std::pair<std::string, ui::Figure>> all;
        for (const auto& [group, key] : ui::figures::values()) all.emplace_back(group + " " + key, ui::figures::value(group, key));
        for (const auto& name : ui::figures::pictures()) all.emplace_back(name, ui::figures::picture(name));
        QImage sheet(8 * 124, static_cast<int>((all.size() + 7) / 8) * 100, QImage::Format_ARGB32);
        sheet.fill(theme::color(theme::Role::Base));
        QPainter p(&sheet);
        p.setRenderHint(QPainter::Antialiasing);
        for (std::size_t i = 0; i < all.size(); ++i) {
            const QRectF cell(static_cast<double>(i % 8) * 124, static_cast<double>(i / 8) * 100, 124, 100);
            p.setPen(theme::color(theme::Role::Muted));
            p.drawText(cell.adjusted(4, 2, 0, 0), Qt::AlignTop | Qt::AlignLeft, QString::fromStdString(all[i].first));
            if (!all[i].second) throw std::runtime_error("no drawing: " + all[i].first);
            all[i].second(p, cell.adjusted(8, 20, -8, -8), false);
        }
        p.end();
        if (const QString dir = qEnvironmentVariable("NIVELEER_SMOKE_SHOTS"); !dir.isEmpty()) sheet.save(dir + "/panel-figures.png");
        out << "     drawings: " << all.size() << "\n";
    });

    kit.step("every number, point and short choice of every command has its own picture", [&] {
        modified_ = false;
        newDocument();
        // Fields that are fine without one, with the reason.
        const std::map<std::string, std::string> allowed = {
            {"fasteners.insert_hole.size", "thread sizes: they differ only in the number"},
            {"parts.insert.size", "thread sizes"},
            {"parts.linear_bearing.size", "bearing types: names with numbers"},
        };
        std::vector<std::string> missing;
        int forms = 0;
        auto check = [&](const std::string& type) {
            if (!commandActive()) throw std::runtime_error(type + " did not start");
            ++forms;
            for (const std::string& key : panel_->keysWithoutDrawing())
                if (!allowed.count(type + "." + key)) missing.push_back(type + "." + key);
            // The form fits the narrowest panel without a horizontal scroll.
            if (panel_->formMinimumWidth() > 276) missing.push_back(type + " is " + std::to_string(panel_->formMinimumWidth()) + " px wide");
        };
        for (const char* type : {"box", "cylinder", "sphere"}) createPrimitive(type), check(type);
        for (const char* type : {"fillet", "chamfer"}) createEdgeFeature(type), check(type);
        createCombine("join"), check("combine");
        createSplit(), check("split_body");
        for (const char* type : {"extrude", "revolve", "sweep", "loft", "shell", "draft", "split_face", "hole", "move", "mirror",
                                 "pattern_rect", "pattern_circ", "cone", "torus", "surface_extrude", "surface_revolve", "surface_loft",
                                 "patch", "stitch", "thicken", "offset_surface", "extend_surface", "trim_surface", "mesh_to_brep",
                                 "construction_plane", "construction_axis", "construction_point"})
            createFeature(type), check(type);
        startCommand("sketch", {{"plane", ""}, {"offset", "0 mm"}}, {});
        check("sketch");
        endCommand();
        const auto commands = commands_.all();
        for (const auto& d : commands) {
            if (!actions_.count(QString::fromStdString("cmd:" + d.id))) {
                // Shown by a panel of its own: its numbers still need drawings.
                for (const auto& in : d.inputs)
                    if ((in.kind == features::InputKind::Length || in.kind == features::InputKind::Angle ||
                         in.kind == features::InputKind::Integer) && !diagrams::has("texture", in.key))
                        missing.push_back(d.id + "." + in.key);
                continue;
            }
            runGeneratedCommand(d.id);
            check(d.id);
            endCommand();
        }
        out << "     forms: " << forms << "\n";
        if (!missing.empty()) {
            std::string all;
            for (const auto& m : missing) all += "\n       " + m;
            throw std::runtime_error("without a picture or too wide:" + all);
        }
    });

    kit.step("command forms at 300, 340 and 700 px", [&] {
        modified_ = false;
        newDocument();
        const QSize before = panel_->size();
        auto shots = [&](const char* name) {
            kit.pump();
            for (int w : {300, 340, 700}) {
                panel_->setParent(nullptr);
                panel_->resize(w, 1000);
                panel_->show();
                for (int i = 0; i < 4; ++i) QCoreApplication::processEvents();
                kit.shotWidget(panel_, (std::string("form-") + name + "-" + std::to_string(w)).c_str());
                dockStack_->addWidget(panel_);
                dockStack_->setCurrentWidget(panel_);
            }
        };
        createFeature("extrude"), shots("extrude"), endCommand();
        createFeature("hole"), panel_->setChoiceValue("holeType", "countersink"), shots("hole"), endCommand();
        createFeature("move"), shots("move"), endCommand();
        createFeature("pattern_rect"), shots("pattern"), endCommand();
        for (const char* id : {"thread", "living_hinge", "box_with_lid", "gear", "text", "part_screw"})
            for (const auto& d : commands_.all())
                if (d.featureType == id) {
                    runGeneratedCommand(d.id);
                    shots(id);
                    endCommand();
                    break;
                }
        panel_->resize(before);
        modified_ = false;
        newDocument();
    });

    // A panel at the widths people give it.
    auto atWidths = [&](QWidget* w, const std::string& name) {
        const QSize before = w->size();
        for (int width : {300, 340}) {
            w->resize(width, 1000);
            kit.shotWidget(w, (name + "-" + std::to_string(width)).c_str());
        }
        w->resize(before);
    };

    kit.step("selection panel: rename, colour, material and hide, each one undo step", [&] {
        modified_ = false;
        newDocument();
        showIdlePanel();
        kit.pump();
        atWidths(selectionPage_, "selection-nothing");
        for (int i = 0; i < 2; ++i) {
            createPrimitive("box");
            acceptCommand();
            kit.pump();
        }
        const auto& bodies = model_.current().bodies;
        if (bodies.size() < 2) throw std::runtime_error("no two bodies");
        std::vector<std::string> ids;
        for (const auto& b : bodies) ids.push_back(b.id);
        auto select = [&](std::vector<PickedItem> items) {
            viewport_->setSelection(items);
            showIdlePanel();
            kit.pump();
        };
        PickedItem one, two;
        one.kind = two.kind = PickKind::Body;
        one.bodyId = ids[0];
        two.bodyId = ids[1];
        select({one});
        atWidths(selectionPage_, "selection-body");
        auto button = [&](const char* name) {
            auto* b = selectionPage_->findChild<QAbstractButton*>(name);
            if (!b) throw std::runtime_error(std::string("no button ") + name);
            return b;
        };
        QLineEdit* edit = selectionPage_->nameEdit();
        edit->setText("Lid");
        emit edit->editingFinished();
        if (objectName(ids[0]) != "Lid") throw std::runtime_error("not renamed");
        undoAct_->trigger();
        if (doc_.bodyNames().count(ids[0])) throw std::runtime_error("rename is not one undo step");
        select({one, two});
        atWidths(selectionPage_, "selection-bodies");
        QAbstractButton* color = nullptr;
        for (auto* b : selectionPage_->findChildren<QAbstractButton*>())
            if (b->objectName().startsWith("bodyColor-")) { color = b; break; }
        if (!color) throw std::runtime_error("no colour buttons");
        const auto colors = doc_.extra("colors").dump(), render = doc_.extra("render").dump();
        color->click();
        const auto all = doc_.extra("colors").dump();
        if (all == colors) throw std::runtime_error("no colour applied");
        undoAct_->trigger();
        if (doc_.extra("colors").dump() != colors) throw std::runtime_error("a colour is not one undo step");
        select({one, two});
        auto* material = selectionPage_->findChild<QComboBox*>("selectionMaterial");
        if (!material || material->count() < 2) throw std::runtime_error("no materials");
        material->setCurrentIndex(material->count() - 1);
        emit material->activated(material->count() - 1);
        if (doc_.extra("render").dump() == render) throw std::runtime_error("no material applied");
        undoAct_->trigger();
        if (doc_.extra("render").dump() != render) throw std::runtime_error("a material is not one undo step");
        select({one});
        button("selectionHide")->click();
        if (!hidden_.count(ids[0])) throw std::runtime_error("not hidden");
        hidden_.clear();
        refresh();
    });

    kit.step("every side panel at 300 and 340 px", [&] {
        std::string wide;
        const auto docks = docks_->manager()->dockWidgetsMap();
        for (auto it = docks.begin(); it != docks.end(); ++it) {
            ads::CDockWidget* d = it.value();
            QWidget* w = d->widget();
            if (!w || it.key().contains("view", Qt::CaseInsensitive)) continue;
            if (it.key() == "assistant") continue;  // lies along the bottom, not in a side column
            const bool wasClosed = d->isClosed();
            DockLayout::open(d);
            kit.pump();
            atWidths(w, "side-" + it.key().toStdString());
            QWidget* page = w;
            if (auto* area = qobject_cast<QScrollArea*>(w); area && area->widget()) page = area->widget();
            const int need = std::max(page->minimumSizeHint().width(), page->minimumWidth());
            out << "     " << it.key() << ": " << need << " px\n";
            if (need > 340) wide += "\n       " + it.key().toStdString() + ": " + std::to_string(need);
            if (wasClosed) DockLayout::close(d);
        }
        if (!wide.empty()) throw std::runtime_error("panels wider than 340 px:" + wide);
    });

    kit.step("pages of the settings, profiles, parameters and plugins dialogs", [&] {
        auto pages = [&](QDialog& dlg, const std::string& name) {
            dlg.show();
            auto* tabs = dlg.findChild<QTabWidget*>();
            for (int i = 0; i < (tabs ? tabs->count() : 1); ++i) {
                if (tabs) tabs->setCurrentIndex(i);
                kit.shotWidget(&dlg, (name + "-" + std::to_string(i + 1)).c_str());
            }
            dlg.close();
        };
        SettingsDialog settings(viewport_, actions_.at("perspective"), actions_.at("free-orbit"), actions_.at("grid"), this);
        pages(settings, "dialog-settings");
        QTemporaryDir dir;
        const auto& plan = print_->plan();
        ProfilesDialog profiles(dir.path(), plan.printer.id, plan.material.id, plan.process.id, this);
        pages(profiles, "dialog-profiles");
        core::ParameterTable table;
        table.set({"width", "60 mm", core::ValueKind::Length, "outer width"});
        table.set({"wall", "width / 30", core::ValueKind::Length, {}});
        ParametersDialog parameters(table, this);
        pages(parameters, "dialog-parameters");
        PluginDialog plugins(plugins_, dir.path(), this);
        pages(plugins, "dialog-plugins");
        modified_ = false;
        newDocument();
    });
}

}  // namespace modeler::app
