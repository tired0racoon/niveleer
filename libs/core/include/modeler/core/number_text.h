// Locale-independent conversion between doubles and text ('.' is always the
// decimal separator, whatever locale a GUI toolkit has set).
// SPDX-License-Identifier: MIT
#pragma once

#include <string>

namespace modeler::core {

// Parses a number at the start of [begin, end). Returns the end of the number,
// or nullptr when there is none. No leading spaces are skipped.
const char* parseDouble(const char* begin, const char* end, double& value);

// The shortest text with at most `precision` significant digits (printf %g style).
std::string formatDouble(double value, int precision);

}  // namespace modeler::core
