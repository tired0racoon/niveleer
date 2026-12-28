// SPDX-License-Identifier: MIT
// The terminal tests need an application object: the pseudo terminal delivers its
// output through the event loop, and one test shows the widget.
#include <catch2/catch_session.hpp>

#include <QApplication>

int main(int argc, char** argv) {
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
    if (qEnvironmentVariableIsEmpty("DISPLAY") && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    QApplication app(argc, argv);
    return Catch::Session().run(argc, argv);
}
