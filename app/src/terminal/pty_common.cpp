// SPDX-License-Identifier: MIT
// Program lookup shared by both pseudo terminal back ends.
#include "terminal/pty.h"

#include <QDir>
#include <QFileInfo>

namespace modeler::app::terminal {

namespace {

bool usable(const QString& path) {
    const QFileInfo fi(path);
#ifdef Q_OS_WIN
    return fi.isFile();
#else
    return fi.isFile() && fi.isExecutable();
#endif
}

QString found(const QString& path) {
    return QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
}

}  // namespace

QString Pty::findProgram(const QString& name, const QProcessEnvironment& env) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) return {};
#ifdef Q_OS_WIN
    QStringList exts;
    for (const QString& e : env.value(QStringLiteral("PATHEXT"), QStringLiteral(".COM;.EXE;.BAT;.CMD"))
                                .split(QLatin1Char(';'), Qt::SkipEmptyParts))
        exts << e.trimmed();
    const QString suffix = QFileInfo(trimmed).suffix();
    bool hasKnownExt = false;
    for (const QString& e : exts) hasKnownExt |= !suffix.isEmpty() && e.compare(QLatin1Char('.') + suffix, Qt::CaseInsensitive) == 0;
    // Names with a known extension are taken as they are; other names get each PATHEXT
    // extension first and are tried bare last (like "script.py" with an association).
    QStringList candidates;
    if (hasKnownExt) {
        candidates << trimmed;
    } else {
        for (const QString& e : exts) candidates << trimmed + e.toLower();
        if (!suffix.isEmpty()) candidates << trimmed;
    }
    const QChar listSep = QLatin1Char(';');
    const bool hasDir = trimmed.contains(QLatin1Char('/')) || trimmed.contains(QLatin1Char('\\')) ||
                        QDir::isAbsolutePath(trimmed);
#else
    const QStringList candidates{trimmed};
    const QChar listSep = QLatin1Char(':');
    const bool hasDir = trimmed.contains(QLatin1Char('/'));
#endif
    if (hasDir) {
        for (const QString& c : candidates)
            if (usable(c)) return found(c);
        return {};
    }
    const QStringList dirs = env.value(QStringLiteral("PATH")).split(listSep, Qt::KeepEmptyParts);
    for (QString dir : dirs) {
        dir = dir.trimmed();
        if (dir.startsWith(QLatin1Char('"')) && dir.endsWith(QLatin1Char('"')) && dir.size() >= 2)
            dir = dir.mid(1, dir.size() - 2);
        if (dir.isEmpty()) {
#ifdef Q_OS_WIN
            continue;  // an empty entry is not the current directory on Windows
#else
            dir = QStringLiteral(".");  // POSIX: an empty entry is the current directory
#endif
        }
        for (const QString& c : candidates) {
            const QString path = QDir(dir).filePath(c);
            if (usable(path)) return found(path);
        }
    }
    return {};
}

}  // namespace modeler::app::terminal
