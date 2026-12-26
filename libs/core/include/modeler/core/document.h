// The parametric document: user parameters plus an ordered feature timeline
// with a rollback marker. Geometry is not stored here; it is recomputed from
// the timeline by the features library.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/parameters.h"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace modeler::core {

using Json = nlohmann::json;

inline constexpr int kDocumentFormatVersion = 1;

struct FeatureRecord {
    std::string id;    // unique and stable for the life of the document, e.g. "f3"
    std::string type;  // registry key, e.g. "box", "combine", "fillet"
    std::string name;  // user-visible, e.g. "Box1"
    Json params = Json::object();  // values are expressions (strings) or references
    bool suppressed = false;

    friend bool operator==(const FeatureRecord&, const FeatureRecord&) = default;
};

class Document {
public:
    Document() = default;

    // ----- Parameters -----
    ParameterTable& parameters() { return params_; }
    const ParameterTable& parameters() const { return params_; }
    void setParameter(const Parameter& p);     // marks everything dirty
    bool removeParameter(const std::string& name);

    // ----- Timeline -----
    const std::vector<FeatureRecord>& features() const { return features_; }
    std::optional<std::size_t> indexOf(const std::string& featureId) const;
    const FeatureRecord* feature(const std::string& featureId) const;

    // Inserts at the rollback marker (like adding a feature while rolled back)
    // and moves the marker past it. Returns the new feature id.
    std::string addFeature(const std::string& type, const Json& params, const std::string& name = {});
    void setFeatureParams(const std::string& featureId, const Json& params);
    void renameFeature(const std::string& featureId, const std::string& name);
    void setSuppressed(const std::string& featureId, bool suppressed);
    bool removeFeature(const std::string& featureId);
    // Moves a feature to `newIndex` (index in the list after removal).
    void moveFeature(const std::string& featureId, std::size_t newIndex);

    // ----- Body names chosen by the user (body id -> name); empty name resets -----
    const std::map<std::string, std::string>& bodyNames() const { return bodyNames_; }
    void setBodyName(const std::string& bodyId, const std::string& name);

    // ----- Settings kept with the design that do not change geometry -----
    // (render materials, ...): one JSON value per key; null removes it.
    Json extra(const std::string& key) const;
    void setExtra(const std::string& key, const Json& value);

    // Number of features that are "before" the marker, i.e. active. Features at
    // index >= marker() exist but are not computed (rolled back).
    std::size_t marker() const { return marker_; }
    void setMarker(std::size_t marker);

    // ----- Change tracking for recompute -----
    // Index of the first feature whose result may have changed since
    // clearDirty(); features().size() if nothing is dirty.
    std::size_t firstDirty() const { return firstDirty_; }
    void clearDirty() { firstDirty_ = features_.size(); }
    std::uint64_t revision() const { return revision_; }

    // ----- Serialization -----
    Json toJson() const;
    static Document fromJson(const Json& j);  // throws std::runtime_error on bad input

    // Replaces the content (used by undo/redo); dirty range covers what changed.
    void restore(const Document& other);

    std::string uniqueFeatureName(const std::string& base) const;

private:
    std::size_t requireIndex(const std::string& featureId) const;
    void markDirty(std::size_t from);

    ParameterTable params_;
    std::vector<FeatureRecord> features_;
    std::map<std::string, std::string> bodyNames_;
    Json extras_ = Json::object();
    std::size_t marker_ = 0;
    std::uint64_t nextId_ = 1;
    std::size_t firstDirty_ = 0;
    std::uint64_t revision_ = 0;
};

// Snapshot-based undo/redo. Feature trees are small JSON documents, so storing
// whole snapshots is simple and robust; geometry is restored by the recompute cache.
class UndoStack {
public:
    explicit UndoStack(Document& doc, std::size_t limit = 200) : doc_(doc), limit_(limit) {}

    // Records the state before a user action. Call before mutating the document.
    void begin(const std::string& label);
    // Drops the last begin() if the action turned out to change nothing.
    void commitOrDiscard();
    // Restores the state recorded by the last begin() and forgets it (on failure).
    void abort();

    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    std::string undoLabel() const { return canUndo() ? undo_.back().label : std::string(); }
    std::string redoLabel() const { return canRedo() ? redo_.back().label : std::string(); }
    bool undo();
    bool redo();
    void clear() { undo_.clear(); redo_.clear(); }

private:
    struct Entry {
        std::string label;
        Json state;
    };
    Document& doc_;
    std::size_t limit_;
    int depth_ = 0;  // nested begin() calls collapse into the outermost one
    std::vector<Entry> undo_, redo_;
};

// RAII helper: UndoTransaction t(stack, "Edit Box1"); ... mutate document ...
class UndoTransaction {
public:
    UndoTransaction(UndoStack& stack, const std::string& label)
        : stack_(stack), exceptions_(std::uncaught_exceptions()) {
        stack_.begin(label);
    }
    // A transaction left by an exception rolls the document back.
    ~UndoTransaction() {
        if (std::uncaught_exceptions() > exceptions_) stack_.abort();
        else stack_.commitOrDiscard();
    }
    UndoTransaction(const UndoTransaction&) = delete;
    UndoTransaction& operator=(const UndoTransaction&) = delete;

private:
    UndoStack& stack_;
    int exceptions_;
};

}  // namespace modeler::core
