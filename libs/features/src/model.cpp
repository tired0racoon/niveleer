// SPDX-License-Identifier: MIT
#include "modeler/features/model.h"

#include <algorithm>
#include <cstdio>
#include <deque>
#include <unordered_map>
#include <numbers>

namespace modeler::features {

// ----- ModelState -----

kernel::Body* ModelState::find(const std::string& bodyId) {
    auto it = std::find_if(bodies.begin(), bodies.end(), [&](const kernel::Body& b) { return b.id == bodyId; });
    return it == bodies.end() ? nullptr : &*it;
}

const kernel::Body* ModelState::find(const std::string& bodyId) const {
    return const_cast<ModelState*>(this)->find(bodyId);
}

const SketchObject* ModelState::sketch(const std::string& id) const {
    for (const auto& s : sketches)
        if (s.id == id) return &s;
    return nullptr;
}

const PlaneObject* ModelState::plane(const std::string& id) const {
    for (const auto& p : planes)
        if (p.id == id) return &p;
    return nullptr;
}

const AxisObject* ModelState::axis(const std::string& id) const {
    for (const auto& a : axes)
        if (a.id == id) return &a;
    return nullptr;
}

const PointObject* ModelState::point(const std::string& id) const {
    for (const auto& p : points)
        if (p.id == id) return &p;
    return nullptr;
}

void ModelState::add(kernel::Body body) {
    if (find(body.id)) throw FeatureError("Body id '" + body.id + "' already exists");
    if (body.name.empty()) body.name = "Body" + std::to_string(nextBodyNumber++);
    bodies.push_back(std::move(body));
}

void ModelState::replace(const kernel::Body& body) {
    kernel::Body* b = find(body.id);
    if (!b) throw FeatureError("Body id '" + body.id + "' does not exist");
    *b = body;
}

void ModelState::remove(const std::string& bodyId) {
    std::erase_if(bodies, [&](const kernel::Body& b) { return b.id == bodyId; });
}

// ----- FeatureContext -----

bool FeatureContext::has(const std::string& key) const {
    return record_.params.is_object() && record_.params.contains(key) && !record_.params[key].is_null();
}

const Json& FeatureContext::require(const std::string& key) const {
    if (!has(key)) throw FeatureError("Missing input '" + key + "'");
    return record_.params[key];
}

double FeatureContext::eval(const Json& v, core::ValueKind kind, const std::string& key) const {
    try {
        if (v.is_number()) {
            double d = v.get<double>();
            return kind == core::ValueKind::Angle ? d * std::numbers::pi / 180.0 : d;
        }
        if (v.is_string()) return core::evaluateExpression(v.get<std::string>(), kind, resolve_);
    } catch (const core::ExpressionError& e) {
        throw FeatureError("Input '" + key + "': " + e.what());
    }
    throw FeatureError("Input '" + key + "' must be a number or an expression");
}

double FeatureContext::length(const std::string& key) const {
    return eval(require(key), core::ValueKind::Length, key);
}

double FeatureContext::length(const std::string& key, double fallback) const {
    return has(key) ? length(key) : fallback;
}

double FeatureContext::angle(const std::string& key) const { return eval(require(key), core::ValueKind::Angle, key); }

double FeatureContext::number(const std::string& key) const {
    return eval(require(key), core::ValueKind::Unitless, key);
}

kernel::Vec3 FeatureContext::point(const std::string& key, kernel::Vec3 fallback) const {
    if (!has(key)) return fallback;
    const Json& v = require(key);
    if (!v.is_array() || v.size() != 3) throw FeatureError("Input '" + key + "' must be [x, y, z]");
    return {eval(v[0], core::ValueKind::Length, key), eval(v[1], core::ValueKind::Length, key),
            eval(v[2], core::ValueKind::Length, key)};
}

kernel::Vec3 FeatureContext::direction(const std::string& key, kernel::Vec3 fallback) const {
    if (!has(key)) return fallback;
    const Json& v = require(key);
    if (!v.is_array() || v.size() != 3) throw FeatureError("Input '" + key + "' must be [x, y, z]");
    return {eval(v[0], core::ValueKind::Unitless, key), eval(v[1], core::ValueKind::Unitless, key),
            eval(v[2], core::ValueKind::Unitless, key)};
}

std::string FeatureContext::string(const std::string& key, const std::string& fallback) const {
    if (!has(key)) return fallback;
    const Json& v = require(key);
    if (!v.is_string()) throw FeatureError("Input '" + key + "' must be a string");
    return v.get<std::string>();
}

bool FeatureContext::flag(const std::string& key, bool fallback) const {
    if (!has(key)) return fallback;
    const Json& v = record_.params[key];
    if (v.is_boolean()) return v.get<bool>();
    if (v.is_string()) return v.get<std::string>() == "true";
    if (v.is_number()) return v.get<double>() != 0;
    return fallback;
}

std::optional<double> FeatureContext::evaluate(const std::string& text, core::ValueKind kind, std::string& error) const {
    try {
        return core::evaluateExpression(text, kind, resolve_);
    } catch (const std::exception& e) {
        error = e.what();
        return std::nullopt;
    }
}

std::vector<std::string> FeatureContext::strings(const std::string& key) const {
    const Json& v = require(key);
    if (v.is_string()) return {v.get<std::string>()};
    if (!v.is_array()) throw FeatureError("Input '" + key + "' must be a list");
    std::vector<std::string> out;
    for (const auto& e : v) {
        if (!e.is_string()) throw FeatureError("Input '" + key + "' must be a list of strings");
        out.push_back(e.get<std::string>());
    }
    return out;
}

std::vector<std::string> FeatureContext::bodyIds(const std::string& key) const {
    std::vector<std::string> out;
    for (const auto& id : strings(key)) {
        if (id.size() > 2 && id.compare(id.size() - 2, 2, ".*") == 0) {
            const std::string prefix = id.substr(0, id.size() - 1);  // "f5."
            for (const auto& b : state_.bodies)
                if (b.id.compare(0, prefix.size(), prefix) == 0) out.push_back(b.id);
        } else {
            out.push_back(id);
        }
    }
    return out;
}

kernel::Body& FeatureContext::body(const std::string& key) {
    std::string id = string(key);
    if (id.empty()) throw FeatureError("Missing input '" + key + "'");
    kernel::Body* b = state_.find(id);
    if (!b) throw FeatureError("Body '" + id + "' referenced by '" + key + "' no longer exists");
    return *b;
}

// ----- FeatureRegistry -----

void FeatureRegistry::add(std::unique_ptr<FeatureType> type) {
    std::string key = type->type();
    types_[key] = std::move(type);
}

const FeatureType* FeatureRegistry::find(const std::string& type) const {
    auto it = types_.find(type);
    return it == types_.end() ? nullptr : it->second.get();
}

std::vector<std::string> FeatureRegistry::types() const {
    std::vector<std::string> out;
    for (const auto& [k, v] : types_) out.push_back(k);
    return out;
}

FeatureRegistry FeatureRegistry::withBuiltins() {
    FeatureRegistry r;
    registerBuiltinFeatures(r);
    return r;
}

// ----- Model -----

struct Model::Cache {
    struct Entry {
        ModelState state;
        FeatureStatus status;
    };
    std::unordered_map<std::uint64_t, Entry> entries;
    std::deque<std::uint64_t> order;  // oldest first
    std::size_t capacity = 600;  // several designs and versions opened in one session
    void put(std::uint64_t key, const ModelState& s, const FeatureStatus& st) {
        if (entries.count(key)) return;
        entries.emplace(key, Entry{s, st});
        order.push_back(key);
        while (order.size() > capacity) {
            entries.erase(order.front());
            order.pop_front();
        }
    }
};

namespace {
std::uint64_t mix(std::uint64_t h, const std::string& s) {
    // FNV-1a over the bytes, then a final avalanche.
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
    h ^= h >> 29;
    return h * 0xbf58476d1ce4e5b9ull;
}
}  // namespace

Model::Model(core::Document& doc, const FeatureRegistry& registry)
    : doc_(doc), registry_(registry), cache_(std::make_shared<Cache>()) {}

Model::Model(core::Document& doc, const Model& seed)
    : doc_(doc), registry_(seed.registry_), states_(seed.states_), status_(seed.status_), keys_(seed.keys_),
      cache_(seed.cache_) {}

void Model::recomputeAll() {
    states_.clear();
    keys_.clear();
    cache_ = std::make_shared<Cache>();  // the registry may have changed
    recompute();
}

void Model::recompute() {
    const auto& features = doc_.features();
    const std::size_t marker = doc_.marker();
    const std::size_t start = std::min({doc_.firstDirty(), states_.size(), marker});
    states_.resize(start);
    keys_.resize(std::min(start, keys_.size()));
    states_.reserve(marker);  // `base` below references an element; no reallocation

    std::map<std::string, FeatureStatus> status;
    for (std::size_t i = 0; i < start; ++i)
        if (auto it = status_.find(features[i].id); it != status_.end()) status[features[i].id] = it->second;

    const auto paramValues = doc_.parameters().evaluate();
    const core::SymbolResolver resolve = core::makeResolver(paramValues);

    lastCount_ = 0;
    lastCached_ = 0;
    std::uint64_t paramsKey = 1469598103934665603ull;
    for (const auto& [name, pv] : paramValues) {
        char buf[40] = "-";
        if (pv.value) std::snprintf(buf, sizeof buf, "%.17g", pv.value->value);
        paramsKey = mix(mix(paramsKey, name), buf + pv.error);
    }
    for (std::size_t i = start; i < marker; ++i) {
        const core::FeatureRecord& rec = features[i];
        const ModelState& base = i == 0 ? empty_ : states_[i - 1];
        // Key 0: the chain is broken (no key for the previous result), no caching.
        const std::uint64_t prev = i == 0 ? paramsKey : (keys_.size() >= i ? keys_[i - 1] : 0);
        std::uint64_t key = 0;
        if (prev != 0) {
            key = mix(mix(mix(prev, rec.id), rec.type), rec.params.dump() + (rec.suppressed ? "S" : "A"));
            if (key == 0) key = 1;
        }
        if (auto hit = key ? cache_->entries.find(key) : cache_->entries.end(); hit != cache_->entries.end()) {
            states_.push_back(hit->second.state);
            status[rec.id] = hit->second.status;
            keys_.push_back(key);
            ++lastCached_;
            continue;
        }
        FeatureStatus st;
        if (rec.suppressed) {
            st.health = FeatureHealth::Suppressed;
            states_.push_back(base);
        } else if (const FeatureType* type = registry_.find(rec.type); !type) {
            st = {FeatureHealth::Error, "Unknown feature type '" + rec.type + "' (is a plugin missing?)", {}};
            states_.push_back(base);
        } else {
            ModelState next = base;  // bodies share OCCT geometry, copying is cheap
            FeatureContext ctx(rec, next, resolve);
            try {
                (void)kernel::takeNameRepairs();
                type->execute(ctx);
                if (!ctx.warnings().empty()) st = {FeatureHealth::Warning, ctx.warnings().front(), {}};
                auto repairs = kernel::takeNameRepairs();
                std::sort(repairs.begin(), repairs.end());
                repairs.erase(std::unique(repairs.begin(), repairs.end()), repairs.end());
                if (!repairs.empty()) {
                    st.health = FeatureHealth::Warning;
                    std::string m = "Reference '" + repairs.front().first + "' changed; using '" +
                                    repairs.front().second + "'";
                    if (repairs.size() > 1) m += " (and " + std::to_string(repairs.size() - 1) + " more)";
                    st.message = m;
                    st.repairs = std::move(repairs);
                }
                states_.push_back(std::move(next));
            } catch (const std::exception& e) {
                (void)kernel::takeNameRepairs();
                st = {FeatureHealth::Error, e.what(), {}};
                states_.push_back(base);
            }
            ++lastCount_;
        }
        status[rec.id] = st;
        if (key) cache_->put(key, states_.back(), st);
        keys_.resize(i);  // keeps keys_ aligned with states_ even after a broken chain
        keys_.push_back(key);
    }
    for (std::size_t i = marker; i < features.size(); ++i) status[features[i].id] = {FeatureHealth::RolledBack, {}, {}};
    status_ = std::move(status);
    // Names the user gave to bodies.
    if (!states_.empty())
        for (auto& b : states_.back().bodies)
            if (auto it = doc_.bodyNames().find(b.id); it != doc_.bodyNames().end()) b.name = it->second;
    doc_.clearDirty();
}

const std::vector<kernel::Body>& Model::bodies() const {
    return states_.empty() ? empty_.bodies : states_.back().bodies;
}

const std::vector<SketchObject>& Model::sketches() const {
    return states_.empty() ? empty_.sketches : states_.back().sketches;
}

const std::vector<PlaneObject>& Model::planes() const {
    return states_.empty() ? empty_.planes : states_.back().planes;
}

const std::vector<AxisObject>& Model::axes() const {
    return states_.empty() ? empty_.axes : states_.back().axes;
}

const std::vector<PointObject>& Model::points() const {
    return states_.empty() ? empty_.points : states_.back().points;
}

const SketchObject* Model::sketch(const std::string& id) const {
    for (const auto& s : sketches())
        if (s.id == id) return &s;
    return nullptr;
}

const ModelState* Model::stateAfter(const std::string& featureId) const {
    auto idx = doc_.indexOf(featureId);
    if (!idx || *idx >= states_.size()) return nullptr;
    return &states_[*idx];
}

const ModelState* Model::stateBefore(const std::string& featureId) const {
    auto idx = doc_.indexOf(featureId);
    if (!idx) return nullptr;
    if (*idx == 0) return &empty_;
    if (*idx - 1 >= states_.size()) return states_.empty() ? &empty_ : &states_.back();
    return &states_[*idx - 1];
}

const kernel::Body* Model::body(const std::string& id) const {
    const auto& b = bodies();
    auto it = std::find_if(b.begin(), b.end(), [&](const kernel::Body& x) { return x.id == id; });
    return it == b.end() ? nullptr : &*it;
}

FeatureStatus Model::status(const std::string& featureId) const {
    auto it = status_.find(featureId);
    return it == status_.end() ? FeatureStatus{} : it->second;
}

bool Model::hasErrors() const {
    return std::any_of(status_.begin(), status_.end(),
                       [](const auto& kv) { return kv.second.health == FeatureHealth::Error; });
}

}  // namespace modeler::features

namespace modeler::features {

std::vector<std::pair<std::string, std::vector<std::string>>> FeatureContext::refsByBody(const std::string& key,
                                                                                         const std::string& bodyKey) const {
    std::vector<std::pair<std::string, std::vector<std::string>>> out;
    auto slot = [&](const std::string& body) -> std::vector<std::string>& {
        for (auto& [b, names] : out)
            if (b == body) return names;
        out.push_back({body, {}});
        return out.back().second;
    };
    const std::string fallback = has(bodyKey) ? string(bodyKey) : std::string();
    if (has(key)) {
        for (const auto& ref : strings(key)) {
            // Body ids never contain ":", face names always do (edge names join
            // two face names with "|").
            const auto bar = ref.find('|');
            if (bar == std::string::npos || ref.substr(0, bar).find(':') != std::string::npos) {
                if (fallback.empty()) throw FeatureError("'" + ref + "' does not say which body it belongs to");
                slot(fallback).push_back(ref);
            } else {
                slot(ref.substr(0, bar)).push_back(ref.substr(bar + 1));
            }
        }
    }
    if (out.empty() && !fallback.empty()) out.push_back({fallback, {}});
    for (const auto& [b, names] : out)
        if (!state_.find(b)) throw FeatureError("Body '" + b + "' no longer exists");
    return out;
}

nlohmann::json applyRepairs(const nlohmann::json& params,
                            const std::vector<std::pair<std::string, std::string>>& repairs) {
    if (params.is_string()) {
        const std::string s = params.get<std::string>();
        for (const auto& [from, to] : repairs) {
            if (s == from) return to;
            if (s.size() > from.size() + 1 && s.compare(s.size() - from.size(), from.size(), from) == 0 &&
                s[s.size() - from.size() - 1] == '|') {
                // "<body>|<name>": the body prefix has no ':' (names do).
                const std::string prefix = s.substr(0, s.size() - from.size() - 1);
                if (prefix.find(':') == std::string::npos) return prefix + "|" + to;
            }
        }
        return params;
    }
    if (params.is_array()) {
        nlohmann::json out = nlohmann::json::array();
        for (const auto& v : params) out.push_back(applyRepairs(v, repairs));
        return out;
    }
    if (params.is_object()) {
        nlohmann::json out = nlohmann::json::object();
        for (auto it = params.begin(); it != params.end(); ++it) out[it.key()] = applyRepairs(it.value(), repairs);
        return out;
    }
    return params;
}

}  // namespace modeler::features
