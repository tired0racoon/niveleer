// Light and dark themes. The application uses the Fusion style with its own
// palettes, so both themes look the same on every platform; on Windows the
// title bars follow through the Qt colour scheme.
//
// Widgets never hard-code colours: style sheets use tokens such as {muted} or
// {border}, resolved with css(), and style() keeps a widget's sheet in step
// when the theme changes. Code that paints or colours items asks color().
// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QObject>
#include <QString>

class QWidget;

namespace modeler::app::theme {

enum class Mode { System, Light, Dark };

// Semantic colours. Tokens in style sheets use the names in braces.
enum class Role {
    Text,        // {text}       main text
    Strong,      // {strong}     labels a little softer than text
    Muted,       // {muted}      secondary text, hints
    Subtle,      // {subtle}     captions, disabled-looking text
    Panel,       // {panel}      list and panel backgrounds
    Border,      // {border}     separators and frames
    Accent,      // {accent}     selection, checked buttons
    AccentSoft,  // {accentSoft} background of checked or highlighted items
    HintBg,      // {hintBg}     background of tips
    HintBorder,  // {hintBorder} frame of tips
    Error,       // {error}
    Success,     // {success}
    Info,        // {info}
    Thumb,       // {thumb}      background of design thumbnails
    Base,        // {base}       background of edit fields and floating editors
    Warning,     // {warning}
};

Mode storedMode();          // from the settings, System by default
void setMode(Mode mode);    // saves and applies at once
bool isDark();              // the theme in effect now
void apply();               // call once after QApplication is created

QColor color(Role role);
QString hex(Role role);     // "#rrggbb"
QString css(const QString& sheet);           // replaces the tokens
void style(QWidget* widget, const QString& sheet);  // themed sheet, kept up to date

// Emits changed() after the theme in effect changed (also when the system
// switches while the mode is System).
class Notifier : public QObject {
    Q_OBJECT
public:
    static Notifier* instance();
signals:
    void changed();
};

}  // namespace modeler::app::theme
