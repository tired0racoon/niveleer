// "Which peg fit?": after printing the tolerance test piece, the user picks
// the station whose peg came out freely. Each row shows the station as it
// looks on the printed plate (the hole, the peg and the tally marks) and its
// clearance per side.
// SPDX-License-Identifier: MIT
#pragma once

#include <QDialog>

#include <vector>

class QListWidget;
class QLabel;

namespace modeler::app {

class FitCalibrationDialog : public QDialog {
    Q_OBJECT
public:
    FitCalibrationDialog(const std::vector<double>& clearances, double current, QWidget* parent = nullptr);

    double clearance() const;             // the chosen clearance, mm
    bool select(double clearance);        // picks the station with this clearance
    int stationCount() const;

private:
    QListWidget* list_ = nullptr;
    QLabel* result_ = nullptr;
    std::vector<double> clearances_;
};

}  // namespace modeler::app
