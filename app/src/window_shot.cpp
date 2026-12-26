// SPDX-License-Identifier: MIT
// Kept apart from OpenCascade headers, which include a trimmed <windows.h>.
#include "window_shot.h"

#include <QImage>
#include <QWidget>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace modeler::app {

bool saveWindowShot(QWidget* w, const QString& path) {
#ifdef _WIN32
    HWND h = reinterpret_cast<HWND>(w->winId());
    RECT r;
    if (!GetWindowRect(h, &r)) return false;
    const int width = r.right - r.left, height = r.bottom - r.top;
    HDC screen = GetDC(h);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, width, height);
    HGDIOBJ old = SelectObject(mem, bmp);
    PrintWindow(h, mem, 2 /* PW_RENDERFULLCONTENT: includes OpenGL content */);
    SelectObject(mem, old);
    const bool ok = QImage::fromHBITMAP(bmp).save(path);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(h, screen);
    return ok;
#else
    (void)w;
    (void)path;
    return false;
#endif
}


QImage grabWindowImage(QWidget* w) {
#ifdef _WIN32
    HWND h = reinterpret_cast<HWND>(w->winId());
    RECT r;
    if (!GetWindowRect(h, &r)) return {};
    const int width = r.right - r.left, height = r.bottom - r.top;
    HDC screen = GetDC(h);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, width, height);
    HGDIOBJ old = SelectObject(mem, bmp);
    PrintWindow(h, mem, 2 /* PW_RENDERFULLCONTENT */);
    SelectObject(mem, old);
    QImage img = QImage::fromHBITMAP(bmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(h, screen);
    return img;
#else
    return w->grab().toImage();
#endif
}
}  // namespace modeler::app
