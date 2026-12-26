// Slicers the plate can be opened in: the installed ones the print library
// detects, plus a program the user picked by hand. Remembers the last used
// slicer (it becomes the default button) in the settings and starts the
// slicer as a detached process. The self-test replaces the detection and the
// launcher so no real program is started.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/print/slicers.h"

#include <QString>
#include <QStringList>

#include <functional>
#include <optional>
#include <vector>

namespace modeler::app::slicers {

// Detected slicers (cached; `rescan` looks again) and the one picked by hand.
std::vector<print::SlicerInfo> available(bool rescan = false);
std::optional<print::SlicerInfo> find(const QString& id);
// The last used slicer when it is still available, else the first one found.
std::optional<print::SlicerInfo> preferred();
void setLastUsed(const QString& id, const QString& name = {});
// The name of the last used slicer, without looking for slicers (for labels).
QString lastUsedName();

// A program picked with "Browse for a slicer program…" (id "custom").
std::optional<print::SlicerInfo> custom();
void setCustom(const QString& program);
inline constexpr const char* kCustomId = "custom";

// Opens `file` in the slicer. False with an error text when it cannot start.
bool open(const print::SlicerInfo& slicer, const QString& file, QString* error = nullptr);

// Self-test hooks: a fixed list instead of the detection, and a launcher
// that records the command line instead of starting it. Empty functions and
// lists restore the real ones.
void setDetectionForTests(std::optional<std::vector<print::SlicerInfo>> list);
void setLauncherForTests(std::function<bool(const QString& program, const QStringList& args)> launcher);

}  // namespace modeler::app::slicers
