// SPDX-License-Identifier: MIT
#include "modeler/publish/license.h"

#include "util.h"

#include <algorithm>

namespace modeler::publish {

namespace {

License make(const char* id, const char* name, const char* url, const char* summary, bool commercial,
             bool derivatives, bool shareAlike, bool attribution, bool redistribution = true) {
    License l;
    l.id = id;
    l.name = name;
    l.url = url;
    l.summary = summary;
    l.commercial = commercial;
    l.derivatives = derivatives;
    l.shareAlike = shareAlike;
    l.attribution = attribution;
    l.redistribution = redistribution;
    return l;
}

}  // namespace

const std::vector<License>& licenses() {
    static const std::vector<License> list = {
        make("CC0-1.0", "Creative Commons Zero 1.0 (public domain dedication)",
             "https://creativecommons.org/publicdomain/zero/1.0/",
             "Anyone may use, change and sell it for any purpose, without credit.", true, true, false, false),
        make("CC-BY-4.0", "Creative Commons Attribution 4.0", "https://creativecommons.org/licenses/by/4.0/",
             "Anyone may use, change and sell it if they credit the author.", true, true, false, true),
        make("CC-BY-SA-4.0", "Creative Commons Attribution-ShareAlike 4.0",
             "https://creativecommons.org/licenses/by-sa/4.0/",
             "Anyone may use, change and sell it with credit; changed versions must use the same licence.", true,
             true, true, true),
        make("CC-BY-NC-4.0", "Creative Commons Attribution-NonCommercial 4.0",
             "https://creativecommons.org/licenses/by-nc/4.0/",
             "Anyone may use and change it with credit, but not for commercial purposes.", false, true, false, true),
        make("CC-BY-NC-SA-4.0", "Creative Commons Attribution-NonCommercial-ShareAlike 4.0",
             "https://creativecommons.org/licenses/by-nc-sa/4.0/",
             "Non-commercial use and changes with credit; changed versions must use the same licence.", false, true,
             true, true),
        make("CC-BY-ND-4.0", "Creative Commons Attribution-NoDerivatives 4.0",
             "https://creativecommons.org/licenses/by-nd/4.0/",
             "Anyone may share it unchanged with credit, also commercially; no modified versions.", true, false,
             false, true),
        make("CC-BY-NC-ND-4.0", "Creative Commons Attribution-NonCommercial-NoDerivatives 4.0",
             "https://creativecommons.org/licenses/by-nc-nd/4.0/",
             "Anyone may share it unchanged with credit, not commercially; no modified versions.", false, false,
             false, true),
        make("CC-BY-3.0", "Creative Commons Attribution 3.0 Unported", "https://creativecommons.org/licenses/by/3.0/",
             "Anyone may use, change and sell it if they credit the author (older version of CC BY).", true, true,
             false, true),
        make("GPL-3.0", "GNU General Public License v3.0", "https://www.gnu.org/licenses/gpl-3.0.html",
             "Anyone may use, change and sell it; changed versions must be GPL too and come with their source files.",
             true, true, true, true),
        make("CERN-OHL-S-2.0", "CERN Open Hardware Licence v2, strongly reciprocal",
             "https://ohwr.org/cern_ohl_s_v2.txt",
             "Open hardware: use, change and make it, also commercially; changed designs must be shared under the same licence with their sources.",
             true, true, true, true),
        make("CERN-OHL-W-2.0", "CERN Open Hardware Licence v2, weakly reciprocal",
             "https://ohwr.org/cern_ohl_w_v2.txt",
             "Open hardware: changes to this design must be shared under the same licence; it may be combined with other designs.",
             true, true, true, true),
        make("CERN-OHL-P-2.0", "CERN Open Hardware Licence v2, permissive", "https://ohwr.org/cern_ohl_p_v2.txt",
             "Open hardware: use, change and make it, also commercially, keeping the notices.", true, true, false,
             true),
        make("MIT", "MIT License", "https://opensource.org/license/mit",
             "Anyone may use, change and sell it, keeping the copyright notice.", true, true, false, true),
        make("ARR", "All rights reserved (standard digital file licence)", "",
             "The buyer or downloader may print it for personal use; no sharing of the files, no selling, no modified versions.",
             false, false, false, true, false),
    };
    return list;
}

const License* findLicense(const std::string& rawId) {
    std::string id = util::lower(util::trim(rawId));
    static const std::vector<std::pair<const char*, const char*>> aliases = {
        {"cc0", "CC0-1.0"},           {"public-domain", "CC0-1.0"},    {"cc-by", "CC-BY-4.0"},
        {"cc-by-sa", "CC-BY-SA-4.0"}, {"cc-by-nc", "CC-BY-NC-4.0"},    {"cc-by-nc-sa", "CC-BY-NC-SA-4.0"},
        {"cc-by-nd", "CC-BY-ND-4.0"}, {"cc-by-nc-nd", "CC-BY-NC-ND-4.0"}, {"gpl", "GPL-3.0"},
        {"gplv3", "GPL-3.0"},         {"gpl-3.0-or-later", "GPL-3.0"}, {"gpl-3.0-only", "GPL-3.0"},
        {"cern-ohl-s", "CERN-OHL-S-2.0"}, {"cern-ohl-w", "CERN-OHL-W-2.0"}, {"cern-ohl-p", "CERN-OHL-P-2.0"},
        {"all-rights-reserved", "ARR"}, {"standard-digital-file", "ARR"}, {"sdfl", "ARR"}, {"proprietary", "ARR"},
    };
    for (const auto& [a, target] : aliases)
        if (id == a) id = util::lower(target);
    for (const auto& l : licenses())
        if (util::lower(l.id) == id) return &l;
    return nullptr;
}

const std::vector<KnownSource>& knownSources() {
    static const std::vector<KnownSource> list = [] {
        std::vector<KnownSource> v;
        auto add = [&](const char* id, const char* name, const char* license, const char* terms, bool redistribution,
                       bool modification, bool commercial, bool designException = false) {
            KnownSource s;
            s.id = id;
            s.name = name;
            s.license = license;
            s.terms = terms;
            s.redistribution = redistribution;
            s.modification = modification;
            s.commercial = commercial;
            s.designException = designException;
            v.push_back(s);
        };
        add("own", "Own work", "", "Made by the author of this design; no third-party terms.", true, true, true);
        add("grabcad", "GrabCAD community library", "",
            "Personal use; commercial use needs the author's permission; the files may not be shared further.", false,
            true, false);
        add("misumi", "Misumi CAD data", "",
            "For designing with the supplier's parts; no modification or redistribution of the data.", false, false,
            true);
        add("vendor", "Component manufacturer CAD download", "",
            "Usually: use in your own designs, no redistribution of the model; check the download page.", false, false,
            true);
        add("kicad", "KiCad 3D model library", "CC-BY-SA-4.0",
            "CC-BY-SA-4.0 with an exception: designs that use the models need not be share-alike; copies of the models keep CC-BY-SA-4.0.",
            true, true, true, true);
        add("freecad-library", "FreeCAD parts library", "CC-BY-3.0",
            "CC-BY-3.0: use, change and sell with credit to the author.", true, true, true);
        add("catalog-remix", "Model from a 3D model catalogue (remix)", "",
            "The licence the original author chose on the catalogue page; set it on this entry.", true, true, true);
        add("standard", "Drawn from a published standard", "",
            "Geometry drawn by you from the dimensions of a standard; no third-party file is used.", true, true,
            true);
        return v;
    }();
    return list;
}

const KnownSource* findKnownSource(const std::string& id) {
    const std::string key = util::lower(util::trim(id));
    for (const auto& s : knownSources())
        if (s.id == key) return &s;
    return nullptr;
}

Json toJson(const ProvenanceEntry& e) {
    Json j = Json::object();
    auto put = [&](const char* k, const std::string& v) {
        if (!v.empty()) j[k] = v;
    };
    put("featureId", e.featureId);
    put("bodyId", e.bodyId);
    put("source", e.source);
    put("title", e.title);
    put("url", e.url);
    put("author", e.author);
    put("license", e.license);
    put("note", e.note);
    j["usage"] = e.usage;
    return j;
}

ProvenanceEntry provenanceFromJson(const Json& j) {
    ProvenanceEntry e;
    if (!j.is_object()) return e;
    e.featureId = util::str(j, "featureId");
    e.bodyId = util::str(j, "bodyId");
    e.source = util::str(j, "source");
    e.title = util::str(j, "title");
    e.url = util::str(j, "url");
    e.author = util::str(j, "author");
    e.license = util::str(j, "license");
    e.note = util::str(j, "note");
    const std::string usage = util::lower(util::str(j, "usage"));
    if (usage == "included" || usage == "reference" || usage == "modified") e.usage = usage;
    return e;
}

std::vector<ProvenanceEntry> readProvenance(const core::Document& doc) {
    std::vector<ProvenanceEntry> out;
    const Json j = doc.extra("provenance");
    const Json* list = nullptr;
    if (j.is_object() && j.contains("entries")) list = &j["entries"];
    else if (j.is_array()) list = &j;
    if (list && list->is_array())
        for (const auto& e : *list) out.push_back(provenanceFromJson(e));
    return out;
}

void writeProvenance(core::Document& doc, const std::vector<ProvenanceEntry>& entries) {
    if (entries.empty()) {
        doc.setExtra("provenance", nullptr);
        return;
    }
    Json list = Json::array();
    for (const auto& e : entries) list.push_back(toJson(e));
    doc.setExtra("provenance", Json{{"entries", list}});
}

EffectiveTerms effectiveTerms(const ProvenanceEntry& e) {
    EffectiveTerms t;
    const KnownSource* src = findKnownSource(e.source);
    std::string licId = e.license;
    if (licId.empty() && src) licId = src->license;
    const License* lic = licId.empty() ? nullptr : findLicense(licId);
    if (lic) {
        t.licenseId = lic->id;
        t.known = true;
        t.redistribution = lic->redistribution;
        t.modification = lic->derivatives;
        t.commercial = lic->commercial;
        t.shareAlike = lic->shareAlike;
        t.attribution = lic->attribution;
        t.text = lic->name + (lic->url.empty() ? std::string() : " (" + lic->url + ")");
    } else if (!licId.empty()) {
        t.licenseId = licId;
        t.text = licId + " (not in the licence list; check its terms)";
    }
    if (src) {
        // A known source's own terms narrow what a licence alone would allow.
        if (!lic) {
            t.known = src->id == "own" || src->id == "standard" || !src->terms.empty();
            if (src->id == "catalog-remix") t.known = false;  // the author's licence must be set
            t.text = src->name + ": " + src->terms;
        } else if (src->license.empty() || util::lower(src->license) != util::lower(lic->id)) {
            t.text += "; source terms: " + src->terms;
        } else {
            t.text = src->name + ": " + src->terms;
        }
        t.redistribution = t.redistribution && src->redistribution;
        t.modification = t.modification && src->modification;
        t.commercial = t.commercial && src->commercial;
        if (src->designException) t.shareAlike = false;
        if (src->id == "own" || src->id == "standard") t.attribution = false;
        else if (!lic) t.attribution = true;
    }
    if (!src && !lic) {
        t.known = false;
        t.attribution = true;
        if (t.text.empty()) t.text = "Unknown terms";
    }
    return t;
}

const char* toString(Severity s) {
    switch (s) {
        case Severity::Info: return "info";
        case Severity::Warning: return "warning";
        case Severity::Error: return "error";
    }
    return "?";
}

Json toJson(const Issue& issue) {
    Json j{{"severity", toString(issue.severity)}, {"code", issue.code}, {"message", issue.message}};
    if (!issue.subject.empty()) j["subject"] = issue.subject;
    if (!issue.args.empty()) j["args"] = issue.args;
    return j;
}

const std::vector<std::pair<std::string, std::string>>& issueCodes() {
    static const std::vector<std::pair<std::string, std::string>> codes = {
        {"field.missing", "label, site"},
        {"field.too-long", "label, characters, limit, site"},
        {"field.category", "site, generic category id"},
        {"tags.too-few", "minimum"},
        {"tags.too-many", "site, maximum, count"},
        {"tags.too-long", "tag, limit"},
        {"license.not-offered", "site, licence id, offered ids"},
        {"listing.paid", "site, site note"},
        {"listing.price", ""},
        {"listing.ai", ""},
        {"image.missing", "path"},
        {"image.format", "file"},
        {"image.too-small", "file, width, height, site, min width, min height"},
        {"image.aspect", "file, aspect"},
        {"images.too-few", "site, minimum, count"},
        {"images.too-many", "site, maximum"},
        {"images.photos", "site, needed, count, \"advice\" or empty"},
        {"images.renders", "site"},
        {"images.no-ai", "site"},
        {"media.not-allowed", "file, site, \"gif\" or \"video\""},
        {"media.too-big", "file, size MB, site, limit MB"},
        {"media.missing", "path"},
        {"files.empty", ""},
        {"model.errors", ""},
        {"files.skipped", "body id, name, reason (hidden, purchased part, reference only, no redistribution, not solid)"},
        {"files.profile", "site"},
        {"files.step-missing", ""},
        {"files.3mf", "file, error"},
        {"files.stl", "file, error"},
        {"files.step", "file, error"},
        {"files.too-big", "file, size MB, site, limit MB"},
        {"variant.parameter", "variant, parameter"},
        {"variant.errors", "variant"},
        {"license.missing", ""},
        {"license.unknown", "licence"},
        {"license.paid-nc", "licence id"},
        {"provenance.reference", "part, address"},
        {"provenance.unknown-terms", "part"},
        {"provenance.no-redistribution", "part, terms"},
        {"license.nc-sold", "part"},
        {"license.nc-relicensed", "part, listing licence id"},
        {"license.nc", "part"},
        {"license.nd-modified", "part, part licence"},
        {"license.share-alike", "part, part licence id, listing licence id"},
        {"license.share-alike-included", "part, part licence id"},
        {"license.design-exception", "part, part licence id"},
        {"license.attribution", "part"},
    };
    return codes;
}

bool hasErrors(const std::vector<Issue>& issues) {
    return std::any_of(issues.begin(), issues.end(), [](const Issue& i) { return i.severity == Severity::Error; });
}

namespace {

std::string entryName(const ProvenanceEntry& e, std::size_t index) {
    if (!e.title.empty()) return "'" + e.title + "'";
    if (!e.bodyId.empty()) return "body " + e.bodyId;
    if (!e.featureId.empty()) return "feature " + e.featureId;
    return "part #" + std::to_string(index + 1);
}

// Licences a modified share-alike part may be published under.
bool shareAlikeCompatible(const std::string& partLicense, const std::string& listingLicense) {
    if (partLicense == listingLicense) return true;
    // Creative Commons lists GPL v3 as compatible with BY-SA 4.0 (one way).
    if (partLicense == "CC-BY-SA-4.0" && listingLicense == "GPL-3.0") return true;
    // The weakly reciprocal CERN licence lets the strong one cover the whole design.
    if (partLicense == "CERN-OHL-W-2.0" && listingLicense == "CERN-OHL-S-2.0") return true;
    return false;
}

}  // namespace

std::vector<Issue> checkLicenses(const std::string& listingLicense, const std::vector<ProvenanceEntry>& provenance,
                                 const LicenseCheckOptions& options) {
    std::vector<Issue> out;
    auto add = [&](Severity s, const char* code, std::string msg, std::string subject = {},
                   std::vector<std::string> args = {}) {
        out.push_back({s, code, std::move(msg), std::move(subject), std::move(args)});
    };
    const License* listing = findLicense(listingLicense);
    if (listingLicense.empty()) {
        add(Severity::Error, "license.missing", "Choose a licence for the listing.", "license");
    } else if (!listing) {
        add(Severity::Error, "license.unknown", "Unknown licence '" + listingLicense + "'.", "license", {listingLicense});
    }
    if (listing && options.selling && listing->id != "ARR" && !listing->commercial)
        add(Severity::Warning, "license.paid-nc",
            "The listing is paid but its licence " + listing->id + " is non-commercial; buyers may expect a personal-use licence instead.",
            "license", {listing->id});

    for (std::size_t i = 0; i < provenance.size(); ++i) {
        const auto& e = provenance[i];
        const std::string who = entryName(e, i);
        // The part as the app names it: its title, else its body or feature, else "#n".
        const std::string part = !e.title.empty()    ? e.title
                                 : !e.bodyId.empty()  ? e.bodyId
                                 : !e.featureId.empty() ? e.featureId
                                                        : "#" + std::to_string(i + 1);
        const std::string subject = "provenance[" + std::to_string(i) + "]";
        const EffectiveTerms t = effectiveTerms(e);
        if (e.usage == "reference") {
            add(Severity::Info, "provenance.reference",
                who + " is used for reference only: it is left out of the files; link to it in the description" +
                    (e.url.empty() ? std::string(".") : " (" + e.url + ")."),
                subject, {part, e.url});
            continue;
        }
        const bool modified = e.usage != "included";
        if (!t.known) {
            add(Severity::Warning, "provenance.unknown-terms",
                who + ": its licence is not known. Find the author's terms before publishing, or mark it as reference only.",
                subject, {part});
        }
        if (!t.redistribution) {
            add(Severity::Error, "provenance.no-redistribution",
                who + " may not be shared further (" + t.text +
                    "). It is left out of the files; mark it as reference only and link to its source.",
                subject, {part, t.text});
        }
        if (!t.commercial) {
            if (options.selling)
                add(Severity::Error, "license.nc-sold",
                    who + " is for non-commercial use only: you may not sell this design or prints of it.", subject, {part});
            else if (listing && listing->commercial)
                add(Severity::Error, "license.nc-relicensed",
                    who + " is for non-commercial use only, but the listing licence " + listing->id +
                        " allows commercial use. Pick a non-commercial licence (for example CC-BY-NC-4.0).",
                    subject, {part, listing->id});
            else
                add(Severity::Info, "license.nc", who + " is non-commercial: this design may not be sold.", subject, {part});
        }
        if (modified && !t.modification) {
            add(Severity::Error, "license.nd-modified",
                who + " may not be modified (" + (t.licenseId.empty() ? t.text : t.licenseId) +
                    "): you may not publish a changed version. Use it unchanged, or as reference only.",
                subject, {part, t.licenseId.empty() ? t.text : t.licenseId});
        }
        if (t.shareAlike && listing) {
            if (modified && !shareAlikeCompatible(t.licenseId, listing->id)) {
                add(Severity::Error, "license.share-alike",
                    who + " is " + t.licenseId + " (share-alike): a design built on it must use the same licence, not " +
                        listing->id + ".",
                    subject, {part, t.licenseId, listing->id});
            } else if (!modified && t.licenseId != listing->id) {
                add(Severity::Warning, "license.share-alike-included",
                    who + " stays under " + t.licenseId + " inside the package; say so in the description.", subject, {part, t.licenseId});
            }
        }
        if (!t.shareAlike && t.licenseId == "CC-BY-SA-4.0") {
            const KnownSource* src = findKnownSource(e.source);
            if (src && src->designException)
                add(Severity::Info, "license.design-exception",
                    who + ": the source's exception means your design need not be share-alike; the part's own file keeps " +
                        t.licenseId + ".",
                    subject, {part, t.licenseId});
        }
        if (t.attribution)
            add(Severity::Info, "license.attribution",
                who + " needs credit: it is listed in README.md and LICENSE.txt.", subject, {part});
    }
    return out;
}

std::vector<std::string> attributionLines(const std::vector<ProvenanceEntry>& provenance) {
    std::vector<std::string> lines;
    for (const auto& e : provenance) {
        const EffectiveTerms t = effectiveTerms(e);
        const KnownSource* src = findKnownSource(e.source);
        if (src && (src->id == "own" || src->id == "standard")) continue;
        std::string line = e.title.empty() ? (e.bodyId.empty() ? std::string("Part") : "Body " + e.bodyId) : e.title;
        if (!e.author.empty()) line += " by " + e.author;
        if (src) line += ", from " + src->name;
        else if (!e.source.empty()) line += ", from " + e.source;
        if (!e.url.empty()) line += " (" + e.url + ")";
        line += t.licenseId.empty() ? ", terms: " + t.text : ", licence " + t.licenseId;
        if (e.usage == "reference") line += "; used for reference only, not included";
        else if (e.usage == "modified") line += "; modified";
        lines.push_back(line);
    }
    return lines;
}

}  // namespace modeler::publish
