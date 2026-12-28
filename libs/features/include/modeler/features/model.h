// Feature types, the feature registry and the recompute engine that turns a
// core::Document timeline into bodies.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/document.h"
#include "modeler/kernel/kernel.h"
#include "modeler/sketch/sketch.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace modeler::features {

using core::Json;

// A solved sketch in the model.
struct SketchObject {
    std::string id;    // the sketch feature id
    std::string name;  // the feature name, e.g. "Sketch1"
    kernel::Frame frame;
    sketch::Sketch sketch;  // solved positions
    sketch::SketchShapes shapes;
    sketch::SolveResult solve;
};

// A construction plane (sketch plane, mirror plane, ...).
struct PlaneObject {
    std::string id;
    std::string name;
    kernel::Frame frame;
};

// A construction axis (revolve axis, circular pattern axis, ...).
struct AxisObject {
    std::string id;
    std::string name;
    kernel::Vec3 origin, direction;
};

// A construction point.
struct PointObject {
    std::string id;
    std::string name;
    kernel::Vec3 position;
};

// Geometry after some prefix of the timeline.
struct ModelState {
    std::vector<kernel::Body> bodies;
    std::vector<SketchObject> sketches;
    std::vector<PlaneObject> planes;
    std::vector<AxisObject> axes;
    std::vector<PointObject> points;
    int nextBodyNumber = 1;  // for user-visible names "Body1", "Body2", ...

    const SketchObject* sketch(const std::string& id) const;
    const PlaneObject* plane(const std::string& id) const;
    const AxisObject* axis(const std::string& id) const;
    const PointObject* point(const std::string& id) const;

    kernel::Body* find(const std::string& bodyId);
    const kernel::Body* find(const std::string& bodyId) const;
    void add(kernel::Body body);  // assigns a name if empty
    void replace(const kernel::Body& body);
    void remove(const std::string& bodyId);
};

enum class FeatureHealth { Ok, Warning, Error, Suppressed, RolledBack };

struct FeatureStatus {
    FeatureHealth health = FeatureHealth::Ok;
    std::string message;
    // References that no longer matched exactly and were resolved by the
    // fallback (old name, name used). applyRepairs writes them into params.
    std::vector<std::pair<std::string, std::string>> repairs;
    // Set when the feature's type is not registered: the id of the plugin the
    // design needs (FeatureRecord::plugin), or the feature type when the record
    // does not name one. Health is Warning when the saved geometry is shown,
    // Error when there is none.
    std::string missingPlugin;
    // False when the feature cannot be edited (its type is not registered).
    bool editable = true;
};

// Feature parameters with repaired references: every string equal to an old
// name, or ending in "|" + old name (body-prefixed refs), gets the new name.
nlohmann::json applyRepairs(const nlohmann::json& params,
                            const std::vector<std::pair<std::string, std::string>>& repairs);

class FeatureError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// What a feature sees while it executes.
class FeatureContext {
public:
    FeatureContext(const core::FeatureRecord& record, ModelState& state, const core::SymbolResolver& resolve)
        : record_(record), state_(state), resolve_(resolve) {}

    const core::FeatureRecord& record() const { return record_; }
    const std::string& featureId() const { return record_.id; }
    ModelState& state() { return state_; }

    // Parameter accessors: values are expressions ("10 mm", "width/2") or numbers.
    bool has(const std::string& key) const;
    double length(const std::string& key) const;
    double length(const std::string& key, double fallback) const;
    double angle(const std::string& key) const;
    double number(const std::string& key) const;
    kernel::Vec3 point(const std::string& key, kernel::Vec3 fallback = {}) const;  // [x, y, z] of lengths
    kernel::Vec3 direction(const std::string& key, kernel::Vec3 fallback) const;   // [x, y, z] unitless
    std::string string(const std::string& key, const std::string& fallback = {}) const;
    bool flag(const std::string& key, bool fallback = false) const;
    // Evaluates an expression with the document parameters; nullopt and `error` on failure.
    std::optional<double> evaluate(const std::string& text, core::ValueKind kind, std::string& error) const;
    std::vector<std::string> strings(const std::string& key) const;
    // Body ids of a list input; "f5.*" stands for every body feature f5 made
    // ("f5.b1", "f5.b2", ...), so a cut follows a pattern whose count changes.
    std::vector<std::string> bodyIds(const std::string& key) const;
    kernel::Body& body(const std::string& key);  // body referenced by id in params[key]
    // Sub-shape names grouped by body. Entries are "<bodyId>|<name>", or a bare
    // name that belongs to the body in params[bodyKey] (older documents). An
    // empty list gives the body of bodyKey with no names, when it is set.
    std::vector<std::pair<std::string, std::vector<std::string>>> refsByBody(const std::string& key,
                                                                             const std::string& bodyKey = "body") const;

    void warn(const std::string& message) { warnings_.push_back(message); }
    const std::vector<std::string>& warnings() const { return warnings_; }

private:
    const Json& require(const std::string& key) const;
    double eval(const Json& v, core::ValueKind kind, const std::string& key) const;

    const core::FeatureRecord& record_;
    ModelState& state_;
    const core::SymbolResolver& resolve_;
    std::vector<std::string> warnings_;
};

class FeatureType {
public:
    virtual ~FeatureType() = default;
    virtual std::string type() const = 0;         // registry key
    virtual std::string displayName() const = 0;  // English; UI translates
    // Modifies ctx.state(). Throw FeatureError / kernel::KernelError on failure;
    // the state is then left as it was before the feature.
    virtual void execute(FeatureContext& ctx) const = 0;
};

class FeatureRegistry {
public:
    void add(std::unique_ptr<FeatureType> type);  // replaces a type with the same key
    // A type owned elsewhere: a plugin (`plugin` = its id) keeps the object alive
    // until it is removed again. Replaces a type with the same key.
    void addExternal(const FeatureType* type, const std::string& plugin);
    // Removes a type (built-in or external). False when there is none.
    bool remove(const std::string& type);
    const FeatureType* find(const std::string& type) const;
    std::vector<std::string> types() const;
    // Id of the plugin that registered the type; empty for built-in and unknown types.
    std::string pluginOf(const std::string& type) const;

    // Registry with all built-in features.
    static FeatureRegistry withBuiltins();

private:
    struct Entry {
        std::unique_ptr<FeatureType> owned;  // built-in types
        const FeatureType* type = nullptr;
        std::string plugin;
    };
    std::map<std::string, Entry> types_;
};

void registerBuiltinFeatures(FeatureRegistry& registry);

// Adds a feature of a registered type at the rollback marker, remembering the
// plugin that provides the type (FeatureRecord::plugin). Use it for every
// feature created from a command. Returns the new feature id.
std::string addRegisteredFeature(core::Document& doc, const FeatureRegistry& registry, const std::string& type,
                                 const Json& params, const std::string& name = {});

// Plane references used by sketches, construction planes and mirrors:
// "XY", "XZ", "YZ" (origin planes), a construction plane id, or
// "<bodyId>|<faceName>" for a planar face. Throws FeatureError.
kernel::Frame resolvePlane(const std::string& ref, const ModelState& state);
// Axis references: "X", "Y", "Z", a construction axis id, a straight sketch
// line "<sketchId>|<curveId>", or "<bodyId>|<name>" of a straight or circular
// edge or a revolved face. Returns origin and direction; throws FeatureError.
std::pair<kernel::Vec3, kernel::Vec3> resolveAxis(const std::string& ref, const ModelState& state);
// Point references: a construction point id, or a sketch curve / body edge /
// body face (see kernel::pointOfShape). Throws FeatureError.
kernel::Vec3 resolvePoint(const std::string& ref, const ModelState& state);
// The shape behind a sketch curve or a body edge/face reference; null if none.
TopoDS_Shape resolveSubShape(const std::string& ref, const ModelState& state);

// Recompute engine. Keeps the geometry state after every active feature, so an
// edit at index k recomputes only features k..marker-1.
//
// Plugin features: the model records the plugin on the feature (FeatureRecord::
// plugin) and keeps each result in the document's geometry cache, which is saved
// with the design. When a feature's type is not registered, the cached result is
// used instead (status Warning, missingPlugin set, not editable) and the features
// after it compute as usual; without a cached result the feature is an Error and
// the features after it compute from the state before it.
class Model {
public:
    Model(core::Document& doc, const FeatureRegistry& registry);
    // Starts from the computed states of `seed`, which must have computed a
    // document whose features match `doc` up to doc.firstDirty(). Used for
    // previews: a scratch copy of the document recomputes only what changed,
    // and unchanged bodies keep sharing their shapes with `seed`.
    Model(core::Document& doc, const Model& seed);

    // Recomputes from doc.firstDirty() up to the marker and clears the dirty flag.
    void recompute();
    // Forces recomputing everything (e.g. after the registry changed).
    void recomputeAll();
    // Recomputes everything after feature types were added or removed (a plugin
    // switched on or off) but keeps the result cache: features whose type is
    // still there are not computed again. Use recomputeAll() when a type was
    // replaced by a different implementation (another version of a plugin).
    void recomputeTypesChanged();

    const std::vector<kernel::Body>& bodies() const;
    // Geometry after the last computed feature.
    const ModelState& current() const { return states_.empty() ? empty_ : states_.back(); }
    const std::vector<SketchObject>& sketches() const;
    const std::vector<PlaneObject>& planes() const;
    const std::vector<AxisObject>& axes() const;
    const std::vector<PointObject>& points() const;
    const SketchObject* sketch(const std::string& id) const;
    // The state after the feature with this id (null when it is not computed).
    const ModelState* stateAfter(const std::string& featureId) const;
    // The state before the feature with this id (empty state for the first).
    const ModelState* stateBefore(const std::string& featureId) const;
    const kernel::Body* body(const std::string& id) const;
    FeatureStatus status(const std::string& featureId) const;
    // False for a feature whose type is not registered (a missing plugin): it is
    // shown from the saved geometry, or as an error, and cannot be edited.
    bool isEditable(const std::string& featureId) const;
    bool hasErrors() const;
    std::size_t lastRecomputedCount() const { return lastCount_; }
    // Features taken from the result cache in the last recompute.
    std::size_t lastCachedCount() const { return lastCached_; }

    core::Document& document() { return doc_; }
    const core::Document& document() const { return doc_; }

private:
    core::Document& doc_;
    const FeatureRegistry& registry_;
    std::vector<ModelState> states_;  // states_[i] = after feature i
    std::map<std::string, FeatureStatus> status_;
    std::map<std::string, std::string> automaticNames_;  // bodies of states_.back() the user renamed
    ModelState empty_;
    std::size_t lastCount_ = 0;
    std::size_t lastCached_ = 0;

    // Results by a hash of everything they depend on: the previous result's
    // key, the feature record and the parameter values. Undo, redo, edits
    // that come back to an earlier value and accepting a previewed command
    // reuse results instead of recomputing. Shared with preview models.
    struct Cache;
    std::vector<std::uint64_t> keys_;  // keys_[i] = key of states_[i]
    std::shared_ptr<Cache> cache_;
};

}  // namespace modeler::features
