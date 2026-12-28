// SPDX-License-Identifier: MIT
#include "modeler/publish/bom.h"

#include "modeler/features/model.h"
#include "modeler/publish/license.h"
#include "util.h"

#if defined(MODELER_PUBLISH_HAS_PARTS)
#  include "modeler/generators/parts.h"
#endif

#include <algorithm>
#include <cctype>
#include <set>

namespace modeler::publish {

namespace {

// A parameter as plain text: choice values are stored as strings, sometimes quoted.
std::string param(const core::Json& params, const char* key, const std::string& def = {}) {
    if (!params.is_object() || !params.contains(key)) return def;
    const auto& v = params[key];
    std::string s;
    if (v.is_string()) s = v.get<std::string>();
    else if (v.is_boolean()) s = v.get<bool>() ? "true" : "false";
    else if (v.is_number()) s = v.dump();
    else return def;
    s = util::trim(s);
    if (s.size() >= 2 && (s.front() == '"' || s.front() == '\'') && s.back() == s.front()) s = s.substr(1, s.size() - 2);
    return s.empty() ? def : s;
}

bool paramFlag(const core::Json& params, const char* key, bool def) {
    const std::string s = util::lower(param(params, key));
    if (s.empty()) return def;
    return s == "true" || s == "1" || s == "yes";
}

std::string metric(const std::string& size) {
    if (size.empty() || util::lower(size) == "auto") return "M?";
    if (util::lower(size) == "custom") return "custom size";
    std::string s = size;
    if (s[0] == 'm') s[0] = 'M';
    return s;
}

bool isPartFeature(const std::string& type) {
#if defined(MODELER_PUBLISH_HAS_PARTS)
    return generators::parts::isPartType(type);
#else
    return type.rfind("part_", 0) == 0;
#endif
}

void addItem(std::vector<BomItem>& items, BomItem item) {
    for (auto& it : items)
        if (it.kind == item.kind && it.name == item.name && it.size == item.size && it.standard == item.standard) {
            it.quantity += item.quantity;
            for (const auto& f : item.featureIds)
                if (std::find(it.featureIds.begin(), it.featureIds.end(), f) == it.featureIds.end())
                    it.featureIds.push_back(f);
            return;
        }
    items.push_back(std::move(item));
}

std::string mdCell(std::string s) {
    for (auto pos = s.find('|'); pos != std::string::npos; pos = s.find('|', pos + 2)) s.replace(pos, 1, "\\|");
    return s;
}

std::string csvCell(const std::string& s) {
    if (s.find_first_of(",\"\n") == std::string::npos) return s;
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += '"';
        out += c;
    }
    return out + "\"";
}

}  // namespace

nlohmann::json toJson(const BomItem& item) {
    nlohmann::json j{{"kind", item.kind}, {"name", item.name}, {"quantity", item.quantity}};
    if (!item.standard.empty()) j["standard"] = item.standard;
    if (!item.size.empty()) j["size"] = item.size;
    if (!item.featureIds.empty()) j["features"] = item.featureIds;
    if (!item.note.empty()) j["note"] = item.note;
    return j;
}

bool partsPackageAvailable() {
#if defined(MODELER_PUBLISH_HAS_PARTS)
    return true;
#else
    return false;
#endif
}

namespace {
std::vector<BomItem> hardwareItems(const core::Document& doc, const features::Model* model) {
    std::vector<BomItem> items;
    const auto& features = doc.features();
    const std::size_t active = std::min(doc.marker(), features.size());
    for (std::size_t i = 0; i < active; ++i) {
        const auto& f = features[i];
        if (f.suppressed) continue;
        const auto& p = f.params;
        BomItem it;
        it.kind = "purchased";
        it.featureIds = {f.id};
        if (f.type == "insert_hole") {
            const std::string size = metric(param(p, "size", "M3"));
            it.name = "Heat-set threaded insert " + size;
            it.size = size;
            it.note = "brass, for melting into the printed hole";
        } else if (f.type == "nut_trap") {
            const std::string size = metric(param(p, "size", "M3"));
            it.name = "Hex nut " + size;
            it.standard = "ISO 4032";
            it.size = size;
        } else if (f.type == "bolt_hole") {
            const std::string size = metric(param(p, "size", "M3"));
            const std::string head = util::lower(param(p, "head", "none"));
            if (head == "counterbore") {
                it.name = "Socket head cap screw " + size;
                it.standard = "ISO 4762";
            } else if (head == "countersink") {
                it.name = "Countersunk screw " + size;
                it.standard = "ISO 10642";
            } else {
                it.name = "Screw " + size;
            }
            it.size = size + " x length to choose";
            it.note = "length depends on the parts it joins";
        } else if (f.type == "thread") {
            const std::string mode = util::lower(param(p, "mode", "external"));
            if (mode != "bolt" && mode != "rod") continue;
            const std::string size = metric(param(p, "size", "auto"));
            it.kind = "printed";
            it.name = mode == "bolt" ? "Printed bolt " + size : "Printed threaded rod " + size;
            it.size = size;
            it.note = "printed with the model, nothing to buy";
        } else if (isPartFeature(f.type)) {
#if defined(MODELER_PUBLISH_HAS_PARTS)
            const features::ModelState* state = model ? model->stateBefore(f.id) : nullptr;
            const auto info = state ? generators::parts::describe(f.type, p, *state)
                                    : generators::parts::describe(f.type, p);
            if (!info) continue;
            it.name = info->name;
            it.standard = info->standard;
            it.size = info->size;
            it.quantity = std::max(1, info->quantity);
#else
            (void)model;
            it.name = f.name.empty() ? f.type : f.name;
            it.note = "standard part (details need the parts package)";
#endif
        } else {
            continue;
        }
        addItem(items, std::move(it));
    }
    return items;
}
}  // namespace

std::vector<BomItem> hardwareBom(const core::Document& doc) { return hardwareItems(doc, nullptr); }

std::vector<BomItem> hardwareBom(const features::Model& model) {
    return hardwareItems(model.document(), &model);
}

BodySplit splitBodies(const features::Model& model) {
    BodySplit split;
    const auto& doc = model.document();
    // Bodies created by standard-part features are bought, not printed.
    std::set<std::string> purchased;
    for (const auto& f : doc.features()) {
        if (f.suppressed || !isPartFeature(f.type)) continue;
        const auto* before = model.stateBefore(f.id);
        const auto* after = model.stateAfter(f.id);
        if (!after) continue;
        for (const auto& b : after->bodies)
            if (!before || !before->find(b.id)) purchased.insert(b.id);
    }
    std::set<std::string> reference, noShare;
    for (const auto& e : readProvenance(doc)) {
        std::vector<std::string> ids;
        if (!e.bodyId.empty()) ids.push_back(e.bodyId);
        if (!e.featureId.empty()) {
            const auto* before = model.stateBefore(e.featureId);
            const auto* after = model.stateAfter(e.featureId);
            if (after)
                for (const auto& b : after->bodies)
                    if (!before || !before->find(b.id)) ids.push_back(b.id);
        }
        const bool ref = e.usage == "reference";
        const bool share = effectiveTerms(e).redistribution;
        for (const auto& id : ids) {
            if (ref) reference.insert(id);
            else if (!share) noShare.insert(id);
        }
    }
    for (const auto& b : model.bodies()) {
        std::string reason;
        if (!b.visible) reason = "hidden";
        else if (purchased.count(b.id)) reason = "purchased part";
        else if (reference.count(b.id)) reason = "reference only";
        else if (noShare.count(b.id)) reason = "no redistribution";
        else if (b.shape.IsNull() || kernel::massProperties(b).volume <= 1e-9) reason = "not solid";
        if (reason.empty()) split.printable.push_back(&b);
        else split.skipped.push_back({b.id, b.name, reason});
    }
    return split;
}

std::vector<BomItem> buildBom(const features::Model& model) {
    std::vector<BomItem> items;
    const auto split = splitBodies(model);
    const auto& names = model.document().bodyNames();
    for (const auto* b : split.printable) {
        BomItem it;
        it.kind = "printed";
        const auto n = names.find(b->id);
        it.name = n != names.end() && !n->second.empty() ? n->second : b->name;
        it.size = "";
        it.note = "body " + b->id;
        addItem(items, std::move(it));
    }
    for (auto& it : hardwareBom(model)) addItem(items, std::move(it));
    return items;
}

std::string bomMarkdown(const std::vector<BomItem>& items) {
    if (items.empty()) return "No parts.\n";
    std::string out = "| Qty | Part | Size | Standard | Type | Note |\n|---:|---|---|---|---|---|\n";
    for (const auto& it : items)
        out += "| " + std::to_string(it.quantity) + " | " + mdCell(it.name) + " | " + mdCell(it.size) + " | " +
               mdCell(it.standard) + " | " + it.kind + " | " + mdCell(it.note) + " |\n";
    return out;
}

std::string bomCsv(const std::vector<BomItem>& items) {
    std::string out = "quantity,name,size,standard,kind,note\n";
    for (const auto& it : items)
        out += std::to_string(it.quantity) + "," + csvCell(it.name) + "," + csvCell(it.size) + "," +
               csvCell(it.standard) + "," + it.kind + "," + csvCell(it.note) + "\n";
    return out;
}

}  // namespace modeler::publish
