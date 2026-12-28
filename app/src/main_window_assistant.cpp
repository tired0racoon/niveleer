// AI assistants and the open window: the live link (libs/assist) serves
// niveleer-cli and MCP clients on this computer. Read-only tools look at the
// design; "apply" edits it as one undo step named "AI: ...", and "@selection"
// lets the user point at what the assistant should work on.
// SPDX-License-Identifier: MIT
#include "main_window.h"
#include "ai_console.h"
#include "analysis_tools.h"
#include "customize_dialog.h"
#include "dock_layout.h"
#include "print_workspace.h"
#include "publish_panel.h"
#include "render_panel.h"
#include "render_scenes.h"
#include "smoke_kit.h"
#include "viewport.h"

#include "modeler/assist/assist.h"
#include "modeler/assist/design_settings.h"
#include "modeler/assist/live.h"

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QClipboard>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QTextStream>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <chrono>
#include <filesystem>
#include <set>
#include <future>

namespace modeler::app {

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

QString cliPath() {
#if defined(_WIN32)
    const QString name = "niveleer-cli.exe";
#else
    const QString name = "niveleer-cli";
#endif
    return QDir(QCoreApplication::applicationDirPath()).filePath(name);
}

}  // namespace

// The open design as the tools see it.
class AssistantWorkspace final : public assist::Workspace {
public:
    explicit AssistantWorkspace(MainWindow& w) : w_(w) {}
    std::string label() const override {
        return "open window: " + (w_.filePath_.isEmpty() ? std::string("unsaved design") : w_.filePath_.toStdString());
    }
    features::Model& model() override {
        if (w_.publish_) w_.publish_->flush();  // listing text still being typed counts
        w_.model_.recompute();
        return w_.model_;
    }
    const features::FeatureRegistry& registry() const override { return w_.registry_; }
    const std::vector<features::CommandDescriptor>& commands() const override { return w_.commands_.all(); }
    void commit(const core::Document& next, const std::string& label) override {
        if (w_.commandActive() || w_.sketchActive())
            throw std::runtime_error("The user is in the middle of a command or a sketch; ask them to finish it first");
        // Undoing an edit of the visibility goes back to what is hidden now.
        if (assist::readHidden(next).step != assist::readHidden(w_.doc_).step)
            assist::writeHidden(w_.doc_, {w_.hidden_, assist::readHidden(w_.doc_).step});
        w_.runCommand(qs(label), [&] { w_.doc_.restore(next); });
        w_.statusBar()->showMessage(MainWindow::tr("AI assistant: %1").arg(qs(label.rfind("AI: ", 0) == 0 ? label.substr(4) : label)), 8000);
    }
    std::vector<const assist::Extension*> extensions() const override {
        if (!w_.assistSettings_) {
            assist::DesignSettingsHost host;
            host.profiles = [w = &w_] { return w->print_ ? w->print_->profiles() : print::ProfileLibrary::builtinPresets(); };
            host.documentPath = [w = &w_] { return std::filesystem::path(w->filePath_.toStdWString()); };
            w_.assistSettings_ = assist::makeDesignSettings(std::move(host));
        }
        return {w_.assistSettings_.get()};
    }
    std::set<std::string> hidden() override { return w_.hidden_; }
    std::string setView(const std::string& view, const std::string& mode) override {
        if (w_.commandActive() || w_.sketchActive()) return "The user is in the middle of a command or a sketch; ask them to finish it first";
        static const std::vector<std::pair<std::string, V3d_TypeOfOrientation>> views = {
            {"iso", V3d_XposYnegZpos}, {"front", V3d_Yneg}, {"back", V3d_Ypos},     {"left", V3d_Xneg},
            {"right", V3d_Xpos},       {"top", V3d_Zpos},   {"bottom", V3d_Zneg}};
        const auto it = std::find_if(views.begin(), views.end(), [&](const auto& v) { return v.first == view; });
        if (view.empty() && mode.empty()) return "Give \"view\" or \"mode\"";
        if (!view.empty() && view != "fit" && it == views.end())
            return "Unknown view '" + view + "'; use iso, front, back, left, right, top, bottom or fit";
        if (!mode.empty() && mode != "model" && mode != "print" && mode != "render")
            return "Unknown mode '" + mode + "'; use model, print or render";
        if (mode == "render" && w_.plugins_.renderers().empty()) return "The Render plugin is switched off";
        if (!mode.empty()) {
            if (w_.print_ && w_.print_->active() != (mode == "print")) w_.print_->setActive(mode == "print");
            if (w_.viewport_->renderMode() != (mode == "render")) mode == "render" ? w_.enterRender() : w_.leaveRender();
        }
        if (it != views.end()) w_.viewport_->setStandardView(it->second, false);
        if (!view.empty()) w_.viewport_->fitModel();
        return {};
    }
    std::vector<std::string> selection() const override {
        std::vector<std::string> out;
        for (const auto& p : w_.viewport_->selection()) out.push_back(MainWindow::SelectionContext::ref(p));
        return out;
    }
    bool select(const std::vector<std::string>& refs) override {
        std::vector<PickedItem> items;
        std::set<SelectionFilter> kinds;
        for (const auto& r : refs) {
            const auto bar = r.find('|');
            items.push_back(bar == std::string::npos ? PickedItem{r, {}, {}} : PickedItem{r.substr(0, bar), r.substr(bar + 1), {}});
            const std::string name = bar == std::string::npos ? std::string() : r.substr(bar + 1);
            if (!w_.model_.body(items.back().bodyId)) kinds.insert(SelectionFilter::Auto);  // sketch curves, planes
            else if (name.empty()) kinds.insert(SelectionFilter::Body);
            else kinds.insert(name.find('|') != std::string::npos ? SelectionFilter::Edge : SelectionFilter::Face);
        }
        // Faces are picked in the face mode, edges in the edge mode, as the user would.
        if (kinds.size() == 1 && *kinds.begin() != SelectionFilter::Auto) w_.viewport_->setSelectionFilter(*kinds.begin());
        else if (kinds.size() > 1) w_.viewport_->setSelectionFilter(SelectionFilter::Auto);
        if (items.empty()) w_.viewport_->clearSelection();
        else w_.viewport_->setSelection(items);
        return true;
    }
    std::string screenshot() override {
        const qreal dpr = w_.viewport_->devicePixelRatioF();
        QImage img = w_.viewport_->viewImage(int(w_.viewport_->width() * dpr), int(w_.viewport_->height() * dpr));
        if (img.isNull()) return {};
        if (img.width() > 1400) img = img.scaledToWidth(1400, Qt::SmoothTransformation);
        QByteArray bytes;
        QBuffer buf(&bytes);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        return bytes.toStdString();
    }
    std::string exportTo(const std::string& path, const std::string& format) override {
        const std::string key = format.empty() ? std::filesystem::path(path).extension().string() : format;
        sdk::IExporter* exporter = w_.plugins_.findExporter(key);
        if (!exporter) return "No exporter for '" + key + "'";
        std::vector<pluginhost::ExportMessage> messages;
        std::vector<kernel::Body> bodies = model().bodies();
        for (auto& b : bodies) b.visible = !w_.hidden_.count(b.id);  // as File > Export does
        const bool ok = pluginhost::exportBodies(*exporter, bodies, w_.currentDesignName().toStdString(),
                                                 std::filesystem::path(path), "{}", messages);
        std::string text;
        for (const auto& m : messages) text += (text.empty() ? "" : "; ") + m.text;
        return ok ? std::string() : (text.empty() ? "Export failed" : text);
    }

private:
    MainWindow& w_;
};

void MainWindow::syncHidden() {
    const assist::HiddenState h = assist::readHidden(doc_);
    if (h.step == hiddenStep_) return;
    hiddenStep_ = h.step;
    hidden_ = h.ids;
}

core::Document MainWindow::documentToSave() const {
    core::Document copy = doc_;
    // Only what still exists; ids of removed features are not worth keeping.
    std::set<std::string> ids;
    for (const auto& id : hidden_)
        if (model_.body(id) || doc_.feature(id)) ids.insert(id);
    assist::writeHidden(copy, {ids, assist::readHidden(doc_).step});
    return copy;
}

std::string MainWindow::assistantRequest(const std::string& line) {
    assist::ToolResult r;
    try {
        const auto j = core::Json::parse(line);
        AssistantWorkspace ws(*this);
        r = assist::runTool(j.value("tool", ""), j.value("args", core::Json::object()), ws);
    } catch (const std::exception& e) {
        r = assist::ToolResult::failure(std::string("Bad request: ") + e.what());
    }
    return r.toJson().dump();
}

void MainWindow::initAssistant() {
    liveBadge_ = new QToolButton(this);
    liveBadge_->setAutoRaise(true);
    liveBadge_->setCursor(Qt::PointingHandCursor);
    connect(liveBadge_, &QToolButton::clicked, this, &MainWindow::showAssistantDialog);
    statusBar()->addPermanentWidget(liveBadge_);
    setAssistantEnabled(QSettings().value("assistant/enabled", true).toBool());
}

void MainWindow::stopAssistant() {
    liveStopping_->store(true);
    if (live_) live_->stop();
    live_.reset();
    if (consoleLive_) consoleLive_->stop();  // the AI console's private endpoint
    consoleLive_.reset();
}

std::function<std::string(const std::string&)> MainWindow::makeLiveHandler() {
    // The server thread hands each request to the GUI thread and waits; it
    // gives up when the window stops the link, so closing never hangs.
    auto stopping = liveStopping_;
    return [this, stopping](const std::string& line) -> std::string {
        auto promise = std::make_shared<std::promise<std::string>>();
        std::future<std::string> answer = promise->get_future();
        QMetaObject::invokeMethod(
            this, [this, line, promise] { promise->set_value(assistantRequest(line)); }, Qt::QueuedConnection);
        while (answer.wait_for(std::chrono::milliseconds(100)) != std::future_status::ready)
            if (stopping->load()) return assist::ToolResult::failure("Niveleer is closing").toJson().dump();
        return answer.get();
    };
}

void MainWindow::setAssistantEnabled(bool on) {
    QSettings().setValue("assistant/enabled", on);
    stopAssistant();
    liveError_.clear();
    if (on) {
        liveStopping_ = std::make_shared<std::atomic<bool>>(false);
        live_ = std::make_unique<assist::LiveServer>(makeLiveHandler());
        std::string error;
        if (!live_->start(error)) {
            liveError_ = error.rfind("Another", 0) == 0 ? tr("Another Niveleer window already serves AI assistants.")
                                                         : tr("AI assistants cannot connect: %1").arg(qs(error));
            live_.reset();
        }
    }
    // Console sessions of this window keep working when another window owns the shared link.
    if (on && !live_ && aiConsole_ && aiConsole_->sessionCount() > 0) consoleLiveEndpoint();
    if (liveBadge_) {
        const bool listening = live_ != nullptr;
        liveBadge_->setText(listening ? tr("AI: on") : tr("AI: off"));
        liveBadge_->setToolTip(listening ? tr("AI assistants on this computer can work with the open design. Click for setup.")
                                         : (liveError_.isEmpty() ? tr("AI assistants cannot connect. Click to switch them on.")
                                                                 : liveError_));
    }
}

void MainWindow::showAssistantDialog() {
    QDialog* dlg = createAssistantDialog();
    dlg->exec();
    delete dlg;
}

QDialog* MainWindow::createAssistantDialog() {
    auto* dlgPtr = new QDialog(this);
    QDialog& dlg = *dlgPtr;
    dlg.setWindowTitle(tr("AI Assistant"));
    auto* layout = new QVBoxLayout(&dlg);
    auto* intro = new QLabel(tr("A coding assistant (Claude Code, or any program that speaks MCP) can build and change "
                                "the open design: it reads the timeline, applies edits, looks at pictures of the model "
                                "and sees what you have selected. Each of its edits is one undo step named \"AI: ...\"."));
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto* enable = new QCheckBox(tr("Let AI assistants on this computer work with the open design"));
    enable->setChecked(live_ != nullptr);
    layout->addWidget(enable);
    auto* state = new QLabel;
    state->setWordWrap(true);
    layout->addWidget(state);
    auto showState = [this, state] {
        state->setText(live_ ? tr("Listening. Nothing leaves this computer: the link is open only to your user account.")
                             : (liveError_.isEmpty() ? tr("Switched off.") : liveError_));
    };
    showState();
    connect(enable, &QCheckBox::toggled, &dlg, [this, showState](bool on) {
        setAssistantEnabled(on);
        showState();
    });

    const QString cli = QDir::fromNativeSeparators(cliPath());
    auto addCopyRow = [&](const QString& caption, const QString& text) {
        auto* label = new QLabel(caption);
        label->setWordWrap(true);
        layout->addWidget(label);
        auto* row = new QHBoxLayout;
        auto* field = new QLineEdit(text);
        field->setReadOnly(true);
        field->setCursorPosition(0);
        auto* copy = new QPushButton(tr("Copy"));
        connect(copy, &QPushButton::clicked, &dlg, [this, text] {
            QApplication::clipboard()->setText(text);
            statusBar()->showMessage(tr("Copied"), 3000);
        });
        row->addWidget(field, 1);
        row->addWidget(copy);
        layout->addLayout(row);
    };
    addCopyRow(tr("Claude Code: run this once in a terminal to add Niveleer as a tool server:"),
               QString("claude mcp add niveleer -- \"%1\" mcp").arg(cli));
    addCopyRow(tr("Other MCP programs: add this server to their settings:"),
               QString("{\"mcpServers\": {\"niveleer\": {\"command\": \"%1\", \"args\": [\"mcp\"]}}}").arg(cli));

    auto* skillRow = new QHBoxLayout;
    auto* skillNote = new QLabel(tr("Or teach Claude Code to use niveleer-cli directly (fewer tokens than MCP):"));
    skillNote->setWordWrap(true);
    auto* install = new QPushButton(tr("Install the skill"));
    connect(install, &QPushButton::clicked, &dlg, [this, cli, skillNote] {
        const QString dir = QDir::home().filePath(".claude/skills/niveleer-modeling");
        QDir().mkpath(dir);
        QFile f(QDir(dir).filePath("SKILL.md"));
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
            f.write(QByteArray::fromStdString(assist::skillMarkdown(cli.toStdString()))) > 0) {
            skillNote->setText(tr("Installed: %1").arg(QDir::toNativeSeparators(f.fileName())));
        } else {
            skillNote->setText(tr("Cannot write %1").arg(QDir::toNativeSeparators(f.fileName())));
        }
    });
    skillRow->addWidget(skillNote, 1);
    skillRow->addWidget(install);
    layout->addLayout(skillRow);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    // Or skip the setup: the AI console runs the assistant inside this window.
    if (aiConsoleDock_) {
        QPushButton* console = buttons->addButton(tr("Open the AI Console"), QDialogButtonBox::ActionRole);
        console->setToolTip(tr("Run Claude Code, Codex or opencode inside Niveleer, already set up for this window"));
        connect(console, &QPushButton::clicked, &dlg, [this, &dlg] {
            dlg.accept();
            showAiConsole();
        });
    }
    layout->addWidget(buttons);
    dlg.resize(660, dlg.sizeHint().height());
    return dlgPtr;
}

void MainWindow::smokeAssistant(SmokeKit& kit) {
    QTextStream& out = *kit.out;
    auto call = [&](const std::string& tool, const core::Json& args) {
        const auto r = assist::ToolResult::fromJson(core::Json::parse(assistantRequest(core::Json{{"tool", tool}, {"args", args}}.dump())));
        if (!r.ok) throw std::runtime_error(tool + ": " + r.error);
        return r;
    };
    kit.step("an assistant builds in the open window, undoably", [&] {
        modified_ = false;
        newDocument();
        const auto r = call("apply", core::Json::parse(R"J({"ops": [
            {"op": "add", "type": "box", "as": "b", "params": {"width": "40 mm", "depth": "30 mm", "height": "10 mm"}},
            {"op": "add", "type": "fillet", "params": {"edges": "@edges(${b}, z)", "radius": "4 mm"}}]})J"));
        if (model_.bodies().size() != 1 || doc_.features().size() != 2) throw std::runtime_error("the edits did not land");
        if (undo_.undoLabel().rfind("AI: ", 0) != 0) throw std::runtime_error("no AI undo step: " + undo_.undoLabel());
        // The user picks the top face; the assistant shells the body through it.
        viewport_->fitAll();
        const std::string box = r.data["added"]["b"].get<std::string>();
        core::Json pick = core::Json::object();
        pick["refs"] = core::Json::array();
        pick["refs"].push_back(box + "|" + box + ":zmax");
        const auto picked = call("select", pick);
        kit.pump();
        if (selectionContext().faces.size() != 1)
            throw std::runtime_error("select did not pick the face: " + picked.data.dump() + " bodies " +
                                     std::to_string(model_.bodies().size()) + " first " + model_.bodies().front().id +
                                     " filter " + std::to_string(int(viewport_->selectionFilter())));
        call("apply", core::Json::parse(R"J({"ops": [{"op": "add", "type": "shell",
            "params": {"faces": "@selection(faces)", "thickness": "2 mm"}}]})J"));
        const double v = kernel::massProperties(model_.bodies().front()).volume;
        if (v > 40 * 30 * 10 * 0.6) throw std::runtime_error("the shell did not hollow the body");
        undo_.undo();
        refresh();
        if (doc_.features().size() != 2) throw std::runtime_error("undo did not take the shell back");
        const auto shot = call("screenshot", core::Json::object());
        const auto pic = call("render", core::Json::parse(R"({"view": "sheet"})"));
        if (shot.png.size() < 1000 || pic.png.size() < 1000) throw std::runtime_error("no pictures");
        // A failing batch changes nothing.
        const std::size_t before = doc_.features().size();
        core::Json op = core::Json::object();
        op["op"] = "add";
        op["type"] = "fillet";
        op["params"] = core::Json::object();
        op["params"]["edges"] = "@edges(" + box + ", z)";
        op["params"]["radius"] = "40 mm";
        core::Json req = core::Json::object();
        req["tool"] = "apply";
        req["args"] = core::Json::object();
        req["args"]["ops"] = core::Json::array();
        req["args"]["ops"].push_back(op);
        const auto bad = assist::ToolResult::fromJson(core::Json::parse(assistantRequest(req.dump())));
        if (bad.ok || doc_.features().size() != before) throw std::runtime_error("a failing batch was kept");
        out << "     assistant: " << QString::fromStdString(undo_.undoLabel()) << "; failing batch: "
            << QString::fromStdString(bad.error.substr(0, 80)) << "\n";
        kit.shot("assistant");
        QDialog* dlg = createAssistantDialog();
        dlg->show();
        kit.pump();
        kit.shotWidget(dlg, "assistant-dialog");
        delete dlg;
    });

    const auto require = [](bool ok, const std::string& what) {
        if (!ok) throw std::runtime_error(what);
    };
    const auto refused = [&](const char* ops) {
        core::Json req = {{"tool", "apply"}, {"args", {{"ops", core::Json::parse(ops)}}}};
        const auto r = assist::ToolResult::fromJson(core::Json::parse(assistantRequest(req.dump())));
        require(!r.ok, std::string("accepted: ") + ops);
        return r.error;
    };
    // "@1" and "@2" stand for the first and the second body.
    const auto apply = [&](std::string ops) {
        for (std::size_t i = 0; i < 2 && i < model_.bodies().size(); ++i)
            for (std::size_t at; (at = ops.find("\"@" + std::to_string(i + 1) + "\"")) != std::string::npos;)
                ops.replace(at + 1, 2, model_.bodies()[i].id);
        return call("apply", {{"ops", core::Json::parse(ops)}});
    };
    const auto inTree = [&](const QString& text) {
        return !browser_->findItems(text, Qt::MatchContains | Qt::MatchRecursive).isEmpty();
    };
    std::string box, pin;  // body ids: they go on counting in a new design
    kit.step("an assistant names, hides and colours bodies; the window follows, also on undo", [&] {
        // Both places that know the names of materials, lights and scenes agree.
        QStringList materials, sceneIds;
        for (const auto& m : assist::renderMaterials()) materials << qs(m);
        require(materials == RenderPanel::presets(), "the render materials differ from the panel's: " + RenderPanel::presets().join(' ').toStdString());
        for (const auto& s : assist::renderSceneNames()) {
            const auto* info = scenes::find(qs(s.id));
            require(info && info->environment == qs(s.light), "scene " + s.id + " differs from the panel's");
            sceneIds << qs(s.id);
        }
        require(sceneIds.size() == int(scenes::all().size()), "a scene is missing: " + sceneIds.join(' ').toStdString());

        modified_ = false;
        newDocument();
        apply(R"J([{"op": "parameter", "name": "size", "expression": "40 mm"},
                   {"op": "add", "type": "box", "params": {"width": "size", "depth": "30 mm", "height": "10 mm"}},
                   {"op": "add", "type": "cylinder", "params": {"center": ["70 mm", "0 mm", "0 mm"], "radius": "12 mm", "height": "20 mm"}}])J");
        viewport_->fitAll();
        require(model_.bodies().size() == 2, "the bodies were not made");
        box = model_.bodies()[0].id;
        pin = model_.bodies()[1].id;
        const std::string automatic = model_.bodies()[0].name;
        apply(R"J([{"op": "body", "body": "@1", "name": "Lid", "color": "#c0392b", "material": "steel"},
                   {"op": "body", "body": "@2", "name": "Knob"},
                   {"op": "face", "faces": "@face(Lid, +z)", "texture": {"pattern": "knurl", "scale": 4, "depth": 0.8}}])J");
        kit.pump();
        require(model_.body(box)->name == "Lid" && inTree("Lid") && inTree("Knob"), "the names are not in the tree");
        require(!analysis_ || analysis_->waitIdle(20000), "the texture preview did not finish");
        kit.pump();
        kit.shot("assistant-names");
        refused(R"J([{"op": "body", "body": "Knob", "name": "Button"}, {"op": "body", "body": "Cover", "name": "X"}])J");
        require(inTree("Knob"), "a failing batch renamed a body");
        undo_.undo();
        refresh();
        require(model_.body(box)->name == automatic && !inTree("Lid"), "undo did not take the name back");
        require(doc_.extra("colors").is_null() && doc_.extra("textures").is_null() && doc_.extra("render").is_null(), "undo left looks behind");
        undo_.redo();
        refresh();
        require(inTree("Lid"), "redo did not bring the name back");

        // Visibility: the user's own hiding stays apart from the assistant's.
        hidden_.insert(pin);
        refresh();
        apply(R"J([{"op": "visibility", "only": "Knob"}])J");
        require(hidden_ == std::set<std::string>{box}, "show only did not reach the window");
        const auto seen = call("inspect", core::Json::object());
        require(seen.data["bodies"][0].value("hidden", false), "inspect does not tell what is hidden");
        kit.shot("assistant-only-knob");
        undo_.undo();
        refresh();
        require(hidden_ == std::set<std::string>{pin}, "undo did not bring the user's visibility back");
        hidden_.clear();  // an eye click after an edit is not undone by a refresh
        refresh();
        require(hidden_.empty(), "a refresh brought the hidden body back");
        apply(R"J([{"op": "body", "body": "Knob", "visible": false}, {"op": "rename_parameter", "name": "size", "to": "length"}])J");
        require(inTree("length ="), "the parameter kept its name");
        // Hidden bodies come back hidden when the design is opened again.
        const core::Document saved = core::Document::fromJson(documentToSave().toJson());
        loadDocument(saved);
        require(hidden_ == std::set<std::string>{pin}, "the saved design forgot what was hidden");
        apply(R"J([{"op": "visibility", "show": "all"}])J");
        require(hidden_.empty(), "show all left something hidden");
    });
    kit.step("an assistant sets the print layout, the render scene and the listing", [&] {
        call("view", {{"mode", "print"}});
        kit.pump();
        apply(R"J([{"op": "print", "material": "generic-petg"}, {"op": "place", "body": "Knob", "plate": 2},
                   {"op": "place", "body": "Lid", "face": "@face(Lid, -x)"}])J");
        kit.pump();
        const print::PrintPlan plan = print_->plan();
        int knob = -1;
        double height = 0;
        for (const auto& b : plan.bodies) {
            if (b.id == pin) knob = b.plate;
            if (b.id == box) height = b.orientation.score.height;
        }
        require(knob == 1, "the print view did not move the part to plate 2");
        require(std::abs(height - 40) < 1.5, "the lid does not stand on its side: " + std::to_string(height));
        const auto report = call("report", {{"about", "print"}});
        require(report.data["plates"].size() == 2 && report.data["material"]["id"] == "generic-petg", "print report: " + report.data.dump());
        kit.shot("assistant-print");
        apply(R"J([{"op": "place", "body": "Knob", "plate": 1}, {"op": "arrange"}])J");
        require(call("report", {{"about", "print"}}).data["plates"].size() == 1, "arrange did not use one plate");
        call("report", {{"about", "check"}});

        call("view", {{"mode", "render"}, {"view", "iso"}});
        kit.pump();
        require(viewport_->renderMode() && !print_->active(), "the render view did not open");
        apply(R"J([{"op": "render", "scene": "workbench", "light": "soft"}, {"op": "body", "body": "Knob", "material": "brass"}])J");
        kit.pump();
        bool lit = false;
        for (const auto* b : renderPanel_->findChildren<QAbstractButton*>())
            if (b->property("scene").toString() == "workbench") lit = b->isChecked();
        require(lit, "the render panel does not show the new scene");
        kit.shot("assistant-render");
        undo_.undo();
        refresh();
        kit.pump();
        for (const auto* b : renderPanel_->findChildren<QAbstractButton*>())
            if (b->property("scene").toString() == "workbench") lit = b->isChecked();
        require(!lit, "undo did not reach the render panel");
        call("view", {{"mode", "model"}});
        require(!viewport_->renderMode(), "the model view did not come back");

        showPublishPanel();
        apply(R"J([{"op": "publish", "title": "Knob with a lid", "tags": ["knob", "lid"], "license": "CC0"}])J");
        kit.pump();
        bool shown = false;
        for (const auto* f : publish_->findChildren<QLineEdit*>()) shown = shown || f->text() == "Knob with a lid";
        require(shown, "the publication panel does not show the title");
        require(call("report", {{"about", "publish"}}).data["listing"]["title"] == "Knob with a lid", "publish report");
        kit.shot("assistant-publish");
        DockLayout::close(publishDock_);
        const std::string error = refused(R"J([{"op": "render", "scene": "moon"}])J");
        out << "     assistant: " << QString::fromStdString(error) << "\n";
        modified_ = false;
        newDocument();
    });
}

}  // namespace modeler::app
