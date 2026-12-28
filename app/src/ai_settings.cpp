// SPDX-License-Identifier: MIT
#include "ai_settings.h"

#include "ai_client.h"
#include "ai_icons.h"
#include "panel_kit.h"
#include "theme.h"

#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace modeler::app {

using theme::Role;
using State = ui::StatusCard::State;

namespace {

// This computer: the window with a model and the assistant, talking to each
// other. A thinner line leaves the computer, from the assistant only.
class HowItWorks : public QWidget {
public:
    HowItWorks(QWidget* parent) : QWidget(parent) {
        setFixedHeight(132);
        connect(theme::Notifier::instance(), &theme::Notifier::changed, this, qOverload<>(&QWidget::update));
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const double w = width(), pc = w * 0.72;
        auto text = [&](const QRectF& r, const QString& s, Role role, bool bold = false) {
            QFont f = font();
            f.setPointSizeF(f.pointSizeF() * 0.92);
            f.setBold(bold);
            p.setFont(f);
            p.setPen(theme::color(role));
            p.drawText(r, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, s);
        };
        // The computer
        p.setPen(QPen(theme::color(Role::Border), 1.5));
        p.setBrush(theme::color(Role::Panel));
        p.drawRoundedRect(QRectF(1, 1, pc - 2, height() - 2), 9, 9);
        text({8, height() - 21.0, pc - 16, 18}, AiSettings::tr("Your computer"), Role::Muted);
        // The window with a model
        const QRectF win(18, 14, pc * 0.36, 66);
        p.setPen(QPen(theme::color(Role::Subtle), 1.3));
        p.setBrush(theme::color(Role::Base));
        p.drawRoundedRect(win, 4, 4);
        p.setPen(Qt::NoPen);
        p.setBrush(theme::color(Role::Border));
        p.drawRect(QRectF(win.left() + 1, win.top() + 1, win.width() - 2, 9));
        paintAiIcon(p, QRectF(win.center().x() - 24, win.top() + 13, 48, 48), "edit");
        text({win.left() - 8, win.bottom() + 6, win.width() + 16, 18}, AiSettings::tr("This window"), Role::Strong, true);
        // The assistant
        const QRectF bot(pc - 18 - pc * 0.30, 14, pc * 0.30, 66);
        paintAiIcon(p, QRectF(bot.center().x() - 31, bot.top() + 2, 62, 62), "assistant");
        text({bot.left() - 14, bot.bottom() + 6, bot.width() + 28, 18}, AiSettings::tr("Your assistant"), Role::Strong, true);
        // Both ways
        const double y = win.center().y();
        ui::draw::arrow(p, {win.right() + 10, y}, {bot.center().x() - 38, y}, ui::draw::accent(2.6), true);
        // Its own service, somewhere else
        const double cx = pc + (w - pc) / 2 + 6;
        QPainterPath cloud;
        cloud.addEllipse(QPointF(cx - 13, y + 5), 13, 11);
        cloud.addEllipse(QPointF(cx + 13, y + 5), 14, 11);
        cloud.addEllipse(QPointF(cx, y - 5), 16, 15);
        p.setPen(Qt::NoPen);
        p.setBrush(theme::color(Role::Subtle));
        p.drawPath(cloud.simplified());
        QPen thin = ui::draw::faint(1.4);
        thin.setStyle(Qt::DashLine);
        p.setPen(thin);
        p.drawLine(QPointF(bot.center().x() + 36, y), QPointF(cx - 32, y));
        text({pc + 4, bot.bottom() + 6, w - pc - 4, 34}, AiSettings::tr("Its service, your account"), Role::Muted);
    }
};

// "Copy" that says it did.
QPushButton* copyButton(const QString& text, QWidget* parent) {
    auto* b = new QPushButton(aiIcon("copy"), AiSettings::tr("Copy"), parent);
    b->setToolTip(text);
    QObject::connect(b, &QPushButton::clicked, b, [b, text] {
        QApplication::clipboard()->setText(text);
        b->setIcon(aiIcon("done"));
        QTimer::singleShot(1500, b, [b] { b->setIcon(aiIcon("copy")); });
    });
    return b;
}

}  // namespace

AiSettings::AiSettings(AiSettingsHost host, QWidget* parent) : QWidget(parent), host_(std::move(host)) {
    QVBoxLayout* v = ui::column(this);
    auto* how = new HowItWorks(this);
    how->setToolTip(tr("Niveleer itself sends nothing anywhere: only your assistant talks to its service, under your own account."));
    v->addWidget(how);

    window_ = new ui::StatusCard(aiIcon("read"), tr("The open design"), this);
    connect(window_->button(), &QPushButton::clicked, this, [this] {
        host_.setEnabled(!host_.enabled());
        refresh();
    });
    v->addSpacing(4);
    v->addWidget(window_);

    v->addWidget(ui::sectionTitle(tr("Assistants"), this));
    int i = 0;
    for (assist::AiClient c : aiclients::kAll) {
        auto* card = cards_[i++] = new ui::StatusCard(aiClientIcon(c), aiclients::name(c), this);
        connect(card->button(), &QPushButton::clicked, this, [this, c, card] {
            const QString what = card->button()->property("does").toString();
            if (what == "install") aiclients::openInstallPage(c);
            else if (what == "login") aiclients::openLogin(c);
            else if (host_.chatWith) host_.chatWith(c);
        });
        v->addWidget(card);
    }

    more_ = new QToolButton(this);
    more_->setAutoRaise(true);
    more_->setCheckable(true);
    more_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    more_->setArrowType(Qt::RightArrow);
    more_->setText(tr("Use from another program"));
    theme::style(more_, "QToolButton { color: {strong}; font-weight: bold; border: none; padding: 6px 0; } "
                        "QToolButton:hover { color: {accent}; }");
    v->addSpacing(4);
    v->addWidget(more_, 0, Qt::AlignLeft);
    others_ = new QWidget(this);
    auto* o = new QVBoxLayout(others_);
    o->setContentsMargins(0, 0, 0, 0);
    o->setSpacing(ui::kGap);
    auto row = [&](const QString& icon, const QString& title, const QString& state, QPushButton* button) {
        auto* c = new ui::StatusCard(aiIcon(icon), title, others_);
        c->setState(State::Off, state);
        c->extra()->addWidget(button);
        o->addWidget(c);
        return c;
    };
    const QString cli = host_.cliPath;
    row("command", tr("Claude Code in a terminal"), tr("Command to run once"),
        copyButton(QString("claude mcp add niveleer -- \"%1\" mcp").arg(cli), others_));
    row("file", tr("Any MCP program"), tr("Entry for its settings file"),
        copyButton(QString("{\"mcpServers\": {\"niveleer\": {\"command\": \"%1\", \"args\": [\"mcp\"]}}}").arg(cli), others_));
    auto* install = new QPushButton(tr("Install"), others_);
    auto* skill = row("guide", tr("Skill for Claude Code"), tr("Works without MCP, uses fewer tokens"), install);
    connect(install, &QPushButton::clicked, this, [this, skill, install] {
        const QString file = host_.installSkill ? host_.installSkill() : QString();
        skill->setState(file.isEmpty() ? State::Problem : State::Ready, file.isEmpty() ? tr("Could not be written") : tr("Installed"));
        skill->setToolTip(file);
        install->setText(tr("Update"));
    });
    others_->hide();
    v->addWidget(others_);
    connect(more_, &QToolButton::toggled, this, &AiSettings::showOtherPrograms);
    v->addStretch(1);
    refresh();
    // After a sign-in in the terminal the user comes back to this window.
    connect(qApp, &QApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) {
        if (s == Qt::ApplicationActive && isVisible()) refresh();
    });
}

void AiSettings::showOtherPrograms(bool on) {
    more_->setChecked(on);
    more_->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
    others_->setVisible(on);
    emit resized();
}

void AiSettings::refresh() {
    const bool on = host_.enabled();
    const QString problem = host_.problem ? host_.problem() : QString();
    window_->setState(!on ? State::Off : problem.isEmpty() ? State::Ready : State::Busy,
                      !on ? tr("Assistants cannot see or change it")
                          : problem.isEmpty() ? tr("Assistants can see and change it. Every change can be undone.") : problem);
    window_->setButton(on ? tr("Switch Off") : tr("Switch On"), !on);
    int i = 0;
    for (assist::AiClient c : aiclients::kAll) probe(c, cards_[i++]);
}

void AiSettings::probe(assist::AiClient c, ui::StatusCard* card) {
    if (card->button()->text().isEmpty()) card->setState(State::Busy, tr("Looking..."));
    aiclients::probe(c, this, [this, c, card](aiclients::State s) {
        const bool on = host_.enabled();
        QString does = "chat";
        if (!s.installed) {
            card->setState(State::Off, tr("Not installed"));
            card->setButton(tr("Install..."));
            does = "install";
        } else if (s.login == aiclients::State::Login::No) {
            card->setState(State::Problem, tr("Version %1, not signed in").arg(s.version));
            card->setButton(tr("Sign In..."), true);
            does = "login";
        } else {
            card->setState(State::Ready, s.login == aiclients::State::Login::Yes ? tr("Version %1, signed in").arg(s.version)
                                                                                  : tr("Version %1").arg(s.version));
            card->setButton(tr("Chat"));
            card->button()->setEnabled(on);
        }
        card->button()->setProperty("does", does);
    });
}

}  // namespace modeler::app
