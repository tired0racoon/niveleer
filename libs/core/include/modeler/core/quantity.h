// Dimensioned scalar values and units.
// Internal units: millimetre for length, radian for angle.
// SPDX-License-Identifier: MIT
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace modeler::core {

// Physical dimension as exponents of length and angle (mm^L * rad^A).
struct Dimension {
    int length = 0;
    int angle = 0;

    friend bool operator==(const Dimension&, const Dimension&) = default;
    Dimension operator+(const Dimension& o) const { return {length + o.length, angle + o.angle}; }
    Dimension operator-(const Dimension& o) const { return {length - o.length, angle - o.angle}; }
    Dimension operator*(int k) const { return {length * k, angle * k}; }
    bool isUnitless() const { return length == 0 && angle == 0; }

    static Dimension unitless() { return {0, 0}; }
    static Dimension len() { return {1, 0}; }
    static Dimension ang() { return {0, 1}; }
};

std::string toString(const Dimension& d);

struct Quantity {
    double value = 0.0;  // in internal units
    Dimension dim;
};

// What a parameter or feature input expects. Unitless numbers given for a
// Length/Angle input are interpreted in the document's default unit (mm / deg).
enum class ValueKind { Unitless, Length, Angle };

Dimension dimensionOf(ValueKind kind);

struct UnitInfo {
    double factor;  // multiply by this to get internal units
    Dimension dim;
};

// Known unit names: mm, cm, m, in, ft, deg, rad.
std::optional<UnitInfo> findUnit(std::string_view name);

}  // namespace modeler::core
