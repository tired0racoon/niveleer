// SPDX-License-Identifier: MIT
#include "timeline_list.h"

#include "theme.h"

#include <QPainter>

namespace modeler::app {

TimelineList::TimelineList(QWidget* parent) : QListWidget(parent) {
    setIconSize(QSize(30, 30));
    setWrapping(false);
    setFrameShape(QFrame::NoFrame);
    // Small enough to dock anywhere: a fixed height kept it out of the sides.
    setMinimumSize(60, 64);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    arrange();
}

void TimelineList::arrange() {
    const bool column = height() > width();
    const Flow flow = column ? TopToBottom : LeftToRight;
    const QSize grid = column ? QSize() : QSize(86, 60);
    if (this->flow() == flow && gridSize() == grid && viewMode() == (column ? ListMode : IconMode)) return;
    setViewMode(column ? ListMode : IconMode);  // resets flow, movement and wrapping
    setFlow(flow);
    setWrapping(false);
    setMovement(Static);
    setGridSize(grid);
    setSpacing(0);
}

void TimelineList::resizeEvent(QResizeEvent* e) {
    arrange();
    QListWidget::resizeEvent(e);
}

void TimelineList::paintEvent(QPaintEvent* e) {
    QListWidget::paintEvent(e);
    if (count() > 1 || hint_.isEmpty()) return;  // the history marker is always there
    QPainter p(viewport());
    p.setPen(theme::color(theme::Role::Muted));
    p.drawText(viewport()->rect().adjusted(34, 4, -10, -4), Qt::AlignCenter | Qt::TextWordWrap, hint_);
}

}  // namespace modeler::app
