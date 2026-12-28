// Listing metadata: what a catalogue page needs besides the files. Stored in
// the document extra "publish", so it travels with the .mdl file.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/document.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace modeler::features {
class Model;
}

namespace modeler::publish {

using Json = nlohmann::json;

struct PrintSettings {
    std::string material = "PLA";
    double layerHeight = 0.2;   // mm
    int perimeters = 2;
    double infill = 15;         // percent
    bool supports = false;
    std::string supportsWhere;  // "touching the bed only", "under the hook", ...
    double nozzle = 0.4;        // mm
    std::string printer;        // free text, optional
    std::string orientation;    // how to place it on the bed, free text
    std::string notes;

    friend bool operator==(const PrintSettings&, const PrintSettings&) = default;
};

// A size or configuration published as its own set of files: the document is
// recomputed with these parameter values (name -> expression, "60 mm").
struct Variant {
    std::string name;  // "S", "M", "L"
    std::map<std::string, std::string> parameters;
    std::string note;

    friend bool operator==(const Variant&, const Variant&) = default;
};

struct Listing {
    std::string title;
    std::string summary;      // one or two sentences
    std::string description;  // Markdown
    std::vector<std::string> tags;
    std::string category;     // generic category id, see genericCategories()
    std::string license;      // licence id, see licenses()
    std::string author;
    PrintSettings print;
    std::vector<Variant> variants;
    std::vector<std::string> photos;  // paths of real print photos (absolute, or relative to the document)
    std::string assemblyNotes;        // Markdown
    bool aiAssisted = false;  // generated with an AI tool (some sites ask to tag it)
    bool paid = false;        // sold rather than free
    double price = 0;
    std::string currency;
    // Site-specific category chosen by the user: target id -> category text.
    std::map<std::string, std::string> siteCategories;

    friend bool operator==(const Listing&, const Listing&) = default;
};

Json toJson(const PrintSettings& p);
PrintSettings printSettingsFromJson(const Json& j);
Json toJson(const Listing& l);
Listing listingFromJson(const Json& j);  // missing keys keep the defaults

Listing readListing(const core::Document& doc);         // empty Listing when none is stored
void writeListing(core::Document& doc, const Listing& listing);
bool hasListing(const core::Document& doc);

// Generic categories (id, English label); targets map them to their own lists.
const std::vector<std::pair<std::string, std::string>>& genericCategories();

// Facts read from the geometry, shown on the listing and in the print card.
struct ModelFacts {
    double sizeX = 0, sizeY = 0, sizeZ = 0;  // mm, bounding box of the printable bodies (design orientation)
    double volume = 0;                        // mm^3, solid volume of the printable bodies
    int bodyCount = 0;                        // printable bodies
    std::vector<std::string> bodyNames;
};
ModelFacts modelFacts(const features::Model& model);

// A fuller description written from the design, in English (the catalogues
// are read worldwide): what it is (the summary), its size and parts, the
// hardware to buy from the parts list and the variants. The print settings
// and the assembly notes are left out: the package and the upload helper add
// them from their own fields. Used by the publication panel's "draft" button.
std::string draftDescription(const features::Model& model, const Listing& listing);

// Fills empty fields from the document: title from the file name (or the
// first body name), a summary with the size, a description skeleton, the
// licence default CC-BY-4.0 and print settings from the document's print
// layout profiles. Filled fields are kept.
Listing withDefaults(const Listing& listing, const features::Model& model, const std::filesystem::path& documentPath);

// Sets one field from text, for the command line and simple editors:
//   title, summary, description, author, category, license, assembly,
//   tags ("a, b, c"), tags+ (adds), tags- (removes), photos ("p1; p2"), photos+,
//   ai, paid (true/false), price, currency,
//   print.material, print.layerHeight, print.perimeters, print.infill,
//   print.supports, print.supportsWhere, print.nozzle, print.printer,
//   print.orientation, print.notes,
//   variant.<name> ("width=60 mm; height=20 mm"; empty value removes it),
//   category.<target> (site category for that target).
// Returns an error text; empty on success.
std::string setField(Listing& listing, const std::string& key, const std::string& value);

}  // namespace modeler::publish
