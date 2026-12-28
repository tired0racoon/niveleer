// The pieces a chat message is made of: formatted text that grows with its
// content, code with a copy button, pictures that open larger.
// SPDX-License-Identifier: MIT
#pragma once

#include <QFrame>
#include <QImage>
#include <QLabel>
#include <QTextBrowser>
#include <QVector>

class QVBoxLayout;

class QPlainTextEdit;
class QTimer;

namespace modeler::app {

// Text without scroll bars, exactly as high as it needs to be. Web links and
// references to the model ("f3.b1|f3:zmax" in code style) can be clicked;
// pictures and pages named in the text are never loaded.
class ChatText : public QTextBrowser {
    Q_OBJECT
public:
    explicit ChatText(QWidget* parent = nullptr);
    void setMarkdownText(const QString& markdown);
    void setPlain(const QString& text);
    double idealWidth() const;  // without wrapping

signals:
    void reference(const QString& ref);

protected:
    QVariant loadResource(int type, const QUrl& name) override;
    void resizeEvent(QResizeEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;

private:
    void render();
    void format();
    void updateHeight();
    QString source_;
    bool markdown_ = false;
};

// A block of code: language, Copy, the text; scrolls sideways.
class ChatCode : public QFrame {
    Q_OBJECT
public:
    explicit ChatCode(QWidget* parent = nullptr);
    void setCode(const QString& language, const QString& code);
    QString code() const { return code_; }

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void updateHeight();
    QString code_;
    QLabel* language_;
    QPlainTextEdit* view_;
};

// An answer: prose and code one under another. Text appears smoothly while
// it arrives.
class ChatAnswer : public QWidget {
    Q_OBJECT
public:
    explicit ChatAnswer(QWidget* parent = nullptr);
    void append(const QString& text);  // shown little by little
    void finish();                     // the rest at once
    void setText(const QString& text);
    QString text() const { return text_; }

signals:
    void reference(const QString& ref);
    void grew();

private:
    void render();
    QString text_;
    qsizetype shown_ = 0;
    QVector<QWidget*> parts_;
    QVBoxLayout* layout_;
    QTimer* timer_;
};

// A small picture; a click shows it large.
class ChatPicture : public QLabel {
    Q_OBJECT
public:
    ChatPicture(const QImage& image, QSize size, QWidget* parent = nullptr);
    static void showLarge(const QImage& image, QWidget* parent);

protected:
    void mouseReleaseEvent(QMouseEvent* e) override;

private:
    QImage image_;
};

}  // namespace modeler::app
