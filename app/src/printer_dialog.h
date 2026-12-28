// Printer, material and process profiles: the built-in presets and the
// user's own. Built-in profiles are read-only; Duplicate makes an editable
// copy, saved as JSON in the user profile folder (one file per profile).
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/print/profiles.h"

#include <QDialog>

#include <functional>
#include <map>
#include <string>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QTabWidget;

namespace modeler::app {

namespace ui {
class ChoiceCards;
class FigureField;
class FigureView;
}  // namespace ui

class ProfilesDialog : public QDialog {
    Q_OBJECT
public:
    enum Kind { Printers = 0, Materials = 1, Processes = 2 };

    // `userDir`: where user profiles are written (<dir>/printers/<id>.json, ...).
    ProfilesDialog(const QString& userDir, const std::string& printerId, const std::string& materialId,
                   const std::string& processId, QWidget* parent = nullptr);

    // The profiles chosen with "Use for this design" (or the ones passed in).
    std::string printerId() const { return chosen_[Printers]; }
    std::string materialId() const { return chosen_[Materials]; }
    std::string processId() const { return chosen_[Processes]; }
    bool libraryChanged() const { return changed_; }

    // For the self-test and for callers: show one profile, copy it, edit fields.
    void showKind(Kind kind);
    bool selectProfile(Kind kind, const std::string& id);
    std::string currentId(Kind kind) const;
    // Copies the profile shown on the tab; returns the new id (empty on failure).
    std::string duplicateCurrent(Kind kind);
    // Sets a numeric field of the profile shown ("bedX", "bedY", "bedZ",
    // "nozzle", "density", "cost", "shrinkXY", "shrinkZ", "clearance", "layer", ...).
    bool setField(Kind kind, const std::string& field, double value);
    bool setName(Kind kind, const QString& name);
    bool save(Kind kind);  // writes the profile shown when it is a user profile
    void useCurrent(Kind kind);

signals:
    // A user profile was saved or deleted.
    void profilesChanged();

private:
    struct Page {
        QListWidget* list = nullptr;
        QWidget* form = nullptr;
        QLabel* note = nullptr;
        QPushButton* duplicate = nullptr;
        QPushButton* remove = nullptr;
        QPushButton* use = nullptr;
        QLineEdit* name = nullptr;
        std::map<std::string, QDoubleSpinBox*> numbers;
        std::map<std::string, QSpinBox*> integers;
        std::map<std::string, ui::FigureField*> fields;  // the drawing round each number
        ui::FigureView* picture = nullptr;               // the whole thing, with the values as they are
    };
    QWidget* createPage(Kind kind);
    void reload();
    void fillList(Kind kind, const std::string& select);
    void showProfile(Kind kind);
    void readForm(Kind kind);  // form -> the edited profile
    bool currentIsUser(Kind kind) const;
    std::string uniqueId(Kind kind, const std::string& base) const;
    QString fileFor(Kind kind, const std::string& id) const;
    void removeCurrent(Kind kind);
    void markDirty(Kind kind);
    void updatePictures(Kind kind);
    void showBedShape();

    QString userDir_;
    print::ProfileLibrary lib_;
    QTabWidget* tabs_ = nullptr;
    Page pages_[3];
    std::string chosen_[3];
    bool changed_ = false;
    bool loading_ = false;
    bool dirty_[3] = {false, false, false};
    // Printer extras
    ui::ChoiceCards* bedShape_ = nullptr;
    ui::ChoiceCards* origin_ = nullptr;
    // Material extras
    QComboBox* family_ = nullptr;
    QLineEdit* currency_ = nullptr;
    QPushButton* colorButton_ = nullptr;
    QString color_;
    QPushButton* saveButtons_[3] = {nullptr, nullptr, nullptr};
};

}  // namespace modeler::app
