// SPDX-License-Identifier: MIT
// A program running in a pseudo terminal: ConPTY on Windows, forkpty on Linux and
// macOS. Output is collected on a background reader (Windows) or a socket notifier
// (Unix) and announced with a queued dataAvailable() signal; readAll() takes it.
#pragma once

#include <QByteArray>
#include <QObject>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <memory>

namespace modeler::app::terminal {

class Pty : public QObject {
    Q_OBJECT
public:
    explicit Pty(QObject* parent = nullptr);
    ~Pty() override;  // ends the program (and its children) and joins the reader

    // Starts `program` (resolved like findProgram) with `args`. An empty `env` means the
    // environment of this process. TERM/COLORTERM are set for the child.
    bool start(const QString& program, const QStringList& args, const QString& workDir,
               const QProcessEnvironment& env, int cols, int rows, QString* error = nullptr);
    bool isRunning() const;
    qint64 processId() const;
    void write(const QByteArray& data);
    void resize(int cols, int rows);
    // Asks the program to end (closes the terminal: CTRL_CLOSE_EVENT / SIGHUP), then
    // kills it and its children after `graceMs`.
    void terminate(int graceMs = 1500);
    QByteArray readAll();
    int exitCode() const;

    // Like Unix `which`: an absolute or relative path is checked as is; a bare name is
    // looked up in PATH (on Windows also with each PATHEXT extension). Empty when not found.
    static QString findProgram(const QString& name,
                               const QProcessEnvironment& env = QProcessEnvironment::systemEnvironment());

signals:
    void dataAvailable();
    void finished(int exitCode);  // after the last output was made available

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

}  // namespace modeler::app::terminal
