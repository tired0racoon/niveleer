// SPDX-License-Identifier: MIT
#include "parameters_dialog.h"
#include "icons.h"
#include "panel_figures.h"
#include "theme.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <numbers>

namespace modeler::app {

namespace {
enum Column { Name, Expression, Kind, Value, Customize, Comment, ColumnCount };

QIcon kindIcon(const char* kind) {
    QPixmap pm(72, 46);
    pm.setDevicePixelRatio(2);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    ui::figures::value("kind", kind)(p, QRectF(0, 0, 36, 23), false);
    p.end();
    return ui::pictureIcon(pm);
}
}

ParametersDialog::ParametersDialog(const core::ParameterTable& table, QWidget* parent)
    : QDialog(parent), table_(table) {
    setWindowTitle(tr("Parameters"));
    resize(760, 420);
    auto* layout = new QVBoxLayout(this);

    grid_ = new QTableWidget(0, ColumnCount, this);
    grid_->setHorizontalHeaderLabels({tr("Name"), tr("Expression"), tr("Type"), tr("Value"), tr("Customize"), tr("Comment")});
    grid_->horizontalHeaderItem(Customize)->setToolTip(tr("Show it as a slider in the Customize window"));
    grid_->horizontalHeader()->setSectionResizeMode(Comment, QHeaderView::Stretch);
    grid_->verticalHeader()->hide();
    grid_->verticalHeader()->setDefaultSectionSize(32);
    grid_->setColumnWidth(Name, 110);
    grid_->setColumnWidth(Expression, 170);
    grid_->setColumnWidth(Kind, 124);
    grid_->setColumnWidth(Value, 100);
    grid_->setColumnWidth(Customize, 80);
    grid_->setSelectionBehavior(QAbstractItemView::SelectRows);
    grid_->setAlternatingRowColors(true);
    auto* help = new ui::HelpText(this);
    help->setText(tr("Name a value once and use the name in any field. A field takes expressions, such as width / 2 + 5 mm; "
                     "change the parameter and everything that uses it follows."));
    layout->addWidget(help);
    layout->addWidget(grid_);
    for (const auto& p : table.all()) addRow(p);
    connect(grid_, &QTableWidget::cellChanged, this, [this](int, int col) {
        if (col != Value) updateValues();
    });

    auto* row = new QHBoxLayout();
    auto* add = new QPushButton(icons::icon("new"), tr("Add"), this);
    auto* remove = new QPushButton(icons::icon("delete"), tr("Remove"), this);
    row->addWidget(add);
    row->addWidget(remove);
    row->addStretch();
    layout->addLayout(row);
    connect(add, &QPushButton::clicked, this, [this] {
        int n = grid_->rowCount() + 1;
        std::string name;
        do {
            name = "p" + std::to_string(n++);
        } while (!grid_->findItems(QString::fromStdString(name), Qt::MatchExactly).isEmpty());
        addRow({name, "10 mm", core::ValueKind::Length, ""});
        updateValues();
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        if (grid_->currentRow() >= 0) grid_->removeRow(grid_->currentRow());
        updateValues();
    });

    error_ = new QLabel(this);
    theme::style(error_, "color: {error};");
    error_->setWordWrap(true);
    layout->addWidget(error_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &ParametersDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &ParametersDialog::reject);
    layout->addWidget(buttons);
    updateValues();
}

void ParametersDialog::addRow(const core::Parameter& p) {
    QSignalBlocker block(grid_);
    const int r = grid_->rowCount();
    grid_->insertRow(r);
    grid_->setItem(r, Name, new QTableWidgetItem(QString::fromStdString(p.name)));
    grid_->setItem(r, Expression, new QTableWidgetItem(QString::fromStdString(p.expression)));
    auto* kind = new QComboBox(grid_);
    kind->setIconSize({36, 23});
    kind->addItem(kindIcon("length"), tr("Length"), static_cast<int>(core::ValueKind::Length));
    kind->addItem(kindIcon("angle"), tr("Angle"), static_cast<int>(core::ValueKind::Angle));
    kind->addItem(kindIcon("count"), tr("Number"), static_cast<int>(core::ValueKind::Unitless));
    kind->setCurrentIndex(kind->findData(static_cast<int>(p.kind)));
    connect(kind, &QComboBox::currentIndexChanged, this, [this](int) { updateValues(); });
    grid_->setCellWidget(r, Kind, kind);
    auto* value = new QTableWidgetItem();
    value->setFlags(Qt::ItemIsEnabled);
    grid_->setItem(r, Value, value);
    auto* custom = new QTableWidgetItem();
    custom->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
    custom->setCheckState(Qt::Unchecked);
    custom->setToolTip(tr("Show it as a slider in the Customize window"));
    grid_->setItem(r, Customize, custom);
    grid_->setItem(r, Comment, new QTableWidgetItem(QString::fromStdString(p.comment)));
}

bool ParametersDialog::collect(core::ParameterTable& out, QString& error) const {
    out = core::ParameterTable();
    // Two passes so that rows may reference parameters defined further down.
    std::vector<core::Parameter> rows;
    for (int r = 0; r < grid_->rowCount(); ++r) {
        core::Parameter p;
        p.name = grid_->item(r, Name)->text().trimmed().toStdString();
        p.expression = grid_->item(r, Expression)->text().trimmed().toStdString();
        p.kind = static_cast<core::ValueKind>(qobject_cast<QComboBox*>(grid_->cellWidget(r, Kind))->currentData().toInt());
        p.comment = grid_->item(r, Comment)->text().toStdString();
        rows.push_back(p);
    }
    for (std::size_t pass = 0; pass <= rows.size(); ++pass) {
        std::vector<core::Parameter> later;
        for (const auto& p : rows) {
            try {
                out.set(p);
            } catch (const core::ExpressionError& e) {
                later.push_back(p);
                error = QString::fromStdString(p.name + ": " + e.what());
            }
        }
        if (later.empty()) {
            error.clear();
            return true;
        }
        if (later.size() == rows.size()) return false;
        rows = std::move(later);
    }
    return false;
}

void ParametersDialog::updateValues() {
    core::ParameterTable t;
    QString err;
    const bool ok = collect(t, err);
    error_->setText(err);
    auto values = t.evaluate();
    QSignalBlocker block(grid_);
    for (int r = 0; r < grid_->rowCount(); ++r) {
        const std::string name = grid_->item(r, Name)->text().trimmed().toStdString();
        auto it = values.find(name);
        QString text;
        if (it != values.end() && it->second.value) {
            const auto& q = *it->second.value;
            if (q.dim == core::Dimension::len()) text = QString::number(q.value, 'g', 8) + " mm";
            else if (q.dim == core::Dimension::ang()) text = QString::number(q.value * 180 / std::numbers::pi, 'g', 8) + QString::fromUtf8("°");
            else text = QString::number(q.value, 'g', 8);
        } else if (it != values.end()) {
            text = QString::fromStdString(it->second.error);
        }
        grid_->item(r, Value)->setText(text);
    }
    (void)ok;
}

void ParametersDialog::accept() {
    QString err;
    core::ParameterTable t;
    if (!collect(t, err)) {
        error_->setText(err);
        return;
    }
    table_ = t;
    QDialog::accept();
}


void ParametersDialog::setCustomizable(const std::set<std::string>& names) {
    QSignalBlocker block(grid_);
    for (int r = 0; r < grid_->rowCount(); ++r) {
        const std::string name = grid_->item(r, Name)->text().trimmed().toStdString();
        grid_->item(r, Customize)->setCheckState(names.count(name) ? Qt::Checked : Qt::Unchecked);
    }
}

std::set<std::string> ParametersDialog::customizable() const {
    std::set<std::string> out;
    for (int r = 0; r < grid_->rowCount(); ++r)
        if (grid_->item(r, Customize)->checkState() == Qt::Checked)
            out.insert(grid_->item(r, Name)->text().trimmed().toStdString());
    return out;
}

}  // namespace modeler::app
