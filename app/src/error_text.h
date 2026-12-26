// Messages of the geometry kernel and the features, in the interface language.
// SPDX-License-Identifier: MIT
#pragma once

#include <QString>

#include <string>

namespace modeler::app {

// The translation of a known message; other messages (with names or numbers
// in them) are shown as they are.
QString errorText(const std::string& message);

}  // namespace modeler::app
