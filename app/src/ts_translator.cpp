// SPDX-License-Identifier: MIT
#include "ts_translator.h"

#include <QFile>
#include <QXmlStreamReader>

namespace modeler::app {

namespace {
QString key(const QString& context, const QString& source) { return context + QChar(0x1f) + source; }
}  // namespace

bool TsTranslator::loadTs(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    QXmlStreamReader xml(&f);
    QString context, source, translation;
    bool unfinished = false;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            const auto name = xml.name();
            if (name == QLatin1String("name")) {
                context = xml.readElementText();
            } else if (name == QLatin1String("message")) {
                source.clear();
                translation.clear();
                unfinished = false;
            } else if (name == QLatin1String("source")) {
                source = xml.readElementText();
            } else if (name == QLatin1String("translation")) {
                const auto type = xml.attributes().value(QLatin1String("type"));
                unfinished = type == QLatin1String("unfinished") || type == QLatin1String("obsolete") ||
                             type == QLatin1String("vanished");
                translation = xml.readElementText();
            }
        } else if (xml.isEndElement() && xml.name() == QLatin1String("message")) {
            if (!unfinished && !translation.isEmpty()) messages_.insert(key(context, source), translation);
        }
    }
    return !xml.hasError() && !messages_.isEmpty();
}

QString TsTranslator::translate(const char* context, const char* sourceText, const char*, int) const {
    if (!context || !sourceText) return {};
    return messages_.value(key(QString::fromUtf8(context), QString::fromUtf8(sourceText)));
}

}  // namespace modeler::app
