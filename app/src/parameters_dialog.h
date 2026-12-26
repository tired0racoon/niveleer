// Table editor for user parameters.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/parameters.h"

#include <QDialog>

class QLabel;
class QTableWidget;

namespace modeler::app {

class ParametersDialog : public QDialog {
    Q_OBJECT
public:
    explicit ParametersDialog(const core::ParameterTable& table, QWidget* parent = nullptr);
    const core::ParameterTable& table() const { return table_; }

private:
    void addRow(const core::Parameter& p);
    bool collect(core::ParameterTable& out, QString& error) const;
    void updateValues();
    void accept() override;

    QTableWidget* grid_ = nullptr;
    QLabel* error_ = nullptr;
    core::ParameterTable table_;
};

}  // namespace modeler::app
