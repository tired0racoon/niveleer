// Translation helper of publishing: every string of the publication panel,
// the upload helper and the "where is this part from?" dialog is in the
// context "Publish" (app/i18n/publish_ru.ts).
// SPDX-License-Identifier: MIT
#pragma once

#include <QCoreApplication>
#include <QString>

namespace modeler::app {

inline QString pub(const char* text) { return QCoreApplication::translate("Publish", text); }
inline QString pub(const char* text, const char* disambiguation, int n) {
    return QCoreApplication::translate("Publish", text, disambiguation, n);
}

}  // namespace modeler::app
