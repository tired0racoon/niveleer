// AI assistants and the open window: the live link (libs/assist) serves
// niveleer-cli and MCP clients on this computer. Read-only tools look at the
// design; "apply" edits it as one undo step named "AI: ...", and "@selection"
// lets the user point at what the assistant should work on.
// SPDX-License-Identifier: MIT
#include "main_window.h"
#include "ai_chat.h"
#include "ai_settings.h"
#include "panel_kit.h"
#include "smoke_kit.h"
#include "viewport.h"

#include "modeler/assist/assist.h"
#include "modeler/assist/live.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QTextStream>
#include <QToolButton>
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
        w_.model_.recompute();
        return w_.model_;
    }
    const features::FeatureRegistry& registry() const override { return w_.registry_; }
    const std::vector<features::CommandDescriptor>& commands() const override { return w_.commands_.all(); }
    void commit(const core::Document& next, const std::string& label) override {
        if (w_.commandActive() || w_.sketchActive())
            throw std::runtime_error("The user is in the middle of a command or a sketch; ask them to finish it first");
        const QString words = qs(label.rfind("AI: ", 0) == 0 ? label.substr(4) : label);
        const std::uint64_t before = w_.undo_.undoId();
        AiChange change;
        if (w_.chatRequest_ && w_.aiChat_) change = w_.describeChange(w_.doc_, next, words);
        w_.runCommand(qs(label), [&] { w_.doc_.restore(next); });
        // An edit of the chat gets a card there, with a picture and its own Undo.
        if (w_.chatRequest_ && w_.aiChat_ && w_.undo_.undoId() != before) {
            change.step = w_.undo_.undoId();
            change.picture = cardPicture();
            w_.aiChat_->modelEdited(change);
        }
        w_.statusBar()->showMessage(MainWindow::tr("AI assistant: %1").arg(words), 8000);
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
        const bool ok = pluginhost::exportBodies(*exporter, model().bodies(), w_.currentDesignName().toStdString(),
                                                 std::filesystem::path(path), "{}", messages);
        std::string text;
        for (const auto& m : messages) text += (text.empty() ? "" : "; ") + m.text;
        return ok ? std::string() : (text.empty() ? "Export failed" : text);
    }

private:
    // The whole model, from the usual corner: the user may look elsewhere.
    QImage cardPicture() const {
        try {
            assist::RenderOptions o;
            o.width = 480, o.height = 360;
            o.labels = false;
            const assist::Image im = assist::render(w_.model_, o);
            return QImage(im.rgb.data(), im.width, im.height, im.width * 3, QImage::Format_RGB888).copy();
        } catch (const std::exception&) {
            return {};  // nothing left to draw
        }
    }

    MainWindow& w_;
};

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
    if (chatLive_) chatLive_->stop();
    chatLive_.reset();
}

std::function<std::string(const std::string&)> MainWindow::makeLiveHandler(bool chat) {
    // The server thread hands each request to the GUI thread and waits; it
    // gives up when the window stops the link, so closing never hangs.
    auto stopping = liveStopping_;
    return [this, stopping, chat](const std::string& line) -> std::string {
        auto promise = std::make_shared<std::promise<std::string>>();
        std::future<std::string> answer = promise->get_future();
        QMetaObject::invokeMethod(
            this, [this, line, promise, chat] {
                chatRequest_ = chat;
                std::string answer = assistantRequest(line);
                chatRequest_ = false;
                promise->set_value(std::move(answer));
            }, Qt::QueuedConnection);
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
            liveError_ = error.rfind("Another", 0) == 0 ? tr("Other programs reach another Niveleer window; the chat works here.")
                                                         : tr("AI assistants cannot connect: %1").arg(qs(error));
            live_.reset();
        }
    }
    // A chat that is open goes on on the same endpoint.
    if (on && aiChat_ && !aiChat_->folder().isEmpty()) chatLiveEndpoint();
    if (aiChat_) aiChat_->refreshState();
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
    auto* dlg = new QDialog(this);
    dlg->setWindowTitle(tr("AI Assistant"));
    auto* layout = new QVBoxLayout(dlg);
    layout->setContentsMargins(0, 0, 0, 0);
    AiSettingsHost host;
    host.enabled = [] { return QSettings().value("assistant/enabled", true).toBool(); };
    host.setEnabled = [this](bool on) { setAssistantEnabled(on); };
    host.problem = [this] { return liveError_; };
    host.chatWith = [this, dlg](assist::AiClient c) {
        dlg->accept();
        aiChat_->setClient(c);
        showAiChat();
    };
    host.cliPath = QDir::fromNativeSeparators(cliPath());
    host.installSkill = [cli = host.cliPath]() -> QString {
        const QString dir = QDir::home().filePath(".claude/skills/niveleer-modeling");
        QDir().mkpath(dir);
        QFile f(QDir(dir).filePath("SKILL.md"));
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
            f.write(QByteArray::fromStdString(assist::skillMarkdown(cli.toStdString()))) <= 0)
            return {};
        return QDir::toNativeSeparators(f.fileName());
    };
    auto* page = new AiSettings(std::move(host), dlg);
    layout->addWidget(page);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    buttons->button(QDialogButtonBox::Close)->setText(tr("Close"));
    buttons->setContentsMargins(ui::kMargin, 0, ui::kMargin, ui::kMargin);
    connect(buttons, &QDialogButtonBox::rejected, dlg, &QDialog::reject);
    layout->addWidget(buttons);
    auto fit = [dlg] { dlg->resize(ui::kColumnWidth + 2 * ui::kMargin, dlg->sizeHint().height()); };
    connect(page, &AiSettings::resized, dlg, [dlg, fit] {
        dlg->layout()->activate();
        fit();
    });
    fit();
    return dlg;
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
        // The dialog, with a pretended client: found, not signed in, missing.
        aiclients::useFake(cliPath());
        QDialog* dlg = createAssistantDialog();
        dlg->show();
        kit.pump();
        kit.shotWidget(dlg, "assistant-dialog");
        dlg->findChild<AiSettings*>()->showOtherPrograms(true);
        kit.pump();
        kit.shotWidget(dlg, "assistant-dialog-programs");
        delete dlg;
        aiclients::useFake({});
    });
}

}  // namespace modeler::app
