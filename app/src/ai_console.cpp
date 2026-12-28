// The AI console dock (see ai_console.h) and its place in the main window:
// the dock, menu and toolbar entries, the live endpoint for console sessions,
// the selection line and the self-test step.
// SPDX-License-Identifier: MIT
#include "ai_console.h"

#include "icons.h"
#include "main_window.h"
#include "smoke_kit.h"
#include "terminal/terminal_view.h"
#include "theme.h"
#include "viewport.h"

#include "modeler/assist/live.h"
#include "modeler/kernel/kernel.h"

#include <BRepAdaptor_Surface.hxx>
#include <TopoDS.hxx>
#include <gp_Pln.hxx>

#include <QAction>
#include <QActionGroup>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <cmath>

namespace modeler::app {

using assist::AiClient;
using assist::AiMode;

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }
std::string ss(const QString& s) { return s.toStdString(); }

const AiClient kClients[] = {AiClient::Claude, AiClient::Codex, AiClient::OpenCode};

QString clientName(AiClient c) {
    // Product names identify the program; "Custom command" is ours.
    return c == AiClient::Custom ? AiConsole::tr("Custom command") : qs(assist::clientDisplayName(c));
}

QString modeName(AiMode m) {
    switch (m) {
        case AiMode::Skill: return AiConsole::tr("Skill + CLI");
        case AiMode::Mcp: return AiConsole::tr("MCP tools");
        case AiMode::Both: return AiConsole::tr("Skill and MCP");
    }
    return {};
}

QString modeTip(AiMode m) {
    switch (m) {
        case AiMode::Skill:
            return AiConsole::tr("The client runs niveleer-cli from its shell, guided by the niveleer-modeling skill. "
                                 "Uses the fewest tokens.");
        case AiMode::Mcp: return AiConsole::tr("The client calls Niveleer's tools directly through MCP.");
        case AiMode::Both: return AiConsole::tr("Both the skill and the MCP tools.");
    }
    return {};
}

// "opencode --version" once per program path: which settings layout it reads.
int opencodeSchema(const QString& program) {
    static std::map<QString, int> cache;
    if (auto it = cache.find(program); it != cache.end()) return it->second;
    QProcess p;
    p.start(program, {"--version"});
    std::string out;
    if (p.waitForFinished(8000)) out = p.readAllStandardOutput().toStdString();
    else p.kill();
    return cache[program] = assist::opencodeSchemaFor(out);
}

}  // namespace

// ----- Settings -----

AiMode AiConsole::mode(AiClient client) {
    return assist::modeFromKey(
        ss(QSettings().value(QString("aiConsole/mode/%1").arg(assist::clientKey(client)), "skill").toString()));
}

void AiConsole::setMode(AiClient client, AiMode m) {
    QSettings().setValue(QString("aiConsole/mode/%1").arg(assist::clientKey(client)), assist::modeKey(m));
}

AiClient AiConsole::defaultClient() {
    return assist::clientFromKey(ss(QSettings().value("aiConsole/defaultClient", "claude").toString()));
}

void AiConsole::setDefaultClient(AiClient client) { QSettings().setValue("aiConsole/defaultClient", assist::clientKey(client)); }

QString AiConsole::programFor(AiClient client) {
    const char* name = assist::clientProgramName(client);
    return *name ? TerminalView::findProgram(QString::fromLatin1(name)) : QString();
}

QIcon AiConsole::consoleIcon() {
    QIcon icon;
    for (int size : {16, 24, 32, 48}) {
        QPixmap pm(size, size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(size / 24.0, size / 24.0);
        const QColor ink = theme::isDark() ? QColor(0xe6, 0xe6, 0xe6) : QColor(0x37, 0x3d, 0x45);
        // A terminal window ...
        p.setPen(QPen(ink, 1.6));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(2, 4, 17, 15), 2.5, 2.5);
        p.drawLine(QPointF(2, 7.5), QPointF(19, 7.5));
        // ... with a prompt ...
        p.setPen(QPen(icons::kAccent, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(QPolygonF({QPointF(5.5, 11), QPointF(8.5, 13.5), QPointF(5.5, 16)}));
        p.drawLine(QPointF(10.5, 16), QPointF(14.5, 16));
        // ... and a spark: the assistant.
        QPainterPath spark;
        const QPointF c(19.5, 4.5);
        spark.moveTo(c + QPointF(0, -4));
        spark.quadTo(c, c + QPointF(4, 0));
        spark.quadTo(c, c + QPointF(0, 4));
        spark.quadTo(c, c + QPointF(-4, 0));
        spark.quadTo(c, c + QPointF(0, -4));
        p.setPen(Qt::NoPen);
        p.setBrush(icons::kWarn);
        p.drawPath(spark);
        p.end();
        icon.addPixmap(pm);
    }
    return icon;
}

// ----- The widget -----

AiConsole::AiConsole(AiConsoleHost host, QWidget* parent) : QWidget(parent), host_(std::move(host)) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(4, 4, 4, 4);
    v->setSpacing(4);

    // Banner: the AI Assistant switch is off.
    banner_ = new QWidget(this);
    auto* bl = new QHBoxLayout(banner_);
    bl->setContentsMargins(8, 4, 4, 4);
    bannerText_ = new QLabel(tr("AI assistants are switched off: a session cannot see or change this window."), banner_);
    bannerText_->setWordWrap(true);
    auto* enable = new QPushButton(tr("Switch On"), banner_);
    connect(enable, &QPushButton::clicked, this, [this] {
        if (host_.enableAssistant) host_.enableAssistant();
        refreshState();
    });
    bl->addWidget(bannerText_, 1);
    bl->addWidget(enable);
    theme::style(banner_, "background: {warnBg}; border-radius: 4px;");
    v->addWidget(banner_);

    // Tool row: new session, ask about the selection, mode, restart, stop, font.
    auto* row = new QHBoxLayout;
    row->setSpacing(2);
    auto tool = [this, row](const QString& text, const QString& tip) {
        auto* b = new QToolButton(this);
        b->setText(text);
        b->setToolTip(tip);
        b->setAutoRaise(true);
        row->addWidget(b);
        return b;
    };
    newButton_ = tool(tr("+ New"), tr("Start a session with an AI assistant in this window"));
    newButton_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    newMenu_ = new QMenu(newButton_);
    connect(newMenu_, &QMenu::aboutToShow, this, &AiConsole::fillNewMenu);
    newButton_->setMenu(newMenu_);
    newButton_->setPopupMode(QToolButton::InstantPopup);
    askButton_ = tool(tr("Ask About Selection"), tr("Paste what is selected in the view into the session, "
                                                     "then type your question"));
    askButton_->setIcon(consoleIcon());
    askButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    connect(askButton_, &QToolButton::clicked, this, &AiConsole::askAboutSelection);
    modeButton_ = tool(QString(), QString());
    modeButton_->setPopupMode(QToolButton::InstantPopup);
    auto* modeMenu = new QMenu(modeButton_);
    modeButton_->setMenu(modeMenu);
    connect(modeMenu, &QMenu::aboutToShow, this, [this, modeMenu] {
        modeMenu->clear();
        Session* s = current();
        const AiClient c = s ? s->client : defaultClient();
        auto* group = new QActionGroup(modeMenu);
        for (AiMode m : {AiMode::Skill, AiMode::Mcp, AiMode::Both}) {
            QAction* a = modeMenu->addAction(modeName(m));
            a->setToolTip(modeTip(m));
            a->setCheckable(true);
            a->setChecked(mode(c) == m);
            group->addAction(a);
            connect(a, &QAction::triggered, this, [this, c, m] {
                setMode(c, m);
                updateButtons();
                if (current() && current()->mode != m)
                    status_->setText(tr("The new mode applies when the session restarts."));
            });
        }
        modeMenu->setToolTipsVisible(true);
    });
    row->addStretch(1);
    restartButton_ = tool(tr("Restart"), tr("Start the session again with fresh context (the open design, the skill "
                                            "and the tools)"));
    connect(restartButton_, &QToolButton::clicked, this, &AiConsole::restartCurrent);
    stopButton_ = tool(tr("Stop"), tr("End the assistant in this tab"));
    connect(stopButton_, &QToolButton::clicked, this, &AiConsole::stopCurrent);
    auto* smaller = tool(QString::fromUtf8("A\xE2\x88\x92"), tr("Smaller text"));
    auto* larger = tool("A+", tr("Larger text"));
    auto font = [this](double step) {
        const double pt = std::clamp(QSettings().value("aiConsole/fontSize", 10.0).toDouble() + step, 7.0, 24.0);
        QSettings().setValue("aiConsole/fontSize", pt);
        applyFontSize();
    };
    connect(smaller, &QToolButton::clicked, this, [font] { font(-1); });
    connect(larger, &QToolButton::clicked, this, [font] { font(+1); });
    v->addLayout(row);

    stack_ = new QStackedWidget(this);
    // Start page: one big button per client; missing ones link to their installation page.
    startPage_ = new QWidget(stack_);
    auto* sv = new QVBoxLayout(startPage_);
    sv->setContentsMargins(12, 12, 12, 12);
    auto* intro = new QLabel(tr("Talk to an AI assistant right here. It starts knowing Niveleer and the open design: "
                                "it can inspect the model, make edits you can undo, and look at pictures. Select "
                                "something in the view and click \"Ask About Selection\" to point at it."),
                             startPage_);
    intro->setWordWrap(true);
    sv->addWidget(intro);
    startButtons_ = new QWidget(startPage_);
    new QVBoxLayout(startButtons_);
    sv->addWidget(startButtons_);
    auto* note = new QLabel(tr("Niveleer does not include these programs and never sees your sign-in: install one and "
                               "sign in to it once in its own way."),
                            startPage_);
    note->setWordWrap(true);
    theme::style(note, "color: {muted};");
    sv->addWidget(note);
    sv->addStretch(1);
    stack_->addWidget(startPage_);

    tabs_ = new QTabWidget(stack_);
    tabs_->setTabsClosable(true);
    tabs_->setMovable(true);
    tabs_->setDocumentMode(true);
    connect(tabs_, &QTabWidget::tabCloseRequested, this, &AiConsole::closeTab);
    connect(tabs_, &QTabWidget::currentChanged, this, [this] { updateButtons(); });
    stack_->addWidget(tabs_);
    v->addWidget(stack_, 1);

    status_ = new QLabel(this);
    status_->setWordWrap(true);
    theme::style(status_, "color: {muted};");
    v->addWidget(status_);

    pasteTimer_ = new QTimer(this);
    pasteTimer_->setInterval(250);
    connect(pasteTimer_, &QTimer::timeout, this, &AiConsole::pasteWhenReady);

    refreshState();
}

AiConsole::~AiConsole() { stopAll(); }

int AiConsole::sessionCount() const { return int(sessions_.size()); }

AiConsole::Session* AiConsole::sessionOf(QWidget* page) {
    auto it = sessions_.find(page);
    return it == sessions_.end() ? nullptr : &it->second;
}

AiConsole::Session* AiConsole::current() { return sessionOf(tabs_->currentWidget()); }

TerminalView* AiConsole::currentTerminal() const {
    auto it = sessions_.find(tabs_->currentWidget());
    return it == sessions_.end() ? nullptr : it->second.view;
}

QString AiConsole::currentWorkspace() const {
    auto it = sessions_.find(tabs_->currentWidget());
    return it == sessions_.end() ? QString() : it->second.dir;
}

void AiConsole::fillNewMenu() {
    newMenu_->clear();
    for (AiClient c : kClients) {
        const QString program = programFor(c);
        if (!program.isEmpty()) {
            QAction* a = newMenu_->addAction(clientName(c), this, [this, c] {
                QString error;
                if (!startSession(c, {}, &error)) showError(error);
            });
            a->setToolTip(QDir::toNativeSeparators(program));
        } else {
            // Not installed: say so, and open its installation page.
            newMenu_->addAction(tr("%1 (not installed): how to install...").arg(clientName(c)), this, [c] {
                QDesktopServices::openUrl(QUrl(QString::fromLatin1(assist::clientInstallUrl(c))));
            });
        }
    }
    newMenu_->addAction(tr("Custom Command..."), this, [this] {
        QString error;
        if (!startSession(AiClient::Custom, {}, &error) && !error.isEmpty()) showError(error);
    });
    newMenu_->addSeparator();
    QMenu* def = newMenu_->addMenu(tr("Default for \"Ask About Selection\""));
    auto* group = new QActionGroup(def);
    for (AiClient c : {AiClient::Claude, AiClient::Codex, AiClient::OpenCode, AiClient::Custom}) {
        QAction* a = def->addAction(clientName(c));
        a->setCheckable(true);
        a->setChecked(defaultClient() == c);
        group->addAction(a);
        connect(a, &QAction::triggered, this, [c] { setDefaultClient(c); });
    }
    newMenu_->setToolTipsVisible(true);
}

void AiConsole::refreshState() {
    const bool on = !host_.assistantEnabled || host_.assistantEnabled();
    banner_->setVisible(!on);
    // Start page buttons follow what is installed now.
    QLayout* l = startButtons_->layout();
    while (QLayoutItem* item = l->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    for (AiClient c : kClients) {
        const QString program = programFor(c);
        auto* b = new QPushButton(startButtons_);
        b->setMinimumHeight(40);
        b->setIcon(consoleIcon());
        b->setIconSize(QSize(22, 22));
        if (!program.isEmpty()) {
            b->setText(tr("Start %1").arg(clientName(c)));
            b->setToolTip(tr("%1, in mode: %2").arg(QDir::toNativeSeparators(program), modeName(mode(c))));
            connect(b, &QPushButton::clicked, this, [this, c] {
                QString error;
                if (!startSession(c, {}, &error)) showError(error);
            });
        } else {
            b->setText(tr("%1 is not installed: how to install").arg(clientName(c)));
            b->setToolTip(QString::fromLatin1(assist::clientInstallUrl(c)));
            b->setFlat(true);
            connect(b, &QPushButton::clicked, this,
                    [c] { QDesktopServices::openUrl(QUrl(QString::fromLatin1(assist::clientInstallUrl(c)))); });
        }
        l->addWidget(b);
    }
    auto* custom = new QPushButton(tr("Custom Command..."), startButtons_);
    custom->setToolTip(tr("Any program that runs in a terminal; it starts in the session folder with NIVELEER_LIVE set"));
    connect(custom, &QPushButton::clicked, this, [this] {
        QString error;
        if (!startSession(AiClient::Custom, {}, &error) && !error.isEmpty()) showError(error);
    });
    l->addWidget(custom);
    updateButtons();
}

void AiConsole::updateButtons() {
    Session* s = current();
    stack_->setCurrentWidget(sessions_.empty() ? startPage_ : static_cast<QWidget*>(tabs_));
    restartButton_->setEnabled(s != nullptr);
    stopButton_->setEnabled(s && !s->ended && s->view && s->view->isRunning());
    const AiClient c = s ? s->client : defaultClient();
    modeButton_->setText(tr("Mode: %1").arg(modeName(mode(c))));
    modeButton_->setToolTip(tr("What %1 learns about Niveleer when the session starts. %2").arg(clientName(c), modeTip(mode(c))));
}

void AiConsole::applyFontSize() {
    const double pt = QSettings().value("aiConsole/fontSize", 10.0).toDouble();
    for (auto& [page, s] : sessions_)
        if (s.view) s.view->setFontPointSize(pt);
}

void AiConsole::showError(const QString& text) {
    status_->setText(text);
    if (host_.message) host_.message(text);
    if (host_.interactive && host_.interactive()) QMessageBox::warning(this, tr("AI Console"), text);
}

bool AiConsole::startSession(AiClient client, const QString& customCommand, QString* error) {
    QString command = customCommand;
    if (client == AiClient::Custom && command.isEmpty()) {
        if (!host_.interactive || !host_.interactive()) {
            if (error) *error = tr("No command given");
            return false;
        }
        bool ok = false;
        command = QInputDialog::getText(this, tr("Custom Command"),
                                        tr("Command to run in the session folder (NIVELEER_LIVE points at this window):"),
                                        QLineEdit::Normal, QSettings().value("aiConsole/customCommand").toString(), &ok);
        if (!ok || command.trimmed().isEmpty()) {
            if (error) error->clear();
            return false;
        }
        QSettings().setValue("aiConsole/customCommand", command);
    }
    // The assistant switch is the user's consent for programs to work with the window.
    if (host_.assistantEnabled && !host_.assistantEnabled() && host_.interactive && host_.interactive()) {
        if (QMessageBox::question(this, tr("AI Console"),
                                  tr("AI assistants are switched off, so the session could not see or change the "
                                     "open design. Switch them on?")) == QMessageBox::Yes &&
            host_.enableAssistant)
            host_.enableAssistant();
        refreshState();
    }
    auto* page = new QWidget;
    auto* pl = new QVBoxLayout(page);
    pl->setContentsMargins(0, 0, 0, 0);
    Session s;
    s.client = client;
    s.mode = mode(client);
    s.customCommand = command;
    std::vector<std::string> taken;
    for (const auto& [p, other] : sessions_) taken.push_back(ss(QDir::fromNativeSeparators(other.dir)));
    const QString name = host_.documentName ? host_.documentName() : QString();
    s.dir = qs(assist::sessionFolder(assist::sessionsRoot(), ss(name), taken));
    Session& stored = sessions_[page] = s;
    // The tab first, so that the terminal starts with its real size.
    const QString stem = name.isEmpty() ? tr("Untitled") : name;
    const int index = tabs_->addTab(page, consoleIcon(), QString("%1 · %2").arg(clientName(client), stem));
    tabs_->setTabToolTip(index, QDir::toNativeSeparators(stored.dir));
    tabs_->setCurrentIndex(index);
    stack_->setCurrentWidget(tabs_);
    if (!launch(stored, page, error)) {
        sessions_.erase(page);
        tabs_->removeTab(tabs_->indexOf(page));
        delete page;
        updateButtons();
        return false;
    }
    if (client != AiClient::Custom) setDefaultClient(client);  // remember the last one
    updateButtons();
    stored.view->setFocus();
    return true;
}

bool AiConsole::launch(Session& s, QWidget* page, QString* error) {
    assist::ClientSessionSpec spec;
    spec.client = s.client;
    spec.mode = s.mode;
    if (s.client == AiClient::Custom) {
        QStringList parts = QProcess::splitCommand(s.customCommand);
        if (parts.isEmpty()) {
            if (error) *error = tr("No command given");
            return false;
        }
        spec.program = ss(parts.takeFirst());
        for (const QString& a : parts) spec.customArgs.push_back(ss(a));
    } else {
        const QString program = programFor(s.client);
        if (program.isEmpty()) {
            if (error)
                *error = tr("%1 is not installed (or not on PATH). Install it from %2 and sign in to it once.")
                             .arg(clientName(s.client), QString::fromLatin1(assist::clientInstallUrl(s.client)));
            return false;
        }
        spec.program = ss(program);
        if (s.client == AiClient::OpenCode && assist::usesMcp(s.mode)) spec.opencodeSchema = opencodeSchema(program);
    }
    // Forward slashes: the path works the same in bash, PowerShell and cmd.
    spec.cliPath = ss(QDir::fromNativeSeparators(host_.cliPath ? host_.cliPath() : QString()));
    spec.workspaceDir = ss(QDir::toNativeSeparators(s.dir));
    spec.documentName = ss(host_.documentName ? host_.documentName() : QString());
    spec.documentPath = ss(QDir::toNativeSeparators(host_.documentPath ? host_.documentPath() : QString()));
    spec.liveEndpoint = ss(host_.liveEndpoint ? host_.liveEndpoint() : QString());
    const assist::ClientLaunch L = assist::prepareClientSession(spec);
    try {
        assist::writeClientFiles(ss(s.dir), L.files);
    } catch (const std::exception& e) {
        if (error) *error = tr("Cannot prepare the session folder: %1").arg(qs(e.what()));
        return false;
    }
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    for (const auto& [k, v] : L.env) env.insert(qs(k), qs(v));
    QStringList args;
    for (const auto& a : L.args) args << qs(a);

    // A fresh terminal each start: the old one (if any) goes.
    if (s.view) {
        s.view->disconnect(this);
        s.view->terminate();
        s.view->deleteLater();
        s.view = nullptr;
    }
    auto* view = new TerminalView(page);
    view->setFontPointSize(QSettings().value("aiConsole/fontSize", 10.0).toDouble());
    page->layout()->addWidget(view);
    page->layout()->activate();
    QString why;
    if (!view->start(qs(L.program), args, s.dir, env, &why)) {
        delete view;
        if (error) *error = tr("%1 did not start: %2").arg(clientName(s.client), why);
        return false;
    }
    s.view = view;
    s.ended = false;
    connect(view, &TerminalView::finished, this, [this, page](int code) {
        Session* x = sessionOf(page);
        if (!x) return;
        x->ended = true;
        const int i = tabs_->indexOf(page);
        if (i >= 0 && !tabs_->tabText(i).endsWith(tr(" (ended)"))) tabs_->setTabText(i, tabs_->tabText(i) + tr(" (ended)"));
        status_->setText(tr("The session ended (code %1). Restart starts it again with fresh context.").arg(code));
        updateButtons();
    });
    connect(view, &TerminalView::titleChanged, this, [this, page](const QString& title) {
        const int i = tabs_->indexOf(page);
        if (i >= 0) tabs_->setTabToolTip(i, title + "\n" + QDir::toNativeSeparators(sessionOf(page) ? sessionOf(page)->dir : QString()));
    });
    status_->setText(tr("%1 in %2 · mode: %3 · works with this window").arg(clientName(s.client),
                                                                              QDir::toNativeSeparators(s.dir), modeName(s.mode)));
    return true;
}

void AiConsole::restartCurrent() {
    Session* s = current();
    if (!s) return;
    QWidget* page = tabs_->currentWidget();
    s->mode = mode(s->client);
    QString error;
    if (!launch(*s, page, &error)) {
        showError(error);
        return;
    }
    const int i = tabs_->indexOf(page);
    if (i >= 0) tabs_->setTabText(i, tabs_->tabText(i).remove(tr(" (ended)")));
    s->view->setFocus();
    updateButtons();
}

void AiConsole::stopCurrent() {
    if (Session* s = current(); s && s->view) s->view->terminate();
    updateButtons();
}

void AiConsole::stopAll() {
    pendingText_.clear();
    for (auto& [page, s] : sessions_)
        if (s.view) {
            s.view->disconnect(this);
            s.view->terminate();
        }
}

void AiConsole::closeTab(int index) {
    QWidget* page = tabs_->widget(index);
    if (Session* s = sessionOf(page); s && s->view) {
        s->view->disconnect(this);
        s->view->terminate();
    }
    sessions_.erase(page);
    tabs_->removeTab(index);
    page->deleteLater();
    updateButtons();
}

void AiConsole::startDefault() {
    AiClient c = defaultClient();
    if (c == AiClient::Custom) {
        const QString cmd = QSettings().value("aiConsole/customCommand").toString();
        QString error;
        if (!cmd.isEmpty() && startSession(c, cmd, &error)) return;
        c = AiClient::Claude;
    }
    if (programFor(c).isEmpty())
        for (AiClient other : kClients)
            if (!programFor(other).isEmpty()) {
                c = other;
                break;
            }
    QString error;
    if (!startSession(c, {}, &error)) showError(error);
}

void AiConsole::askAboutSelection() {
    const QString text = host_.selectionText ? host_.selectionText() : QString();
    if (text.isEmpty()) {
        status_->setText(tr("Select a body, a face or an edge in the view first."));
        if (host_.message) host_.message(status_->text());
        return;
    }
    if (host_.raise) host_.raise();
    Session* s = current();
    if (!s || s->ended || !s->view || !s->view->isRunning()) {
        // A running session in another tab?
        for (int i = 0; i < tabs_->count(); ++i) {
            Session* x = sessionOf(tabs_->widget(i));
            if (x && !x->ended && x->view && x->view->isRunning()) {
                tabs_->setCurrentIndex(i);
                s = x;
                break;
            }
        }
    }
    if (!s || s->ended || !s->view || !s->view->isRunning()) {
        startDefault();
        s = current();
        if (!s || !s->view) return;
        // A client that has just started needs a moment before it reads input.
        pendingText_ = text;
        lastScreen_.clear();
        quietTicks_ = waitTicks_ = 0;
        pasteTimer_->start();
        status_->setText(tr("Starting %1; the selection is pasted when it is ready...").arg(clientName(s->client)));
        return;
    }
    s->view->sendText(text);
    s->view->setFocus();
    status_->setText(tr("Selection pasted: finish the question and press Enter."));
}

void AiConsole::pasteWhenReady() {
    Session* s = current();
    if (pendingText_.isEmpty() || !s || !s->view || !s->view->isRunning()) {
        pasteTimer_->stop();
        pendingText_.clear();
        return;
    }
    // Ready: something is on the screen and it has not changed for a second
    // (or 20 seconds have passed).
    const QString screen = s->view->screenText();
    if (!screen.trimmed().isEmpty() && screen == lastScreen_) ++quietTicks_;
    else quietTicks_ = 0;
    lastScreen_ = screen;
    if (quietTicks_ < 4 && ++waitTicks_ < 80) return;
    pasteTimer_->stop();
    s->view->sendText(pendingText_);
    pendingText_.clear();
    s->view->setFocus();
    status_->setText(tr("Selection pasted: finish the question and press Enter."));
}

// ----- The main window's side -----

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

QString MainWindow::consoleLiveEndpoint() {
    // Switched off: an endpoint nobody serves, so the CLI says so plainly
    // instead of reaching another window.
    if (!QSettings().value("assistant/enabled", true).toBool()) return QString::fromStdString(assist::windowLiveEndpoint());
    if (live_) return QString::fromStdString(live_->endpoint());
    if (!consoleLive_) {
        // Another window serves the per-user endpoint: this window serves its
        // own console sessions on a private one.
        consoleLive_ = std::make_unique<assist::LiveServer>(makeLiveHandler(), assist::windowLiveEndpoint());
        std::string error;
        if (!consoleLive_->start(error)) {
            statusBar()->showMessage(tr("AI console cannot connect to this window: %1").arg(QString::fromStdString(error)), 8000);
            consoleLive_.reset();
            return QString::fromStdString(assist::windowLiveEndpoint());
        }
    }
    return QString::fromStdString(consoleLive_->endpoint());
}

void MainWindow::initAiConsole() {
    AiConsoleHost host;
    host.interactive = [this] { return interactive_; };
    host.assistantEnabled = [this] { return QSettings().value("assistant/enabled", true).toBool(); };
    host.enableAssistant = [this] { setAssistantEnabled(true); };
    host.liveEndpoint = [this] { return consoleLiveEndpoint(); };
    host.documentName = [this] { return currentDesignName(); };
    host.documentPath = [this] { return filePath_; };
    host.selectionText = [this] { return selectionPromptText(); };
    host.cliPath = [] {
#if defined(_WIN32)
        return QDir(QCoreApplication::applicationDirPath()).filePath("niveleer-cli.exe");
#else
        return QDir(QCoreApplication::applicationDirPath()).filePath("niveleer-cli");
#endif
    };
    host.raise = [this] {
        aiConsoleDock_->show();
        aiConsoleDock_->raise();
    };
    host.message = [this](const QString& m) { statusBar()->showMessage(m, 8000); };
    aiConsole_ = new AiConsole(std::move(host), this);
    aiConsoleDock_ = new QDockWidget(tr("AI Console"), this);
    aiConsoleDock_->setObjectName("aiConsoleDock");
    aiConsoleDock_->setWidget(aiConsole_);
    aiConsoleDock_->setMinimumHeight(180);
    aiConsole_->setMinimumWidth(460);  // a terminal narrower than ~60 columns wraps every line
    addDockWidget(Qt::BottomDockWidgetArea, aiConsoleDock_);
    aiConsoleDock_->hide();
    connect(aiConsoleDock_, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (visible) aiConsole_->refreshState();
    });

    QAction* toggle = aiConsoleDock_->toggleViewAction();
    toggle->setIcon(AiConsole::consoleIcon());
    toggle->setText(tr("AI &Console"));
    toggle->setIconText(tr("AI Console"));
    toggle->setToolTip(tr("Talk to an AI assistant (Claude Code, Codex, opencode) inside Niveleer; it knows the open design"));
    toggle->setStatusTip(toggle->toolTip());
    actions_["ai_console"] = toggle;
    auto* ask = new QAction(AiConsole::consoleIcon(), tr("Ask AI About the Selection"), this);
    ask->setIconText(tr("Ask AI"));
    ask->setToolTip(tr("Paste the selected items into the AI console and type your question"));
    ask->setStatusTip(ask->toolTip());
    connect(ask, &QAction::triggered, this, [this] { aiConsole_->askAboutSelection(); });
    actions_["ai_ask"] = ask;
    for (QAction* a : menuBar()->actions())
        if (a->menu() && a->text() == tr("&View")) {
            a->menu()->addSeparator();
            a->menu()->addAction(toggle);
        }
    addToolbarGroup("Model", tr("AI"), {toggle});
}

void MainWindow::showAiConsole() {
    if (!aiConsoleDock_) return;
    aiConsoleDock_->show();
    aiConsoleDock_->raise();
    aiConsole_->refreshState();
}

void MainWindow::smokeAiConsole(SmokeKit& kit) {
    QTextStream& out = *kit.out;
    kit.step("AI console: a session starts with Niveleer context and gets the selection", [&] {
        modified_ = false;
        newDocument();
        runCommand("Box", [&] { doc_.addFeature("box", {{"width", "40"}, {"depth", "30"}, {"height", "10"}}); });
        viewport_->fitAll();
        showAiConsole();
        kit.pump();
        if (!aiConsoleDock_->isVisible()) throw std::runtime_error("the dock did not open");
        for (AiClient c : kClients)
            out << "     " << clientName(c) << ": "
                << (AiConsole::programFor(c).isEmpty() ? QString("not installed") : AiConsole::programFor(c)) << "\n";
        kit.shot("ai-console-start");
        kit.shotWidget(aiConsoleDock_, "ai-console-start-dock");

        // A fake client: a shell that shows its folder and NIVELEER_LIVE, then waits for input.
        const AiMode before = AiConsole::mode(AiClient::Custom);
        AiConsole::setMode(AiClient::Custom, AiMode::Both);
#if defined(_WIN32)
        const QString fake = "cmd.exe /k \"echo FAKE-CLIENT & cd & dir /b /a & echo LIVE=%NIVELEER_LIVE%\"";
#else
        const QString fake = "sh -c 'echo FAKE-CLIENT; pwd; ls -A; echo LIVE=$NIVELEER_LIVE; exec sh'";
#endif
        QString error;
        const bool started = aiConsole_->startSession(AiClient::Custom, fake, &error);
        AiConsole::setMode(AiClient::Custom, before);
        if (!started) throw std::runtime_error("the fake client did not start: " + error.toStdString());
        TerminalView* term = aiConsole_->currentTerminal();
        const QString dir = aiConsole_->currentWorkspace();
        auto waitFor = [&](const QString& needle, int ms) {
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < ms) {
                kit.pump();
                if (term->screenText().remove('\n').contains(needle)) return true;
            }
            return false;
        };
        const QString endpoint = consoleLiveEndpoint();
        if (!waitFor("LIVE=" + endpoint, 15000))
            throw std::runtime_error("the fake client did not show NIVELEER_LIVE=" + endpoint.toStdString() + "; screen:\n" +
                                     term->screenText().toStdString());
        for (const char* f : {"AGENTS.md", ".agents/skills/niveleer-modeling/SKILL.md", "mcp.json"})
            if (!QFileInfo::exists(QDir(dir).filePath(f))) throw std::runtime_error(std::string("missing in the session folder: ") + f);
        if (!term->screenText().remove('\n').contains("AGENTS.md")) throw std::runtime_error("the fake client does not run in the session folder");
        // The session reaches this window through the live link.
        const QString cli = QDir::toNativeSeparators(QDir(QCoreApplication::applicationDirPath()).filePath(
#if defined(_WIN32)
            "niveleer-cli.exe"
#else
            "niveleer-cli"
#endif
            ));
        if (QFileInfo::exists(cli)) {
            term->sendText(QString("\"%1\" inspect live\r").arg(cli));
            if (!waitFor("\"bodies\"", 30000)) throw std::runtime_error("niveleer-cli inspect live did not answer in the session");
        }
        // Ask about the top face: the line arrives in the session.
        const std::string body = model_.bodies().front().id;
        viewport_->setSelectionFilter(SelectionFilter::Face);
        viewport_->setSelection({PickedItem{body, body.substr(0, body.find('.')) + ":zmax", {}}});
        kit.pump();
        const QString line = selectionPromptText();
        if (!line.startsWith("Selection: ") || !line.contains("+Z"))
            throw std::runtime_error("selection line: " + line.toStdString());
#if defined(_WIN32)
        term->sendKeys("cls\r");
#else
        term->sendKeys("clear\r");
#endif
        kit.pump();
        aiConsole_->askAboutSelection();
        if (!waitFor("Selection: ", 10000)) throw std::runtime_error("the selection did not arrive: " + term->screenText().toStdString());
        out << "     " << line << "\n     folder: " << QDir::toNativeSeparators(dir) << "\n";
        kit.shot("ai-console");
        kit.shotWidget(aiConsoleDock_, "ai-console-dock");
        aiConsole_->stopAll();
        kit.pump();
        // NIVELEER_SMOKE_AI_CLIENT=claude|codex|opencode: also start that real
        // client, paste the selection into its input (nothing is sent to the
        // model) and take a picture. Off by default: it needs the client.
        if (const QString real = qEnvironmentVariable("NIVELEER_SMOKE_AI_CLIENT"); !real.isEmpty()) {
            const AiClient c = assist::clientFromKey(real.toStdString());
            const AiClient keepDefault = AiConsole::defaultClient();
            QString why;
            if (!aiConsole_->startSession(c, {}, &why)) {
                out << "     " << clientName(c) << " did not start: " << why << "\n";
            } else {
                TerminalView* t = aiConsole_->currentTerminal();
                QElapsedTimer timer;
                timer.start();
                QString last;
                int quiet = 0;
                while (timer.elapsed() < 45000 && quiet < 12) {
                    for (int i = 0; i < 25; ++i) kit.pump();
                    const QString now = t->screenText();
                    quiet = (!now.trimmed().isEmpty() && now == last) ? quiet + 1 : 0;
                    last = now;
                }
                aiConsole_->askAboutSelection();
                for (int i = 0; i < 100; ++i) kit.pump();
                out << "     " << clientName(c) << " screen:\n" << t->screenText() << "\n";
                kit.shotWidget(aiConsoleDock_, "ai-console-real");
                aiConsole_->stopAll();
                kit.pump();
            }
            AiConsole::setDefaultClient(keepDefault);
        }
        kit.pump();
        aiConsoleDock_->hide();
        viewport_->clearSelection();
    });
}

}  // namespace modeler::app
