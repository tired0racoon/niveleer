// The AI chat in the main window: its panel, menu entries, the link that
// serves its tools, what is selected in words, and the self-test.
// SPDX-License-Identifier: MIT
#include "ai_chat.h"
#include "ai_icons.h"
#include "ai_settings.h"
#include "ai_text.h"
#include "dock_layout.h"
#include "main_window.h"
#include "smoke_kit.h"
#include "theme.h"
#include "timeline_list.h"
#include "viewport.h"

#include "modeler/assist/live.h"
#include "modeler/kernel/kernel.h"

#include <BRepAdaptor_Surface.hxx>
#include <TopoDS.hxx>
#include <gp_Pln.hxx>

#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QMenu>
#include <QMenuBar>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QUrl>

#include <algorithm>
#include <cmath>

namespace modeler::app {

using assist::AiClient;

QString MainWindow::selectionPromptText() const {
    std::vector<assist::SelectionItem> items;
    auto num = [](double v) { return QString::number(v, 'g', std::abs(v) >= 1000 ? 6 : 4); };
    for (const auto& p : viewport_->selection()) {
        assist::SelectionItem it;
        it.ref = SelectionContext::ref(p);
        QStringList detail;
        switch (p.kind) {
            case PickKind::Body: {
                it.kind = "body";
                if (const kernel::Body* b = model_.body(p.bodyId)) {
                    const auto mp = kernel::massProperties(*b);
                    detail << QString::fromStdString(b->name) << QString("volume %1 mm³").arg(num(mp.volume));
                }
                break;
            }
            case PickKind::Face: {
                it.kind = "face";
                if (p.shape.IsNull() || p.shape.ShapeType() != TopAbs_FACE) break;
                const auto m = kernel::measure(p.shape);
                using K = kernel::ShapeMeasure::Kind;
                if (m.kind == K::Plane) {
                    detail << "plane";
                    BRepAdaptor_Surface surf(TopoDS::Face(p.shape));
                    gp_Dir n = surf.Plane().Axis().Direction();
                    if (p.shape.Orientation() == TopAbs_REVERSED) n.Reverse();
                    const double c[3] = {n.X(), n.Y(), n.Z()};
                    for (int a = 0; a < 3; ++a)
                        if (std::abs(c[a]) > 0.999) detail << QString("%1%2").arg(c[a] > 0 ? '+' : '-').arg(QChar("XYZ"[a]));
                } else if (m.kind == K::Cylinder) {
                    detail << QString("cylinder R%1 mm").arg(num(m.radius));
                } else if (m.kind == K::Sphere) {
                    detail << QString("sphere R%1 mm").arg(num(m.radius));
                } else if (m.kind == K::Cone) {
                    detail << "cone";
                } else if (m.kind == K::Torus) {
                    detail << QString("torus R%1 mm").arg(num(m.radius));
                }
                detail << QString("area %1 mm²").arg(num(m.area));
                break;
            }
            case PickKind::Edge: {
                it.kind = "edge";
                if (p.shape.IsNull()) break;
                const auto m = kernel::measure(p.shape);
                using K = kernel::ShapeMeasure::Kind;
                if (m.kind == K::Line) detail << "line";
                else if (m.kind == K::Circle) detail << QString("circle R%1 mm").arg(num(m.radius));
                detail << QString("length %1 mm").arg(num(m.length));
                break;
            }
            case PickKind::Profile: it.kind = "profile"; break;
            case PickKind::Curve: it.kind = "sketch curve"; break;
            case PickKind::Plane: it.kind = "plane"; break;
            case PickKind::Axis: it.kind = "axis"; break;
            case PickKind::Point: it.kind = "point"; break;
        }
        it.detail = detail.join(", ").toStdString();
        items.push_back(std::move(it));
    }
    return QString::fromStdString(assist::selectionPrompt(items));
}

QString MainWindow::chatSelectionLabel() const {
    const auto items = viewport_->selection();
    if (items.empty()) return {};
    if (items.size() > 1) return tr("Selected: %n", nullptr, int(items.size()));
    const PickedItem& p = items.front();
    const kernel::Body* body = model_.body(p.bodyId);
    const QString name = body ? QString::fromStdString(body->name) : QString();
    switch (p.kind) {
        case PickKind::Body: return name;
        case PickKind::Face: return tr("Face of %1").arg(name);
        case PickKind::Edge: return tr("Edge of %1").arg(name);
        case PickKind::Profile: return tr("Sketch region");
        case PickKind::Curve: return tr("Sketch curve");
        case PickKind::Plane: return tr("Plane");
        case PickKind::Axis: return tr("Axis");
        case PickKind::Point: return tr("Point");
    }
    return {};
}

QString MainWindow::chatLiveEndpoint() {
    // The chat has a link of its own, for this window only: another window may
    // serve the shared one, and edits that come this way are the chat's.
    // Switched off: an endpoint nobody serves, so the client is told plainly.
    if (!QSettings().value("assistant/enabled", true).toBool()) return QString::fromStdString(assist::windowLiveEndpoint());
    if (!chatLive_) {
        chatLive_ = std::make_unique<assist::LiveServer>(makeLiveHandler(true), assist::windowLiveEndpoint());
        std::string error;
        if (!chatLive_->start(error)) {
            statusBar()->showMessage(tr("The AI chat cannot connect to this window: %1").arg(QString::fromStdString(error)), 8000);
            chatLive_.reset();
        }
    }
    return QString::fromStdString(assist::windowLiveEndpoint());
}

bool MainWindow::showReference(const QString& ref) {
    const std::string s = ref.toStdString();
    const auto bar = s.find('|');
    const std::string id = s.substr(0, bar);
    if (const kernel::Body* body = model_.body(id)) {
        const std::string name = bar == std::string::npos ? std::string() : s.substr(bar + 1);
        auto known = [&](const std::vector<std::string>& names) { return std::find(names.begin(), names.end(), name) != names.end(); };
        if (!name.empty() && !known(kernel::faceNames(*body)) && !known(kernel::edgeNames(*body))) return false;
        viewport_->setSelectionFilter(name.empty() ? SelectionFilter::Body
                                      : name.find('|') != std::string::npos ? SelectionFilter::Edge : SelectionFilter::Face);
        viewport_->setSelection({PickedItem{id, name, {}}});
        return true;
    }
    // Not a body: a step of the history.
    for (int i = 0; i < timeline_->count(); ++i)
        if (timeline_->item(i)->data(Qt::UserRole + 1).toString().toStdString() == id) {
            timeline_->setCurrentRow(i);
            timeline_->scrollToItem(timeline_->item(i));
            return true;
        }
    return false;
}

void MainWindow::initAiChat() {
    AiChatHost host;
    host.assistantEnabled = [] { return QSettings().value("assistant/enabled", true).toBool(); };
    host.enableAssistant = [this] { setAssistantEnabled(true); };
    host.liveEndpoint = [this] { return chatLiveEndpoint(); };
    host.cliPath = [] {
#if defined(_WIN32)
        return QDir(QCoreApplication::applicationDirPath()).filePath("niveleer-cli.exe");
#else
        return QDir(QCoreApplication::applicationDirPath()).filePath("niveleer-cli");
#endif
    };
    // The self-test keeps its chats apart from the user's.
    static QTemporaryDir testChats;
    host.sessionsRoot = [this] { return interactive_ ? QString::fromStdString(assist::sessionsRoot()) : testChats.path(); };
    host.documentName = [this] { return currentDesignName(); };
    host.documentPath = [this] { return filePath_; };
    host.hasBodies = [this] { return !model_.bodies().empty(); };
    host.selectionPrompt = [this] { return selectionPromptText(); };
    host.selectionLabel = [this] { return chatSelectionLabel(); };
    host.selectionKind = [this] {
        const auto items = viewport_->selection();
        if (items.empty()) return QString();
        return QString(items.front().kind == PickKind::Face ? "face" : items.front().kind == PickKind::Edge ? "edge"
                       : items.front().kind == PickKind::Body ? "body" : "other");
    };
    host.viewPicture = [this] {
        const qreal dpr = viewport_->devicePixelRatioF();
        return viewport_->viewImage(int(viewport_->width() * dpr), int(viewport_->height() * dpr));
    };
    host.selectReference = [this](const QString& ref) { return showReference(ref); };
    host.stepState = [this](quint64 id) { return undo_.isUndone(id) ? -1 : undo_.stepsAfter(id) < 0 ? -2 : undo_.stepsAfter(id); };
    host.undoStep = [this](quint64 id) -> QString {
        if (commandActive() || sketchActive()) return tr("Finish the command or the sketch first.");
        const int newer = undo_.stepsAfter(id);
        if (newer < 0) return tr("This change is no longer in the undo history.");
        if (newer > 0)
            return tr("Newer changes stand on this one: %n. Undo them first (Ctrl+Z).", nullptr, newer);
        if (undo_.undo()) setModified(true), refresh();
        return {};
    };
    host.openSettings = [this] { showAssistantDialog(); };
    host.message = [this](const QString& m) { statusBar()->showMessage(m, 8000); };
    aiChat_ = new AiChat(std::move(host), this);
    aiChatDock_ = docks_->add(aiChat_, "assistant", tr("AI Chat"), DockLayout::Place::Right, nullptr, 400);
    DockLayout::close(aiChatDock_);
    connect(aiChatDock_, &ads::CDockWidget::visibilityChanged, this, [this](bool visible) {
        if (visible) aiChat_->refreshState();
    });
    connect(viewport_, &Viewport::selectionChanged, aiChat_, &AiChat::selectionChanged);

    QAction* toggle = aiChatDock_->toggleViewAction();
    toggle->setText(tr("AI &Chat"));
    toggle->setIconText(tr("AI Chat"));
    toggle->setToolTip(tr("Talk to an AI assistant that sees and changes the open design"));
    toggle->setStatusTip(toggle->toolTip());
    actions_["ai_console"] = toggle;
    auto* ask = new QAction(tr("Ask AI About the Selection"), this);
    ask->setIconText(tr("Ask AI"));
    ask->setToolTip(tr("Open the chat with what is selected and type your question"));
    ask->setStatusTip(ask->toolTip());
    connect(ask, &QAction::triggered, this, [this] {
        showAiChat();
        aiChat_->ask();
    });
    actions_["ai_ask"] = ask;
    auto icons = [toggle, ask] {
        toggle->setIcon(aiIcon("assistant"));
        ask->setIcon(aiIcon("ask"));
    };
    icons();
    connect(theme::Notifier::instance(), &theme::Notifier::changed, this, icons);
}

void MainWindow::showAiChat() {
    if (!aiChatDock_) return;
    DockLayout::open(aiChatDock_);
    aiChat_->refreshState();
}

namespace {

// The size that names a feature best: "Fillet 3 mm".
QString mainSize(const core::FeatureRecord& f) {
    for (const char* key : {"radius", "diameter", "distance", "thickness", "height", "angle"}) {
        const auto it = f.params.find(key);
        if (it == f.params.end()) continue;
        if (it->is_string()) {
            const QString s = QString::fromStdString(it->get<std::string>());
            if (s.size() < 16) return s.contains(QRegularExpression("^[0-9.]+$")) ? s + " mm" : s;
        }
    }
    return {};
}

}  // namespace

AiChange MainWindow::describeChange(const core::Document& before, const core::Document& after, const QString& label) const {
    AiChange c;
    QStringList added, changed, removed;
    auto one = [&](const core::FeatureRecord& f) {
        if (c.feature.isEmpty()) c.feature = QString::fromStdString(f.type);
        return QString::fromStdString(f.name);
    };
    auto sized = [&](const core::FeatureRecord& f) {
        const QString size = mainSize(f);
        return size.isEmpty() ? one(f) : one(f) + " (" + size + ")";
    };
    for (const auto& f : after.features()) {
        const core::FeatureRecord* old = before.feature(f.id);
        if (!old) added << sized(f);
        else if (!(*old == f)) changed << sized(f);
    }
    for (const auto& f : before.features())
        if (!after.feature(f.id)) removed << one(f);
    auto list = [](const QStringList& names) {
        return names.size() > 4 ? names.mid(0, 3).join(", ") + tr(" and %n more", nullptr, int(names.size()) - 3) : names.join(", ");
    };
    QStringList parts;
    if (!added.isEmpty()) parts << tr("Added: %1").arg(list(added));
    if (!changed.isEmpty()) parts << tr("Changed: %1").arg(list(changed));
    if (!removed.isEmpty()) parts << tr("Removed: %1").arg(list(removed));
    c.title = parts.isEmpty() ? tr("Changed: %1").arg(label) : parts.join("\n");
    return c;
}

// ----- Self-test -----

void MainWindow::smokeAiChat(SmokeKit& kit) {
    QTextStream& out = *kit.out;
    auto fail = [](const std::string& s) { throw std::runtime_error(s); };
    auto wait = [&](const std::function<bool()>& done, int ms) {
        QElapsedTimer t;
        t.start();
        while (!done() && t.elapsed() < ms) kit.pump();
        return done();
    };
    auto button = [&](const char* name) {
        const auto all = aiChat_->findChildren<QPushButton*>(name);
        for (QPushButton* b : all)
            if (b->isVisible()) return b;
        return static_cast<QPushButton*>(nullptr);
    };
    auto say = [&](const QString& text) {
        aiChat_->input()->setPlainText(text);
        aiChat_->send();
    };
    auto finished = [&](int ms = 20000) {
        if (!wait([&] { return !aiChat_->busy(); }, ms)) fail("the turn did not end: " + aiChat_->transcript().toStdString());
    };
    const QString cli = QDir(QCoreApplication::applicationDirPath()).filePath(
#if defined(_WIN32)
        "niveleer-cli.exe"
#else
        "niveleer-cli"
#endif
    );
    const QString real = qEnvironmentVariable("NIVELEER_SMOKE_AI_CLIENT");
    if (real.isEmpty() && !QFileInfo::exists(cli)) {
        out << "     niveleer-cli is not beside the program: the chat is not tested\n";
        return;
    }
    if (!real.isEmpty()) {
        // NIVELEER_SMOKE_AI_CLIENT=claude|opencode|codex, NIVELEER_SMOKE_AI_MODEL=...: a
        // short talk with the real client, on the user's account. By hand only.
        kit.step("AI chat with a real client", [&] {
            modified_ = false;
            newDocument();
            aiChat_->setClient(assist::clientFromKey(real.toStdString()));
            AiChat::setModel(aiChat_->client(), qEnvironmentVariable("NIVELEER_SMOKE_AI_MODEL"));
            showAiChat();
            say("Make a small box 30 x 20 x 10 mm with rounded vertical edges. Then answer in one sentence.");
            wait([&] { return !aiChat_->busy(); }, 180000);
            viewport_->fitAll();
            kit.pump();
            kit.shot("ai-real-box");
            kit.shotWidget(aiChatDock_, "ai-real-box-chat");
            QImage im(400, 300, QImage::Format_RGB32);
            im.fill(Qt::white);
            QPainter p(&im);
            p.setBrush(Qt::red);
            p.drawEllipse(60, 80, 120, 120);
            p.setBrush(Qt::blue);
            p.drawRect(230, 90, 110, 110);
            p.end();
            QMimeData paste;
            paste.setImageData(im);
            aiChat_->input()->insertFromMimeData(&paste);
            say("Which shapes and colours does the picture show? One short sentence.");
            wait([&] { return !aiChat_->busy(); }, 120000);
            kit.pump();
            kit.shotWidget(aiChatDock_, "ai-real-picture-chat");
            // The properties of what is there: names and colours, asked for in Russian.
            say(QString::fromUtf8("Добавь рядом цилиндр диаметром 12 и высотой 20 мм отдельным телом. Назови коробку «Корпус», а цилиндр «Штифт», и покрась штифт в красный."));
            wait([&] { return !aiChat_->busy(); }, 180000);
            viewport_->fitAll();
            kit.pump();
            kit.shot("ai-real-names");
            for (const auto& b : model_.bodies()) out << "     body " << QString::fromStdString(b.name) << "\n";
            out << aiChat_->transcript() << "\n     undo: " << QString::fromStdString(undo_.undoLabel()) << ", bodies "
                << int(model_.bodies().size()) << "\n";
            aiChat_->newChat();
        });
        return;
    }

    aiclients::useFake(cli);
    QString sample;  // the folder of the long chat
    kit.step("AI chat: suggestions that fit the design", [&] {
        modified_ = false;
        newDocument();
        showAiChat();
        kit.pump();
        if (!DockLayout::isOpen(aiChatDock_)) fail("the panel did not open");
        kit.shot("ai-chat-empty");
        kit.shotWidget(aiChatDock_, "ai-chat-empty-panel");
    });
    kit.step("AI chat: the assistant builds, the card shows it and undoes it", [&] {
        say("Make a box, please");
        if (!aiChat_->busy()) fail("nothing was sent");
        finished();
        kit.pump();
        if (model_.bodies().size() != 1) fail("no body: " + aiChat_->transcript().toStdString());
        if (!aiChat_->transcript().contains("change: ")) fail("no change card: " + aiChat_->transcript().toStdString());
        viewport_->fitAll();
        kit.shot("ai-chat-change");
        // A second edit stands on the first: the first cannot go alone.
        say("Now a hole");
        finished();
        kit.pump();
        if (doc_.features().size() != 3) fail("no hole: " + aiChat_->transcript().toStdString());
        QList<QPushButton*> undo;
        for (QPushButton* b : aiChat_->findChildren<QPushButton*>())
            if (b->isVisible() && b->text() == AiChat::tr("Undo")) undo << b;
        if (undo.size() != 2) fail("undo buttons: " + std::to_string(undo.size()));
        undo[0]->click();
        kit.pump();
        if (doc_.features().size() != 3) fail("an older change was undone under a newer one");
        kit.shotWidget(aiChatDock_, "ai-chat-undo-refused");
        undo[1]->click();
        kit.pump();
        if (doc_.features().size() != 2) fail("the change was not undone");
        kit.shotWidget(aiChatDock_, "ai-chat-undone");
        undo[0]->click();
        kit.pump();
        if (!doc_.features().empty()) fail("the first change was not undone");
        undo_.redo();
        refresh();
        kit.pump();
        if (!undo[0]->isVisible()) fail("redo did not bring the Undo button back");
    });
    kit.step("AI chat: a click on a reference selects it; the selection goes with the question", [&] {
        ChatText* text = nullptr;
        for (ChatText* t : aiChat_->findChildren<ChatText*>())
            if (t->toPlainText().contains(":zmax")) text = t;
        if (!text) fail("no reference in the answer");
        emit text->anchorClicked(QUrl("ref:" + QString::fromLatin1(QUrl::toPercentEncoding(
                                                    text->toPlainText().section("Its top is ", 1).section(QRegularExpression("\\.?$"), 0, 0)))));
        kit.pump();
        if (selectionContext().faces.size() != 1) fail("the face was not selected");
        if (!selectionPromptText().contains("+Z")) fail("selection line: " + selectionPromptText().toStdString());
        aiChat_->ask();
        kit.pump();
        kit.shotWidget(aiChatDock_, "ai-chat-selection");
    });
    kit.step("AI chat: pictures and formatting", [&] {
        QImage im(640, 420, QImage::Format_RGB32);
        im.fill(QColor(0xf4, 0xee, 0xdc));
        QPainter p(&im);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor(0x30, 0x50, 0x90), 6));
        p.drawRect(120, 200, 360, 60);
        p.drawRect(120, 60, 60, 140);
        p.drawEllipse(360, 215, 30, 30);
        p.end();
        QMimeData paste;
        paste.setImageData(im);
        aiChat_->input()->insertFromMimeData(&paste);
        aiChat_->attach(im);
        aiChat_->input()->setPlainText("How do I print the part in the picture?\nIt has to be strong.");
        kit.pump();
        kit.shotWidget(aiChatDock_, "ai-chat-attached");
        auto* note = aiChat_->findChild<QFrame*>("blindNote");
        if (note->isVisible()) fail("a model that sees pictures is said not to");
        const QString chosen = AiChat::model(aiChat_->client());
        AiChat::setModel(aiChat_->client(), "fake-blind");
        aiChat_->refreshState();
        kit.pump();
        if (!note->isVisible()) fail("no word about a model that sees no pictures");
        kit.shotWidget(aiChatDock_, "ai-chat-blind-model");
        AiChat::setModel(aiChat_->client(), chosen);
        aiChat_->refreshState();
        aiChat_->send();
        finished();
        if (!aiChat_->transcript().contains("I see 2 pictures")) fail("the pictures did not arrive: " + aiChat_->transcript().toStdString());
        kit.pump();
        kit.shot("ai-chat");
        kit.shotWidget(aiChatDock_, "ai-chat-formatting");
    });
    kit.step("AI chat: questions about the computer", [&] {
        say("Run a command");
        if (!wait([&] { return button("deny") != nullptr; }, 10000)) fail("no question");
        kit.pump();
        kit.shotWidget(aiChatDock_, "ai-chat-question");
        button("deny")->click();
        finished();
        if (!aiChat_->transcript().contains("was denied")) fail("not denied: " + aiChat_->transcript().toStdString());
        say("Run a command");
        if (!wait([&] { return button("allow-chat") != nullptr; }, 10000)) fail("no second question");
        button("allow-chat")->click();
        finished();
        say("The same command");
        finished();
        if (aiChat_->transcript().count("The command was allowed") != 2) fail("allowed for the chat, but asked again");
        say("export it");
        if (!wait([&] { return button("allow-once") != nullptr; }, 10000)) fail("no question about a file outside the folder");
        kit.pump();
        kit.shotWidget(aiChatDock_, "ai-chat-question-file");
        aiChat_->interrupt();  // stopping answers it too
        finished();
        if (button("allow-once")) fail("the question stayed after Stop");
    });
    kit.step("AI chat: Stop", [&] {
        say("a slow answer");
        if (!wait([&] { return aiChat_->transcript().contains("Line 5 "); }, 10000)) fail("no text");
        kit.shotWidget(aiChatDock_, "ai-chat-streaming");
        aiChat_->interrupt();
        finished(5000);
        say("a box");  // the session goes on
        finished();
    });
    kit.step("AI chat: an earlier chat opens again", [&] {
        const QString folder = sample = aiChat_->folder(), before = aiChat_->transcript();
        aiChat_->newChat();
        if (!aiChat_->transcript().isEmpty()) fail("a new chat is not empty");
        if (!aiChat_->openChat(folder)) fail("the chat did not open");
        if (aiChat_->transcript() != before) fail("the chat changed: " + aiChat_->transcript().toStdString());
        say("hello again");
        finished();
        kit.pump();
        // The client may have thrown the conversation away: the chat starts it anew.
        aiChat_->newChat();
        if (!aiChat_->openChat(folder)) fail("the chat did not open again");
        QFile(folder + "/lost-session").open(QIODevice::WriteOnly);
        say("and once more");
        finished();
        kit.pump();
        const QString last = aiChat_->transcript().section("and once more", 1);
        if (!last.contains("How to print it")) fail("no answer after a lost session: " + last.toStdString());
        if (button("fix")) fail("a lost session showed an error");
        if (QFile::exists(folder + "/lost-session")) fail("the client was not asked for the earlier conversation");
    });
    kit.step("AI chat: errors with the button that helps", [&] {
        for (const char* what : {"login", "limit", "offline"}) {
            aiChat_->newChat();
            say(what);
            finished();
            kit.pump();
            if (!button("fix")) fail(std::string("no card for ") + what);
            kit.shotWidget(aiChatDock_, (std::string("ai-chat-error-") + what).c_str());
        }
        aiChat_->newChat();
        aiChat_->setDebug(true);
        say("limit");
        finished();
        kit.pump();
        kit.shotWidget(aiChatDock_, "ai-chat-debug");
        aiChat_->setDebug(false);
        setAssistantEnabled(false);
        aiChat_->newChat();
        aiChat_->refreshState();
        kit.pump();
        kit.shotWidget(aiChatDock_, "ai-chat-off");
        setAssistantEnabled(true);
        aiChat_->refreshState();
    });
    kit.step("AI chat: the narrowest panel", [&] {
        AiChat narrow([&] {
            AiChatHost h;
            h.sessionsRoot = [&] { return QFileInfo(sample).path(); };
            h.selectionKind = [] { return QString("face"); };
            h.selectionLabel = [] { return QString("Face of Body1"); };
            return h;
        }());
        narrow.resize(320, 620);
        narrow.show();
        kit.pump();
        kit.shotWidget(&narrow, "ai-chat-320-empty");
        narrow.openChat(sample);
        kit.pump();
        kit.shotWidget(&narrow, "ai-chat-320");
    });
    aiChat_->newChat();
    kit.pump();
    DockLayout::close(aiChatDock_);
    viewport_->clearSelection();
    aiclients::useFake({});
}

}  // namespace modeler::app
