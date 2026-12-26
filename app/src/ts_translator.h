// Loads Qt Linguist .ts files directly (no lrelease step), so building the app
// does not require qttools. Translations are embedded as resources.
// SPDX-License-Identifier: MIT
#pragma once

#include <QHash>
#include <QTranslator>

namespace modeler::app {

class TsTranslator : public QTranslator {
public:
    using QTranslator::QTranslator;

    // Reads a .ts file (also from ":/..." resources). Returns false if it cannot
    // be read or contains no finished translations.
    bool loadTs(const QString& path);

    QString translate(const char* context, const char* sourceText, const char* disambiguation = nullptr,
                      int n = -1) const override;
    bool isEmpty() const override { return messages_.isEmpty(); }

private:
    QHash<QString, QString> messages_;  // key: context + '\x1f' + source
};

}  // namespace modeler::app
