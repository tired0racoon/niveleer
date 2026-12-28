// The publish package: everything needed to fill one catalogue site's upload
// form by hand, in one folder (and optionally one ZIP):
//
//   files/            3MF (plates, object names), one STL per printable body in
//                     its print orientation, STEP for changes; variants/<name>/...
//   images/           the pictures in upload order, cover first
//   listing.md        the form's fields in the site's order, licence as the site names it
//   listing.json      the same as data
//   README.md         print card: size, volume, filament estimate, settings,
//                     parts list, assembly notes, credits
//   LICENSE.txt       the chosen licence and the credits from provenance
//   bom.md, bom.csv   hardware to buy and parts to print
//   report.json       what the check found (missing photos, licence conflicts, ...)
//
// No network access: the user uploads the files through the site's form.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/kernel/kernel.h"
#include "modeler/publish/bom.h"
#include "modeler/publish/license.h"
#include "modeler/publish/metadata.h"
#include "modeler/publish/targets.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace modeler::features {
class Model;
}

namespace modeler::publish {

// An image supplied by the caller (render set, screenshots, photos).
struct ImageInput {
    std::filesystem::path path;
    // cover, view, turntable, orientation, photo (a real photo of the print);
    // turntable-video (MP4) and turntable-gif go to media/ where the site takes them
    std::string kind = "view";
    std::string caption;
};
const std::vector<std::string>& imageKinds();

struct ImageInfo {
    int width = 0, height = 0;
    std::string format;  // "png", "jpeg", "webp"
};
// Reads the size from the file header (PNG, JPEG, WebP); nullopt for other files.
std::optional<ImageInfo> probeImage(const std::filesystem::path& path);
std::optional<ImageInfo> probeImageBytes(const std::string& bytes);

// Writes the STEP file of the bodies; returns an error text, empty on success.
// The CLI and the app pass the STEP exporter of the formats plugin.
using StepWriter = std::function<std::string(const std::vector<kernel::Body>& bodies, const std::string& title,
                                             const std::filesystem::path& path)>;

struct CheckReport {
    std::string targetId;
    std::vector<Issue> issues;
    bool ok() const { return !hasErrors(issues); }
    nlohmann::json toJson() const;
};

struct CheckOptions {
    std::filesystem::path documentPath;  // relative photo paths in the listing start here
    int plannedRenders = 0;  // studio views the build will add (counted as views)
    bool stepAvailable = true;
    const std::vector<Target>* targets = nullptr;  // null: builtinTargets()
};

// Checks the listing, the licences and the images against a target. `images`
// are the caller's; the listing's photos are added as kind "photo".
CheckReport checkListing(const features::Model& model, const Listing& listing, const Target& target,
                         const std::vector<ImageInput>& images, const CheckOptions& options = {});

struct PackageOptions {
    std::string targetId = "generic";
    std::filesystem::path outDir;        // created; existing files with the same names are replaced
    std::filesystem::path documentPath;  // title default and base of relative photo paths
    bool zip = false;                    // also write <outDir>.zip with the whole folder
    std::vector<ImageInput> images;      // in the caller's order; sorted cover first
    // Render studio views (iso cover, front, top, right) when the caller gives
    // no cover or view image.
    bool generateViews = true;
    StepWriter stepWriter;               // empty: no STEP file (reported)
    std::string printerId, materialId, processId;  // print profiles; empty: the document's layout or defaults
    bool variants = true;                // export the listing's variants
    const std::vector<Target>* targets = nullptr;  // null: builtinTargets()
    // The listing to publish; empty optional: readListing(document) with defaults.
    std::optional<Listing> listing;
    // Called before each step: done and total steps, the step ("3mf", "stl",
    // "step", "variant", "images", "media", "texts", "zip") and what it works on
    // (a file, a variant). Return false to stop: the result's error is "cancelled".
    // Called on the thread that runs buildPackage.
    std::function<bool(int done, int total, const std::string& step, const std::string& detail)> progress;
};

struct PackageFile {
    std::string path;  // relative to the package folder, '/' separated
    std::string kind;  // "model", "image", "media", "text", "data"
    std::uintmax_t size = 0;
};

struct PackageResult {
    std::filesystem::path dir;
    std::filesystem::path zipPath;  // empty when no ZIP was asked for
    std::vector<PackageFile> files;
    Listing listing;                // with defaults filled in
    CheckReport report;
    std::string error;              // the package could not be written
    bool cancelled = false;         // stopped through PackageOptions::progress
    bool ok() const { return error.empty(); }
    nlohmann::json toJson() const;
};

// Builds the package. Errors of the check do not stop the build (the report
// lists them); only failures to write files do.
PackageResult buildPackage(const features::Model& model, const PackageOptions& options);

// Studio pictures drawn in software: iso (cover), front, top, right, at the
// target's preferred size, written as PNG into `dir`.
std::vector<ImageInput> renderStudioViews(const features::Model& model, const Target& target,
                                          const std::filesystem::path& dir);

// The text of listing.md; `files` (the package content) adds the files and images sections.
std::string listingMarkdown(const Listing& listing, const Target& target, const ModelFacts& facts,
                            const std::vector<PackageFile>& files = {});

// One field of the site's form with the text to paste into it, in the site's
// order (the upload helper shows each with a Copy button). Keys: title,
// summary, description (with the assembly notes, and the print settings when
// the site has no print field), category, tags, license, print, price; the
// "files" and "images" steps carry no text (the files are dragged in).
struct ListingBlock {
    std::string key;
    std::string label;  // the field's name on the site's form
    std::string text;   // what to paste
    std::string note;   // a hint: limits, "pick from the site's list", ...
};
std::vector<ListingBlock> listingBlocks(const Listing& listing, const Target& target);

}  // namespace modeler::publish
