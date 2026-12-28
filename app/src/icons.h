// Application icons, drawn in code (original artwork of this project, MIT).
// How they are drawn: icon_kit.h.
// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QIcon>
#include <QString>

#include <string>

namespace modeler::app::icons {

// Colours of states, also used by the viewport and timeline.
inline const QColor kAccent{0x1e, 0x88, 0xe5};
inline const QColor kJoin{0x2e, 0x9d, 0x4f};
inline const QColor kCut{0xe0, 0x45, 0x3a};
inline const QColor kWarn{0xf2, 0xa9, 0x00};

// Named icon. A command's icon has the command's key as its name ("fillet",
// "print:arrange", "sketch:line" is "line", ...); values have "dim-...",
// constraints "c-...". Unknown names give a neutral placeholder.
QIcon icon(const QString& name);
bool has(const QString& name);

// Icon for a feature type ("box", "fillet", ...), as shown in the timeline.
QIcon featureIcon(const std::string& type);

// Variants for the timeline: grey and translucent (rolled back or suppressed),
// or with a small coloured status dot (error, warning).
QIcon faded(const QIcon& base);
QIcon badged(const QIcon& base, const QColor& color);

}  // namespace modeler::app::icons
