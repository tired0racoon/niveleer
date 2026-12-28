// Licences and provenance for publishing a design on a model catalogue.
//
// The licence catalogue lists the licences a listing can use, with the four
// flags that decide what others may do with the files. Provenance records the
// parts of a design that came from somewhere else (an imported STEP model, a
// part rebuilt from somebody's drawing) with their source, author and terms;
// it is stored in the document extra "provenance". checkLicenses() compares
// the two and says what the listing may and may not do.
//
// This is a helper, not legal advice: the texts point at the licence and say
// what to check, the user decides.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/document.h"

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <vector>

namespace modeler::publish {

using Json = nlohmann::json;

struct License {
    std::string id;       // SPDX-style id: "CC-BY-4.0"; "ARR" = all rights reserved
    std::string name;     // "Creative Commons Attribution 4.0"
    std::string url;      // licence text
    std::string summary;  // one plain sentence
    bool commercial = true;    // others may sell prints or the files
    bool derivatives = true;   // others may publish modified versions
    bool shareAlike = false;   // modified versions must use the same licence
    bool attribution = true;   // others must credit the author
    bool redistribution = true;  // others may share the files at all
};

// Every licence known to the publisher, in the order a picker shows them.
const std::vector<License>& licenses();
// By id, case-insensitive; a few common spellings are accepted ("CC0",
// "CC-BY", "GPLv3", "all-rights-reserved", "standard-digital-file"). Null if unknown.
const License* findLicense(const std::string& id);

// A place parts commonly come from, with the terms that usually apply. The
// user can override the licence of each entry.
struct KnownSource {
    std::string id;          // "grabcad"
    std::string name;        // "GrabCAD community library"
    std::string license;     // default licence id, empty when the site has its own terms
    std::string terms;       // short text of the usual terms
    bool redistribution = true;  // the files may be shared further
    bool modification = true;    // the files may be changed
    bool commercial = true;      // prints or files may be sold
    // The licence waives share-alike for designs that merely use the part
    // (as the KiCad library exception does); copies of the part keep it.
    bool designException = false;
};
const std::vector<KnownSource>& knownSources();
const KnownSource* findKnownSource(const std::string& id);

// Where one part of the design came from.
struct ProvenanceEntry {
    std::string featureId;  // the import or derived feature, may be empty
    std::string bodyId;     // the body it made, may be empty
    std::string source;     // known source id or free text ("Customer drawing")
    std::string title;      // what it is: "NEMA 17 motor model"
    std::string url;
    std::string author;
    std::string license;    // licence id; empty = the known source's default or unknown
    std::string note;
    // How the design uses the part:
    //   "modified"  its geometry is in the published model and was changed (default)
    //   "included"  its geometry is in the published model unchanged
    //   "reference" it was used to fit or measure only; its body is left out of
    //               the files and the listing links to it
    std::string usage = "modified";
};

Json toJson(const ProvenanceEntry& e);
ProvenanceEntry provenanceFromJson(const Json& j);
// Document extra "provenance": {"entries": [...]}.
std::vector<ProvenanceEntry> readProvenance(const core::Document& doc);
void writeProvenance(core::Document& doc, const std::vector<ProvenanceEntry>& entries);

// The effective terms of one entry: its own licence, else the known source's.
struct EffectiveTerms {
    std::string licenseId;   // may be empty (unknown)
    bool known = false;      // a licence or a known source decides the terms
    bool redistribution = true, modification = true, commercial = true, shareAlike = false, attribution = true;
    std::string text;        // what applies, for README and LICENSE
};
EffectiveTerms effectiveTerms(const ProvenanceEntry& e);

enum class Severity { Info, Warning, Error };
const char* toString(Severity s);

// One finding of a check: a licence conflict, a missing photo, a too long title.
struct Issue {
    Severity severity = Severity::Warning;
    std::string code;     // stable id, e.g. "license.nc-sold"
    std::string message;  // plain English for the user
    std::string subject;  // what it is about: a field, a file, a provenance entry
    // The values in the message, in a fixed order per code, so a program can
    // word the finding in another language (see issueCodes()).
    std::vector<std::string> args;
};
// Every issue code the library reports, with the meaning of its args:
// "field.too-long: label, characters, limit, site". The app translates each.
const std::vector<std::pair<std::string, std::string>>& issueCodes();
Json toJson(const Issue& issue);
bool hasErrors(const std::vector<Issue>& issues);

struct LicenseCheckOptions {
    bool selling = false;   // the listing is paid, or prints are sold
};

// Checks the listing's licence against every provenance entry (parts used
// for reference only are not published and only get notes):
//   unknown or missing listing licence           -> error
//   non-commercial part, paid listing            -> error
//   non-commercial part, listing allows sale     -> error (pick an NC licence)
//   no-derivatives / no-modification part, modified -> error
//   share-alike part, modified, other licence    -> error (same licence needed)
//   share-alike part, included unchanged         -> warning (it keeps its licence)
//   source without redistribution, in the files  -> error (reference only: link it)
//   unknown terms                                -> warning
//   attribution needed                           -> info (README and LICENSE credit it)
std::vector<Issue> checkLicenses(const std::string& listingLicense, const std::vector<ProvenanceEntry>& provenance,
                                 const LicenseCheckOptions& options = {});

// Attribution lines for README and LICENSE: "<title> by <author> (<url>), <licence>".
std::vector<std::string> attributionLines(const std::vector<ProvenanceEntry>& provenance);

}  // namespace modeler::publish
