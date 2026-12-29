// SPDX-License-Identifier: MIT
#include "modeler/publish/package.h"

#include "modeler/assist/assist.h"
#include "modeler/features/model.h"
#include "modeler/print/plan.h"
#include "modeler/print/stl_zip.h"
#include "util.h"
#include "zip_writer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <set>

namespace modeler::publish {

namespace fs = std::filesystem;

namespace {

// ----- Helpers -----

int kindRank(const std::string& kind) {
    const auto& k = imageKinds();
    const auto it = std::find(k.begin(), k.end(), kind);
    return it == k.end() ? static_cast<int>(k.size()) : static_cast<int>(it - k.begin());
}

bool isMediaKind(const std::string& kind) { return kind == "turntable-video" || kind == "turntable-gif"; }

// The build's steps for the caller's progress bar; a "stop" from the caller
// ends the build with the error "cancelled".
struct Cancelled {};
struct Progress {
    const PackageOptions* options = nullptr;
    int done = 0, total = 1;
    void tick(const std::string& step, const std::string& detail = {}) {
        ++done;
        if (done > total) total = done;
        if (options && options->progress && !options->progress(done, total, step, detail)) throw Cancelled{};
    }
};

fs::path resolvePath(const std::string& p, const fs::path& documentPath) {
    fs::path path = util::pathFromUtf8(p);
    if (path.is_relative() && !documentPath.empty()) path = documentPath.parent_path() / path;
    return path;
}

// The caller's images plus the listing's photos (as kind "photo"), without duplicates.
std::vector<ImageInput> allImages(const std::vector<ImageInput>& images, const Listing& listing,
                                  const fs::path& documentPath) {
    std::vector<ImageInput> out = images;
    std::set<std::string> seen;
    for (const auto& im : out) seen.insert(util::pathString(fs::absolute(im.path).lexically_normal()));
    for (const auto& p : listing.photos) {
        ImageInput im;
        im.path = resolvePath(p, documentPath);
        im.kind = "photo";
        const std::string key = util::pathString(fs::absolute(im.path).lexically_normal());
        if (seen.insert(key).second) out.push_back(im);
    }
    return out;
}

bool parseAspect(const std::string& a, double& ratio) {
    const auto colon = a.find(':');
    if (colon == std::string::npos) return false;
    try {
        const double w = std::stod(a.substr(0, colon)), h = std::stod(a.substr(colon + 1));
        if (w <= 0 || h <= 0) return false;
        ratio = w / h;
        return true;
    } catch (...) {
        return false;
    }
}

std::string fileSizeText(std::uintmax_t bytes) {
    if (bytes >= 1024 * 1024) return util::formatNumber(static_cast<double>(bytes) / (1024.0 * 1024.0), 1) + " MB";
    if (bytes >= 1024) return util::formatNumber(static_cast<double>(bytes) / 1024.0, 0) + " KB";
    return std::to_string(bytes) + " bytes";
}

std::string licenseFor(const Listing& l, const Target& t) {
    const License* lic = findLicense(l.license);
    if (!lic) return l.license;
    const std::string label = t.licenseLabel(lic->id);
    return label.empty() ? lic->name + " (" + lic->id + ")" : label;
}

std::string categoryLabel(const std::string& id) {
    for (const auto& [cid, label] : genericCategories())
        if (cid == id) return label;
    return id;
}

std::string printSettingsMarkdown(const PrintSettings& p) {
    std::string s;
    s += "- Material: " + p.material + "\n";
    s += "- Layer height: " + util::formatNumber(p.layerHeight, 2) + " mm\n";
    s += "- Perimeters: " + std::to_string(p.perimeters) + "\n";
    s += "- Infill: " + util::formatNumber(p.infill, 0) + " %\n";
    s += "- Supports: " + std::string(p.supports ? "yes" : "no") +
         (p.supports && !p.supportsWhere.empty() ? " (" + p.supportsWhere + ")" : std::string()) + "\n";
    s += "- Nozzle: " + util::formatNumber(p.nozzle, 2) + " mm\n";
    if (!p.printer.empty()) s += "- Printer: " + p.printer + "\n";
    if (!p.orientation.empty()) s += "- Orientation: " + p.orientation + "\n";
    if (!p.notes.empty()) s += "- Notes: " + p.notes + "\n";
    return s;
}

int currentYear() {
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    return tm.tm_year + 1900;
}

// ----- Model files -----

struct ExportOutcome {
    print::PrintPlan plan;
    std::vector<std::string> written;  // relative paths
    std::vector<Issue> issues;
};

print::ProfileLibrary profiles() { return print::ProfileLibrary::builtinPresets(); }

ExportOutcome exportModelFiles(const features::Model& model, const PackageOptions& options, const Listing& listing,
                               const Target& target, const fs::path& root, const std::string& subdir,
                               const std::string& title, const std::string& slug, Progress& progress) {
    ExportOutcome out;
    const auto split = splitBodies(model);
    std::vector<kernel::Body> bodies;
    for (const auto* b : split.printable) bodies.push_back(*b);
    const auto lib = profiles();
    auto layout = print::readLayout(model.document());
    if (!options.printerId.empty()) layout.printerId = options.printerId;
    if (!options.processId.empty()) layout.processId = options.processId;
    if (!options.materialId.empty()) layout.materialId = options.materialId;
    if (layout.materialId.empty()) {
        // A built-in material of the listing's family ("PETG" -> generic PETG).
        for (const auto& m : lib.materials)
            if (util::lower(print::toString(m.family)) == util::lower(listing.print.material)) {
                layout.materialId = m.id;
                break;
            }
    }
    out.plan = print::buildPlan(bodies, layout, lib, print::PlanOptions{}, model.document().extra("colors"));
    if (bodies.empty()) return out;

    const fs::path dir = subdir.empty() ? root / "files" : root / "files" / util::pathFromUtf8(subdir);
    fs::create_directories(dir);
    const std::string rel = subdir.empty() ? "files/" : "files/" + subdir + "/";

    if (target.includes("3mf")) {
        progress.tick("3mf", subdir);
        print::PlanExportOptions eo;
        eo.title = title;
        const auto r = print::exportThreeMf(out.plan, dir / util::pathFromUtf8(slug + ".3mf"), eo);
        if (!r.ok()) out.issues.push_back({Severity::Error, "files.3mf", "3MF export failed: " + r.error, rel + slug + ".3mf", {rel + slug + ".3mf", r.error}});
        for (const auto& f : r.files) out.written.push_back(rel + util::pathString(f.filename()));
    }
    if (target.includes("stl")) {
        std::vector<print::StlZipEntry> entries;
        for (const auto& b : out.plan.bodies) {
            if (!b.solid || b.excluded) continue;
            // Centred on the origin, lying on z = 0 in its print orientation.
            const auto box = print::meshBounds(b.mesh);
            const double cx = (box.min.x + box.max.x) / 2, cy = (box.min.y + box.max.y) / 2;
            entries.push_back({b.name, print::transformedMesh(b.mesh, print::translationMatrix(-cx, -cy, -box.min.z)), 0});
        }
        const auto names = print::stlFileNames(entries);
        const fs::path stlDir = target.includes("3mf") || target.includes("step") ? dir / "stl" : dir;
        const std::string stlRel = stlDir == dir ? rel : rel + "stl/";
        fs::create_directories(stlDir);
        for (std::size_t i = 0; i < entries.size(); ++i) {
            progress.tick("stl", names[i]);
            try {
                util::writeFile(stlDir / util::pathFromUtf8(names[i]), print::binaryStl(entries[i].mesh, title));
                out.written.push_back(stlRel + names[i]);
            } catch (const std::exception& e) {
                out.issues.push_back({Severity::Error, "files.stl", e.what(), stlRel + names[i], {stlRel + names[i], e.what()}});
            }
        }
    }
    if (target.includes("step")) {
        if (!options.stepWriter) {
            out.issues.push_back({Severity::Warning, "files.step-missing",
                                  "No STEP exporter was available, so the package has no STEP file for changes.", ""});
        } else {
            progress.tick("step", subdir);
            const fs::path p = dir / util::pathFromUtf8(slug + ".step");
            const std::string err = options.stepWriter(bodies, title, p);
            if (!err.empty()) out.issues.push_back({Severity::Error, "files.step", "STEP export failed: " + err, rel + slug + ".step", {rel + slug + ".step", err}});
            else out.written.push_back(rel + slug + ".step");
        }
    }
    return out;
}

void listFiles(const fs::path& root, std::vector<PackageFile>& files) {
    std::error_code ec;
    std::vector<PackageFile> found;
    for (auto it = fs::recursive_directory_iterator(root, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (!it->is_regular_file()) continue;
        PackageFile f;
        f.path = util::pathString(fs::relative(it->path(), root));
        for (char& c : f.path)
            if (c == '\\') c = '/';
        f.size = it->file_size(ec);
        const std::string top = f.path.substr(0, f.path.find('/'));
        if (top == "files") f.kind = "model";
        else if (top == "images") f.kind = "image";
        else if (top == "media") f.kind = "media";
        else if (f.path.size() > 5 && (f.path.substr(f.path.size() - 5) == ".json" || f.path.substr(f.path.size() - 4) == ".csv"))
            f.kind = "data";
        else f.kind = "text";
        found.push_back(f);
    }
    std::sort(found.begin(), found.end(), [](const PackageFile& a, const PackageFile& b) { return a.path < b.path; });
    files = std::move(found);
}

}  // namespace

// ----- Reports -----

nlohmann::json CheckReport::toJson() const {
    nlohmann::json list = nlohmann::json::array();
    int errors = 0, warnings = 0;
    for (const auto& i : issues) {
        list.push_back(publish::toJson(i));
        if (i.severity == Severity::Error) ++errors;
        else if (i.severity == Severity::Warning) ++warnings;
    }
    return {{"target", targetId}, {"ok", ok()}, {"errors", errors}, {"warnings", warnings}, {"issues", list}};
}

nlohmann::json PackageResult::toJson() const {
    nlohmann::json files_ = nlohmann::json::array();
    for (const auto& f : files) files_.push_back({{"path", f.path}, {"kind", f.kind}, {"size", f.size}});
    nlohmann::json j{{"dir", util::pathString(dir)}, {"files", files_}, {"report", report.toJson()}};
    if (!zipPath.empty()) j["zip"] = util::pathString(zipPath);
    if (!error.empty()) j["error"] = error;
    return j;
}

// ----- Check -----

CheckReport checkListing(const features::Model& model, const Listing& listing, const Target& target,
                         const std::vector<ImageInput>& images, const CheckOptions& options) {
    CheckReport rep;
    rep.targetId = target.id;
    auto add = [&](Severity s, const char* code, std::string msg, std::string subject = {},
                   std::vector<std::string> args = {}) {
        rep.issues.push_back({s, code, std::move(msg), std::move(subject), std::move(args)});
    };
    auto sev = [](bool uncertain) { return uncertain ? Severity::Warning : Severity::Error; };

    // Text fields.
    auto text = [&](const char* key, const std::string& value) {
        const FieldRule* r = target.field(key);
        if (!r) return;
        if (util::trim(value).empty()) {
            if (r->required) add(Severity::Error, "field.missing", "'" + r->label + "' is required on " + target.name + ".", key, {r->label, target.name});
            return;
        }
        const std::size_t n = util::utf8Length(value);
        if (r->maxLength > 0 && n > static_cast<std::size_t>(r->maxLength))
            add(sev(r->uncertain), "field.too-long",
                "'" + r->label + "' has " + std::to_string(n) + " characters; " + target.name + " allows " +
                    std::to_string(r->maxLength) + ".",
                key, {r->label, std::to_string(n), std::to_string(r->maxLength), target.name});
    };
    text("title", listing.title);
    text("summary", listing.summary);
    text("description", listing.description);
    if (const FieldRule* r = target.field("category"); r && r->required) {
        const auto it = listing.siteCategories.find(target.id);
        if (it == listing.siteCategories.end())
            add(Severity::Info, "field.category",
                "Pick the category in " + target.name + "'s own list (generic: " + categoryLabel(listing.category) + ").",
                "category", {target.name, listing.category});
    }
    if (const FieldRule* r = target.field("tags")) {
        const int n = static_cast<int>(listing.tags.size());
        if (r->min > 0 && n < r->min)
            add(Severity::Warning, "tags.too-few", "Add at least " + std::to_string(r->min) + " tag(s); tags help people find the model.", "tags", {std::to_string(r->min)});
        if (r->max > 0 && n > r->max)
            add(sev(r->uncertain), "tags.too-many", target.name + " takes up to " + std::to_string(r->max) + " tags; you have " + std::to_string(n) + ".", "tags", {target.name, std::to_string(r->max), std::to_string(n)});
        if (r->itemMaxLength > 0)
            for (const auto& t : listing.tags)
                if (util::utf8Length(t) > static_cast<std::size_t>(r->itemMaxLength))
                    add(sev(r->uncertain), "tags.too-long", "Tag '" + t + "' is longer than " + std::to_string(r->itemMaxLength) + " characters.", "tags", {t, std::to_string(r->itemMaxLength)});
    }

    // Licence.
    const License* lic = findLicense(listing.license);
    if (lic && target.licenseLabel(lic->id).empty()) {
        std::string offered;
        for (const auto& [id, label] : target.licenseLabels) offered += (offered.empty() ? "" : ", ") + id;
        add(target.licensesUncertain ? Severity::Warning : Severity::Error, "license.not-offered",
            target.name + " does not offer " + lic->id + (offered.empty() ? "." : "; it offers: " + offered + "."), "license", {target.name, lic->id, offered});
    }
    for (auto& i : checkLicenses(listing.license, readProvenance(model.document()), {listing.paid}))
        rep.issues.push_back(i);
    if (listing.paid && !target.paidSupported)
        add(Severity::Error, "listing.paid", target.name + " is set up for free models here; " + target.paidNote, "paid", {target.name, target.paidNote});
    if (target.field("price") && listing.paid && listing.price <= 0)
        add(Severity::Warning, "listing.price", "The listing is paid but has no price.", "price");
    if (listing.aiAssisted) {
        add(Severity::Info, "listing.ai", "Mark the model as AI-assisted on the form if the site asks for it.", "aiAssisted");
    }

    // Images.
    int count = options.plannedRenders, photos = 0, renders = options.plannedRenders;
    double aspect = 0;
    const bool haveAspect = parseAspect(target.images.aspect, aspect);
    for (const auto& im : images) {
        const std::string name = util::pathString(im.path.filename());
        std::error_code ec;
        if (isMediaKind(im.kind)) {
            // A turntable animation or video: not a gallery picture.
            if (!fs::is_regular_file(im.path, ec)) {
                add(Severity::Warning, "media.missing", "Animation not found: " + util::pathString(im.path), name, {util::pathString(im.path)});
                continue;
            }
            const bool gif = im.kind == "turntable-gif";
            if (gif ? !target.images.gifAllowed : !target.images.videoAllowed) {
                add(Severity::Warning, "media.not-allowed",
                    name + ": " + target.name + (gif ? " does not take animated GIFs" : " does not take video uploads") +
                        "; it is left out of the package" + (gif ? "." : " (put it on a video site and link it)."),
                    name, {name, target.name, gif ? "gif" : "video"});
                continue;
            }
            const double mb = static_cast<double>(fs::file_size(im.path, ec)) / (1024.0 * 1024.0);
            if (target.images.maxMediaMB > 0 && mb > target.images.maxMediaMB)
                add(Severity::Warning, "media.too-big",
                    name + " is " + util::formatNumber(mb, 1) + " MB; " + target.name + " takes up to " +
                        util::formatNumber(target.images.maxMediaMB, 0) + " MB; it is left out of the package.",
                    name, {name, util::formatNumber(mb, 1), target.name, util::formatNumber(target.images.maxMediaMB, 0)});
            continue;
        }
        if (!fs::is_regular_file(im.path, ec)) {
            add(Severity::Error, "image.missing", "Image not found: " + util::pathString(im.path), name, {util::pathString(im.path)});
            continue;
        }
        ++count;
        if (im.kind == "photo") ++photos;
        else ++renders;
        const auto info = probeImage(im.path);
        if (!info) {
            add(Severity::Warning, "image.format", name + " is not a PNG, JPEG or WebP picture.", name, {name});
            continue;
        }
        if ((target.images.minWidth > 0 && info->width < target.images.minWidth) ||
            (target.images.minHeight > 0 && info->height < target.images.minHeight))
            add(Severity::Error, "image.too-small",
                name + " is " + std::to_string(info->width) + " x " + std::to_string(info->height) + "; " + target.name +
                    " needs at least " + std::to_string(target.images.minWidth) + " x " + std::to_string(target.images.minHeight) + ".",
                name, {name, std::to_string(info->width), std::to_string(info->height), target.name,
                       std::to_string(target.images.minWidth), std::to_string(target.images.minHeight)});
        if (haveAspect && info->height > 0) {
            const double a = static_cast<double>(info->width) / info->height;
            if (std::abs(a - aspect) / aspect > 0.03)
                add(target.images.aspectUncertain ? Severity::Info : Severity::Warning, "image.aspect",
                    name + " is not " + target.images.aspect + "; the site may crop it.", name, {name, target.images.aspect});
        }
    }
    if (target.images.min > 0 && count < target.images.min)
        add(Severity::Error, "images.too-few",
            target.name + " needs at least " + std::to_string(target.images.min) + " image(s); the package has " + std::to_string(count) + ".",
            "images", {target.name, std::to_string(target.images.min), std::to_string(count)});
    if (target.images.max > 0 && count > target.images.max)
        add(Severity::Warning, "images.too-many",
            target.name + " takes up to " + std::to_string(target.images.max) + " images; upload the first ones.", "images", {target.name, std::to_string(target.images.max)});
    if (target.images.minPhotos > 0 && photos < target.images.minPhotos) {
        const bool advice = target.images.minPhotosAdvice;
        add(advice ? Severity::Warning : Severity::Error, "images.photos",
            advice ? target.name + " strongly recommends a photo of the printed model; add one with kind 'photo'."
                   : target.name + " needs " + std::to_string(target.images.minPhotos) +
                         " real photos of the printed model from different angles; the package has " + std::to_string(photos) +
                         ". Print it and add the photos (kind 'photo').",
            "images", {target.name, std::to_string(target.images.minPhotos), std::to_string(photos), advice ? "advice" : ""});
    }
    if (!target.images.rendersAllowed && renders > 0)
        add(Severity::Warning, "images.renders", target.name + " does not accept renders; use photos.", "images", {target.name});
    if (!target.images.aiImagesAllowed)
        add(Severity::Info, "images.no-ai", target.name + " does not allow AI-generated covers; renders must match the model exactly (Niveleer's views are drawn from the model).", "images", {target.name});

    // Files.
    const auto split = splitBodies(model);
    if (split.printable.empty())
        add(Severity::Error, "files.empty", "No printable body: every body is hidden, a purchased part, reference only or not allowed to be shared.", "files");
    if (model.hasErrors()) add(Severity::Warning, "model.errors", "The design has feature errors; the files show its current state.", "files");
    for (const auto& s : split.skipped)
        if (s.reason != "hidden")
            add(Severity::Info, "files.skipped", "Body " + s.bodyId + " (" + s.name + ") is left out: " + s.reason + ".", s.bodyId, {s.bodyId, s.name, s.reason});
    if (target.files.threeMfProfile)
        add(Severity::Warning, "files.profile",
            target.name + " wants a 3MF project with a print profile: open files/*.3mf in your slicer, slice it, save it as a project and upload that.",
            "files", {target.name});
    if (target.includes("step") && !options.stepAvailable)
        add(Severity::Warning, "files.step-missing", "No STEP exporter is available; the package will have no STEP file.", "files");
    for (const auto& v : listing.variants)
        for (const auto& [name, expr] : v.parameters)
            if (!model.document().parameters().find(name))
                add(Severity::Warning, "variant.parameter", "Variant '" + v.name + "' sets '" + name + "', which is not a parameter of the design.", v.name, {v.name, name});
    return rep;
}

// ----- listing.md -----

std::string listingMarkdown(const Listing& l, const Target& t, const ModelFacts& facts,
                            const std::vector<PackageFile>& files) {
    std::string s = "# " + l.title + " - listing for " + t.name + "\n\n";
    if (!t.uploadUrl.empty())
        s += "Upload form: " + t.uploadUrl + (t.uploadUrlUncertain ? " (address not confirmed; start from " + t.homepage + " if it moved)" : "") + "\n\n";
    if (!t.checked.empty()) s += "Site rules checked: " + t.checked + ".\n\n";
    s += "Copy each block into the field of the same name, top to bottom.\n\n";
    auto label = [&](const char* key, const char* def) {
        const FieldRule* r = t.field(key);
        return r && !r->label.empty() ? r->label : std::string(def);
    };
    auto limit = [&](const char* key, const std::string& v) {
        const FieldRule* r = t.field(key);
        std::string out = "(" + std::to_string(util::utf8Length(v)) + " characters";
        if (r && r->maxLength > 0) out += " of " + std::to_string(r->maxLength);
        return out + ")";
    };
    for (const auto& key : t.fieldOrder) {
        if (key == "title") {
            s += "## " + label("title", "Title") + " " + limit("title", l.title) + "\n\n" + l.title + "\n\n";
        } else if (key == "summary") {
            if (l.summary.empty() && !t.field("summary")) continue;
            s += "## " + label("summary", "Summary") + " " + limit("summary", l.summary) + "\n\n" + l.summary + "\n\n";
        } else if (key == "description") {
            s += "## " + label("description", "Description") + "\n\n";
            if (!t.markdown) s += "_The site uses a formatted text editor: paste the text and set headings there._\n\n";
            s += "```markdown\n" + l.description + (l.description.empty() || l.description.back() == '\n' ? "" : "\n");
            if (!l.assemblyNotes.empty()) s += "\n## Assembly\n\n" + l.assemblyNotes + "\n";
            if (!t.field("print")) s += "\n## Print settings\n\n" + printSettingsMarkdown(l.print);
            if (l.aiAssisted) s += "\nMade with the help of an AI tool.\n";
            s += "```\n\n";
        } else if (key == "category") {
            s += "## " + label("category", "Category") + "\n\n";
            const auto it = l.siteCategories.find(t.id);
            s += it != l.siteCategories.end() ? it->second + "\n\n"
                                              : "Generic category: " + categoryLabel(l.category) + ". Pick the closest one in the site's list.\n\n";
        } else if (key == "tags") {
            const FieldRule* r = t.field("tags");
            s += "## " + label("tags", "Tags") + " (" + std::to_string(l.tags.size()) +
                 (r && r->max > 0 ? " of " + std::to_string(r->max) : std::string()) + ")\n\n" + util::join(l.tags, ", ") + "\n\n";
        } else if (key == "license") {
            s += "## Licence\n\n" + licenseFor(l, t) + "\n\n";
            if (!t.licenseNote.empty()) s += "_" + t.licenseNote + "_\n\n";
        } else if (key == "print") {
            s += "## " + label("print", "Print settings") + "\n\n" + printSettingsMarkdown(l.print) + "\n";
        } else if (key == "price") {
            s += "## " + label("price", "Price") + "\n\n" +
                 (l.paid ? util::formatNumber(l.price, 2) + (l.currency.empty() ? "" : " " + l.currency) : std::string("Free")) + "\n\n";
        } else if (key == "files") {
            s += "## Files to upload\n\n";
            bool any = false;
            for (const auto& f : files)
                if (f.kind == "model") {
                    s += "- " + f.path + " (" + fileSizeText(f.size) + ")\n";
                    any = true;
                }
            if (!any) s += "- (the files/ folder of the package)\n";
            if (!t.files.note.empty()) s += "\n_" + t.files.note + "_\n";
            s += "\n";
        } else if (key == "images") {
            s += "## Images, in this order\n\n";
            bool any = false;
            for (const auto& f : files)
                if (f.kind == "image") {
                    s += "- " + f.path + "\n";
                    any = true;
                }
            if (!any) s += "- (none yet)\n";
            for (const auto& f : files)
                if (f.kind == "media") s += "- " + f.path + " (animation or video, " + fileSizeText(f.size) + ")\n";
            for (const auto& r : t.images.rules) s += "\n- Rule: " + r;
            s += "\n\n";
        }
    }
    s += "## Facts\n\n";
    s += "- Size: " + util::formatNumber(facts.sizeX) + " x " + util::formatNumber(facts.sizeY) + " x " +
         util::formatNumber(facts.sizeZ) + " mm\n";
    s += "- Printable parts: " + std::to_string(facts.bodyCount) + "\n";
    if (!t.notes.empty()) {
        s += "\n## Notes for " + t.name + "\n\n";
        for (const auto& n : t.notes) s += "- " + n + "\n";
    }
    return s;
}

std::vector<ListingBlock> listingBlocks(const Listing& l, const Target& t) {
    std::vector<ListingBlock> out;
    auto label = [&](const char* key, const char* def) {
        const FieldRule* r = t.field(key);
        return r && !r->label.empty() ? r->label : std::string(def);
    };
    auto note = [&](const char* key) {
        const FieldRule* r = t.field(key);
        return r ? r->note : std::string();
    };
    for (const auto& key : t.fieldOrder) {
        ListingBlock b;
        b.key = key;
        if (key == "title") {
            b.label = label("title", "Title");
            b.text = l.title;
            if (const FieldRule* r = t.field("title"); r && r->maxLength > 0)
                b.note = std::to_string(util::utf8Length(l.title)) + " of " + std::to_string(r->maxLength) + " characters";
        } else if (key == "summary") {
            if (l.summary.empty() && !t.field("summary")) continue;
            b.label = label("summary", "Summary");
            b.text = l.summary;
            if (const FieldRule* r = t.field("summary"); r && r->maxLength > 0)
                b.note = std::to_string(util::utf8Length(l.summary)) + " of " + std::to_string(r->maxLength) + " characters";
        } else if (key == "description") {
            b.label = label("description", "Description");
            b.text = l.description;
            if (!b.text.empty() && b.text.back() != '\n') b.text += "\n";
            if (!l.assemblyNotes.empty()) b.text += "\n## Assembly\n\n" + l.assemblyNotes + "\n";
            if (!t.field("print")) b.text += "\n## Print settings\n\n" + printSettingsMarkdown(l.print);
            if (l.aiAssisted) b.text += "\nMade with the help of an AI tool.\n";
            b.note = t.markdown ? std::string("Markdown") : std::string("formatted text editor: set headings there");
        } else if (key == "category") {
            b.label = label("category", "Category");
            const auto it = l.siteCategories.find(t.id);
            b.text = it != l.siteCategories.end() ? it->second : categoryLabel(l.category);
            b.note = it != l.siteCategories.end() ? note("category") : std::string("pick the closest one in the site's list");
        } else if (key == "tags") {
            b.label = label("tags", "Tags");
            b.text = util::join(l.tags, ", ");
            if (const FieldRule* r = t.field("tags"); r && r->max > 0)
                b.note = std::to_string(l.tags.size()) + " of " + std::to_string(r->max);
        } else if (key == "license") {
            b.label = "Licence";
            b.text = licenseFor(l, t);
            b.note = t.licenseNote;
        } else if (key == "print") {
            b.label = label("print", "Print settings");
            b.text = printSettingsMarkdown(l.print);
            b.note = note("print");
        } else if (key == "price") {
            b.label = label("price", "Price");
            b.text = l.paid ? util::formatNumber(l.price, 2) + (l.currency.empty() ? "" : " " + l.currency) : std::string("Free");
        } else if (key == "files") {
            b.label = "Files";
            b.note = t.files.note;
        } else if (key == "images") {
            b.label = "Images";
        } else {
            continue;
        }
        out.push_back(std::move(b));
    }
    return out;
}

// ----- Pictures -----

std::vector<ImageInput> renderStudioViews(const features::Model& model, const Target& target, const fs::path& dir) {
    std::vector<ImageInput> out;
    fs::create_directories(dir);
    const std::pair<const char*, const char*> views[] = {{"iso", "cover"}, {"front", "view"}, {"top", "view"}, {"right", "view"}};
    for (const auto& [view, kind] : views) {
        assist::RenderOptions ro;
        ro.view = view;
        ro.width = std::max(64, target.images.preferredWidth);
        ro.height = std::max(64, target.images.preferredHeight);
        ro.labels = false;
        ro.sketches = false;
        try {
            const auto img = assist::render(model, ro);
            const fs::path p = dir / (std::string("render-") + view + ".png");
            util::writeFile(p, assist::encodePng(img));
            out.push_back({p, kind, std::string(view) + " view"});
        } catch (const std::exception&) {
            // A view that cannot be drawn is skipped; the check counts what exists.
        }
    }
    return out;
}

// ----- Build -----

PackageResult buildPackage(const features::Model& model, const PackageOptions& options) {
    PackageResult res;
    const auto& targets = options.targets ? *options.targets : builtinTargets();
    const Target* target = findTarget(targets, options.targetId);
    if (!target) {
        res.error = "Unknown target '" + options.targetId + "'";
        return res;
    }
    if (options.outDir.empty()) {
        res.error = "No output folder";
        return res;
    }
    fs::path root = options.outDir.lexically_normal();
    if (!root.has_filename()) root = root.parent_path();
    res.dir = root;
    Listing listing = withDefaults(options.listing ? *options.listing : readListing(model.document()), model,
                                   options.documentPath);
    res.listing = listing;
    const std::string slug = util::fileSlug(listing.title);
    std::vector<Issue> buildIssues;
    Progress progress;
    progress.options = &options;
    {
        // Steps: per model set (the design and each variant) a 3MF, an STL per
        // part and a STEP; then the pictures, the animations, the texts and the ZIP.
        const int sets = 1 + (options.variants ? static_cast<int>(listing.variants.size()) : 0);
        const int parts = static_cast<int>(splitBodies(model).printable.size());
        const int perSet = (target->includes("3mf") ? 1 : 0) + (target->includes("stl") ? parts : 0) +
                           (target->includes("step") && options.stepWriter ? 1 : 0);
        progress.total = sets * perSet + (sets - 1) + 3 + (options.zip ? 1 : 0);
    }

    try {
        fs::create_directories(root);
        // A previous build of the same package leaves no stale files behind.
        for (const char* sub : {"files", "images", "media"}) fs::remove_all(root / sub);

        // Model files of the design and of every variant.
        auto main = exportModelFiles(model, options, listing, *target, root, "", listing.title, slug, progress);
        buildIssues.insert(buildIssues.end(), main.issues.begin(), main.issues.end());
        struct VariantOutcome {
            std::string name;
            print::Estimate total;
            ModelFacts facts;
        };
        std::vector<VariantOutcome> variants;
        if (options.variants) {
            for (const auto& v : listing.variants) {
                progress.tick("variant", v.name);
                core::Document copy = model.document();
                for (const auto& [name, expr] : v.parameters) {
                    core::Parameter p;
                    if (const auto* old = copy.parameters().find(name)) p = *old;
                    p.name = name;
                    p.expression = expr;
                    copy.setParameter(p);
                }
                features::Model vm(copy, model);
                vm.recompute();
                if (vm.hasErrors())
                    buildIssues.push_back({Severity::Warning, "variant.errors",
                                           "Variant '" + v.name + "' has feature errors with its parameter values.", v.name, {v.name}});
                const std::string vslug = util::fileSlug(v.name, "variant");
                auto r = exportModelFiles(vm, options, listing, *target, root, "variants/" + vslug,
                                          listing.title + " - " + v.name, slug + "-" + vslug, progress);
                buildIssues.insert(buildIssues.end(), r.issues.begin(), r.issues.end());
                variants.push_back({v.name, r.plan.total, modelFacts(vm)});
            }
        }

        // Images: the caller's, the listing's photos, studio views when there is no picture of the model.
        std::vector<ImageInput> images = allImages(options.images, listing, options.documentPath);
        progress.tick("images");
        const bool haveView = std::any_of(images.begin(), images.end(),
                                          [](const ImageInput& im) { return im.kind != "photo" && !isMediaKind(im.kind); });
        const fs::path renderDir = root / ".renders";
        if (options.generateViews && !haveView) {
            auto renders = renderStudioViews(model, *target, renderDir);
            images.insert(images.end(), renders.begin(), renders.end());
        }
        std::stable_sort(images.begin(), images.end(),
                         [](const ImageInput& a, const ImageInput& b) { return kindRank(a.kind) < kindRank(b.kind); });
        CheckOptions co;
        co.documentPath = options.documentPath;
        co.stepAvailable = static_cast<bool>(options.stepWriter);
        res.report = checkListing(model, listing, *target, images, co);
        // Not twice: the build reports these itself.
        res.report.issues.erase(std::remove_if(res.report.issues.begin(), res.report.issues.end(),
                                               [](const Issue& i) { return i.code == "files.step-missing"; }),
                                res.report.issues.end());
        fs::create_directories(root / "images");
        int n = 0;
        for (const auto& im : images) {
            std::error_code ec;
            if (isMediaKind(im.kind) || !fs::is_regular_file(im.path, ec)) continue;
            ++n;
            const std::string kind = n == 1 && target->images.coverFirst && im.kind != "photo" ? std::string("cover") : im.kind;
            char num[8];
            std::snprintf(num, sizeof num, "%02d", n);
            std::string ext = util::lower(util::pathString(im.path.extension()));
            if (ext.empty()) ext = ".png";
            const std::string caption = im.caption.empty() ? std::string() : "-" + util::fileSlug(im.caption, "");
            const fs::path dest = root / "images" / util::pathFromUtf8(std::string(num) + "-" + kind + caption + ext);
            fs::copy_file(im.path, dest, fs::copy_options::overwrite_existing);
        }
        fs::remove_all(renderDir);

        // The turntable animation and video, where the site takes them (the check said why not).
        progress.tick("media");
        for (const auto& im : images) {
            std::error_code ec;
            if (!isMediaKind(im.kind) || !fs::is_regular_file(im.path, ec)) continue;
            const bool gif = im.kind == "turntable-gif";
            if (gif ? !target->images.gifAllowed : !target->images.videoAllowed) continue;
            const double mb = static_cast<double>(fs::file_size(im.path, ec)) / (1024.0 * 1024.0);
            if (target->images.maxMediaMB > 0 && mb > target->images.maxMediaMB) continue;
            std::string ext = util::lower(util::pathString(im.path.extension()));
            if (ext.empty()) ext = gif ? ".gif" : ".mp4";
            fs::create_directories(root / "media");
            fs::copy_file(im.path, root / "media" / util::pathFromUtf8(slug + "-turntable" + ext),
                          fs::copy_options::overwrite_existing);
        }

        // File size limits.
        listFiles(root, res.files);
        if (target->files.maxFileMB > 0)
            for (const auto& f : res.files)
                if (f.kind == "model" && static_cast<double>(f.size) > target->files.maxFileMB * 1024 * 1024)
                    buildIssues.push_back({Severity::Error, "files.too-big",
                                           f.path + " is " + fileSizeText(f.size) + "; " + target->name + " takes up to " +
                                               util::formatNumber(target->files.maxFileMB, 0) + " MB per file" +
                                               (target->files.maxFileNote.empty() ? "." : " (" + target->files.maxFileNote + ")."),
                                           f.path,
                                           {f.path, util::formatNumber(static_cast<double>(f.size) / (1024.0 * 1024.0), 1),
                                            target->name, util::formatNumber(target->files.maxFileMB, 0)}});
        for (const auto& i : buildIssues) res.report.issues.push_back(i);

        // Texts.
        progress.tick("texts");
        const ModelFacts facts = modelFacts(model);
        const auto bom = buildBom(model);
        const auto provenance = readProvenance(model.document());
        const auto credits = attributionLines(provenance);
        const License* lic = findLicense(listing.license);
        const auto& plan = main.plan;

        std::string readme = "# " + listing.title + "\n\n";
        if (!listing.summary.empty()) readme += listing.summary + "\n\n";
        readme += "## Print card\n\n| | |\n|---|---|\n";
        readme += "| Size | " + util::formatNumber(facts.sizeX) + " x " + util::formatNumber(facts.sizeY) + " x " +
                  util::formatNumber(facts.sizeZ) + " mm |\n";
        readme += "| Printable parts | " + std::to_string(facts.bodyCount) + " |\n";
        readme += "| Part volume | " + util::formatNumber(facts.volume / 1000.0, 1) + " cm3 |\n";
        if (plan.total.printedVolume > 0) {
            readme += "| Filament (estimate) | " + util::formatNumber(plan.total.mass, 0) + " g, " +
                      util::formatNumber(plan.total.filamentLength / 1000.0, 1) + " m of " + plan.material.name + " |\n";
            // About 5 mm3/s of average flow, plus a quarter for travel and layer changes.
            const double minutes = plan.total.printedVolume / 5.0 * 1.25 / 60.0;
            readme += "| Print time (rough) | about " +
                      (minutes >= 60 ? util::formatNumber(std::floor(minutes / 60), 0) + " h " +
                                           util::formatNumber(std::fmod(minutes, 60.0), 0) + " min"
                                     : util::formatNumber(std::max(1.0, minutes), 0) + " min") +
                      "; your slicer gives the real time |\n";
        }
        readme += "| Plates | " + std::to_string(plan.plateCount) + " (" + plan.printer.name + ") |\n\n";
        readme += "### Settings\n\n" + printSettingsMarkdown(listing.print) + "\n";
        readme += "## Files\n\n";
        for (const auto& f : res.files)
            if (f.kind == "model") readme += "- " + f.path + " (" + fileSizeText(f.size) + ")\n";
        readme += "\nSTL files lie in their print orientation; the 3MF holds every part on its plate; STEP is for changes in any CAD program.\n\n";
        if (!variants.empty()) {
            readme += "## Variants\n\n| Variant | Size | Filament |\n|---|---|---|\n";
            for (const auto& v : variants)
                readme += "| " + v.name + " | " + util::formatNumber(v.facts.sizeX) + " x " + util::formatNumber(v.facts.sizeY) +
                          " x " + util::formatNumber(v.facts.sizeZ) + " mm | " + util::formatNumber(v.total.mass, 0) + " g |\n";
            readme += "\n";
        }
        readme += "## Parts list\n\n" + bomMarkdown(bom) + "\n";
        if (!listing.assemblyNotes.empty()) readme += "## Assembly\n\n" + listing.assemblyNotes + "\n\n";
        readme += "## Licence\n\n" + (lic ? lic->name + (lic->url.empty() ? "" : " - " + lic->url) : listing.license) + "\n\n";
        if (!credits.empty()) {
            readme += "## Credits\n\n";
            for (const auto& c : credits) readme += "- " + c + "\n";
            readme += "\n";
        }
        readme += "Designed in Niveleer (open-source parametric CAD).\n";
        util::writeFile(root / "README.md", readme);

        std::string license = listing.title + "\n\n";
        license += "Copyright (c) " + std::to_string(currentYear()) + " " + (listing.author.empty() ? std::string("the author") : listing.author) + "\n\n";
        if (lic) {
            if (lic->id == "ARR") license += "All rights reserved.\n\n" + lic->summary + "\n";
            else license += "Licensed under " + lic->name + " (" + lic->id + ").\n" + lic->url + "\n\n" + lic->summary + "\n";
        } else {
            license += "Licence: " + listing.license + "\n";
        }
        if (!credits.empty()) {
            license += "\nThird-party parts and their terms:\n\n";
            for (const auto& c : credits) license += "- " + c + "\n";
        }
        license += "\nThis summary is not the licence text; the address above has the full text.\n";
        util::writeFile(root / "LICENSE.txt", license);

        util::writeFile(root / "bom.md", "# Parts list - " + listing.title + "\n\n" + bomMarkdown(bom));
        util::writeFile(root / "bom.csv", bomCsv(bom));
        nlohmann::json lj = toJson(listing);
        lj["target"] = target->id;
        lj["licenseLabel"] = licenseFor(listing, *target);
        lj["facts"] = {{"size", {facts.sizeX, facts.sizeY, facts.sizeZ}}, {"volume", facts.volume}, {"bodies", facts.bodyCount}};
        nlohmann::json bj = nlohmann::json::array();
        for (const auto& b : bom) bj.push_back(toJson(b));
        lj["bom"] = bj;
        util::writeFile(root / "listing.json", lj.dump(2));
        util::writeFile(root / "report.json", res.report.toJson().dump(2));
        listFiles(root, res.files);
        util::writeFile(root / "listing.md", listingMarkdown(listing, *target, facts, res.files));
        listFiles(root, res.files);

        if (options.zip) {
            progress.tick("zip");
            res.zipPath = root.parent_path() / (util::pathString(root.filename()) + ".zip");
            std::vector<std::pair<std::string, fs::path>> entries;
            for (const auto& f : res.files) entries.push_back({f.path, root / util::pathFromUtf8(f.path)});
            const std::string err = detail::writeZip(res.zipPath, entries);
            if (!err.empty()) res.error = err;
        }
    } catch (const Cancelled&) {
        res.error = "cancelled";
        res.cancelled = true;
    } catch (const std::exception& e) {
        res.error = e.what();
    }
    return res;
}

}  // namespace modeler::publish
