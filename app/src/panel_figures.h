// Drawings of the panels and dialogs outside the commands: the printer and its
// bed, materials, print settings, the view and the mouse, licences. They are
// made on the same sheet as the drawings of the command fields
// (param_diagram_ctx.h), so everything looks drawn by one hand.
// SPDX-License-Identifier: MIT
#pragma once

#include "panel_kit.h"

#include <QColor>

#include <optional>
#include <string>
#include <vector>

namespace modeler::app::ui::figures {

// The current value of a key of the same group, for a drawing that follows it.
using Read = std::function<std::optional<double>(const std::string& key)>;

// What a value of `group` measures, its own dimension in the accent colour:
//   "printer":  bedX bedY bedZ nozzle minLayer maxLayer maxPlates; "" shows the
//               whole printer (key "round" other than 0: a round bed)
//   "material": density filament cost shrinkXY shrinkZ clearance
//   "process":  layer lineWidth walls top bottom infill; "" a part cut open
//   "check":    nozzle overhang minWall
//   "view":     fov zoomSpeed orbitSpeed
//   "kind":     length angle count, of a parameter
Figure value(const std::string& group, const std::string& key, Read read = {});

// The picture of a choice or a switch, see pictures().
Figure picture(const std::string& name);

// The picture of what a licence lets others do, with a tick or a cross.
Figure permission(const std::string& name, bool allowed);

// A spool wound with a material, in its colour.
void spool(QPainter& p, const QRectF& r, const QColor& color);

// Every group and key with a drawing, and every picture (tests).
std::vector<std::pair<std::string, std::string>> values();
std::vector<std::string> pictures();

}  // namespace modeler::app::ui::figures
