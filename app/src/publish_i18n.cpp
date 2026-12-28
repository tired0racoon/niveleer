// Publishing texts in the language of the interface: the check's findings
// (worded here from the issue code and its values, so the library stays
// language-neutral and its package files stay English), the site texts of
// the target files ("i18n" entries), the form's field names and the build's steps.
// SPDX-License-Identifier: MIT
#include "publish_panel.h"
#include "publish_text.h"

#include <map>

namespace modeler::app {

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

// "ru" when the Russian translation is loaded, else "en".
QString uiLanguage() {
    const QString code = pub("language-code");
    return code == QLatin1String("language-code") ? QStringLiteral("en") : code;
}

// %1..%9 replaced by the values; placeholders without a value are left out.
QString fill(QString text, const std::vector<QString>& values) {
    for (int k = 9; k >= 1; --k) {
        const QString key = QStringLiteral("%") + QString::number(k);
        text.replace(key, k <= int(values.size()) ? values[k - 1] : QString());
    }
    return text;
}

QString reasonText(const std::string& r) {
    if (r == "hidden") return pub("it is hidden");
    if (r == "purchased part") return pub("it is a purchased part");
    if (r == "reference only") return pub("it is used only for fitting");
    if (r == "no redistribution") return pub("its source may not be shared");
    if (r == "not solid") return pub("it is not a solid");
    return qs(r);
}

}  // namespace

QString publishSiteText(const publish::Target& target, const char* key, const std::string& english, int index) {
    const QString lang = uiLanguage();
    if (lang != QLatin1String("en") && target.raw.is_object() && target.raw.contains("i18n")) {
        const auto& i18n = target.raw["i18n"];
        const std::string l = lang.toStdString();
        if (i18n.is_object() && i18n.contains(l) && i18n[l].is_object()) {
            const auto& t = i18n[l];
            const std::string k = key;
            const publish::Json* v = nullptr;
            if (k.rfind("fields.", 0) == 0) {
                const std::string field = k.substr(7);
                if (t.contains("fields") && t["fields"].is_object() && t["fields"].contains(field)) v = &t["fields"][field];
            } else if (t.contains(k)) {
                v = &t[k];
            }
            if (v && v->is_array() && index >= 0 && index < int(v->size()) && (*v)[index].is_string())
                return qs((*v)[index].get<std::string>());
            if (v && v->is_string()) return qs(v->get<std::string>());
        }
    }
    return qs(english);
}

QString publishFieldName(const std::string& key) {
    if (key == "title") return pub("Title");
    if (key == "summary") return pub("Summary");
    if (key == "description") return pub("Description");
    if (key == "category") return pub("Category");
    if (key == "tags") return pub("Tags");
    if (key == "license") return pub("Licence");
    if (key == "print") return pub("Print settings");
    if (key == "price") return pub("Price");
    if (key == "files") return pub("Files");
    if (key == "images") return pub("Pictures");
    return qs(key);
}

QString publishStepText(const std::string& step, const std::string& detail) {
    const QString d = qs(detail);
    if (step == "3mf") return d.isEmpty() ? pub("Writing the 3MF file") : pub("Writing the 3MF file of %1").arg(d);
    if (step == "stl") return pub("Writing %1").arg(d);
    if (step == "step") return d.isEmpty() ? pub("Writing the STEP file") : pub("Writing the STEP file of %1").arg(d);
    if (step == "variant") return pub("Rebuilding the variant %1").arg(d);
    if (step == "images") return pub("Copying the pictures");
    if (step == "media") return pub("Copying the animation");
    if (step == "texts") return pub("Writing the listing text, print card and licence");
    if (step == "zip") return pub("Packing the ZIP file");
    return qs(step);
}

QString publishIssueHeadline(const publish::Issue& i) {
    static const std::map<std::string, const char*> h = {
        {"field.missing", QT_TRANSLATE_NOOP("Publish", "A required field is empty")},
        {"field.too-long", QT_TRANSLATE_NOOP("Publish", "The text is too long for this site")},
        {"field.category", QT_TRANSLATE_NOOP("Publish", "Pick the site's own category on its form")},
        {"tags.too-few", QT_TRANSLATE_NOOP("Publish", "Add more tags")},
        {"tags.too-many", QT_TRANSLATE_NOOP("Publish", "Too many tags")},
        {"tags.too-long", QT_TRANSLATE_NOOP("Publish", "A tag is too long")},
        {"license.not-offered", QT_TRANSLATE_NOOP("Publish", "The site does not offer this licence")},
        {"listing.paid", QT_TRANSLATE_NOOP("Publish", "This site takes free models here")},
        {"listing.price", QT_TRANSLATE_NOOP("Publish", "The listing is paid but has no price")},
        {"listing.ai", QT_TRANSLATE_NOOP("Publish", "Mark the model as AI-assisted on the form")},
        {"image.missing", QT_TRANSLATE_NOOP("Publish", "A picture file is missing")},
        {"image.format", QT_TRANSLATE_NOOP("Publish", "A file is not a picture the site takes")},
        {"image.too-small", QT_TRANSLATE_NOOP("Publish", "A picture is too small")},
        {"image.aspect", QT_TRANSLATE_NOOP("Publish", "A picture has another shape than the site prefers")},
        {"images.too-few", QT_TRANSLATE_NOOP("Publish", "Not enough pictures")},
        {"images.too-many", QT_TRANSLATE_NOOP("Publish", "Too many pictures")},
        {"images.photos", QT_TRANSLATE_NOOP("Publish", "Real photos of the print are needed")},
        {"images.renders", QT_TRANSLATE_NOOP("Publish", "This site does not take renders")},
        {"images.no-ai", QT_TRANSLATE_NOOP("Publish", "No AI-made covers on this site")},
        {"media.not-allowed", QT_TRANSLATE_NOOP("Publish", "The site does not take this animation")},
        {"media.too-big", QT_TRANSLATE_NOOP("Publish", "The animation is too big for the site")},
        {"media.missing", QT_TRANSLATE_NOOP("Publish", "The animation file is missing")},
        {"files.empty", QT_TRANSLATE_NOOP("Publish", "Nothing to print in the files")},
        {"model.errors", QT_TRANSLATE_NOOP("Publish", "The design has feature errors")},
        {"files.skipped", QT_TRANSLATE_NOOP("Publish", "A body is left out of the files")},
        {"files.profile", QT_TRANSLATE_NOOP("Publish", "The site wants a 3MF project with a print profile")},
        {"files.step-missing", QT_TRANSLATE_NOOP("Publish", "There will be no STEP file")},
        {"files.too-big", QT_TRANSLATE_NOOP("Publish", "A file is too big for the site")},
        {"files.3mf", QT_TRANSLATE_NOOP("Publish", "A file could not be written")},
        {"files.stl", QT_TRANSLATE_NOOP("Publish", "A file could not be written")},
        {"files.step", QT_TRANSLATE_NOOP("Publish", "A file could not be written")},
        {"variant.parameter", QT_TRANSLATE_NOOP("Publish", "A variant sets an unknown parameter")},
        {"variant.errors", QT_TRANSLATE_NOOP("Publish", "A variant does not build")},
        {"license.missing", QT_TRANSLATE_NOOP("Publish", "Choose a licence")},
        {"license.unknown", QT_TRANSLATE_NOOP("Publish", "Unknown licence")},
        {"license.paid-nc", QT_TRANSLATE_NOOP("Publish", "A non-commercial licence on a paid listing")},
        {"provenance.reference", QT_TRANSLATE_NOOP("Publish", "A part used only for fitting is left out")},
        {"provenance.unknown-terms", QT_TRANSLATE_NOOP("Publish", "The terms of an imported part are unknown")},
        {"provenance.no-redistribution", QT_TRANSLATE_NOOP("Publish", "An imported part may not be shared")},
        {"license.nc-sold", QT_TRANSLATE_NOOP("Publish", "A non-commercial part may not be sold")},
        {"license.nc-relicensed", QT_TRANSLATE_NOOP("Publish", "A non-commercial part needs a non-commercial licence")},
        {"license.nc", QT_TRANSLATE_NOOP("Publish", "A non-commercial part: the design may not be sold")},
        {"license.nd-modified", QT_TRANSLATE_NOOP("Publish", "A part that may not be changed was changed")},
        {"license.share-alike", QT_TRANSLATE_NOOP("Publish", "A share-alike part needs the same licence")},
        {"license.share-alike-included", QT_TRANSLATE_NOOP("Publish", "A share-alike part keeps its own licence")},
        {"license.design-exception", QT_TRANSLATE_NOOP("Publish", "The part's licence allows using it in this design")},
        {"license.attribution", QT_TRANSLATE_NOOP("Publish", "An imported part's author is credited")},
    };
    const auto it = h.find(i.code);
    return it != h.end() ? pub(it->second) : qs(i.message);
}

QString publishIssueText(const publish::Issue& i) {
    static const std::map<std::string, const char*> t = {
        {"field.missing", QT_TRANSLATE_NOOP("Publish", "The field \"%1\" is required on %2.")},
        {"field.too-long", QT_TRANSLATE_NOOP("Publish", "\"%1\" has %2 characters; %4 allows %3.")},
        {"field.category", QT_TRANSLATE_NOOP("Publish", "Pick the category in the list of %1 (generic: %2).")},
        {"tags.too-few", QT_TRANSLATE_NOOP("Publish", "Add at least %1 tag(s): tags help people find the model.")},
        {"tags.too-many", QT_TRANSLATE_NOOP("Publish", "%1 takes up to %2 tags; you have %3.")},
        {"tags.too-long", QT_TRANSLATE_NOOP("Publish", "The tag \"%1\" is longer than %2 characters.")},
        {"license.not-offered", QT_TRANSLATE_NOOP("Publish", "%1 does not offer %2; it offers: %3.")},
        {"listing.paid", QT_TRANSLATE_NOOP("Publish", "%1 takes free models here; paid models go through the site's own programme.")},
        {"listing.price", QT_TRANSLATE_NOOP("Publish", "Set the price, or switch off \"Sold, not free\".")},
        {"listing.ai", QT_TRANSLATE_NOOP("Publish", "Mark the model as AI-assisted on the form if the site asks for it.")},
        {"image.missing", QT_TRANSLATE_NOOP("Publish", "The file %1 is gone: make the renders again or remove it.")},
        {"image.format", QT_TRANSLATE_NOOP("Publish", "%1 is not a PNG, JPEG or WebP picture.")},
        {"image.too-small", QT_TRANSLATE_NOOP("Publish", "%1 is %2 x %3 pixels; %4 needs at least %5 x %6.")},
        {"image.aspect", QT_TRANSLATE_NOOP("Publish", "%1 is not %2: the site may crop it.")},
        {"images.too-few", QT_TRANSLATE_NOOP("Publish", "%1 needs at least %2 pictures; there are %3.")},
        {"images.too-many", QT_TRANSLATE_NOOP("Publish", "%1 takes up to %2 pictures: upload the first ones.")},
        {"images.photos", QT_TRANSLATE_NOOP("Publish", "%1 needs %2 real photos of the printed model from different angles; there are %3. Print it and add the photos.")},
        {"images.renders", QT_TRANSLATE_NOOP("Publish", "%1 does not accept renders: use photos.")},
        {"images.no-ai", QT_TRANSLATE_NOOP("Publish", "%1 does not allow AI-made covers; renders must match the model exactly (Niveleer renders the model itself).")},
        {"media.too-big", QT_TRANSLATE_NOOP("Publish", "%1 is %2 MB; %3 takes up to %4 MB, so it is left out of the package.")},
        {"media.missing", QT_TRANSLATE_NOOP("Publish", "The animation %1 is gone: make the renders again.")},
        {"files.empty", QT_TRANSLATE_NOOP("Publish", "No printable body: every body is hidden, a purchased part, used only for fitting or not allowed to be shared.")},
        {"model.errors", QT_TRANSLATE_NOOP("Publish", "The design has feature errors; the files show its current state.")},
        {"files.skipped", QT_TRANSLATE_NOOP("Publish", "The body \"%2\" is left out: %3.")},
        {"files.profile", QT_TRANSLATE_NOOP("Publish", "%1 wants a 3MF project with a print profile: open the 3MF in your slicer, slice it, save it as a project and upload that file.")},
        {"files.step-missing", QT_TRANSLATE_NOOP("Publish", "No STEP exporter is available (the Formats plugin is off): the package will have no STEP file.")},
        {"files.3mf", QT_TRANSLATE_NOOP("Publish", "%1 could not be written: %2")},
        {"files.stl", QT_TRANSLATE_NOOP("Publish", "%1 could not be written: %2")},
        {"files.step", QT_TRANSLATE_NOOP("Publish", "%1 could not be written: %2")},
        {"files.too-big", QT_TRANSLATE_NOOP("Publish", "%1 is %2 MB; %3 takes up to %4 MB per file.")},
        {"variant.parameter", QT_TRANSLATE_NOOP("Publish", "The variant \"%1\" sets \"%2\", which is not a parameter of the design.")},
        {"variant.errors", QT_TRANSLATE_NOOP("Publish", "The variant \"%1\" has feature errors with its parameter values.")},
        {"license.missing", QT_TRANSLATE_NOOP("Publish", "Choose a licence for the listing.")},
        {"license.unknown", QT_TRANSLATE_NOOP("Publish", "The licence \"%1\" is unknown.")},
        {"license.paid-nc", QT_TRANSLATE_NOOP("Publish", "The listing is paid but its licence %1 is non-commercial; buyers may expect a personal-use licence.")},
        {"provenance.unknown-terms", QT_TRANSLATE_NOOP("Publish", "\"%1\": its licence is unknown. Find the author's terms before publishing, or mark it as used only for fitting.")},
        {"provenance.no-redistribution", QT_TRANSLATE_NOOP("Publish", "\"%1\" may not be shared further, so it is left out of the files. Mark it as used only for fitting and link to its source.")},
        {"license.nc-sold", QT_TRANSLATE_NOOP("Publish", "\"%1\" is for non-commercial use only: you may not sell this design or prints of it.")},
        {"license.nc-relicensed", QT_TRANSLATE_NOOP("Publish", "\"%1\" is for non-commercial use only, but the listing licence %2 allows commercial use. Pick a non-commercial licence (for example CC BY-NC 4.0).")},
        {"license.nc", QT_TRANSLATE_NOOP("Publish", "\"%1\" is non-commercial: this design may not be sold.")},
        {"license.nd-modified", QT_TRANSLATE_NOOP("Publish", "\"%1\" may not be changed (%2): you may not publish a changed version. Use it unchanged, or only for fitting.")},
        {"license.share-alike", QT_TRANSLATE_NOOP("Publish", "\"%1\" is %2 (share-alike): a design built on it must use the same licence, not %3.")},
        {"license.share-alike-included", QT_TRANSLATE_NOOP("Publish", "\"%1\" stays under %2 inside the package; say so in the description.")},
        {"license.design-exception", QT_TRANSLATE_NOOP("Publish", "\"%1\": the source's exception means your design need not be share-alike; the part's own file keeps %2.")},
        {"license.attribution", QT_TRANSLATE_NOOP("Publish", "\"%1\" needs credit: it is listed in README.md and LICENSE.txt.")},
    };
    std::vector<QString> v;
    for (const auto& a : i.args) v.push_back(qs(a));
    // Codes whose wording depends on a value.
    if (i.code == "images.photos" && v.size() > 3 && v[3] == QLatin1String("advice"))
        return fill(pub("%1 strongly recommends a photo of the printed model."), v);
    if (i.code == "media.not-allowed") {
        const bool gif = v.size() > 2 && v[2] == QLatin1String("gif");
        return fill(gif ? pub("%1: %2 does not take animated GIFs, so it is left out of the package.")
                        : pub("%1: %2 does not take video uploads, so it is left out of the package; put it on a video site and link it."),
                    v);
    }
    if (i.code == "provenance.reference") {
        QString s = fill(pub("\"%1\" is used only for fitting: it is left out of the files; link to it in the description."), v);
        if (v.size() > 1 && !v[1].isEmpty()) s += QStringLiteral(" (%1)").arg(v[1]);
        return s;
    }
    if (i.code == "field.missing" || i.code == "field.too-long") {
        // The field in the interface language, with the site's own label.
        if (!v.empty() && !i.subject.empty()) v[0] = publishFieldName(i.subject) + QStringLiteral(" (") + v[0] + QStringLiteral(")");
    }
    if (i.code == "field.category" && v.size() > 1) {
        for (const auto& [id, label] : publish::genericCategories())
            if (id == i.args[1]) v[1] = pub(label.c_str());
    }
    if (i.code == "files.skipped" && v.size() > 2) v[2] = reasonText(i.args[2]);
    const auto it = t.find(i.code);
    if (it == t.end()) return qs(i.message);
    if (v.empty() && QString::fromLatin1(it->second).contains('%')) return qs(i.message);  // an older report without values
    return fill(pub(it->second), v);
}

}  // namespace modeler::app
