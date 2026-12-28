// SPDX-License-Identifier: MIT
#include "modeler/publish/targets.h"

#include "embedded_targets.h"
#include "util.h"

#include <algorithm>
#include <stdexcept>

namespace modeler::publish {

namespace fs = std::filesystem;

const FieldRule* Target::field(const std::string& key) const {
    const auto it = fields.find(key);
    return it == fields.end() ? nullptr : &it->second;
}

std::string Target::licenseLabel(const std::string& licenseId) const {
    const auto it = licenseLabels.find(licenseId);
    return it == licenseLabels.end() ? std::string() : it->second;
}

bool Target::includes(const std::string& format) const {
    return std::find(files.include.begin(), files.include.end(), format) != files.include.end();
}

bool Target::needs(const std::string& item) const {
    return std::find(required.begin(), required.end(), item) != required.end();
}

Target targetFromJson(const Json& j) {
    if (!j.is_object()) throw std::runtime_error("A target must be a JSON object");
    Target t;
    t.raw = j;
    t.id = util::str(j, "id");
    t.name = util::str(j, "name");
    if (t.id.empty() || t.name.empty()) throw std::runtime_error("A target needs an id and a name");
    t.homepage = util::str(j, "homepage");
    t.uploadUrl = util::str(j, "uploadUrl");
    t.uploadUrlUncertain = util::flag(j, "uploadUrlUncertain", false);
    t.checked = util::str(j, "checked");
    t.markdown = util::flag(j, "markdown", true);
    if (j.contains("fields") && j["fields"].is_object()) {
        const auto& f = j["fields"];
        t.fieldOrder = util::strings(f, "order");
        for (const auto& [key, v] : f.items()) {
            if (key == "order" || !v.is_object()) continue;
            FieldRule r;
            r.label = util::str(v, "label", key);
            r.required = util::flag(v, "required", false);
            r.maxLength = util::integer(v, "maxLength", 0);
            r.min = util::integer(v, "min", 0);
            r.max = util::integer(v, "max", 0);
            r.itemMaxLength = util::integer(v, "itemMaxLength", util::integer(v, "maxLengthEach", 0));
            if (key == "tags") r.itemMaxLength = util::integer(v, "maxLength", r.itemMaxLength), r.maxLength = 0;
            r.uncertain = util::flag(v, "uncertain", false);
            r.note = util::str(v, "note");
            t.fields[key] = r;
        }
    }
    if (t.fieldOrder.empty()) t.fieldOrder = {"title", "summary", "category", "tags", "license", "description", "print", "files", "images"};
    if (j.contains("licenses") && j["licenses"].is_object())
        for (const auto& [id, label] : j["licenses"].items())
            if (label.is_string()) t.licenseLabels[id] = label.get<std::string>();
    t.licensesUncertain = util::flag(j, "licensesUncertain", false);
    t.licenseNote = util::str(j, "licenseNote");
    if (j.contains("paid")) {
        t.paidSupported = util::flag(j["paid"], "supported", false);
        t.paidNote = util::str(j["paid"], "note");
    }
    if (j.contains("images")) {
        const auto& im = j["images"];
        auto& r = t.images;
        r.min = util::integer(im, "min", 0);
        r.max = util::integer(im, "max", 0);
        r.minWidth = util::integer(im, "minWidth", 0);
        r.minHeight = util::integer(im, "minHeight", 0);
        r.preferredWidth = util::integer(im, "preferredWidth", r.preferredWidth);
        r.preferredHeight = util::integer(im, "preferredHeight", r.preferredHeight);
        r.aspect = util::str(im, "aspect");
        r.aspectUncertain = util::flag(im, "aspectUncertain", false);
        r.coverFirst = util::flag(im, "coverFirst", true);
        r.minPhotos = util::integer(im, "minPhotos", 0);
        r.minPhotosAdvice = util::flag(im, "minPhotosAdvice", false);
        r.rendersAllowed = util::flag(im, "rendersAllowed", true);
        r.aiImagesAllowed = util::flag(im, "aiImagesAllowed", true);
        r.rules = util::strings(im, "rules");
        r.gifAllowed = util::flag(im, "gif", true);
        r.videoAllowed = util::flag(im, "video", false);
        r.maxMediaMB = util::num(im, "maxMediaMB", 0);
    }
    if (j.contains("files")) {
        const auto& fj = j["files"];
        auto& r = t.files;
        for (auto s : util::strings(fj, "formats")) r.formats.push_back(util::lower(s));
        for (auto s : util::strings(fj, "include")) r.include.push_back(util::lower(s));
        r.maxFileMB = util::num(fj, "maxFileMB", 0);
        r.maxFileNote = util::str(fj, "maxFileMBNote");
        r.threeMfProfile = util::flag(fj, "threeMfProfile", false);
        r.note = util::str(fj, "note");
    }
    if (t.files.include.empty()) t.files.include = {"3mf", "stl", "step"};
    t.required = util::strings(j, "required");
    t.notes = util::strings(j, "notes");
    return t;
}

namespace {

int orderOf(const std::string& id) {
    static const char* order[] = {"printables", "makerworld", "thingiverse", "cults3d", "myminifactory", "generic"};
    for (int i = 0; i < 6; ++i)
        if (id == order[i]) return i;
    return 100;
}

void sortTargets(std::vector<Target>& v) {
    std::stable_sort(v.begin(), v.end(), [](const Target& a, const Target& b) {
        const int oa = orderOf(a.id), ob = orderOf(b.id);
        return oa != ob ? oa < ob : a.id < b.id;
    });
}

}  // namespace

const std::vector<Target>& builtinTargets() {
    static const std::vector<Target> list = [] {
        std::vector<Target> v;
        for (std::size_t i = 0; i < detail::kEmbeddedTargetCount; ++i) {
            const auto& e = detail::kEmbeddedTargets[i];
            v.push_back(targetFromJson(Json::parse(e.json)));  // a broken built-in file is a build error
        }
        sortTargets(v);
        return v;
    }();
    return list;
}

std::vector<Target> loadTargets(const fs::path& dir, std::vector<std::string>* errors) {
    std::vector<Target> out = builtinTargets();
    std::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec)) return out;
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(dir, ec))
        if (entry.is_regular_file() && util::lower(util::pathString(entry.path().extension())) == ".json")
            files.push_back(entry.path());
    std::sort(files.begin(), files.end());
    for (const auto& f : files) {
        try {
            Target t = targetFromJson(Json::parse(util::readFile(f)));
            auto it = std::find_if(out.begin(), out.end(), [&](const Target& x) { return x.id == t.id; });
            if (it != out.end()) *it = std::move(t);
            else out.push_back(std::move(t));
        } catch (const std::exception& e) {
            if (errors) errors->push_back(util::pathString(f) + ": " + e.what());
        }
    }
    sortTargets(out);
    return out;
}

const Target* findTarget(const std::vector<Target>& targets, const std::string& id) {
    const std::string key = util::lower(util::trim(id));
    for (const auto& t : targets)
        if (t.id == key) return &t;
    return nullptr;
}

const Target* findBuiltinTarget(const std::string& id) { return findTarget(builtinTargets(), id); }

}  // namespace modeler::publish
