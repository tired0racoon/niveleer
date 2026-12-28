// SPDX-License-Identifier: MIT
#include "modeler/publish/metadata.h"

#include "modeler/features/model.h"
#include "modeler/print/layout.h"
#include "modeler/print/profiles.h"
#include "modeler/publish/bom.h"
#include "modeler/publish/license.h"
#include "util.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace modeler::publish {

namespace fs = std::filesystem;

Json toJson(const PrintSettings& p) {
    Json j{{"material", p.material},  {"layerHeight", p.layerHeight}, {"perimeters", p.perimeters},
           {"infill", p.infill},      {"supports", p.supports},       {"nozzle", p.nozzle}};
    if (!p.supportsWhere.empty()) j["supportsWhere"] = p.supportsWhere;
    if (!p.printer.empty()) j["printer"] = p.printer;
    if (!p.orientation.empty()) j["orientation"] = p.orientation;
    if (!p.notes.empty()) j["notes"] = p.notes;
    return j;
}

PrintSettings printSettingsFromJson(const Json& j) {
    PrintSettings p;
    if (!j.is_object()) return p;
    p.material = util::str(j, "material", p.material);
    p.layerHeight = util::num(j, "layerHeight", p.layerHeight);
    p.perimeters = util::integer(j, "perimeters", p.perimeters);
    p.infill = util::num(j, "infill", p.infill);
    p.supports = util::flag(j, "supports", p.supports);
    p.supportsWhere = util::str(j, "supportsWhere");
    p.nozzle = util::num(j, "nozzle", p.nozzle);
    p.printer = util::str(j, "printer");
    p.orientation = util::str(j, "orientation");
    p.notes = util::str(j, "notes");
    return p;
}

Json toJson(const Listing& l) {
    Json j = Json::object();
    j["title"] = l.title;
    j["summary"] = l.summary;
    j["description"] = l.description;
    j["tags"] = l.tags;
    j["category"] = l.category;
    j["license"] = l.license;
    j["author"] = l.author;
    j["print"] = toJson(l.print);
    Json vars = Json::array();
    for (const auto& v : l.variants) {
        Json vj{{"name", v.name}, {"parameters", v.parameters}};
        if (!v.note.empty()) vj["note"] = v.note;
        vars.push_back(vj);
    }
    j["variants"] = vars;
    j["photos"] = l.photos;
    j["assemblyNotes"] = l.assemblyNotes;
    j["aiAssisted"] = l.aiAssisted;
    j["paid"] = l.paid;
    if (l.paid || l.price != 0) j["price"] = l.price;
    if (!l.currency.empty()) j["currency"] = l.currency;
    if (!l.siteCategories.empty()) j["siteCategories"] = l.siteCategories;
    return j;
}

Listing listingFromJson(const Json& j) {
    Listing l;
    if (!j.is_object()) return l;
    l.title = util::str(j, "title");
    l.summary = util::str(j, "summary");
    l.description = util::str(j, "description");
    l.tags = util::strings(j, "tags");
    l.category = util::str(j, "category");
    l.license = util::str(j, "license");
    l.author = util::str(j, "author");
    if (j.contains("print")) l.print = printSettingsFromJson(j["print"]);
    if (j.contains("variants") && j["variants"].is_array())
        for (const auto& vj : j["variants"]) {
            Variant v;
            v.name = util::str(vj, "name");
            v.note = util::str(vj, "note");
            if (vj.contains("parameters") && vj["parameters"].is_object())
                for (const auto& [k, val] : vj["parameters"].items())
                    v.parameters[k] = val.is_string() ? val.get<std::string>() : val.dump();
            if (!v.name.empty()) l.variants.push_back(v);
        }
    l.photos = util::strings(j, "photos");
    l.assemblyNotes = util::str(j, "assemblyNotes");
    l.aiAssisted = util::flag(j, "aiAssisted", false);
    l.paid = util::flag(j, "paid", false);
    l.price = util::num(j, "price", 0);
    l.currency = util::str(j, "currency");
    if (j.contains("siteCategories") && j["siteCategories"].is_object())
        for (const auto& [k, val] : j["siteCategories"].items())
            if (val.is_string()) l.siteCategories[k] = val.get<std::string>();
    return l;
}

Listing readListing(const core::Document& doc) { return listingFromJson(doc.extra("publish")); }

void writeListing(core::Document& doc, const Listing& listing) { doc.setExtra("publish", toJson(listing)); }

bool hasListing(const core::Document& doc) { return doc.extra("publish").is_object(); }

const std::vector<std::pair<std::string, std::string>>& genericCategories() {
    static const std::vector<std::pair<std::string, std::string>> list = {
        {"tools", "Tools and workshop"},
        {"organizers", "Storage and organizers"},
        {"household", "Household"},
        {"kitchen", "Kitchen"},
        {"mechanical", "Mechanical parts"},
        {"replacement", "Replacement and spare parts"},
        {"electronics", "Electronics enclosures and mounts"},
        {"printer-parts", "3D printer parts and upgrades"},
        {"garden", "Garden and outdoor"},
        {"automotive", "Automotive"},
        {"office", "Office and desk"},
        {"education", "Education and science"},
        {"toys", "Toys and games"},
        {"art", "Art and decor"},
        {"other", "Other"},
    };
    return list;
}

ModelFacts modelFacts(const features::Model& model) {
    ModelFacts f;
    const auto split = splitBodies(model);
    double lo[3] = {std::numeric_limits<double>::max(), std::numeric_limits<double>::max(),
                    std::numeric_limits<double>::max()};
    double hi[3] = {-lo[0], -lo[0], -lo[0]};
    const auto& names = model.document().bodyNames();
    for (const auto* b : split.printable) {
        const auto [mn, mx] = kernel::boundingBox(*b);
        lo[0] = std::min(lo[0], mn.x);
        lo[1] = std::min(lo[1], mn.y);
        lo[2] = std::min(lo[2], mn.z);
        hi[0] = std::max(hi[0], mx.x);
        hi[1] = std::max(hi[1], mx.y);
        hi[2] = std::max(hi[2], mx.z);
        f.volume += kernel::massProperties(*b).volume;
        ++f.bodyCount;
        const auto n = names.find(b->id);
        f.bodyNames.push_back(n != names.end() && !n->second.empty() ? n->second : b->name);
    }
    if (f.bodyCount > 0) {
        f.sizeX = hi[0] - lo[0];
        f.sizeY = hi[1] - lo[1];
        f.sizeZ = hi[2] - lo[2];
    }
    return f;
}

namespace {

std::string titleFromStem(const std::string& stem) {
    std::string t;
    bool up = true;
    for (char c : stem) {
        if (c == '_' || c == '-') {
            t += ' ';
            up = true;
            continue;
        }
        if (up && c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        up = false;
        t += c;
    }
    return util::trim(t);
}

std::string sizeText(const ModelFacts& f) {
    return util::formatNumber(f.sizeX) + " x " + util::formatNumber(f.sizeY) + " x " + util::formatNumber(f.sizeZ) +
           " mm";
}

}  // namespace

std::string draftDescription(const features::Model& model, const Listing& listing) {
    const ModelFacts facts = modelFacts(model);
    std::string s = "## About\n\n";
    const std::string summary = util::trim(listing.summary);
    s += (summary.empty() ? (listing.title.empty() ? std::string("A printable design.") : listing.title) : summary) + "\n\n";

    s += "## Details\n\n";
    if (facts.bodyCount > 0) {
        s += "- Size: " + sizeText(facts) + "\n";
        s += "- Printed parts: " + std::to_string(facts.bodyCount);
        if (facts.bodyCount > 1 && facts.bodyNames.size() == static_cast<std::size_t>(facts.bodyCount) &&
            facts.bodyCount <= 8)
            s += " (" + util::join(facts.bodyNames, ", ") + ")";
        s += "\n";
        if (facts.volume > 0) s += "- Volume: " + util::formatNumber(facts.volume / 1000.0, 1) + " cm3\n";
    }
    s += "- Designed parametrically: the STEP file is included for changes.\n\n";

    std::vector<BomItem> hardware;
    for (const auto& item : buildBom(model))
        if (item.kind == "purchased") hardware.push_back(item);
    if (!hardware.empty()) {
        s += "## You will also need\n\n";
        for (const auto& h : hardware) {
            s += "- " + std::to_string(h.quantity) + " x " + h.name;
            if (!h.size.empty()) s += ", " + h.size;
            if (!h.standard.empty()) s += " (" + h.standard + ")";
            s += "\n";
        }
        s += "\n";
    }

    if (!listing.variants.empty()) {
        s += "## Variants\n\n";
        for (const auto& v : listing.variants) {
            s += "- " + v.name;
            std::vector<std::string> values;
            for (const auto& [name, value] : v.parameters) values.push_back(name + " = " + value);
            if (!values.empty()) s += ": " + util::join(values, ", ");
            if (!v.note.empty()) s += " (" + v.note + ")";
            s += "\n";
        }
        s += "\n";
    }
    s += "Made with Niveleer, an open-source parametric CAD.\n";
    return s;
}

Listing withDefaults(const Listing& in, const features::Model& model, const fs::path& documentPath) {
    Listing l = in;
    const ModelFacts facts = modelFacts(model);
    if (util::trim(l.title).empty()) {
        std::string stem = documentPath.empty() ? std::string() : util::pathString(documentPath.stem());
        l.title = titleFromStem(stem);
        if (l.title.empty() && !facts.bodyNames.empty()) l.title = facts.bodyNames.front();
        if (l.title.empty()) l.title = "Untitled model";
    }
    if (util::trim(l.summary).empty() && facts.bodyCount > 0) {
        l.summary = l.title + ": " + std::to_string(facts.bodyCount) +
                    (facts.bodyCount == 1 ? " printable part, " : " printable parts, ") + sizeText(facts) + ".";
    }
    if (util::trim(l.description).empty()) {
        l.description = "## About\n\n" + (l.summary.empty() ? l.title : l.summary) +
                        "\n\n## Printing\n\nSee the print settings below.\n\n"
                        "Designed parametrically in Niveleer; the STEP file is included for changes.\n";
    }
    if (l.license.empty()) l.license = "CC-BY-4.0";
    if (l.category.empty()) l.category = "other";
    if (l.print == PrintSettings{}) {
        // Take the print workspace's profiles when the design has chosen some.
        const auto layout = print::readLayout(model.document());
        if (!layout.materialId.empty() || !layout.processId.empty() || !layout.printerId.empty()) {
            const auto lib = print::ProfileLibrary::builtinPresets();
            const auto mat = lib.materialOrDefault(layout.materialId);
            const auto proc = lib.processOrDefault(layout.processId);
            const auto prn = lib.printerOrDefault(layout.printerId);
            l.print.material = mat.family == print::MaterialFamily::Other ? mat.name : print::toString(mat.family);
            l.print.layerHeight = proc.layerHeight;
            l.print.perimeters = proc.wallCount;
            l.print.infill = proc.infillPercent;
            l.print.nozzle = prn.nozzleDiameter;
        }
    }
    return l;
}

namespace {

bool parseBool(const std::string& v, bool& out) {
    const std::string s = util::lower(util::trim(v));
    if (s == "true" || s == "yes" || s == "1" || s == "on") out = true;
    else if (s == "false" || s == "no" || s == "0" || s == "off" || s.empty()) out = false;
    else return false;
    return true;
}

bool parseNumber(const std::string& v, double& out) {
    try {
        std::size_t used = 0;
        std::string s = util::trim(v);
        if (!s.empty() && s.back() == '%') s.pop_back();
        if (s.size() > 2 && s.substr(s.size() - 2) == "mm") s = util::trim(s.substr(0, s.size() - 2));
        out = std::stod(s, &used);
        return used == s.size() && std::isfinite(out);
    } catch (...) {
        return false;
    }
}

std::vector<std::string> splitList(const std::string& v, char sep) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= v.size()) {
        auto end = v.find(sep, start);
        if (end == std::string::npos) end = v.size();
        const std::string item = util::trim(v.substr(start, end - start));
        if (!item.empty()) out.push_back(item);
        start = end + 1;
    }
    return out;
}

void addUnique(std::vector<std::string>& list, const std::vector<std::string>& items, bool caseInsensitive) {
    for (const auto& it : items) {
        const bool found = std::any_of(list.begin(), list.end(), [&](const std::string& x) {
            return caseInsensitive ? util::lower(x) == util::lower(it) : x == it;
        });
        if (!found) list.push_back(it);
    }
}

}  // namespace

std::string setField(Listing& l, const std::string& rawKey, const std::string& value) {
    const std::string key = util::trim(rawKey);
    double n = 0;
    bool b = false;
    if (key == "title") l.title = util::trim(value);
    else if (key == "summary") l.summary = value;
    else if (key == "description") l.description = value;
    else if (key == "author") l.author = util::trim(value);
    else if (key == "assembly" || key == "assemblyNotes") l.assemblyNotes = value;
    else if (key == "category") {
        const std::string c = util::lower(util::trim(value));
        const auto& cats = genericCategories();
        if (std::none_of(cats.begin(), cats.end(), [&](const auto& p) { return p.first == c; })) {
            std::string ids;
            for (const auto& p : cats) ids += (ids.empty() ? "" : ", ") + p.first;
            return "Unknown category '" + value + "'; use one of: " + ids;
        }
        l.category = c;
    } else if (key == "license" || key == "licence") {
        const License* lic = findLicense(value);
        if (!lic) return "Unknown licence '" + value + "'";
        l.license = lic->id;
    } else if (key == "tags") {
        l.tags.clear();
        addUnique(l.tags, splitList(value, ','), true);
    } else if (key == "tags+") addUnique(l.tags, splitList(value, ','), true);
    else if (key == "tags-") {
        for (const auto& t : splitList(value, ','))
            l.tags.erase(std::remove_if(l.tags.begin(), l.tags.end(),
                                        [&](const std::string& x) { return util::lower(x) == util::lower(t); }),
                         l.tags.end());
    } else if (key == "photos") {
        l.photos = splitList(value, ';');
    } else if (key == "photos+") addUnique(l.photos, splitList(value, ';'), false);
    else if (key == "ai" || key == "aiAssisted") {
        if (!parseBool(value, l.aiAssisted)) return "Expected true or false for " + key;
    } else if (key == "paid") {
        if (!parseBool(value, l.paid)) return "Expected true or false for " + key;
    } else if (key == "price") {
        if (!parseNumber(value, n) || n < 0) return "Expected a price >= 0";
        l.price = n;
    } else if (key == "currency") l.currency = util::trim(value);
    else if (key == "print.material") l.print.material = util::trim(value);
    else if (key == "print.layerHeight") {
        if (!parseNumber(value, n) || n <= 0 || n > 2) return "Expected a layer height in mm (0..2)";
        l.print.layerHeight = n;
    } else if (key == "print.perimeters") {
        if (!parseNumber(value, n) || n < 0 || n > 50) return "Expected a perimeter count";
        l.print.perimeters = static_cast<int>(n);
    } else if (key == "print.infill") {
        if (!parseNumber(value, n) || n < 0 || n > 100) return "Expected infill in percent (0..100)";
        l.print.infill = n;
    } else if (key == "print.supports") {
        if (!parseBool(value, b)) {
            // "print.supports=under the hook" means yes, there.
            l.print.supports = true;
            l.print.supportsWhere = util::trim(value);
        } else {
            l.print.supports = b;
        }
    } else if (key == "print.supportsWhere") l.print.supportsWhere = util::trim(value);
    else if (key == "print.nozzle") {
        if (!parseNumber(value, n) || n <= 0 || n > 3) return "Expected a nozzle diameter in mm";
        l.print.nozzle = n;
    } else if (key == "print.printer") l.print.printer = util::trim(value);
    else if (key == "print.orientation") l.print.orientation = value;
    else if (key == "print.notes") l.print.notes = value;
    else if (key.rfind("variant.", 0) == 0) {
        const std::string name = util::trim(key.substr(8));
        if (name.empty()) return "Missing variant name";
        auto it = std::find_if(l.variants.begin(), l.variants.end(), [&](const Variant& v) { return v.name == name; });
        if (util::trim(value).empty()) {
            if (it != l.variants.end()) l.variants.erase(it);
            return {};
        }
        Variant v;
        v.name = name;
        for (const auto& pair : splitList(value, ';')) {
            const auto eq = pair.find('=');
            if (eq == std::string::npos) return "Variant values look like 'width=60 mm; height=20 mm'";
            const std::string p = util::trim(pair.substr(0, eq));
            if (p.empty()) return "Missing parameter name in '" + pair + "'";
            v.parameters[p] = util::trim(pair.substr(eq + 1));
        }
        if (it != l.variants.end()) {
            v.note = it->note;
            *it = v;
        } else {
            l.variants.push_back(v);
        }
    } else if (key.rfind("category.", 0) == 0) {
        const std::string target = util::trim(key.substr(9));
        if (target.empty()) return "Missing target id in " + key;
        if (util::trim(value).empty()) l.siteCategories.erase(target);
        else l.siteCategories[target] = util::trim(value);
    } else {
        return "Unknown field '" + key + "'";
    }
    return {};
}

}  // namespace modeler::publish
