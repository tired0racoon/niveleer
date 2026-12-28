// Licence catalogue, provenance and the compatibility checker.
// SPDX-License-Identifier: MIT
#include "modeler/publish/license.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace modeler;
using namespace modeler::publish;

namespace {

bool has(const std::vector<Issue>& issues, const std::string& code, Severity s) {
    return std::any_of(issues.begin(), issues.end(), [&](const Issue& i) { return i.code == code && i.severity == s; });
}
bool hasCode(const std::vector<Issue>& issues, const std::string& code) {
    return std::any_of(issues.begin(), issues.end(), [&](const Issue& i) { return i.code == code; });
}

ProvenanceEntry part(const std::string& license, const std::string& usage = "modified", const std::string& source = {}) {
    ProvenanceEntry e;
    e.title = "Part";
    e.license = license;
    e.usage = usage;
    e.source = source;
    return e;
}

}  // namespace

TEST_CASE("Licence catalogue has the expected entries and flags", "[publish][license]") {
    for (const char* id : {"CC0-1.0", "CC-BY-4.0", "CC-BY-SA-4.0", "CC-BY-NC-4.0", "CC-BY-NC-SA-4.0", "CC-BY-ND-4.0",
                           "CC-BY-NC-ND-4.0", "GPL-3.0", "CERN-OHL-S-2.0", "CERN-OHL-W-2.0", "CERN-OHL-P-2.0", "MIT", "ARR"})
        REQUIRE(findLicense(id));
    const auto* nc = findLicense("CC-BY-NC-4.0");
    CHECK_FALSE(nc->commercial);
    CHECK(nc->derivatives);
    const auto* nd = findLicense("CC-BY-ND-4.0");
    CHECK_FALSE(nd->derivatives);
    CHECK(nd->commercial);
    CHECK(findLicense("CC-BY-SA-4.0")->shareAlike);
    CHECK(findLicense("GPL-3.0")->shareAlike);
    CHECK_FALSE(findLicense("CC0-1.0")->attribution);
    CHECK_FALSE(findLicense("ARR")->redistribution);
    CHECK(findLicense("CERN-OHL-S-2.0")->shareAlike);
    CHECK_FALSE(findLicense("CERN-OHL-P-2.0")->shareAlike);
}

TEST_CASE("Licence lookup accepts common spellings", "[publish][license]") {
    CHECK(findLicense("cc0")->id == "CC0-1.0");
    CHECK(findLicense(" cc-by ")->id == "CC-BY-4.0");
    CHECK(findLicense("CC-by-nc-sa")->id == "CC-BY-NC-SA-4.0");
    CHECK(findLicense("gplv3")->id == "GPL-3.0");
    CHECK(findLicense("all-rights-reserved")->id == "ARR");
    CHECK(findLicense("cern-ohl-w")->id == "CERN-OHL-W-2.0");
    CHECK(findLicense("nonsense") == nullptr);
}

TEST_CASE("Missing or unknown listing licence is an error", "[publish][license]") {
    CHECK(has(checkLicenses("", {}), "license.missing", Severity::Error));
    CHECK(has(checkLicenses("WTFPL-9", {}), "license.unknown", Severity::Error));
    CHECK(checkLicenses("CC-BY-4.0", {}).empty());
}

TEST_CASE("Non-commercial parts may not be sold or relicensed for commercial use", "[publish][license]") {
    const std::vector<ProvenanceEntry> p = {part("CC-BY-NC-4.0")};
    CHECK(has(checkLicenses("CC-BY-NC-4.0", p, {true}), "license.nc-sold", Severity::Error));
    CHECK(has(checkLicenses("CC-BY-4.0", p), "license.nc-relicensed", Severity::Error));
    const auto ok = checkLicenses("CC-BY-NC-4.0", p);
    CHECK_FALSE(hasErrors(ok));
    CHECK(has(ok, "license.nc", Severity::Info));
}

TEST_CASE("No-derivatives parts may not be published modified", "[publish][license]") {
    CHECK(has(checkLicenses("CC-BY-ND-4.0", {part("CC-BY-ND-4.0")}), "license.nd-modified", Severity::Error));
    CHECK_FALSE(hasErrors(checkLicenses("CC-BY-4.0", {part("CC-BY-ND-4.0", "included")})));
    CHECK_FALSE(hasErrors(checkLicenses("CC-BY-4.0", {part("CC-BY-NC-ND-4.0", "reference")})));
}

TEST_CASE("Share-alike parts force the listing licence", "[publish][license]") {
    CHECK(has(checkLicenses("CC-BY-4.0", {part("CC-BY-SA-4.0")}), "license.share-alike", Severity::Error));
    CHECK_FALSE(hasErrors(checkLicenses("CC-BY-SA-4.0", {part("CC-BY-SA-4.0")})));
    // BY-SA 4.0 may go one way into GPL v3.
    CHECK_FALSE(hasErrors(checkLicenses("GPL-3.0", {part("CC-BY-SA-4.0")})));
    CHECK(hasErrors(checkLicenses("CC-BY-SA-4.0", {part("GPL-3.0")})));
    CHECK(hasErrors(checkLicenses("ARR", {part("GPL-3.0")})));
    CHECK_FALSE(hasErrors(checkLicenses("CERN-OHL-S-2.0", {part("CERN-OHL-W-2.0")})));
    // Unchanged copies keep their own licence: a warning only.
    const auto inc = checkLicenses("CC-BY-4.0", {part("CC-BY-SA-4.0", "included")});
    CHECK_FALSE(hasErrors(inc));
    CHECK(has(inc, "license.share-alike-included", Severity::Warning));
}

TEST_CASE("Sources without redistribution may only be linked", "[publish][license]") {
    const auto grab = part("", "modified", "grabcad");
    const auto t = effectiveTerms(grab);
    CHECK(t.known);
    CHECK_FALSE(t.redistribution);
    CHECK_FALSE(t.commercial);
    const auto issues = checkLicenses("CC-BY-NC-4.0", {grab});
    CHECK(has(issues, "provenance.no-redistribution", Severity::Error));
    // Used for reference only: nothing is published, so no error.
    const auto ref = checkLicenses("CC-BY-4.0", {part("", "reference", "grabcad")});
    CHECK_FALSE(hasErrors(ref));
    CHECK(has(ref, "provenance.reference", Severity::Info));
    // Supplier data may not be modified.
    CHECK(has(checkLicenses("CC-BY-4.0", {part("", "modified", "misumi")}), "license.nd-modified", Severity::Error));
}

TEST_CASE("Known sources supply default licences", "[publish][license]") {
    const auto kicad = effectiveTerms(part("", "modified", "kicad"));
    CHECK(kicad.licenseId == "CC-BY-SA-4.0");
    CHECK_FALSE(kicad.shareAlike);  // the library's design exception
    const auto kicadIssues = checkLicenses("CC-BY-4.0", {part("", "modified", "kicad")});
    CHECK_FALSE(hasErrors(kicadIssues));
    CHECK(hasCode(kicadIssues, "license.design-exception"));
    const auto fc = effectiveTerms(part("", "modified", "freecad-library"));
    CHECK(fc.licenseId == "CC-BY-3.0");
    CHECK(fc.attribution);
    CHECK(has(checkLicenses("CC-BY-4.0", {part("", "modified", "freecad-library")}), "license.attribution", Severity::Info));
    // An explicit licence on the entry wins over the source's default.
    CHECK(effectiveTerms(part("CC0-1.0", "modified", "catalog-remix")).licenseId == "CC0-1.0");
}

TEST_CASE("Unknown terms give a warning", "[publish][license]") {
    const auto issues = checkLicenses("CC-BY-4.0", {part("", "modified", "a forum post")});
    CHECK(has(issues, "provenance.unknown-terms", Severity::Warning));
    CHECK(has(checkLicenses("CC-BY-4.0", {part("", "modified", "catalog-remix")}), "provenance.unknown-terms", Severity::Warning));
    CHECK_FALSE(hasCode(checkLicenses("CC-BY-4.0", {part("", "modified", "own")}), "provenance.unknown-terms"));
}

TEST_CASE("Provenance round-trips through the document", "[publish][license]") {
    core::Document doc;
    ProvenanceEntry e;
    e.featureId = "f3";
    e.bodyId = "f3.b1";
    e.source = "kicad";
    e.title = "USB-C connector";
    e.url = "https://example.org/usb-c";
    e.author = "Someone";
    e.usage = "reference";
    writeProvenance(doc, {e, part("CC-BY-4.0")});
    const auto back = readProvenance(doc);
    REQUIRE(back.size() == 2);
    CHECK(back[0].featureId == "f3");
    CHECK(back[0].bodyId == "f3.b1");
    CHECK(back[0].usage == "reference");
    CHECK(back[0].url == e.url);
    CHECK(back[1].license == "CC-BY-4.0");
    const auto doc2 = core::Document::fromJson(doc.toJson());
    CHECK(readProvenance(doc2).size() == 2);
    const auto lines = attributionLines(back);
    REQUIRE(lines.size() == 2);
    CHECK(lines[0].find("USB-C connector by Someone") != std::string::npos);
    CHECK(lines[0].find("reference only") != std::string::npos);
    writeProvenance(doc, {});
    CHECK(readProvenance(doc).empty());
}
