// SPDX-License-Identifier: MIT
// Terminal emulator widget: a pseudo terminal (ConPTY on Windows, forkpty elsewhere)
// rendered through libvterm.
#pragma once

#include <QByteArray>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <memory>

namespace modeler::app {

class TerminalView : public QWidget {
    Q_OBJECT
public:
    explicit TerminalView(QWidget* parent = nullptr);
    ~TerminalView() override;
    // Starts `program` (resolved through PATH/PATHEXT) in a pseudo terminal. False + error text on failure.
    bool start(const QString& program, const QStringList& args, const QString& workDir,
               const QProcessEnvironment& env, QString* error = nullptr);
    bool isRunning() const;
    void sendText(const QString& text);   // as if pasted (bracketed paste when the program enabled it)
    void sendKeys(const QByteArray& raw); // raw bytes to the program (e.g. "\r")
    void terminate();                     // ends the program (and its children) politely, then forcefully
    QString screenText() const;           // visible screen as plain text (for tests and smoke checks)
    void setFontPointSize(double pt);
    static QString findProgram(const QString& name); // full path or empty
signals:
    void finished(int exitCode);
    void titleChanged(const QString& title);

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    bool focusNextPrevChild(bool next) override;
    void changeEvent(QEvent* event) override;

private:
    void selectAllText();
    struct Impl;
    std::unique_ptr<Impl> d;
    friend struct Impl;
};

} // namespace modeler::app
