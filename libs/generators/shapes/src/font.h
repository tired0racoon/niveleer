// The built-in stroke font used by the text generator. Glyphs are drawn on a
// grid with the capital height 6 and most letters 4 wide; each glyph is a set
// of strokes (polylines; a single point is a dot). The text generator draws
// every stroke with round ends at a chosen weight. The font is original to
// this project: simple geometric block capitals for Latin and Cyrillic,
// digits and common punctuation.
// SPDX-License-Identifier: MIT
#pragma once

#include <gp_Pnt2d.hxx>

#include <vector>

namespace modeler::generators::font {

struct Glyph {
    std::vector<std::vector<gp_Pnt2d>> strokes;
    double minX = 0, maxX = 0;  // horizontal extent of the stroke centre lines
};

inline constexpr double kCapHeight = 6.0;
inline constexpr double kSpaceWidth = 2.5;
inline constexpr double kSmallCapScale = 0.75;  // lowercase letters

// The glyph for a code point, or null. `smallCap` is set for lowercase
// letters drawn as smaller capitals.
const Glyph* glyph(char32_t codePoint, bool& smallCap);

}  // namespace modeler::generators::font
