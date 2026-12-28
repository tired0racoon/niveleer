// Size tables of the purchased parts. Screw, nut and washer values are the
// nominal (or maximum) sizes of the published ISO standards; the other parts
// use the nominal public sizes of generic components (see docs/parts.md).
// SPDX-License-Identifier: MIT
#include "modeler/generators/parts.h"

#include "modeler/generators/fasteners.h"
#include "modeler/generators/shapes.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace modeler::generators::parts {

namespace {

std::string upper(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

const std::vector<ScrewSize>& screwTable() {
    // name, d, P,
    // ISO 4762 dk, k, s, socket depth t;   ISO 7380 dk, k, s;   ISO 10642 dk, s;
    // ISO 4017 s, k;   ISO 4032 m, ISO 4035 m, ISO 10511 h;   ISO 7089 d1, d2, h
    static const std::vector<ScrewSize> t = {
        {"M2", 2, 0.40, 3.8, 2, 1.5, 1.0, 0, 0, 0, 0, 0, 4, 1.4, 1.6, 1.2, 0, 2.2, 5, 0.3},
        {"M2.5", 2.5, 0.45, 4.5, 2.5, 2, 1.1, 0, 0, 0, 0, 0, 5, 1.7, 2, 1.6, 0, 2.7, 6, 0.5},
        {"M3", 3, 0.50, 5.5, 3, 2.5, 1.3, 5.7, 1.65, 2, 6.72, 2, 5.5, 2, 2.4, 1.8, 4, 3.2, 7, 0.5},
        {"M4", 4, 0.70, 7, 4, 3, 2, 7.6, 2.2, 2.5, 8.96, 2.5, 7, 2.8, 3.2, 2.2, 5, 4.3, 9, 0.8},
        {"M5", 5, 0.80, 8.5, 5, 4, 2.5, 9.5, 2.75, 3, 11.2, 3, 8, 3.5, 4.7, 2.7, 5, 5.3, 10, 1},
        {"M6", 6, 1.00, 10, 6, 5, 3, 10.5, 3.3, 4, 13.44, 4, 10, 4, 5.2, 3.2, 6, 6.4, 12, 1.6},
        {"M8", 8, 1.25, 13, 8, 6, 4, 14, 4.4, 5, 17.92, 5, 13, 5.3, 6.8, 4, 8, 8.4, 16, 1.6},
        {"M10", 10, 1.50, 16, 10, 8, 5, 17.5, 5.5, 6, 22.4, 6, 16, 6.4, 8.4, 5, 10, 10.5, 20, 2},
        {"M12", 12, 1.75, 18, 12, 10, 6, 21, 6.6, 8, 26.88, 8, 18, 7.5, 10.8, 6, 12, 13, 24, 2.5},
    };
    return t;
}

const ScrewSize* findScrew(const std::string& name) {
    const std::string key = upper(name);
    for (const auto& s : screwTable())
        if (upper(s.name) == key) return &s;
    return nullptr;
}

std::vector<double> screwLengths(const std::string& size, const std::string& head) {
    // The preferred length series of the screw standards.
    static const double series[] = {3, 4, 5, 6, 8, 10, 12, 14, 16, 20, 25, 30, 35, 40, 45, 50,
                                    55, 60, 65, 70, 80, 90, 100, 110, 120};
    const ScrewSize* s = findScrew(size);
    if (!s) return {};
    // Commercial ranges per head, as multiples of d (clamped to the series).
    double lo = 1.5 * s->d, hi = 10 * s->d;
    if (head == "button") lo = 2 * s->d, hi = std::min(5 * s->d, 40.0);
    else if (head == "countersunk") lo = 2 * s->d, hi = 8 * s->d;
    else if (head == "hex") lo = 2 * s->d, hi = 10 * s->d;
    std::vector<double> out;
    for (double l : series)
        if (l >= lo - 1e-9 && l <= hi + 1e-9) out.push_back(l);
    return out;
}

const std::vector<InsertSize>& insertTable() {
    // Lengths follow the insert holes of the fasteners package (insert_hole),
    // so a purchased insert drops into the hole made for it. Knurl diameters
    // are typical for brass heat-set inserts.
    static const std::vector<InsertSize> t = [] {
        const struct { const char* name; double outer, bore; } extra[] = {
            {"M2", 3.6, 1.6}, {"M2.5", 4.1, 2.05}, {"M3", 4.6, 2.5}, {"M4", 6.3, 3.3}, {"M5", 7.1, 4.2}};
        std::vector<InsertSize> v;
        for (const auto& e : extra) {
            const auto hole = findInsertSize(e.name);
            v.push_back({e.name, e.outer, hole ? hole->insertLength : 5.0, e.bore});
        }
        return v;
    }();
    return t;
}

const std::vector<ProfileSize>& profileTable() {
    // name, width, height, slot opening, centre bore
    static const std::vector<ProfileSize> t = {
        {"20x20", 20, 20, 6.2, 4.2},
        {"20x40", 20, 40, 6.2, 4.2},
        {"30x30", 30, 30, 8.2, 6.8},
        {"40x40", 40, 40, 8.2, 6.8},
    };
    return t;
}

const std::vector<StepperSize>& stepperTable() {
    // frame, hole square, hole diameter, pilot diameter and height, shaft, shaft length, body length
    static const std::vector<StepperSize> t = {
        {"42", 42.3, 31, 3, 22, 2, 5, 24, 40},
        {"56", 56.4, 47.14, 5, 38.1, 1.6, 6.35, 21, 56},
    };
    return t;
}

const std::vector<RailSize>& railTable() {
    // rail width, height, hole pitch, hole; counterbore diameter, depth;
    // carriage width, length, total height; carriage holes across, along, diameter
    static const std::vector<RailSize> t = {
        {"9", 9, 6.5, 20, 3.5, 6, 3.5, 20, 28.9, 10, 15, 10, 2},
        {"12", 12, 8, 25, 3.5, 6, 4.5, 27, 34.7, 13, 20, 15, 2.5},
        {"15", 15, 10, 40, 3.5, 6, 5.3, 32, 42.1, 16, 25, 20, 2.5},
    };
    return t;
}

const std::vector<LinearBearingSize>& linearBearingTable() {
    // The linear bearings of the shared bearing table (bearing_pocket), named
    // by their shaft diameter.
    static const std::vector<LinearBearingSize> t = [] {
        std::vector<LinearBearingSize> v;
        for (const auto& b : bearingTable()) {
            if (b.name.rfind("LM", 0) != 0) continue;
            char name[16];
            std::snprintf(name, sizeof name, "%g", b.bore);
            v.push_back({name, b.bore, b.outer, b.width});
        }
        return v;
    }();
    return t;
}

}  // namespace modeler::generators::parts
