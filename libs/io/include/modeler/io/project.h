// Projects: a folder that keeps several designs, each with its saved versions.
//
//   <project>/project.json                  {"format": "niveleer-project", "name", "created"}
//   <project>/designs/<id>/design.json      {"name", "created", "versions": [...]}
//   <project>/designs/<id>/v0001.mdl        version 1 of the design (see mdl.h)
//   <project>/designs/<id>/v0001.png        its thumbnail (optional)
//   <project>/.trash/                       removed designs, kept until emptied by hand
//
// Versions are never overwritten: saving adds the next number, and an old version
// is brought back by saving it again as the newest. Version files dropped into a
// design folder by hand are picked up even when design.json does not list them.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/document.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace modeler::io {

struct VersionInfo {
    int number = 0;
    std::int64_t savedAt = 0;  // seconds since the Unix epoch
    std::string comment;
    int features = 0;  // timeline length when saved
    std::filesystem::path file;
    std::filesystem::path thumbnail;  // empty when there is none
};

struct DesignInfo {
    std::string id;  // folder name; stays when the design is renamed
    std::string name;
    std::int64_t createdAt = 0;
    std::vector<VersionInfo> versions;  // oldest first
    std::filesystem::path dir;

    int latest() const { return versions.empty() ? 0 : versions.back().number; }
    const VersionInfo* version(int number) const;  // 0 = latest; null if none
    std::int64_t changedAt() const { return versions.empty() ? createdAt : versions.back().savedAt; }
};

class Project {
public:
    // Creates the project folder (and its parents). Throws IoError when the folder
    // already holds a project or cannot be written.
    static Project create(const std::filesystem::path& dir, const std::string& name);
    static Project open(const std::filesystem::path& dir);
    static bool isProject(const std::filesystem::path& dir);

    const std::filesystem::path& dir() const { return dir_; }
    const std::string& name() const { return name_; }
    void rename(const std::string& name);

    // Most recently changed first.
    std::vector<DesignInfo> designs() const;
    std::optional<DesignInfo> design(const std::string& id) const;

    // A new design without versions; the name is made unique ("Part", "Part 2", ...).
    std::string addDesign(const std::string& name);
    // Saves the next version and returns its number. thumbnailPng may be empty.
    int saveVersion(const std::string& id, const core::Document& doc, const std::string& thumbnailPng = {},
                    const std::string& comment = {});
    // version 0 = the newest. Throws IoError when the design or version is missing.
    core::Document load(const std::string& id, int version = 0) const;

    void renameDesign(const std::string& id, const std::string& name);
    void setComment(const std::string& id, int version, const std::string& comment);
    // A new design whose first version is a copy of the given one (0 = newest).
    std::string duplicateDesign(const std::string& id, int version, const std::string& name);
    // Copies an .mdl/.json file in as a new design.
    std::string importDesign(const std::filesystem::path& file, const std::string& name);
    // Moves the design folder into .trash.
    void removeDesign(const std::string& id);

    // A name not used by another design: "name", "name 2", "name 3", ...
    std::string uniqueName(const std::string& name, const std::string& exceptId = {}) const;

private:
    explicit Project(std::filesystem::path dir) : dir_(std::move(dir)) {}
    void writeManifest() const;
    std::filesystem::path designDir(const std::string& id) const;
    DesignInfo readDesign(const std::filesystem::path& dir) const;
    void writeDesign(const DesignInfo& d) const;

    std::filesystem::path dir_;
    std::string name_;
    std::int64_t createdAt_ = 0;
};

}  // namespace modeler::io
