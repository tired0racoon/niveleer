// Translation helper of the print workspace: every string of the Print tab,
// view, panel and dialogs is in the context "Print" (app/i18n/print_ru.ts).
// SPDX-License-Identifier: MIT
#pragma once

#include <QCoreApplication>
#include <QString>

namespace modeler::app {

inline QString pt(const char* text) { return QCoreApplication::translate("Print", text); }
inline QString pt(const char* text, int n) { return QCoreApplication::translate("Print", text, nullptr, n); }

}  // namespace modeler::app
