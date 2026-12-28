// SPDX-License-Identifier: MIT
#include "app_errors.h"
#include "brand.h"
#include "main_window.h"
#include "theme.h"
#include "ts_translator.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QLibraryInfo>
#include <QLocale>
#include <QMessageBox>
#include <QSettings>
#include <QSplashScreen>
#include <QStandardPaths>
#include <QTextStream>
#include <QTranslator>

#include <clocale>
#include <cstdio>
#include <exception>
#include <memory>
#include <string>

#if defined(_WIN32)
#  include <windows.h>
#  include <dbghelp.h>
#  include <cstdio>
#endif

namespace {
int g_errorCount = 0;
bool g_quiet = false;

QString logPath() {
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QDir().mkpath(dir);
    return dir + "/niveleer.log";
}

// The app was called "Modeler" before it became Niveleer: carry the settings
// (language, disabled plugins, ...) and user-installed plugins over once.
void migrateOldSettings() {
    QSettings now;
    if (now.value("migratedFromModeler").toBool()) return;
    QSettings old("Modeler", "Modeler");
    for (const QString& key : old.allKeys())
        if (!now.contains(key)) now.setValue(key, old.value(key));
    const QString newData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QString oldData = newData;
    oldData.replace("/Niveleer/Niveleer", "/Modeler/Modeler");
    if (oldData != newData && QDir(oldData + "/plugins").exists() && !QDir(newData + "/plugins").exists()) {
        QDir().mkpath(newData);
        QDir().rename(oldData + "/plugins", newData + "/plugins");
    }
    now.setValue("migratedFromModeler", true);
}

void appendLog(const QString& text) {
    QFile f(logPath());
    if (f.open(QIODevice::Append | QIODevice::Text)) {
        QTextStream(&f) << QDateTime::currentDateTime().toString(Qt::ISODate) << "  " << text << "\n";
    }
}

#if defined(_WIN32)
// Prints the call stack of a crash (symbols from the .pdb next to the exe) to
// stderr and the log, so crashes in the field come with a usable report.
LONG WINAPI crashHandler(EXCEPTION_POINTERS* info) {
    HANDLE process = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(process, nullptr, TRUE);
    CONTEXT ctx = *info->ContextRecord;
    STACKFRAME64 frame{};
    frame.AddrPC.Offset = ctx.Rip;
    frame.AddrFrame.Offset = ctx.Rbp;
    frame.AddrStack.Offset = ctx.Rsp;
    frame.AddrPC.Mode = frame.AddrFrame.Mode = frame.AddrStack.Mode = AddrModeFlat;
    QString text = QString("CRASH: exception 0x%1 at 0x%2\n")
                       .arg(info->ExceptionRecord->ExceptionCode, 8, 16, QChar('0'))
                       .arg(reinterpret_cast<quintptr>(info->ExceptionRecord->ExceptionAddress), 0, 16);
    for (int i = 0; i < 40; ++i) {
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &ctx, nullptr,
                         SymFunctionTableAccess64, SymGetModuleBase64, nullptr) || frame.AddrPC.Offset == 0)
            break;
        char buffer[sizeof(SYMBOL_INFO) + 512] = {};
        auto* sym = reinterpret_cast<SYMBOL_INFO*>(buffer);
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 511;
        DWORD64 disp = 0;
        QString line = QString("  #%1 ").arg(i);
        if (SymFromAddr(process, frame.AddrPC.Offset, &disp, sym)) line += QString::fromLocal8Bit(sym->Name);
        else line += QString("0x%1").arg(frame.AddrPC.Offset, 0, 16);
        IMAGEHLP_LINE64 src{};
        src.SizeOfStruct = sizeof(src);
        DWORD lineDisp = 0;
        if (SymGetLineFromAddr64(process, frame.AddrPC.Offset, &lineDisp, &src))
            line += QString("  %1:%2").arg(QString::fromLocal8Bit(src.FileName)).arg(src.LineNumber);
        text += line + "\n";
    }
    fprintf(stderr, "%s", text.toLocal8Bit().constData());
    fflush(stderr);
    appendLog(text);
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

// Qt cannot propagate exceptions out of event handlers; without this an
// unexpected exception in any slot terminates the application.
class Application final : public QApplication {
public:
    using QApplication::QApplication;

    bool notify(QObject* receiver, QEvent* event) override {
        try {
            return QApplication::notify(receiver, event);
        } catch (const std::exception& e) {
            report(QString::fromUtf8(e.what()));
        } catch (...) {
            report(QStringLiteral("unknown exception"));
        }
        return false;
    }

private:
    void report(const QString& what) {
        ++g_errorCount;
        appendLog("Unhandled exception: " + what);
        if (g_quiet) {
            QTextStream(stderr) << "Unhandled exception: " << what << "\n";
            return;
        }
        if (reporting_) return;  // avoid nested dialogs
        reporting_ = true;
        QMessageBox::critical(activeWindow(), QStringLiteral("Niveleer"),
                              QCoreApplication::translate("Application", "An internal error occurred:\n%1\n\n"
                                                                         "The action was cancelled. Details: %2")
                                  .arg(what, QDir::toNativeSeparators(logPath())));
        reporting_ = false;
    }
    bool reporting_ = false;
};

}  // namespace

namespace modeler::app {
int unhandledErrorCount() { return g_errorCount; }
void setQuietErrors(bool quiet) { g_quiet = quiet; }
void logError(const QString& text) {
    ++g_errorCount;
    appendLog(text);
}
}  // namespace modeler::app

int main(int argc, char** argv) {
#if defined(_WIN32)
    SetUnhandledExceptionFilter(crashHandler);
#endif
#if defined(__linux__)
    // The 3D view draws through Open CASCADE on X11; under Wayland Qt runs on XWayland.
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "xcb");
    // The bundled fontconfig reads the system's font configuration.
    if (!qEnvironmentVariableIsSet("FONTCONFIG_FILE") && QFile::exists("/etc/fonts/fonts.conf"))
        qputenv("FONTCONFIG_FILE", "/etc/fonts/fonts.conf");
#endif
    Application app(argc, argv);
    // On Unix Qt sets the C locale from the system: with ru_RU, printf/strtod
    // would write and read "0,25", breaking expressions and text file formats.
    // The interface formats numbers through QLocale, which this does not touch.
    std::setlocale(LC_NUMERIC, "C");
    // NIVELEER_* variables; the older MODELER_* names keep working.
    for (const char* name : {"SMOKE_SHOTS", "TRACE_INPUT", "DEBUG_SHELL"}) {
        const QByteArray now = QByteArray("NIVELEER_") + name, old = QByteArray("MODELER_") + name;
        if (qEnvironmentVariableIsSet(now.constData())) qputenv(old.constData(), qgetenv(now.constData()));
    }
    QCoreApplication::setOrganizationName("Niveleer");
    QCoreApplication::setApplicationName("Niveleer");
    QCoreApplication::setApplicationVersion(MODELER_VERSION);
    QApplication::setWindowIcon(modeler::app::brand::appIcon());
    {
        // Self-tests and demos run with their own, fresh settings: they never
        // change the user's preferences, plugins or recent projects, and their
        // screenshots do not show them.
        const QStringList a = QCoreApplication::arguments();
        if (a.contains("--smoke-test") || !a.filter(QStringLiteral("--demo-")).isEmpty()) {
            // Copies running side by side keep apart: NIVELEER_SCRIPTED_ID=a, b...
            const QString id = qEnvironmentVariable("NIVELEER_SCRIPTED_ID");
            QCoreApplication::setApplicationName("Niveleer-scripted" + (id.isEmpty() ? QString() : "-" + id));
            QSettings().clear();
        } else {
            migrateOldSettings();
        }
    }

    std::set_terminate([] {
        // Say what escaped: the message is all a report from the field may carry.
        std::string what = "std::terminate called";
        if (const std::exception_ptr e = std::current_exception()) {
            try {
                std::rethrow_exception(e);
            } catch (const std::exception& x) {
                what += std::string(": ") + x.what();
            } catch (...) {
                what += ": unknown exception";
            }
        }
        std::fprintf(stderr, "%s\n", what.c_str());
        std::fflush(stderr);
        appendLog(QString::fromStdString(what));
        std::abort();
    });

    QString lang = QSettings().value("language", "auto").toString();
    if (const QString forced = qEnvironmentVariable("NIVELEER_LANG"); !forced.isEmpty()) lang = forced;  // screenshots, tests
    if (lang == "auto") lang = QLocale::system().name().section('_', 0, 0);
    app.setProperty("niveleerLanguage", lang);

    QTranslator qtTr;
    modeler::app::TsTranslator appTr;
    if (lang != "en") {
        if (qtTr.load("qtbase_" + lang, QLibraryInfo::path(QLibraryInfo::TranslationsPath))) app.installTranslator(&qtTr);
        // Every package keeps its strings in its own file: i18n/<name>_<lang>.ts.
        bool any = false;
        for (const QString& f : QDir(":/i18n").entryList({"*_" + lang + ".ts"}, QDir::Files))
            any = appTr.loadTs(":/i18n/" + f) || any;
        if (any) app.installTranslator(&appTr);
    }

    const QStringList args = QCoreApplication::arguments();
    if (const int i = args.indexOf("--write-brand"); i >= 0 && i + 1 < args.size()) {
        QString err;
        const bool ok = modeler::app::brand::writeAssets(args[i + 1], &err);
        if (!ok) QTextStream(stderr) << err << "\n";
        return ok ? 0 : 1;
    }
    const bool scripted = args.contains("--smoke-test") || args.contains("--render") || args.contains("--render-set") ||
                          args.filter(QStringLiteral("--demo-")).size() > 0;
    // Self-tests and demos draw in the light theme unless NIVELEER_THEME says otherwise,
    // so their pictures do not depend on the desktop.
    if (scripted)
        QSettings().setValue("ui/theme", qEnvironmentVariableIsSet("NIVELEER_THEME")
                                             ? qEnvironmentVariable("NIVELEER_THEME")
                                             : QStringLiteral("light"));
    modeler::app::theme::apply();
    std::unique_ptr<QSplashScreen> splash;
    if (!scripted && QSettings().value("ui/splash", true).toBool()) {
        splash = std::make_unique<QSplashScreen>(modeler::app::brand::splash(
            QCoreApplication::applicationVersion(), QCoreApplication::translate("Application", "Parametric 3D CAD")));
        splash->show();
        splash->showMessage(QCoreApplication::translate("Application", "Loading plugins…"),
                            Qt::AlignRight | Qt::AlignBottom, QColor(255, 255, 255, 150));
        app.processEvents();
    }
    std::unique_ptr<modeler::app::MainWindow> window;
    try {
        window = std::make_unique<modeler::app::MainWindow>();
    } catch (const std::exception& e) {
        // Most often the 3D view: no OpenGL on this computer or in this session.
        const QString what = QString::fromUtf8(e.what());
        appendLog("Start-up failed: " + what);
        std::fprintf(stderr, "Start-up failed: %s\n", e.what());
        if (splash) splash->close();
        if (!scripted)
            QMessageBox::critical(nullptr, QStringLiteral("Niveleer"),
                                  QCoreApplication::translate("Application", "Niveleer could not start:\n%1\n\nDetails: %2")
                                      .arg(what, QDir::toNativeSeparators(logPath())));
        return 1;
    }
    modeler::app::MainWindow& w = *window;
    // `--customize design.mdl`: only the Customize window (U3b).
    if (const int i = args.indexOf("--customize"); i >= 0 && i + 1 < args.size()) {
        if (splash) splash->close();
        return w.runCustomizer(args[i + 1]) ? app.exec() : 1;
    }
    w.show();
    if (splash) splash->finish(&w);
    if (args.contains("--smoke-test")) {
        modeler::app::setQuietErrors(true);
        return w.runSmokeTest();
    }
    if (const int i = args.indexOf("--demo-teapot3"); i >= 0) {
        modeler::app::setQuietErrors(true);
        return w.runTeapot3Demo(i + 1 < args.size() ? args[i + 1] : QStringLiteral("teapot3-demo"));
    }
    if (const int i = args.indexOf("--demo-print"); i >= 0) {
        modeler::app::setQuietErrors(true);
        const QString dir = i + 1 < args.size() ? args[i + 1] : QStringLiteral("print-demo");
        return w.runPrintDemo(dir, i + 2 < args.size() ? args[i + 2] : QString());
    }
    if (const int i = args.indexOf("--demo-teapot2"); i >= 0) {
        modeler::app::setQuietErrors(true);
        return w.runTeapot2Demo(i + 1 < args.size() ? args[i + 1] : QStringLiteral("teapot2-demo"));
    }
    if (const int i = args.indexOf("--demo-teapot"); i >= 0) {
        modeler::app::setQuietErrors(true);
        return w.runTeapotDemo(i + 1 < args.size() ? args[i + 1] : QStringLiteral("teapot-demo"));
    }
    if (const int i = args.indexOf("--render-set"); i >= 0 && i + 2 < args.size()) {
        modeler::app::setQuietErrors(true);
        // --edge-lines anywhere: thin dark outlines on the studio views.
        QStringList a = args;
        const bool edges = a.removeAll("--edge-lines") > 0;
        const int j = a.indexOf("--render-set");
        return w.renderSetToFiles(a[j + 1], a[j + 2], j + 3 < a.size() ? a[j + 3] : QString(),
                                  j + 4 < a.size() ? a[j + 4].toInt() : 0, j + 5 < a.size() ? a[j + 5] : QString(), edges);
    }
    if (const int i = args.indexOf("--render"); i >= 0 && i + 2 < args.size()) {
        modeler::app::setQuietErrors(true);
        return w.renderToFile(args[i + 1], args[i + 2], i + 3 < args.size() ? args[i + 3].toInt() : 96,
                              i + 4 < args.size() ? args[i + 4] : QString());
    }
    if (args.size() > 1) w.openFile(args.last());
    return app.exec();
}
