// Process-wide record of exceptions caught by the event loop guard (main.cpp).
// SPDX-License-Identifier: MIT
#pragma once

#include <QString>

namespace modeler::app {

int unhandledErrorCount();
// When quiet, caught exceptions are only logged (no message box) — used by tests.
void setQuietErrors(bool quiet);
void logError(const QString& text);

}  // namespace modeler::app
