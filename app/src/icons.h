// Application icons, drawn in code (original artwork of this project, MIT).
// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QIcon>

#include <string>
#include <QString>

namespace modeler::app::icons {

// Shared palette, also used by the viewport and timeline.
inline const QColor kAccent{0x1e, 0x88, 0xe5};
inline const QColor kJoin{0x2e, 0x9d, 0x4f};
inline const QColor kCut{0xe0, 0x45, 0x3a};
inline const QColor kWarn{0xf2, 0xa9, 0x00};

// Named icon: "new", "open", "save", "export", "undo", "redo", "parameters",
// "box", "cylinder", "sphere", "combine", "join", "cut", "intersect", "split",
// "fillet", "chamfer", "fit", "home", "view-top", "view-front", "view-right",
// "wireframe", "select-body", "select-face", "select-edge", "body", "folder",
// "marker", "edit", "delete", "hide", "show", "suppress"; dimensions:
// "dim-width", "dim-depth", "dim-height", "dim-radius", "dim-distance",
// "dim-position", "dim-axis", "dim-normal".
// Unknown names give a neutral placeholder.
QIcon icon(const QString& name);

// Icon for a feature type ("box", "fillet", ...), as shown in the timeline.
QIcon featureIcon(const std::string& type);

// Variants for the timeline: grey and translucent (rolled back or suppressed),
// or with a small coloured status dot (error, warning).
QIcon faded(const QIcon& base);
QIcon badged(const QIcon& base, const QColor& color);

}  // namespace modeler::app::icons
