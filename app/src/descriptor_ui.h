// What the application shows for commands described as data (SDK v4
// CommandDescriptor): translated names, labels and tooltips, and icons drawn
// from the descriptor's SVG in the colours of the current theme.
//
// Descriptor strings are English; they are translated through the "Commands"
// context of the .ts files (app/i18n/commands_<lang>.ts), so a plugin that
// ships no translation still shows its own English text.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/command_descriptor.h"

#include <QIcon>
#include <QString>

#include <string>

namespace modeler::app::descriptors {

// The translation of a descriptor string ("Commands" context), or the string itself.
QString text(const std::string& english);

// An icon drawn from SVG source (24x24 viewBox; strokes and fills in
// "currentColor" take the theme's icon colour). Supports the subset line icons
// use: path (all commands), rect, circle, ellipse, line, polyline, polygon and
// g, with stroke, fill, stroke-width, stroke-dasharray, stroke-linecap and
// stroke-linejoin. Empty or unreadable source gives a neutral placeholder.
QIcon svgIcon(const std::string& svg);

// Feature types made by descriptor commands: their names and icons for the
// history and the browser. Types stay known after their plugin goes away, so a
// feature that needs a missing plugin keeps its name.
void remember(const features::CommandDescriptor& d);
QString typeLabel(const std::string& featureType);  // empty when unknown
QIcon typeIcon(const std::string& featureType);     // null when unknown

}  // namespace modeler::app::descriptors
