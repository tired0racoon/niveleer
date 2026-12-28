// The "AI Assistant" settings: which assistants are there and what each one
// needs, whether they may work with the window, and how another program can
// use Niveleer. State cards instead of instructions.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/assist/client_context.h"

#include <QWidget>

#include <functional>

class QToolButton;

namespace modeler::app {

namespace ui {
class StatusCard;
}

struct AiSettingsHost {
    std::function<bool()> enabled;
    std::function<void(bool)> setEnabled;
    std::function<QString()> problem;                      // why the window cannot be reached, or empty
    std::function<void(assist::AiClient)> chatWith;        // chooses it and opens the chat
    QString cliPath;
    std::function<QString()> installSkill;                 // the file written, or empty on failure
};

class AiSettings : public QWidget {
    Q_OBJECT
public:
    explicit AiSettings(AiSettingsHost host, QWidget* parent = nullptr);
    void refresh();
    void showOtherPrograms(bool on);

signals:
    void resized();  // a section opened or closed

private:
    void probe(assist::AiClient c, ui::StatusCard* card);
    AiSettingsHost host_;
    ui::StatusCard *window_, *cards_[3];
    QToolButton* more_;
    QWidget* others_;
};

}  // namespace modeler::app
