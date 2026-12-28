// Catalogue targets: what one model catalogue site asks for on its upload form
// (fields and limits, licences and their labels on that site, image and file
// rules). Each target is a JSON file in resources/publish/targets; the files
// are compiled into the library, and a folder can override them.
//
// The data comes from public help pages and is dated ("checked"); rules
// marked uncertain only give warnings. Nothing here talks to the sites: the
// package is uploaded by hand through the site's own form.
// SPDX-License-Identifier: MIT
#pragma once

#include <nlohmann/json.hpp>

#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace modeler::publish {

using Json = nlohmann::json;

struct FieldRule {
    std::string label;   // the field's name on the site's form
    bool required = false;
    int maxLength = 0;   // characters; 0 = no known limit
    int min = 0, max = 0;  // tags: count limits (0 = none)
    int itemMaxLength = 0; // tags: characters per tag
    bool uncertain = false;
    std::string note;
};

struct ImageRules {
    int min = 0, max = 0;  // 0 = no limit
    int minWidth = 0, minHeight = 0;
    int preferredWidth = 1600, preferredHeight = 1200;  // size of generated images
    std::string aspect;                                 // "4:3", empty = any
    bool aspectUncertain = false;
    bool coverFirst = true;
    int minPhotos = 0;          // real photos of the printed model
    bool minPhotosAdvice = false;  // the photo rule is a recommendation (warning only)
    bool rendersAllowed = true;
    bool aiImagesAllowed = true;
    std::vector<std::string> rules;  // plain-text rules for the user
    // Animations and videos (the turntable): an animated GIF in the gallery,
    // an uploaded video file. Not allowed: left out of the package with a warning.
    bool gifAllowed = true;
    bool videoAllowed = false;
    double maxMediaMB = 0;  // per file; 0 = no known limit
};

struct FileRules {
    std::vector<std::string> formats;  // accepted extensions, lower case without dot
    std::vector<std::string> include;  // what the package writes: "3mf", "stl", "step"
    double maxFileMB = 0;              // 0 = no known limit
    std::string maxFileNote;
    bool threeMfProfile = false;       // the site wants a 3MF project with a slicer print profile
    std::string note;
};

struct Target {
    std::string id, name, homepage, uploadUrl, checked;
    bool uploadUrlUncertain = false;
    bool markdown = true;                 // the description field renders Markdown
    std::vector<std::string> fieldOrder;  // listing.md follows this order
    std::map<std::string, FieldRule> fields;  // title, summary, description, category, tags, print, price
    std::map<std::string, std::string> licenseLabels;  // licence id -> label on the site
    bool licensesUncertain = false;
    std::string licenseNote;
    bool paidSupported = false;
    std::string paidNote;
    ImageRules images;
    FileRules files;
    std::vector<std::string> required;  // listing items the site needs
    std::vector<std::string> notes;
    Json raw;  // the whole file

    const FieldRule* field(const std::string& key) const;
    // The site's label for a licence, empty when the site does not offer it.
    std::string licenseLabel(const std::string& licenseId) const;
    bool includes(const std::string& format) const;  // in files.include
    bool needs(const std::string& item) const;       // in required
};

// Throws std::runtime_error on a broken file (missing id or name).
Target targetFromJson(const Json& j);

// The targets compiled into the library, in a fixed order (printables,
// makerworld, thingiverse, cults3d, myminifactory, generic).
const std::vector<Target>& builtinTargets();
// The built-in targets with every <dir>/*.json added or replacing one by id.
// Files that cannot be read are reported in `errors`.
std::vector<Target> loadTargets(const std::filesystem::path& dir, std::vector<std::string>* errors = nullptr);
const Target* findTarget(const std::vector<Target>& targets, const std::string& id);
const Target* findBuiltinTarget(const std::string& id);

}  // namespace modeler::publish
