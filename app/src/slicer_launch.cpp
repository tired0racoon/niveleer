// SPDX-License-Identifier: MIT
#include "slicer_launch.h"

#include "print_text.h"

#include <QFileInfo>
#include <QProcess>
#include <QSettings>

namespace modeler::app::slicers {

namespace {

std::optional<std::vector<print::SlicerInfo>> g_detected;
std::optional<std::vector<print::SlicerInfo>> g_testList;
std::function<bool(const QString&, const QStringList&)> g_launcher;

print::SlicerPlatform currentPlatform() {
#if defined(_WIN32)
    return print::SlicerPlatform::Windows;
#elif defined(__APPLE__)
    return print::SlicerPlatform::MacOS;
#else
    return print::SlicerPlatform::Linux;
#endif
}

}  // namespace

std::optional<print::SlicerInfo> custom() {
    const QString program = QSettings().value("print/customSlicer").toString();
    if (program.isEmpty() || !QFileInfo::exists(program)) return std::nullopt;
    print::SlicerInfo s;
    s.id = kCustomId;
    s.name = QFileInfo(program).completeBaseName().toStdString();
    s.executable = std::filesystem::path(program.toStdWString());
    s.platform = currentPlatform();
    s.kind = program.endsWith(".app", Qt::CaseInsensitive)        ? print::SlicerInstallKind::MacBundle
             : program.endsWith(".AppImage", Qt::CaseInsensitive) ? print::SlicerInstallKind::AppImage
                                                                  : print::SlicerInstallKind::Executable;
    return s;
}

void setCustom(const QString& program) {
    QSettings().setValue("print/customSlicer", program);
    if (!program.isEmpty()) setLastUsed(kCustomId, QFileInfo(program).completeBaseName());
}

std::vector<print::SlicerInfo> available(bool rescan) {
    std::vector<print::SlicerInfo> list;
    if (g_testList) {
        list = *g_testList;
    } else {
        if (!g_detected || rescan) {
            try {
                g_detected = print::detectSlicers(print::SlicerSearchRoots::system());
            } catch (const std::exception&) {
                g_detected = std::vector<print::SlicerInfo>{};
            }
        }
        list = *g_detected;
    }
    if (auto c = custom()) list.push_back(*c);
    return list;
}

std::optional<print::SlicerInfo> find(const QString& id) {
    for (const auto& s : available())
        if (QString::fromStdString(s.id) == id) return s;
    return std::nullopt;
}

std::optional<print::SlicerInfo> preferred() {
    const QString last = QSettings().value("print/lastSlicer").toString();
    if (!last.isEmpty())
        if (auto s = find(last)) return s;
    const auto list = available();
    if (list.empty()) return std::nullopt;
    return list.front();
}

void setLastUsed(const QString& id, const QString& name) {
    QSettings().setValue("print/lastSlicer", id);
    if (!name.isEmpty()) QSettings().setValue("print/lastSlicerName", name);
}

QString lastUsedName() { return QSettings().value("print/lastSlicerName").toString(); }

bool open(const print::SlicerInfo& slicer, const QString& file, QString* error) {
    const auto cmd = slicer.openCommand(std::filesystem::path(file.toStdWString()));
    if (cmd.empty()) {
        if (error) *error = pt("The slicer has no program to start.");
        return false;
    }
    const QString program = QString::fromStdString(cmd.front());
    QStringList args;
    for (std::size_t i = 1; i < cmd.size(); ++i) args << QString::fromStdString(cmd[i]);
    bool ok = false;
    if (g_launcher) {
        ok = g_launcher(program, args);
    } else {
        ok = QProcess::startDetached(program, args, QFileInfo(program).absolutePath());
    }
    if (!ok && error) *error = pt("%1 could not be started (%2).").arg(QString::fromStdString(slicer.name), program);
    if (ok) setLastUsed(QString::fromStdString(slicer.id), QString::fromStdString(slicer.name));
    return ok;
}

void setDetectionForTests(std::optional<std::vector<print::SlicerInfo>> list) { g_testList = std::move(list); }

void setLauncherForTests(std::function<bool(const QString&, const QStringList&)> launcher) {
    g_launcher = std::move(launcher);
}

}  // namespace modeler::app::slicers
