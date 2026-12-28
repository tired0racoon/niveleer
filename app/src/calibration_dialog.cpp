// SPDX-License-Identifier: MIT
#include "calibration_dialog.h"

#include "panel_kit.h"
#include "print_text.h"
#include "theme.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace modeler::app {

namespace {

// The station as printed: a hole with a peg in it (the gap drawn larger than
// life so the stations differ), and below it the tally marks of the plate
// (a notch counts five, a dot one); station 1 also has the bevelled corner.
QPixmap stationPicture(int station, double clearance, double maxClearance, qreal dpr) {
    const int w = 96, h = 64;
    QPixmap pm(QSize(w, h) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor plate = theme::color(theme::Role::Thumb);
    const QColor line = theme::color(theme::Role::Strong);
    const QColor peg = theme::color(theme::Role::Accent);
    QRectF r(4, 2, w - 8, h - 4);
    QPainterPath body;
    body.addRoundedRect(r, 6, 6);
    if (station == 1) {
        QPainterPath corner;
        corner.moveTo(r.topLeft());
        corner.lineTo(r.topLeft() + QPointF(14, 0));
        corner.lineTo(r.topLeft() + QPointF(0, 14));
        corner.closeSubpath();
        body = body.subtracted(corner);
    }
    p.setPen(QPen(line, 1.2));
    p.setBrush(plate);
    p.drawPath(body);
    const QPointF c(w / 2.0, 24);
    const double pegR = 12;
    const double gap = 1.0 + 7.0 * (maxClearance > 0 ? clearance / maxClearance : 0);
    p.setBrush(theme::color(theme::Role::Base));
    p.drawEllipse(c, pegR + gap, pegR + gap);
    p.setBrush(peg);
    p.setPen(QPen(peg.darker(130), 1.2));
    p.drawEllipse(c, pegR, pegR);
    // Tally marks.
    const int notches = station / 5, dots = station % 5;
    const int marks = notches + dots;
    double x = c.x() - (marks - 1) * 7.0 / 2;
    p.setPen(Qt::NoPen);
    p.setBrush(line);
    for (int k = 0; k < notches; ++k, x += 7) p.drawRect(QRectF(x - 1.5, 46, 3, 10));
    for (int k = 0; k < dots; ++k, x += 7) p.drawEllipse(QPointF(x, 51), 2.2, 2.2);
    return pm;
}

}  // namespace

FitCalibrationDialog::FitCalibrationDialog(const std::vector<double>& clearances, double current, QWidget* parent)
    : QDialog(parent), clearances_(clearances) {
    setWindowTitle(pt("Which Peg Fit?"));
    setObjectName("fitCalibrationDialog");
    auto* v = new QVBoxLayout(this);
    auto* intro = new ui::HelpText(this);
    intro->setText(pt("Push each peg out of the printed test plate. Pick the station with the smallest "
                                "clearance whose peg comes out and turns freely. Stations are counted by the marks "
                                "under the holes: a notch is five, a dot is one; station 1 has the bevelled corner."));
    v->addWidget(intro);
    list_ = new QListWidget(this);
    list_->setViewMode(QListView::IconMode);
    list_->setFlow(QListView::LeftToRight);
    list_->setWrapping(true);
    list_->setResizeMode(QListView::Adjust);
    list_->setMovement(QListView::Static);
    list_->setIconSize(QSize(96, 64));
    list_->setGridSize(QSize(118, 112));
    list_->setSpacing(4);
    list_->setUniformItemSizes(true);
    ui::makePictureList(list_);
    const double maxC = clearances.empty() ? 0.5 : *std::max_element(clearances.begin(), clearances.end());
    const qreal dpr = devicePixelRatioF();
    int closest = 0;
    for (std::size_t i = 0; i < clearances.size(); ++i) {
        const int station = static_cast<int>(i) + 1;
        auto* item = new QListWidgetItem(ui::pictureIcon(stationPicture(station, clearances[i], maxC, dpr)),
                                         pt("Station %1\n%2 mm").arg(station).arg(clearances[i], 0, 'f', 2));
        item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
        item->setData(Qt::UserRole, clearances[i]);
        item->setToolTip(pt("Clearance %1 mm per side").arg(clearances[i], 0, 'f', 3));
        list_->addItem(item);
        if (std::abs(clearances[i] - current) < std::abs(clearances[static_cast<std::size_t>(closest)] - current))
            closest = static_cast<int>(i);
    }
    v->addWidget(list_, 1);
    result_ = new QLabel(this);
    result_->setWordWrap(true);
    theme::style(result_, "color: {muted};");
    v->addWidget(result_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(pt("Use This Clearance"));
    buttons->button(QDialogButtonBox::Cancel)->setText(pt("Cancel"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);
    connect(list_, &QListWidget::currentRowChanged, this, [this, buttons](int row) {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(row >= 0);
        if (row >= 0)
            result_->setText(pt("Holes, threads, snap fits and pins of this design and of new designs get %1 mm "
                                "per side. The material profile remembers it too.")
                                 .arg(clearance(), 0, 'f', 2));
    });
    connect(list_, &QListWidget::itemDoubleClicked, this, &QDialog::accept);
    if (!clearances.empty()) list_->setCurrentRow(closest);
    resize(620, 440);
}

double FitCalibrationDialog::clearance() const {
    const auto* it = list_->currentItem();
    return it ? it->data(Qt::UserRole).toDouble() : 0.0;
}

bool FitCalibrationDialog::select(double clearance) {
    for (int i = 0; i < list_->count(); ++i)
        if (std::abs(list_->item(i)->data(Qt::UserRole).toDouble() - clearance) < 1e-6) {
            list_->setCurrentRow(i);
            return true;
        }
    return false;
}

int FitCalibrationDialog::stationCount() const { return list_->count(); }

}  // namespace modeler::app
