// Icons of the AI chat: solid two-tone shapes drawn in code, grey for the
// thing and the accent for what is done with it. Original artwork (MIT).
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/assist/client_context.h"

#include <QIcon>
#include <QPainter>
#include <QString>

namespace modeler::app {

// "assistant", "ask", "send", "stop", "picture", "view", "new", "history",
// "more", "read", "edit", "look", "point", "guide", "save", "command",
// "file", "web", "search", "warning", "done", "failed", "copy", "undo",
// "close", "key", "clock", "offline".
QIcon aiIcon(const QString& name);
// Draws it into a rectangle, for pictures made of several of them.
void paintAiIcon(QPainter& p, const QRectF& rect, const QString& name);
// A neutral badge with the program's first letter; not its logo.
QIcon aiClientIcon(assist::AiClient client);

}  // namespace modeler::app
