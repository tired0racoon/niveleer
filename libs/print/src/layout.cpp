// SPDX-License-Identifier: MIT
#include "modeler/print/layout.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>

namespace modeler::print {

namespace {

constexpr int kLayoutVersion = 1;
constexpr std::size_t kMaxStale = 64;

double num(const Json& j, const char* key, double def) {
    if (!j.is_object() || !j.contains(key) || !j[key].is_number()) return def;
    const double v = j[key].get<double>();
    return std::isfinite(v) ? v : def;
}

bool flag(const Json& j, const char* key, bool def) {
    if (!j.is_object() || !j.contains(key) || !j[key].is_boolean()) return def;
    return j[key].get<bool>();
}

std::string str(const Json& j, const char* key) {
    if (!j.is_object() || !j.contains(key) || !j[key].is_string()) return {};
    return j[key].get<std::string>();
}

Json placementJson(const BodyPlacement& p) {
    Json j{{"plate", p.plate}, {"rest", toString(p.rest)}, {"rotation", p.rotationZ}, {"x", p.x},
           {"y", p.y},         {"placed", p.placed},       {"pinned", p.pinned},      {"excluded", p.excluded}};
    if (!p.restFace.empty()) j["face"] = p.restFace;
    if (!p.color.empty()) j["color"] = p.color;
    return j;
}

std::optional<BodyPlacement> placementFromJson(const std::string& id, const Json& j, RestMode defaultRest) {
    if (id.empty() || !j.is_object()) return std::nullopt;
    BodyPlacement p;
    p.bodyId = id;
    p.plate = std::max(0, static_cast<int>(std::lround(num(j, "plate", 0))));
    p.rest = restModeFromString(str(j, "rest")).value_or(defaultRest);
    p.restFace = str(j, "face");
    if (p.rest == RestMode::Face && p.restFace.empty()) p.rest = defaultRest;
    p.rotationZ = num(j, "rotation", 0);
    p.x = num(j, "x", 0);
    p.y = num(j, "y", 0);
    p.placed = flag(j, "placed", j.contains("x") && j.contains("y"));
    p.pinned = flag(j, "pinned", false);
    p.excluded = flag(j, "excluded", false);
    p.color = str(j, "color");
    return p;
}

}  // namespace

const char* toString(RestMode m) {
    switch (m) {
        case RestMode::AutoFlat: return "auto-flat";
        case RestMode::AutoOverhang: return "auto-overhang";
        case RestMode::Face: return "face";
        case RestMode::AsDesigned: return "as-designed";
    }
    return "auto-flat";
}

std::optional<RestMode> restModeFromString(const std::string& s) {
    if (s == "auto-flat" || s == "auto") return RestMode::AutoFlat;
    if (s == "auto-overhang") return RestMode::AutoOverhang;
    if (s == "face") return RestMode::Face;
    if (s == "as-designed") return RestMode::AsDesigned;
    return std::nullopt;
}

BodyPlacement* PrintLayout::find(const std::string& bodyId) {
    for (auto& b : bodies)
        if (b.bodyId == bodyId) return &b;
    return nullptr;
}

const BodyPlacement* PrintLayout::find(const std::string& bodyId) const {
    for (const auto& b : bodies)
        if (b.bodyId == bodyId) return &b;
    return nullptr;
}

int PrintLayout::plateCount() const {
    int n = 1;
    for (const auto& b : bodies)
        if (b.placed && !b.excluded) n = std::max(n, b.plate + 1);
    return n;
}

std::pair<std::string, std::string> splitFaceRef(const std::string& ref) {
    const auto bar = ref.find('|');
    if (bar == std::string::npos) return {std::string(), ref};
    return {ref.substr(0, bar), ref.substr(bar + 1)};
}

std::string makeFaceRef(const std::string& bodyId, const std::string& faceName) { return bodyId + "|" + faceName; }

Json toJson(const PrintLayout& layout) {
    Json bodies = Json::object();
    for (const auto& b : layout.bodies) bodies[b.bodyId] = placementJson(b);
    Json j{{"version", kLayoutVersion},
           {"printer", layout.printerId},
           {"material", layout.materialId},
           {"process", layout.processId},
           {"defaultRest", toString(layout.defaultRest)},
           {"spacing", layout.spacing},
           {"margin", layout.margin},
           {"overhangAngle", layout.overhangAngle},
           {"bodies", bodies},
           // Body order matters (it is the design's order); JSON objects do not keep it.
           {"order", Json::array()}};
    for (const auto& b : layout.bodies) j["order"].push_back(b.bodyId);
    if (!layout.stale.empty()) {
        Json stale = Json::array();
        for (const auto& b : layout.stale) {
            Json e = placementJson(b);
            e["id"] = b.bodyId;
            stale.push_back(e);
        }
        j["stale"] = stale;
    }
    return j;
}

PrintLayout layoutFromJson(const Json& j) {
    PrintLayout layout;
    if (!j.is_object()) return layout;
    layout.printerId = str(j, "printer");
    layout.materialId = str(j, "material");
    layout.processId = str(j, "process");
    layout.defaultRest = restModeFromString(str(j, "defaultRest")).value_or(RestMode::AutoFlat);
    if (layout.defaultRest == RestMode::Face) layout.defaultRest = RestMode::AutoFlat;
    layout.spacing = std::clamp(num(j, "spacing", layout.spacing), 0.0, 1000.0);
    layout.margin = std::clamp(num(j, "margin", layout.margin), 0.0, 1000.0);
    layout.overhangAngle = std::clamp(num(j, "overhangAngle", layout.overhangAngle), 0.0, 90.0);

    if (j.contains("bodies") && j["bodies"].is_object()) {
        const Json& bodies = j["bodies"];
        std::vector<std::string> order;
        if (j.contains("order") && j["order"].is_array())
            for (const auto& id : j["order"])
                if (id.is_string() && bodies.contains(id.get<std::string>()) &&
                    std::find(order.begin(), order.end(), id.get<std::string>()) == order.end())
                    order.push_back(id.get<std::string>());
        for (const auto& [id, _] : bodies.items())
            if (std::find(order.begin(), order.end(), id) == order.end()) order.push_back(id);
        for (const auto& id : order)
            if (auto p = placementFromJson(id, bodies[id], layout.defaultRest)) layout.bodies.push_back(*p);
    }
    if (j.contains("stale") && j["stale"].is_array())
        for (const auto& e : j["stale"])
            if (auto p = placementFromJson(str(e, "id"), e, layout.defaultRest)) layout.stale.push_back(*p);
    return layout;
}

PrintLayout readLayout(const core::Document& doc) { return layoutFromJson(doc.extra(kLayoutExtraKey)); }

void writeLayout(core::Document& doc, const PrintLayout& layout) {
    const Json j = toJson(layout);
    if (doc.extra(kLayoutExtraKey) != j) doc.setExtra(kLayoutExtraKey, j);
}

SyncReport syncLayout(PrintLayout& layout, const std::vector<kernel::Body>& bodies) {
    SyncReport report;
    std::map<std::string, BodyPlacement> current;
    std::vector<std::string> order;
    for (auto& b : layout.bodies)
        if (current.emplace(b.bodyId, b).second) order.push_back(b.bodyId);
    std::vector<BodyPlacement> next;
    next.reserve(bodies.size());
    for (const auto& body : bodies) {
        if (body.id.empty()) continue;
        if (std::any_of(next.begin(), next.end(), [&](const BodyPlacement& p) { return p.bodyId == body.id; })) continue;
        auto it = current.find(body.id);
        if (it != current.end()) {
            next.push_back(std::move(it->second));
            current.erase(it);
            continue;
        }
        auto st = std::find_if(layout.stale.begin(), layout.stale.end(),
                               [&](const BodyPlacement& p) { return p.bodyId == body.id; });
        if (st != layout.stale.end()) {
            next.push_back(*st);
            layout.stale.erase(st);
            report.restored.push_back(body.id);
            continue;
        }
        BodyPlacement p;
        p.bodyId = body.id;
        p.rest = layout.defaultRest;
        next.push_back(p);
        report.added.push_back(body.id);
    }
    // Whatever is left belongs to bodies that are gone. They go to the end of
    // the stale list in the order they had in the layout.
    for (const auto& id : order) {
        auto it = current.find(id);
        if (it == current.end()) continue;
        layout.stale.erase(std::remove_if(layout.stale.begin(), layout.stale.end(),
                                          [&](const BodyPlacement& s) { return s.bodyId == id; }),
                           layout.stale.end());
        layout.stale.push_back(std::move(it->second));
        current.erase(it);
        report.removed.push_back(id);
    }
    if (layout.stale.size() > kMaxStale)
        layout.stale.erase(layout.stale.begin(),
                           layout.stale.begin() + static_cast<std::ptrdiff_t>(layout.stale.size() - kMaxStale));
    layout.bodies = std::move(next);
    return report;
}

}  // namespace modeler::print
