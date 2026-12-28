// The strip of the construction history. It runs along the longer side of
// its panel, so the history works at the bottom, at a side or floating.
// SPDX-License-Identifier: MIT
#pragma once

#include <QListWidget>

namespace modeler::app {

class TimelineList : public QListWidget {
public:
    explicit TimelineList(QWidget* parent = nullptr);
    void setEmptyHint(const QString& text) { hint_ = text; }

protected:
    void resizeEvent(QResizeEvent* e) override;
    void paintEvent(QPaintEvent* e) override;

private:
    void arrange();
    QString hint_;
};

}  // namespace modeler::app
