// Glyph table of the built-in stroke font (see font.h). Each entry is a code
// point and its strokes: strokes are separated by ';', points by spaces,
// coordinates by ','. The grid: x from 0 to 4 (5 for wide letters), capital
// height 6, descenders to -1, accents up to about 7.3.
// SPDX-License-Identifier: MIT
#include "font.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <sstream>
#include <string>

namespace modeler::generators::font {

namespace {

struct Entry {
    char32_t code;
    const char* strokes;
};

// Shared shapes.
#define O_RING "1,0 0,1 0,5 1,6 3,6 4,5 4,1 3,0 1,0"
#define B_SHAPE "0,0 0,6 3,6 4,5 4,4 3,3 0,3; 3,3 4,2 4,1 3,0 0,0"
#define E_SHAPE "4,6 0,6 0,0 4,0; 0,3 3,3"
#define H_SHAPE "0,0 0,6; 4,0 4,6; 0,3 4,3"
#define K_SHAPE "0,0 0,6; 4,6 0,2; 1.5,3.5 4,0"
#define P_SHAPE "0,0 0,6 3,6 4,5 4,4 3,3 0,3"
#define C_SHAPE "4,5 3,6 1,6 0,5 0,1 1,0 3,0 4,1"
#define I_SHAPE "2,0 2,6; 1,6 3,6; 1,0 3,0"

const Entry kGlyphs[] = {
    // ----- Latin capitals -----
    {U'A', "0,0 2,6 4,0; 0.7,2 3.3,2"},
    {U'B', B_SHAPE},
    {U'C', C_SHAPE},
    {U'D', "0,0 0,6 2.5,6 4,4.5 4,1.5 2.5,0 0,0"},
    {U'E', E_SHAPE},
    {U'F', "4,6 0,6 0,0; 0,3 3,3"},
    {U'G', "4,5 3,6 1,6 0,5 0,1 1,0 3,0 4,1 4,3 2,3"},
    {U'H', H_SHAPE},
    {U'I', I_SHAPE},
    {U'J', "4,6 4,1 3,0 1,0 0,1"},
    {U'K', K_SHAPE},
    {U'L', "0,6 0,0 4,0"},
    {U'M', "0,0 0,6 2,3 4,6 4,0"},
    {U'N', "0,0 0,6 4,0 4,6"},
    {U'O', O_RING},
    {U'P', P_SHAPE},
    {U'Q', O_RING "; 2.5,1.5 4,0"},
    {U'R', P_SHAPE "; 2,3 4,0"},
    {U'S', "4,5 3,6 1,6 0,5 0,4 1,3 3,3 4,2 4,1 3,0 1,0 0,1"},
    {U'T', "0,6 4,6; 2,6 2,0"},
    {U'U', "0,6 0,1 1,0 3,0 4,1 4,6"},
    {U'V', "0,6 2,0 4,6"},
    {U'W', "0,6 1,0 2,4 3,0 4,6"},
    {U'X', "0,0 4,6; 0,6 4,0"},
    {U'Y', "0,6 2,3 4,6; 2,3 2,0"},
    {U'Z', "0,6 4,6 0,0 4,0"},
    // ----- Digits -----
    {U'0', "1.5,0 0.5,1 0.5,5 1.5,6 2.5,6 3.5,5 3.5,1 2.5,0 1.5,0"},
    {U'1', "1,5 2.5,6 2.5,0; 1,0 4,0"},
    {U'2', "0,5 1,6 3,6 4,5 4,4 0,0 4,0"},
    {U'3', "0,5 1,6 3,6 4,5 4,4 3,3 1.5,3; 3,3 4,2 4,1 3,0 1,0 0,1"},
    {U'4', "3,0 3,6 0,2 4,2"},
    {U'5', "4,6 0,6 0,3.5 3,3.5 4,2.5 4,1 3,0 1,0 0,1"},
    {U'6', "3.5,6 1.5,6 0,4.5 0,1 1,0 3,0 4,1 4,2.5 3,3.5 0,3.5"},
    {U'7', "0,6 4,6 1.5,0"},
    {U'8', "1,3 0,4 0,5 1,6 3,6 4,5 4,4 3,3 1,3 0,2 0,1 1,0 3,0 4,1 4,2 3,3"},
    {U'9', "0.5,0 2.5,0 4,1.5 4,5 3,6 1,6 0,5 0,3.5 1,2.5 4,2.5"},
    // ----- Punctuation and signs -----
    {U'.', "0,0"},
    {U',', "0.7,0.3 0,-1"},
    {U':', "0,0; 0,3.5"},
    {U';', "0,3.5; 0.7,0.3 0,-1"},
    {U'!', "0,6 0,2; 0,0"},
    {U'?', "0,5 1,6 3,6 4,5 4,4 2,2.5 2,1.8; 2,0"},
    {U'-', "0,3 2.5,3"},
    {U'+', "0,3 3,3; 1.5,1.5 1.5,4.5"},
    {U'=', "0,2 3,2; 0,4 3,4"},
    {U'/', "0,0 3,6"},
    {U'\\', "0,6 3,0"},
    {U'(', "1.5,6.5 0,5 0,1 1.5,-0.5"},
    {U')', "0,6.5 1.5,5 1.5,1 0,-0.5"},
    {U'[', "1.5,6.5 0,6.5 0,-0.5 1.5,-0.5"},
    {U']', "0,6.5 1.5,6.5 1.5,-0.5 0,-0.5"},
    {U'\'', "0,6 0,4.5"},
    {U'"', "0,6 0,4.5; 1.4,6 1.4,4.5"},
    {U'_', "0,-0.8 4,-0.8"},
    {U'#', "1.3,0.5 1.3,5.5; 2.7,0.5 2.7,5.5; 0,2 4,2; 0,4 4,4"},
    {U'%', "0,0 4,6; 0.5,5; 3.5,1"},
    {U'*', "1.5,1.5 1.5,4.5; 0.2,2.2 2.8,3.8; 0.2,3.8 2.8,2.2"},
    {U'<', "3,5 0,3 3,1"},
    {U'>', "0,5 3,3 0,1"},
    {U'&', "4,0 1,4 1,5 1.8,6 2.6,5.4 2.6,4.6 0,2.4 0,1 1,0 2.5,0 4,2"},
    {U'@', "3,2 3,4 1.5,4 1,3 1.5,2 3,2 4,2.5 4,5 3,6 1,6 0,5 0,1 1,0 3.5,0"},
    {U'$', "4,5 3,5.5 1,5.5 0,4.5 1,3 3,3 4,1.5 3,0.5 1,0.5 0,1; 2,6.5 2,-0.5"},
    {U'|', "0,6.5 0,-0.5"},
    {0x00B0, "0,6 1,6 1,5 0,5 0,6"},                                                 // degree
    {0x2116, "0,0 0,6 2.6,0 2.6,6; 3.6,4.2 4.6,4.2 4.6,6 3.6,6 3.6,4.2; 3.4,3 4.8,3"},  // numero
    {0x2013, "0,3 4,3"},                                                             // en dash
    {0x2014, "0,3 5,3"},                                                             // em dash
    {0x00AB, "2,5 0,3 2,1; 4,5 2,3 4,1"},                                            // guillemets
    {0x00BB, "0,5 2,3 0,1; 2,5 4,3 2,1"},
    // ----- Cyrillic capitals -----
    {0x0410, "0,0 2,6 4,0; 0.7,2 3.3,2"},                                   // A
    {0x0411, "4,6 0,6 0,0 3,0 4,1 4,2.5 3,3.5 0,3.5"},                      // BE
    {0x0412, B_SHAPE},                                                      // VE
    {0x0413, "4,6 0,6 0,0"},                                                // GHE
    {0x0414, "0,-1 0,0 4.4,0 4.4,-1; 0.8,0 1.5,6 3.6,6 3.6,0"},             // DE
    {0x0415, E_SHAPE},                                                      // IE
    {0x0401, E_SHAPE "; 1.2,7.3; 2.8,7.3"},                                 // IO
    {0x0416, "2.5,0 2.5,6; 0,6 2.5,3 0,0; 5,6 2.5,3 5,0"},                  // ZHE
    {0x0417, "0,5 1,6 3,6 4,5 4,4 3,3 1.5,3; 3,3 4,2 4,1 3,0 1,0 0,1"},     // ZE
    {0x0418, "0,6 0,0 4,6 4,0"},                                            // I
    {0x0419, "0,6 0,0 4,6 4,0; 1.2,7.4 2,6.9 2.8,7.4"},                     // SHORT I
    {0x041A, K_SHAPE},                                                      // KA
    {0x041B, "0,0 1.5,6 4,6 4,0"},                                          // EL
    {0x041C, "0,0 0,6 2,3 4,6 4,0"},                                        // EM
    {0x041D, H_SHAPE},                                                      // EN
    {0x041E, O_RING},                                                       // O
    {0x041F, "0,0 0,6 4,6 4,0"},                                            // PE
    {0x0420, P_SHAPE},                                                      // ER
    {0x0421, C_SHAPE},                                                      // ES
    {0x0422, "0,6 4,6; 2,6 2,0"},                                           // TE
    {0x0423, "0,6 2.7,3; 4,6 1.5,0 0.5,0"},                                   // U
    {0x0424, "2.5,0 2.5,6; 1,5 0,4 0,2.5 1,1.5 4,1.5 5,2.5 5,4 4,5 1,5"},   // EF
    {0x0425, "0,0 4,6; 0,6 4,0"},                                           // HA
    {0x0426, "0,6 0,0 4,0 4,6; 4,0 4.7,0 4.7,-1"},                          // TSE
    {0x0427, "0,6 0,4 1,3 4,3; 4,6 4,0"},                                   // CHE
    {0x0428, "0,6 0,0 5,0 5,6; 2.5,0 2.5,6"},                               // SHA
    {0x0429, "0,6 0,0 5,0 5,6; 2.5,0 2.5,6; 5,0 5.7,0 5.7,-1"},             // SHCHA
    {0x042A, "0,6 1,6 1,0 3.5,0 4.5,1 4.5,2.5 3.5,3.5 1,3.5"},              // HARD SIGN
    {0x042B, "0,6 0,0 2.5,0 3.5,1 3.5,2.5 2.5,3.5 0,3.5; 5,6 5,0"},         // YERU
    {0x042C, "0,6 0,0 3,0 4,1 4,2.5 3,3.5 0,3.5"},                          // SOFT SIGN
    {0x042D, "0,5 1,6 3,6 4,5 4,1 3,0 1,0 0,1; 1.5,3 4,3"},                 // E
    {0x042E, "0,6 0,0; 0,3 1.5,3; 2.5,0 1.5,1 1.5,5 2.5,6 4,6 5,5 5,1 4,0 2.5,0"},  // YU
    {0x042F, "4,0 4,6 1,6 0,5 0,4 1,3 4,3; 1.5,3 0,0"},                     // YA
    // Ukrainian and Kazakh letters
    {0x0404, "4,5 3,6 1,6 0,5 0,1 1,0 3,0 4,1; 0,3 2.5,3"},                 // UKRAINIAN IE
    {0x0406, I_SHAPE},                                                      // BYELORUSSIAN-UKRAINIAN I
    {0x0407, I_SHAPE "; 1,7.3; 3,7.3"},                                     // YI
    {0x0490, "0,0 0,6 3.5,6 3.5,7"},                                        // GHE WITH UPTURN
    {0x04D8, "0,5 1,6 3,6 4,5 4,1 3,0 1,0 0,1 0,3 4,3"},                    // SCHWA
    {0x0492, "4,6 0.8,6 0.8,0; 0,3 2.2,3"},                                 // GHE WITH STROKE
    {0x049A, K_SHAPE "; 4,0 4.6,-1"},                                       // KA WITH DESCENDER
    {0x04A2, H_SHAPE "; 4,0 4.6,0 4.6,-1"},                                 // EN WITH DESCENDER
    {0x04E8, O_RING "; 0,3 4,3"},                                           // BARRED O
    {0x04B0, "0,6 2,3 4,6; 2,3 2,0; 0.8,1.8 3.2,1.8"},                      // STRAIGHT U WITH STROKE
    {0x04AE, "0,6 2,3 4,6; 2,3 2,0"},                                       // STRAIGHT U
    {0x04BA, "0,0 0,6; 0,3.5 3,3.5 4,2.5 4,0"},                             // SHHA
};

// Lowercase -> capital for the letters drawn as small capitals.
char32_t capitalOf(char32_t c) {
    if (c >= U'a' && c <= U'z') return c - 0x20;
    if (c >= 0x0430 && c <= 0x044F) return c - 0x20;  // Cyrillic a..ya
    if (c >= 0x0450 && c <= 0x045F) return c - 0x50;  // Cyrillic io, yi, ...
    static const std::pair<char32_t, char32_t> pairs[] = {{0x0491, 0x0490}, {0x04D9, 0x04D8}, {0x0493, 0x0492},
                                                          {0x049B, 0x049A}, {0x04A3, 0x04A2}, {0x04E9, 0x04E8},
                                                          {0x04B1, 0x04B0}, {0x04AF, 0x04AE}, {0x04BB, 0x04BA}};
    for (const auto& [lower, upper] : pairs)
        if (c == lower) return upper;
    return 0;
}

Glyph parse(const char* text) {
    Glyph g;
    std::string all(text);
    std::size_t start = 0;
    bool first = true;
    while (start <= all.size()) {
        const std::size_t semi = all.find(';', start);
        const std::string stroke = all.substr(start, semi == std::string::npos ? std::string::npos : semi - start);
        std::istringstream in(stroke);
        std::string pt;
        std::vector<gp_Pnt2d> pts;
        while (in >> pt) {
            const auto comma = pt.find(',');
            const double x = std::strtod(pt.substr(0, comma).c_str(), nullptr);
            const double y = std::strtod(pt.substr(comma + 1).c_str(), nullptr);
            pts.emplace_back(x, y);
            g.minX = first ? x : std::min(g.minX, x);
            g.maxX = first ? x : std::max(g.maxX, x);
            first = false;
        }
        if (!pts.empty()) g.strokes.push_back(std::move(pts));
        if (semi == std::string::npos) break;
        start = semi + 1;
    }
    return g;
}

const std::map<char32_t, Glyph>& table() {
    static const std::map<char32_t, Glyph> glyphs = [] {
        std::map<char32_t, Glyph> m;
        for (const auto& e : kGlyphs) m[e.code] = parse(e.strokes);
        return m;
    }();
    return glyphs;
}

}  // namespace

const Glyph* glyph(char32_t codePoint, bool& smallCap) {
    const auto& t = table();
    smallCap = false;
    if (auto it = t.find(codePoint); it != t.end()) return &it->second;
    if (const char32_t cap = capitalOf(codePoint)) {
        if (auto it = t.find(cap); it != t.end()) {
            smallCap = true;
            return &it->second;
        }
    }
    return nullptr;
}

}  // namespace modeler::generators::font
