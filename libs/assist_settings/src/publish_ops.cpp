// The listing for a model catalogue: its fields and the check against a site's rules.
// SPDX-License-Identifier: MIT
#include "settings.h"

#include "modeler/publish/publish.h"

#include <algorithm>

namespace modeler::assist::settings {

namespace {

std::vector<std::string> targetIds() {
    std::vector<std::string> out;
    for (const auto& t : publish::builtinTargets()) out.push_back(t.id);
    return out;
}
std::vector<std::string> licenseIds() {
    std::vector<std::string> out;
    for (const auto& l : publish::licenses()) out.push_back(l.id);
    return out;
}

std::string storedTarget(const core::Document& doc) {
    const Json app = objectExtra(doc, "publish-app");
    const auto it = app.find("target");
    return it != app.end() && it->is_string() ? it->get<std::string>() : std::string("printables");
}

std::string plain(const Json& v, const std::string& key) {
    if (v.is_string()) return v.get<std::string>();
    if (v.is_number() || v.is_boolean()) return v.dump();
    throw std::runtime_error("\"" + key + "\" must be text, a number or true/false, not " + v.dump());
}

std::vector<std::string> words(const Json& op, const char* key) {
    const Json& v = op.at(key);
    if (!v.is_array() || !std::all_of(v.begin(), v.end(), [](const Json& x) { return x.is_string(); }))
        throw std::runtime_error("\"" + std::string(key) + "\" must be a list of texts");
    return v.get<std::vector<std::string>>();
}

}  // namespace

std::string runPublish(const Json& op, OpContext& ctx, const std::filesystem::path& documentPath) {
    checkKeys(op, "\"publish\"", {"title", "summary", "description", "tags", "addTags", "removeTags", "category", "siteCategory", "license",
                                  "author", "assembly", "aiAssisted", "paid", "price", "currency", "photos", "print", "variants",
                                  "sources", "target", "draftDescription"});
    if (op.size() < 2) throw std::runtime_error("\"publish\" changes nothing: give \"title\", \"summary\", \"tags\", \"license\", ...");
    core::Document& doc = ctx.document();
    publish::Listing listing = publish::readListing(doc);
    auto set = [&](const std::string& key, const std::string& value) {
        const std::string err = publish::setField(listing, key, value);
        if (err.empty()) return;
        throw std::runtime_error(err + (key == "license" ? "; use one of: " + joined(licenseIds()) : ""));
    };
    for (const char* k : {"title", "summary", "description", "category", "license", "author", "assembly", "aiAssisted", "paid", "price", "currency"})
        if (op.contains(k)) set(k, plain(op[k], k));
    if (op.contains("tags")) listing.tags.clear();
    for (const char* k : {"tags", "addTags"})
        if (op.contains(k))
            for (const auto& t : words(op, k)) set("tags+", t);
    if (op.contains("removeTags"))
        for (const auto& t : words(op, "removeTags")) set("tags-", t);
    if (op.contains("photos")) listing.photos = words(op, "photos");
    if (op.contains("print")) {
        if (!op["print"].is_object()) throw std::runtime_error("\"print\" is an object of recommended settings, e.g. {\"infill\": 20}");
        checkKeys(op["print"], "\"print\" of the listing", {"material", "layerHeight", "perimeters", "infill", "supports", "supportsWhere",
                                                            "nozzle", "printer", "orientation", "notes"});
        for (auto it = op["print"].begin(); it != op["print"].end(); ++it) set("print." + it.key(), plain(it.value(), it.key()));
    }
    if (op.contains("variants")) {
        const Json& v = op["variants"];
        if (!v.is_object()) throw std::runtime_error("\"variants\" is {\"<name>\": {\"<parameter>\": \"60 mm\"}}, null removes one");
        for (auto it = v.begin(); it != v.end(); ++it) {
            std::string values;
            if (!it.value().is_null()) {
                if (!it.value().is_object() || it.value().empty()) throw std::runtime_error("Variant '" + it.key() + "' needs parameter values, e.g. {\"width\": \"60 mm\"}");
                for (auto p = it.value().begin(); p != it.value().end(); ++p) {
                    if (!doc.parameters().find(p.key())) throw std::runtime_error("Variant '" + it.key() + "': there is no parameter '" + p.key() + "'");
                    values += p.key() + "=" + plain(p.value(), p.key()) + ";";
                }
            }
            set("variant." + it.key(), values);
        }
    }
    if (op.contains("target")) {
        Json app = objectExtra(doc, "publish-app");
        app["target"] = oneOf("site", textIn(op, "target"), targetIds());
        doc.setExtra("publish-app", app);
    }
    if (op.contains("siteCategory")) set("category." + storedTarget(doc), textIn(op, "siteCategory"));
    if (op.contains("sources")) {
        if (!op["sources"].is_array()) throw std::runtime_error("\"sources\" is a list of parts made by others (the whole list; [] clears it)");
        std::vector<publish::ProvenanceEntry> entries;
        for (Json j : op["sources"]) {
            if (!j.is_object()) throw std::runtime_error("Each source is an object");
            checkKeys(j, "A source", {"body", "feature", "source", "title", "url", "author", "license", "note", "usage"});
            for (auto& [k, v] : j.items())
                if (!v.is_string()) throw std::runtime_error("\"" + k + "\" of a source must be text");
            if (j.contains("body")) j["bodyId"] = ctx.bodies(j["body"]).front();
            if (j.contains("feature")) {
                if (!doc.feature(j["feature"].get<std::string>())) throw std::runtime_error("There is no feature '" + j["feature"].get<std::string>() + "'");
                j["featureId"] = j["feature"];
            }
            if (j.contains("usage")) j["usage"] = oneOf("usage", j["usage"].get<std::string>(), {"modified", "included", "reference"});
            if (j.contains("license")) {
                const auto* l = publish::findLicense(j["license"].get<std::string>());
                if (!l) throw std::runtime_error("Unknown licence '" + j["license"].get<std::string>() + "'; use one of: " + joined(licenseIds()));
                j["license"] = l->id;
            }
            entries.push_back(publish::provenanceFromJson(j));
        }
        publish::writeProvenance(doc, entries);
    }
    // A first edit stores a complete listing, like the panel and "publish set".
    listing = publish::withDefaults(listing, ctx.model(), documentPath);
    if (op.contains("draftDescription") && flagIn(op, "draftDescription")) listing.description = publish::draftDescription(ctx.model(), listing);
    publish::writeListing(doc, listing);
    return op.size() == 2 ? "listing " + std::string(op.begin().key() == "op" ? std::next(op.begin()).key() : op.begin().key()) : "edit the listing";
}

void describePublish(const core::Document& doc, Json& out) {
    if (publish::hasListing(doc)) out["listing"] = publish::readListing(doc).title;
}

Json publishReport(const Json& args, const features::Model& model, const std::filesystem::path& documentPath) {
    const core::Document& doc = model.document();
    const std::string id = args.contains("target") ? oneOf("site", textIn(args, "target"), targetIds()) : storedTarget(doc);
    const publish::Target* target = publish::findBuiltinTarget(id);
    if (!target) target = publish::findBuiltinTarget("generic");
    const publish::Listing listing = publish::withDefaults(publish::readListing(doc), model, documentPath);

    // The pictures the publish panel collected; the photos are in the listing.
    std::vector<publish::ImageInput> images;
    const Json app = objectExtra(doc, "publish-app");
    if (app.contains("images") && app["images"].is_array())
        for (const auto& im : app["images"])
            if (im.is_object() && im.value("kind", "view") != "photo") {
                const std::string path = im.value("path", "");
                images.push_back({std::filesystem::path(std::u8string(path.begin(), path.end())), im.value("kind", "view"), im.value("caption", "")});
            }
    publish::CheckOptions o;
    o.documentPath = documentPath;
    o.plannedRenders = images.empty() ? 4 : 0;
    const publish::CheckReport report = publish::checkListing(model, listing, *target, images, o);
    Json issues = Json::array();
    for (const auto& i : report.issues)
        issues.push_back({{"severity", publish::toString(i.severity)}, {"message", i.message}, {"about", i.subject}});
    Json out = {{"target", target->id}, {"stored", publish::hasListing(doc)}, {"listing", publish::toJson(listing)}, {"ok", report.ok()}, {"issues", issues}};
    Json sources = Json::array();
    for (const auto& e : publish::readProvenance(doc)) sources.push_back(publish::toJson(e));
    if (!sources.empty()) out["sources"] = sources;
    if (args.value("choices", false)) {
        Json categories = Json::array();
        for (const auto& c : publish::genericCategories()) categories.push_back(c.first);
        out["choices"] = {{"license", licenseIds()}, {"category", categories}, {"target", targetIds()}};
    }
    return out;
}

}  // namespace modeler::assist::settings
