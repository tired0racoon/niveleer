// SPDX-License-Identifier: MIT
#include "modeler/core/document.h"

#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace modeler::core {

namespace {

const char* kindToString(ValueKind k) {
    switch (k) {
        case ValueKind::Length: return "length";
        case ValueKind::Angle: return "angle";
        case ValueKind::Unitless: return "unitless";
    }
    return "unitless";
}

ValueKind kindFromString(const std::string& s) {
    if (s == "length") return ValueKind::Length;
    if (s == "angle") return ValueKind::Angle;
    if (s == "unitless") return ValueKind::Unitless;
    throw std::runtime_error("Unknown parameter kind '" + s + "'");
}

}  // namespace

// ----- Parameters -----

void Document::setParameter(const Parameter& p) {
    params_.set(p);
    markDirty(0);  // any feature may reference any parameter
}

bool Document::removeParameter(const std::string& name) {
    if (!params_.remove(name)) return false;
    markDirty(0);
    return true;
}

// ----- Timeline -----

std::optional<std::size_t> Document::indexOf(const std::string& featureId) const {
    for (std::size_t i = 0; i < features_.size(); ++i)
        if (features_[i].id == featureId) return i;
    return std::nullopt;
}

const FeatureRecord* Document::feature(const std::string& featureId) const {
    auto i = indexOf(featureId);
    return i ? &features_[*i] : nullptr;
}

std::size_t Document::requireIndex(const std::string& featureId) const {
    auto i = indexOf(featureId);
    if (!i) throw std::out_of_range("No feature with id '" + featureId + "'");
    return *i;
}

void Document::markDirty(std::size_t from) {
    firstDirty_ = std::min(firstDirty_, from);
    ++revision_;
}

std::string Document::uniqueFeatureName(const std::string& base) const {
    std::string b = base.empty() ? std::string("Feature") : base;
    b[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(b[0])));
    for (int n = 1;; ++n) {
        std::string candidate = b + std::to_string(n);
        bool used = std::any_of(features_.begin(), features_.end(),
                                [&](const FeatureRecord& f) { return f.name == candidate; });
        if (!used) return candidate;
    }
}

std::string Document::addFeature(const std::string& type, const Json& params, const std::string& name) {
    FeatureRecord f;
    f.id = "f" + std::to_string(nextId_++);
    f.type = type;
    f.name = name.empty() ? uniqueFeatureName(type) : name;
    f.params = params.is_null() ? Json::object() : params;
    const std::size_t at = marker_;
    features_.insert(features_.begin() + static_cast<std::ptrdiff_t>(at), std::move(f));
    ++marker_;
    markDirty(at);
    return features_[at].id;
}

void Document::setFeatureParams(const std::string& featureId, const Json& params) {
    std::size_t i = requireIndex(featureId);
    if (features_[i].params == params) return;
    features_[i].params = params;
    markDirty(i);
}

void Document::renameFeature(const std::string& featureId, const std::string& name) {
    std::size_t i = requireIndex(featureId);
    if (features_[i].name == name) return;
    features_[i].name = name;
    ++revision_;  // names are cosmetic; geometry is unaffected
}

void Document::setSuppressed(const std::string& featureId, bool suppressed) {
    std::size_t i = requireIndex(featureId);
    if (features_[i].suppressed == suppressed) return;
    features_[i].suppressed = suppressed;
    markDirty(i);
}

bool Document::removeFeature(const std::string& featureId) {
    auto idx = indexOf(featureId);
    if (!idx) return false;
    features_.erase(features_.begin() + static_cast<std::ptrdiff_t>(*idx));
    if (*idx < marker_) --marker_;
    markDirty(*idx);
    return true;
}

void Document::moveFeature(const std::string& featureId, std::size_t newIndex) {
    std::size_t from = requireIndex(featureId);
    if (newIndex >= features_.size()) newIndex = features_.size() - 1;
    if (from == newIndex) return;
    const bool active = from < marker_;
    FeatureRecord f = std::move(features_[from]);
    features_.erase(features_.begin() + static_cast<std::ptrdiff_t>(from));
    if (active) --marker_;
    features_.insert(features_.begin() + static_cast<std::ptrdiff_t>(newIndex), std::move(f));
    if (newIndex < marker_ || (active && newIndex == marker_)) ++marker_;
    markDirty(std::min(from, newIndex));
}

void Document::setMarker(std::size_t marker) {
    marker = std::min(marker, features_.size());
    if (marker == marker_) return;
    const std::size_t from = std::min(marker, marker_);
    marker_ = marker;
    markDirty(from);
}

// ----- Serialization -----

Json Document::toJson() const {
    Json params = Json::array();
    for (const auto& p : params_.all()) {
        Json jp = {{"name", p.name}, {"expression", p.expression}, {"kind", kindToString(p.kind)}};
        if (!p.comment.empty()) jp["comment"] = p.comment;
        params.push_back(std::move(jp));
    }
    Json feats = Json::array();
    for (const auto& f : features_) {
        Json jf = {{"id", f.id}, {"type", f.type}, {"name", f.name}, {"params", f.params}};
        if (f.suppressed) jf["suppressed"] = true;
        if (!f.plugin.empty()) jf["plugin"] = f.plugin;
        feats.push_back(std::move(jf));
    }
    return {{"format", "modeler-document"},
            {"version", kDocumentFormatVersion},
            {"parameters", std::move(params)},
            {"features", std::move(feats)},
            {"marker", marker_},
            {"nextId", nextId_},
            {"bodyNames", bodyNames_},
            {"extras", extras_}};
}

Document Document::fromJson(const Json& j) {
    try {
        if (j.value("format", std::string()) != "modeler-document")
            throw std::runtime_error("Not a Niveleer document");
        int version = j.at("version").get<int>();
        if (version > kDocumentFormatVersion)
            throw std::runtime_error("Document was saved by a newer version of Niveleer (format " +
                                     std::to_string(version) + ")");
        Document d;
        for (const auto& jp : j.value("parameters", Json::array())) {
            Parameter p;
            p.name = jp.at("name").get<std::string>();
            p.expression = jp.at("expression").get<std::string>();
            p.kind = kindFromString(jp.value("kind", std::string("length")));
            p.comment = jp.value("comment", std::string());
            d.params_.set(p);
        }
        std::uint64_t maxId = 0;
        for (const auto& jf : j.value("features", Json::array())) {
            FeatureRecord f;
            f.id = jf.at("id").get<std::string>();
            f.type = jf.at("type").get<std::string>();
            f.name = jf.value("name", f.id);
            f.params = jf.value("params", Json::object());
            f.suppressed = jf.value("suppressed", false);
            f.plugin = jf.value("plugin", std::string());
            if (d.indexOf(f.id)) throw std::runtime_error("Duplicate feature id '" + f.id + "'");
            if (f.id.size() > 1 && f.id[0] == 'f') {
                try {
                    maxId = std::max<std::uint64_t>(maxId, std::stoull(f.id.substr(1)));
                } catch (...) {
                }
            }
            d.features_.push_back(std::move(f));
        }
        if (j.contains("bodyNames")) d.bodyNames_ = j["bodyNames"].get<std::map<std::string, std::string>>();
        if (j.contains("extras") && j["extras"].is_object()) d.extras_ = j["extras"];
        d.marker_ = std::min<std::size_t>(j.value("marker", d.features_.size()), d.features_.size());
        d.nextId_ = std::max<std::uint64_t>(j.value("nextId", std::uint64_t{1}), maxId + 1);
        d.firstDirty_ = 0;
        return d;
    } catch (const Json::exception& e) {
        throw std::runtime_error(std::string("Malformed document: ") + e.what());
    } catch (const ExpressionError& e) {
        throw std::runtime_error(std::string("Malformed document parameter: ") + e.what());
    }
}

void Document::restore(const Document& other) {
    std::size_t firstDiff = 0;
    if (params_ == other.params_) {
        const std::size_t n = std::min(features_.size(), other.features_.size());
        while (firstDiff < n && features_[firstDiff] == other.features_[firstDiff]) ++firstDiff;
        firstDiff = std::min({firstDiff, marker_, other.marker_});
    }
    const std::size_t prevDirty = firstDirty_;
    params_ = other.params_;
    features_ = other.features_;
    marker_ = other.marker_;
    bodyNames_ = other.bodyNames_;
    extras_ = other.extras_;
    // The geometry cache is not part of undo snapshots (toJson): take what the
    // other document has, and keep ours for features it has with the same type
    // (undo, redo). A different design opened here drops the rest.
    {
        std::map<std::string, GeometrySlot> cache = other.geometryCache_;
        for (auto& [id, slot] : geometryCache_) {
            if (cache.count(id)) continue;
            const auto it = std::find_if(other.features_.begin(), other.features_.end(),
                                         [&](const FeatureRecord& f) { return f.id == id; });
            if (it != other.features_.end() && it->type == slot.type)
                cache.emplace(id, std::move(slot));
        }
        geometryCache_ = std::move(cache);
    }
    nextId_ = std::max(nextId_, other.nextId_);  // never reuse ids, even across undo
    firstDirty_ = std::min(prevDirty, firstDiff);
    ++revision_;
}

void Document::setBodyName(const std::string& bodyId, const std::string& name) {
    if (name.empty()) bodyNames_.erase(bodyId);
    else bodyNames_[bodyId] = name;
    ++revision_;  // names do not change geometry: nothing to recompute
}

Json Document::extra(const std::string& key) const {
    const auto it = extras_.find(key);
    return it == extras_.end() ? Json() : *it;
}

void Document::setExtra(const std::string& key, const Json& value) {
    if (value.is_null()) extras_.erase(key);
    else extras_[key] = value;
    ++revision_;  // nothing to recompute
}

// ----- Undo -----

void UndoStack::begin(const std::string& label) {
    if (depth_++ > 0) return;
    undo_.push_back({label, doc_.toJson(), ++lastId_});
}

void UndoStack::commitOrDiscard() {
    if (depth_ == 0 || --depth_ > 0) return;
    Json now = doc_.toJson();
    // nextId is bookkeeping, not user-visible state: ignore it when comparing.
    Json before = undo_.back().state;
    before.erase("nextId");
    now.erase("nextId");
    if (before == now) {
        undo_.pop_back();
        return;
    }
    redo_.clear();
    if (undo_.size() > limit_) undo_.erase(undo_.begin());
}

void UndoStack::abort() {
    if (depth_ == 0) return;
    depth_ = 0;
    Entry e = std::move(undo_.back());
    undo_.pop_back();
    doc_.restore(Document::fromJson(e.state));
}

int UndoStack::stepsAfter(std::uint64_t id) const {
    for (std::size_t i = undo_.size(); i-- > 0;)
        if (undo_[i].id == id) return static_cast<int>(undo_.size() - 1 - i);
    return -1;
}

bool UndoStack::isUndone(std::uint64_t id) const {
    for (const Entry& e : redo_)
        if (e.id == id) return true;
    return false;
}

bool UndoStack::undo() {
    if (undo_.empty() || depth_ > 0) return false;
    Entry e = std::move(undo_.back());
    undo_.pop_back();
    redo_.push_back({e.label, doc_.toJson(), e.id});
    doc_.restore(Document::fromJson(e.state));
    return true;
}

bool UndoStack::redo() {
    if (redo_.empty() || depth_ > 0) return false;
    Entry e = std::move(redo_.back());
    redo_.pop_back();
    undo_.push_back({e.label, doc_.toJson(), e.id});
    doc_.restore(Document::fromJson(e.state));
    return true;
}

}  // namespace modeler::core

namespace modeler::core {

void Document::setFeaturePlugin(const std::string& featureId, const std::string& plugin) {
    std::size_t i = requireIndex(featureId);
    if (features_[i].plugin == plugin) return;
    features_[i].plugin = plugin;
    ++revision_;  // saved with the design, but the geometry is unaffected
}

void Document::setCachedGeometry(const std::string& featureId, FeatureGeometry geometry) {
    GeometrySlot& slot = geometryCache_[featureId];
    if (const FeatureRecord* f = feature(featureId)) slot.type = f->type;
    slot.key = geometry.key;
    slot.data = std::make_shared<const FeatureGeometry>(std::move(geometry));
    slot.produce = nullptr;
}

void Document::setCachedGeometry(const std::string& featureId, std::uint64_t key, GeometryProducer produce) {
    GeometrySlot& slot = geometryCache_[featureId];
    if (const FeatureRecord* f = feature(featureId)) slot.type = f->type;
    slot.key = key;
    slot.data.reset();
    slot.produce = std::move(produce);
}

const FeatureGeometry* Document::cachedGeometry(const std::string& featureId) const {
    const auto it = geometryCache_.find(featureId);
    if (it == geometryCache_.end()) return nullptr;
    const GeometrySlot& slot = it->second;
    if (!slot.data && slot.produce) {
        GeometryProducer produce = std::move(slot.produce);
        slot.produce = nullptr;
        try {
            FeatureGeometry g = produce();
            g.key = slot.key;
            slot.data = std::make_shared<const FeatureGeometry>(std::move(g));
        } catch (const std::exception&) {
            slot.data.reset();
        }
    }
    return slot.data.get();
}

std::uint64_t Document::cachedGeometryKey(const std::string& featureId) const {
    const auto it = geometryCache_.find(featureId);
    return it == geometryCache_.end() ? 0 : it->second.key;
}

std::vector<std::string> Document::cachedGeometryIds() const {
    std::vector<std::string> out;
    for (const auto& [id, slot] : geometryCache_) out.push_back(id);
    return out;
}

void Document::clearCachedGeometry(const std::string& featureId) { geometryCache_.erase(featureId); }

}  // namespace modeler::core
