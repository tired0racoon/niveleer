// SPDX-License-Identifier: MIT
#include "modeler/core/quantity.h"

#include <cmath>
#include <numbers>

namespace modeler::core {

std::string toString(const Dimension& d) {
    if (d.isUnitless()) return "unitless";
    std::string s;
    auto part = [&s](const char* unit, int exp) {
        if (exp == 0) return;
        if (!s.empty()) s += "*";
        s += unit;
        if (exp != 1) s += "^" + std::to_string(exp);
    };
    part("mm", d.length);
    part("rad", d.angle);
    return s;
}

Dimension dimensionOf(ValueKind kind) {
    switch (kind) {
        case ValueKind::Length: return Dimension::len();
        case ValueKind::Angle: return Dimension::ang();
        case ValueKind::Unitless: break;
    }
    return Dimension::unitless();
}

std::optional<UnitInfo> findUnit(std::string_view name) {
    constexpr double deg = std::numbers::pi / 180.0;
    if (name == "mm") return UnitInfo{1.0, Dimension::len()};
    if (name == "cm") return UnitInfo{10.0, Dimension::len()};
    if (name == "m") return UnitInfo{1000.0, Dimension::len()};
    if (name == "in") return UnitInfo{25.4, Dimension::len()};
    if (name == "ft") return UnitInfo{304.8, Dimension::len()};
    if (name == "deg") return UnitInfo{deg, Dimension::ang()};
    if (name == "rad") return UnitInfo{1.0, Dimension::ang()};
    return std::nullopt;
}

}  // namespace modeler::core
