// SPDX-License-Identifier: MIT
#include "theme.h"

#include <QApplication>
#include <QPalette>
#include <QSettings>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleHints>
#include <QWidget>

namespace modeler::app::theme {

namespace {

constexpr const char* kSheetProperty = "niveleerThemeSheet";

bool g_dark = false;

struct Colours {
    const char* text;
    const char* strong;
    const char* muted;
    const char* subtle;
    const char* panel;
    const char* border;
    const char* accent;
    const char* accentSoft;
    const char* hintBg;
    const char* hintBorder;
    const char* error;
    const char* success;
    const char* info;
    const char* thumb;
    const char* base;
    const char* warning;
};

constexpr Colours kLight{"#1f2933", "#46546a", "#6b7785", "#8a95a3", "#f4f6f9", "#dde3ea", "#1e88e5",
                         "#e3effc", "#eef4fb", "#d3e3f5", "#b00020", "#2e7d32", "#1e5aa8", "#e9eef4", "#ffffff", "#8a5300"};
constexpr Colours kDark{"#e4e8ed", "#c4ccd6", "#9aa5b2", "#7d8794", "#24282e", "#3a4049", "#4ea4f2",
                        "#1e3550", "#1f2a37", "#2f4560", "#ff6b6b", "#6cc070", "#6fb0f2", "#2c3138", "#1e2126", "#f2b552"};

const Colours& current() { return g_dark ? kDark : kLight; }

const char* value(Role r) {
    const Colours& c = current();
    switch (r) {
        case Role::Text: return c.text;
        case Role::Strong: return c.strong;
        case Role::Muted: return c.muted;
        case Role::Subtle: return c.subtle;
        case Role::Panel: return c.panel;
        case Role::Border: return c.border;
        case Role::Accent: return c.accent;
        case Role::AccentSoft: return c.accentSoft;
        case Role::HintBg: return c.hintBg;
        case Role::HintBorder: return c.hintBorder;
        case Role::Error: return c.error;
        case Role::Success: return c.success;
        case Role::Info: return c.info;
        case Role::Thumb: return c.thumb;
        case Role::Base: return c.base;
        case Role::Warning: return c.warning;
    }
    return c.text;
}

QPalette lightPalette() {
    QPalette p;
    const QColor window(0xf3, 0xf5, 0xf8), base(0xff, 0xff, 0xff), text(0x1f, 0x29, 0x33);
    p.setColor(QPalette::Window, window);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::AlternateBase, QColor(0xf4, 0xf6, 0xf9));
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::PlaceholderText, QColor(0x8a, 0x95, 0xa3));
    p.setColor(QPalette::Button, QColor(0xf7, 0xf8, 0xfa));
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::BrightText, Qt::white);
    p.setColor(QPalette::Highlight, QColor(0x1e, 0x88, 0xe5));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Accent, QColor(0x1e, 0x88, 0xe5));
    p.setColor(QPalette::Link, QColor(0x1e, 0x6f, 0xc8));
    p.setColor(QPalette::ToolTipBase, QColor(0xff, 0xff, 0xf4));
    p.setColor(QPalette::ToolTipText, text);
    p.setColor(QPalette::Light, Qt::white);
    p.setColor(QPalette::Midlight, QColor(0xe6, 0xea, 0xef));
    p.setColor(QPalette::Mid, QColor(0xc5, 0xce, 0xd8));
    p.setColor(QPalette::Dark, QColor(0xa0, 0xaa, 0xb6));
    p.setColor(QPalette::Shadow, QColor(0x6b, 0x77, 0x85));
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, QColor(0xa3, 0xac, 0xb7));
    return p;
}

QPalette darkPalette() {
    QPalette p;
    const QColor window(0x2a, 0x2e, 0x35), base(0x1e, 0x21, 0x26), text(0xe4, 0xe8, 0xed);
    p.setColor(QPalette::Window, window);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::AlternateBase, QColor(0x25, 0x29, 0x2f));
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::PlaceholderText, QColor(0x7d, 0x87, 0x94));
    p.setColor(QPalette::Button, QColor(0x34, 0x39, 0x41));
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::BrightText, QColor(0xff, 0x6b, 0x6b));
    p.setColor(QPalette::Highlight, QColor(0x2f, 0x7f, 0xd0));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Accent, QColor(0x4e, 0xa4, 0xf2));
    p.setColor(QPalette::Link, QColor(0x6f, 0xb0, 0xf2));
    p.setColor(QPalette::LinkVisited, QColor(0xa8, 0x8c, 0xe8));
    p.setColor(QPalette::ToolTipBase, QColor(0x3a, 0x40, 0x49));
    p.setColor(QPalette::ToolTipText, text);
    p.setColor(QPalette::Light, QColor(0x4a, 0x50, 0x59));
    p.setColor(QPalette::Midlight, QColor(0x3d, 0x43, 0x4c));
    p.setColor(QPalette::Mid, QColor(0x30, 0x35, 0x3c));
    p.setColor(QPalette::Dark, QColor(0x1a, 0x1d, 0x21));
    p.setColor(QPalette::Shadow, QColor(0x10, 0x12, 0x15));
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, QColor(0x6b, 0x74, 0x80));
    p.setColor(QPalette::Disabled, QPalette::Button, QColor(0x2e, 0x32, 0x39));
    return p;
}

bool systemIsDark() {
    return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
}

void refreshSheets() {
    for (QWidget* w : QApplication::allWidgets()) {
        const QVariant v = w->property(kSheetProperty);
        if (v.isValid()) w->setStyleSheet(css(v.toString()));
    }
}

bool g_applying = false;

void applyEffective(bool dark, bool notify) {
    const bool changed = dark != g_dark;
    g_dark = dark;
    g_applying = true;
    QApplication::setStyle(QStyleFactory::create("Fusion"));
    QApplication::setPalette(dark ? darkPalette() : lightPalette());
    g_applying = false;
    refreshSheets();
    if (notify && changed) emit Notifier::instance()->changed();
}

}  // namespace

Notifier* Notifier::instance() {
    static Notifier* n = new Notifier;
    return n;
}

Mode storedMode() {
    const QString v = QSettings().value("ui/theme", "system").toString();
    if (v == "light") return Mode::Light;
    if (v == "dark") return Mode::Dark;
    return Mode::System;
}

void setMode(Mode mode) {
    QSettings().setValue("ui/theme", mode == Mode::Light ? "light" : mode == Mode::Dark ? "dark" : "system");
    // The scheme hint gives native title bars and dialogs the same look.
    QGuiApplication::styleHints()->setColorScheme(mode == Mode::Light  ? Qt::ColorScheme::Light
                                                  : mode == Mode::Dark ? Qt::ColorScheme::Dark
                                                                       : Qt::ColorScheme::Unknown);
    applyEffective(mode == Mode::Dark || (mode == Mode::System && systemIsDark()), true);
}

bool isDark() { return g_dark; }

void apply() {
    const Mode mode = storedMode();
    if (mode != Mode::System)
        QGuiApplication::styleHints()->setColorScheme(mode == Mode::Dark ? Qt::ColorScheme::Dark
                                                                         : Qt::ColorScheme::Light);
    applyEffective(mode == Mode::Dark || (mode == Mode::System && systemIsDark()), false);
    QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, Notifier::instance(),
                     [](Qt::ColorScheme) {
                         if (!g_applying && storedMode() == Mode::System) applyEffective(systemIsDark(), true);
                     });
}

QColor color(Role role) { return QColor(QString::fromLatin1(value(role))); }

QString hex(Role role) { return QString::fromLatin1(value(role)); }

QString css(const QString& sheet) {
    static const std::pair<const char*, Role> tokens[] = {
        {"{text}", Role::Text},     {"{strong}", Role::Strong},         {"{muted}", Role::Muted},
        {"{subtle}", Role::Subtle}, {"{panel}", Role::Panel},           {"{border}", Role::Border},
        {"{accent}", Role::Accent}, {"{accentSoft}", Role::AccentSoft}, {"{hintBg}", Role::HintBg},
        {"{hintBorder}", Role::HintBorder}, {"{error}", Role::Error},   {"{success}", Role::Success},
        {"{info}", Role::Info},     {"{thumb}", Role::Thumb},           {"{base}", Role::Base}, {"{warning}", Role::Warning}};
    QString out = sheet;
    for (const auto& [token, role] : tokens) out.replace(QLatin1String(token), hex(role));
    return out;
}

void style(QWidget* widget, const QString& sheet) {
    widget->setProperty(kSheetProperty, sheet);
    widget->setStyleSheet(css(sheet));
}

}  // namespace modeler::app::theme
