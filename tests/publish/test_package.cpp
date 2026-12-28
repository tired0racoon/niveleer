// Parts list, image probing, checks and the package build on a small design.
// SPDX-License-Identifier: MIT
#include "modeler/features/model.h"
#include "modeler/publish/publish.h"
#include "unique_temp.h"

#if defined(PUBLISH_TEST_FASTENERS)
#  include "modeler/generators/fasteners.h"
#endif
#if defined(PUBLISH_TEST_PARTS)
#  include "modeler/generators/parts.h"
#endif
#if defined(PUBLISH_TEST_PARTS) && defined(PUBLISH_TEST_FASTENERS)
#  include "modeler/kernel/kernel.h"
#  include <BRepAdaptor_Surface.hxx>
#  include <TopoDS.hxx>
#  include <cmath>
#endif

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <fstream>
#include <set>

using namespace modeler;
using namespace modeler::publish;
namespace fs = std::filesystem;

namespace {

features::FeatureRegistry registry() {
    auto r = features::FeatureRegistry::withBuiltins();
#if defined(PUBLISH_TEST_FASTENERS)
    generators::registerFastenerFeatures(r);
#endif
#if defined(PUBLISH_TEST_PARTS)
    generators::parts::registerPartFeatures(r);
#endif
    return r;
}

// A 40 x 30 x 12 block with an insert hole, a counterbored bolt hole and a nut trap.
core::Document bracket() {
    core::Document doc;
    doc.setParameter({"width", "40 mm", core::ValueKind::Length, ""});
    doc.addFeature("box", {{"width", "width"}, {"depth", "30"}, {"height", "12"}});
#if defined(PUBLISH_TEST_FASTENERS)
    doc.addFeature("insert_hole", {{"size", "M3"}, {"face", "f1|f1:zmax"}, {"position", nlohmann::json::array({10, 15, 12})}});
    doc.addFeature("bolt_hole", {{"size", "M4"}, {"head", "counterbore"}, {"face", "f1|f1:zmax"}, {"position", nlohmann::json::array({28, 15, 12})}});
    doc.addFeature("nut_trap", {{"size", "M3"}, {"face", "f1|f1:zmin"}, {"position", nlohmann::json::array({10, 15, 0})}});
    doc.addFeature("insert_hole", {{"size", "M3"}, {"face", "f1|f1:zmax"}, {"position", nlohmann::json::array({20, 22, 12})}});
#endif
    return doc;
}

const BomItem* find(const std::vector<BomItem>& items, const std::string& prefix) {
    for (const auto& i : items)
        if (i.name.rfind(prefix, 0) == 0) return &i;
    return nullptr;
}

bool hasIssue(const CheckReport& r, const std::string& code, Severity s) {
    return std::any_of(r.issues.begin(), r.issues.end(), [&](const Issue& i) { return i.code == code && i.severity == s; });
}

std::string pngHeader(unsigned w, unsigned h) {
    std::string b = "\x89PNG\r\n\x1a\n";
    b += std::string("\0\0\0\x0dIHDR", 8);
    for (unsigned v : {w, h})
        for (int s = 24; s >= 0; s -= 8) b += static_cast<char>((v >> s) & 0xFF);
    b += std::string(5, '\0');
    return b;
}

void writeBytes(const fs::path& p, const std::string& b) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << b;
}

}  // namespace

#if defined(PUBLISH_TEST_FASTENERS)
TEST_CASE("Parts list from fastener features", "[publish][bom]") {
    auto doc = bracket();
    doc.addFeature("thread", {{"mode", "bolt"}, {"size", "M8"}});
    const auto items = hardwareBom(doc);
    const auto* insert = find(items, "Heat-set threaded insert M3");
    REQUIRE(insert);
    CHECK(insert->quantity == 2);
    CHECK(insert->featureIds.size() == 2);
    CHECK(insert->kind == "purchased");
    const auto* screw = find(items, "Socket head cap screw M4");
    REQUIRE(screw);
    CHECK(screw->standard == "ISO 4762");
    CHECK(screw->size.find("length to choose") != std::string::npos);
    const auto* nut = find(items, "Hex nut M3");
    REQUIRE(nut);
    CHECK(nut->standard == "ISO 4032");
    const auto* bolt = find(items, "Printed bolt M8");
    REQUIRE(bolt);
    CHECK(bolt->kind == "printed");
    // Suppressed and rolled-back features do not count.
    doc.setSuppressed("f2", true);
    CHECK(find(hardwareBom(doc), "Heat-set threaded insert M3")->quantity == 1);
    doc.setMarker(1);
    CHECK(hardwareBom(doc).empty());
    const std::string md = bomMarkdown(items), csv = bomCsv(items);
    CHECK(md.find("| 2 | Heat-set threaded insert M3") != std::string::npos);
    CHECK(csv.find("2,Heat-set threaded insert M3,M3") != std::string::npos);
}
#endif

#if defined(PUBLISH_TEST_PARTS)
TEST_CASE("Standard parts are bought, not printed", "[publish][bom]") {
    REQUIRE(partsPackageAvailable());
    core::Document doc;
    doc.addFeature("box", {{"width", "30"}, {"depth", "30"}, {"height", "10"}});
    doc.addFeature("part_screw", {{"size", "M3"}});
    const auto reg = registry();
    features::Model model(doc, reg);
    model.recompute();
    REQUIRE_FALSE(model.hasErrors());
    REQUIRE(model.bodies().size() >= 2);
    const auto split = splitBodies(model);
    CHECK(split.printable.size() == 1);
    CHECK(std::any_of(split.skipped.begin(), split.skipped.end(), [](const auto& s) { return s.reason == "purchased part"; }));
    const auto items = buildBom(model);
    CHECK(std::any_of(items.begin(), items.end(), [](const BomItem& i) {
        return i.kind == "purchased" && i.name.find("screw") != std::string::npos && i.standard == "ISO 4762";
    }));
}
#endif

#if defined(PUBLISH_TEST_PARTS) && defined(PUBLISH_TEST_FASTENERS)
TEST_CASE("A screw left on the automatic size is listed with the size of its hole", "[publish][bom]") {
    core::Document doc;
    const std::string plate = doc.addFeature("box", {{"width", "30"}, {"depth", "30"}, {"height", "10"}});
    doc.addFeature("bolt_hole", {{"size", "M4"}, {"head", "counterbore"}, {"face", plate + "|" + plate + ":zmax"}});
    const auto reg = registry();
    features::Model model(doc, reg);
    model.recompute();
    REQUIRE_FALSE(model.hasErrors());
    // The round wall of the M4 clearance hole (radius about 2.2 mm).
    const kernel::Body* body = model.body(plate);
    REQUIRE(body);
    std::string wall;
    double err = 1e9;
    for (const auto& n : kernel::faceNames(*body)) {
        const TopoDS_Shape s = kernel::findByName(*body, n);
        if (s.IsNull() || s.ShapeType() != TopAbs_FACE) continue;
        BRepAdaptor_Surface surf(TopoDS::Face(s));
        if (surf.GetType() != GeomAbs_Cylinder) continue;
        const double e = std::abs(surf.Cylinder().Radius() - 2.0);
        if (e < err) err = e, wall = plate + "|" + n;
    }
    REQUIRE_FALSE(wall.empty());
    doc.addFeature("part_screw", {{"face", wall}, {"size", "auto"}, {"length", "12 mm"}});
    model.recompute();
    REQUIRE_FALSE(model.hasErrors());
    const auto items = buildBom(model);
    const auto screw = std::find_if(items.begin(), items.end(), [](const BomItem& i) {
        return i.kind == "purchased" && i.name.find("screw") != std::string::npos && i.featureIds.size() == 1 &&
               i.standard == "ISO 4762" && i.size.find("length to choose") == std::string::npos;
    });
    REQUIRE(screw != items.end());
    CHECK(screw->size.rfind("M4", 0) == 0);
    CHECK(screw->name.find("M4") != std::string::npos);
    // Without the model the automatic size is the default one.
    const auto plain = hardwareBom(doc);
    CHECK(std::none_of(plain.begin(), plain.end(), [](const BomItem& i) {
        return i.size.rfind("M4", 0) == 0 && i.size.find("length to choose") == std::string::npos;
    }));
}
#endif

TEST_CASE("Image sizes are read from the headers", "[publish][images]") {
    const auto png = probeImageBytes(pngHeader(1600, 1200));
    REQUIRE(png);
    CHECK(png->width == 1600);
    CHECK(png->height == 1200);
    CHECK(png->format == "png");
    // JPEG: SOI, an APP0 segment, then SOF0 with height 480 and width 640.
    std::string jpg = "\xFF\xD8";
    jpg += std::string("\xFF\xE0\x00\x06JFIF", 8);
    jpg += std::string("\xFF\xC0\x00\x11\x08\x01\xE0\x02\x80\x03", 10);
    jpg += std::string(16, '\0');
    const auto j = probeImageBytes(jpg);
    REQUIRE(j);
    CHECK(j->width == 640);
    CHECK(j->height == 480);
    CHECK(j->format == "jpeg");
    CHECK_FALSE(probeImageBytes("hello, not an image at all......"));
}

TEST_CASE("Check against a target's rules", "[publish][check]") {
    auto doc = bracket();
    const auto reg = registry();
    features::Model model(doc, reg);
    model.recompute();
    Listing l = withDefaults(Listing{}, model, "bracket.mdl");
    const fs::path dir = modeler::tests::uniqueTemp("publish-check");
    writeBytes(dir / "small.png", pngHeader(1600, 1200));

    // MakerWorld wants real photos.
    const auto mw = checkListing(model, l, *findBuiltinTarget("makerworld"), {{dir / "small.png", "cover", ""}});
    CHECK(hasIssue(mw, "images.photos", Severity::Error));
    CHECK(hasIssue(mw, "files.profile", Severity::Warning));
    CHECK_FALSE(mw.ok());
    std::vector<ImageInput> photos = {{dir / "small.png", "cover", ""}};
    for (int i = 0; i < 3; ++i) photos.push_back({dir / "small.png", "photo", ""});
    CHECK_FALSE(hasIssue(checkListing(model, l, *findBuiltinTarget("makerworld"), photos), "images.photos", Severity::Error));
    // MyMiniFactory only recommends a photo.
    CHECK(hasIssue(checkListing(model, l, *findBuiltinTarget("myminifactory"), {{dir / "small.png", "cover", ""}}),
                   "images.photos", Severity::Warning));

    // Printables: no images is an error, renders planned by the build count.
    const Target& pr = *findBuiltinTarget("printables");
    CHECK(hasIssue(checkListing(model, l, pr, {}), "images.too-few", Severity::Error));
    CheckOptions co;
    co.plannedRenders = 4;
    CHECK(checkListing(model, l, pr, {}, co).ok());
    CHECK(hasIssue(checkListing(model, l, pr, {{dir / "missing.png", "view", ""}}), "image.missing", Severity::Error));

    // A licence the site does not offer, and a paid listing on a free-only target.
    Listing cern = l;
    cern.license = "CERN-OHL-S-2.0";
    CHECK(hasIssue(checkListing(model, cern, pr, {}, co), "license.not-offered", Severity::Warning));
    Listing paid = l;
    paid.paid = true;
    CHECK(hasIssue(checkListing(model, paid, *findBuiltinTarget("thingiverse"), {}, co), "listing.paid", Severity::Error));

    // Licence conflicts from provenance show up in the check.
    ProvenanceEntry e;
    e.title = "Borrowed knob";
    e.license = "CC-BY-NC-4.0";
    writeProvenance(doc, {e});
    CHECK(hasIssue(checkListing(model, l, pr, {}, co), "license.nc-relicensed", Severity::Error));
}

TEST_CASE("Package build writes the expected files", "[publish][package]") {
    auto doc = bracket();
    Listing l;
    l.title = "Test Bracket";
    l.tags = {"bracket"};
    l.license = "CC-BY-4.0";
    l.author = "Tester";
    l.assemblyNotes = "Melt the inserts in.";
    l.variants = {{"Wide", {{"width", "60 mm"}}, ""}};
    writeListing(doc, l);
    const auto reg = registry();
    features::Model model(doc, reg);
    model.recompute();

    const fs::path out = modeler::tests::uniqueTemp("publish-pkg") / "pkg";
    const fs::path photos = modeler::tests::uniqueTemp("publish-photos");
    writeBytes(photos / "print.png", pngHeader(1600, 1200));

    PackageOptions po;
    po.targetId = "printables";
    po.outDir = out;
    po.zip = true;
    po.images = {{photos / "print.png", "photo", "on the wall"}};
    int stepCalls = 0;
    po.stepWriter = [&](const std::vector<kernel::Body>& bodies, const std::string&, const fs::path& p) {
        ++stepCalls;
        std::ofstream(p) << "ISO-10303-21; bodies " << bodies.size();
        return std::string();
    };
    const auto r = buildPackage(model, po);
    REQUIRE(r.ok());
    std::set<std::string> paths;
    for (const auto& f : r.files) paths.insert(f.path);
    for (const char* p : {"README.md", "LICENSE.txt", "listing.md", "listing.json", "bom.md", "bom.csv", "report.json",
                          "files/test-bracket.3mf", "files/test-bracket.step", "files/variants/wide/test-bracket-wide.3mf",
                          "files/variants/wide/test-bracket-wide.step"}) {
        INFO(p);
        CHECK(paths.count(p) == 1);
    }
    CHECK(stepCalls == 2);
    CHECK(std::any_of(paths.begin(), paths.end(), [](const std::string& p) { return p.rfind("files/stl/", 0) == 0 && p.size() > 14; }));
    CHECK(std::any_of(paths.begin(), paths.end(), [](const std::string& p) { return p.rfind("files/variants/wide/stl/", 0) == 0; }));
    // The photo is the only image given, so studio views are drawn; the cover comes first.
    std::vector<std::string> images;
    for (const auto& f : r.files)
        if (f.kind == "image") images.push_back(f.path);
    REQUIRE(images.size() == 5);
    CHECK(images[0].rfind("images/01-", 0) == 0);
    CHECK(std::count_if(images.begin(), images.end(), [](const std::string& p) { return p.find("photo") != std::string::npos; }) == 1);
    CHECK(probeImage(out / "images" / fs::path(images.back()).filename()).has_value());
    CHECK_FALSE(fs::exists(out / ".renders"));
    REQUIRE_FALSE(r.zipPath.empty());
    CHECK(fs::file_size(r.zipPath) > 1000);

    auto read = [&](const char* name) {
        std::ifstream f(out / name, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(f), {});
    };
    const std::string listing = read("listing.md");
    CHECK(listing.find("Creative Commons - Attribution") != std::string::npos);
    CHECK(listing.find("Test Bracket") != std::string::npos);
    CHECK(listing.find("files/test-bracket.3mf") != std::string::npos);
    const std::string readme = read("README.md");
    CHECK(readme.find("Print card") != std::string::npos);
    CHECK(readme.find("40 x 30 x 12 mm") != std::string::npos);
    CHECK(readme.find("60 x 30 x 12 mm") != std::string::npos);
    CHECK(readme.find("Melt the inserts in.") != std::string::npos);
#if defined(PUBLISH_TEST_FASTENERS)
    CHECK(readme.find("Heat-set threaded insert M3") != std::string::npos);
#endif
    CHECK(read("LICENSE.txt").find("Tester") != std::string::npos);
    CHECK(r.report.ok());
    const auto report = nlohmann::json::parse(read("report.json"));
    CHECK(report["target"] == "printables");

    // Building again replaces the package without stale files.
    po.images.clear();
    po.variants = false;
    const auto again = buildPackage(model, po);
    REQUIRE(again.ok());
    CHECK_FALSE(fs::exists(out / "files" / "variants"));
}

TEST_CASE("Unknown target and missing STEP exporter are reported", "[publish][package]") {
    auto doc = bracket();
    const auto reg = registry();
    features::Model model(doc, reg);
    model.recompute();
    PackageOptions po;
    po.targetId = "nowhere";
    po.outDir = modeler::tests::uniqueTemp("publish-bad");
    CHECK_FALSE(buildPackage(model, po).ok());
    po.targetId = "myminifactory";
    po.generateViews = false;
    const auto r = buildPackage(model, po);
    REQUIRE(r.ok());
    // MyMiniFactory gets STL only, so no STEP warning; no images is an error.
    CHECK(hasIssue(r.report, "images.too-few", Severity::Error));
    for (const auto& f : r.files) CHECK(f.path.find(".3mf") == std::string::npos);
    po.targetId = "generic";
    const auto g = buildPackage(model, po);
    CHECK(hasIssue(g.report, "files.step-missing", Severity::Warning));
}

TEST_CASE("Draft description and the blocks of the upload form", "[publish][listing]") {
    auto doc = bracket();
    const auto reg = registry();
    features::Model model(doc, reg);
    model.recompute();
    Listing l = withDefaults(Listing{}, model, "C:/designs/test_bracket.mdl");
    l.tags = {"bracket", "wall"};
    l.assemblyNotes = "Melt the inserts in.";
    l.variants = {{"Wide", {{"width", "60 mm"}}, ""}};

    const std::string d = draftDescription(model, l);
    CHECK(d.find("40 x 30 x 12 mm") != std::string::npos);
    CHECK(d.find("Wide: width = 60 mm") != std::string::npos);
    CHECK(d.find("Melt the inserts in.") == std::string::npos);  // added from its own field
#if defined(PUBLISH_TEST_FASTENERS)
    CHECK(d.find("## You will also need") != std::string::npos);
#endif

    l.description = d;
    const Target& mw = *findBuiltinTarget("makerworld");
    const auto blocks = listingBlocks(l, mw);
    REQUIRE(blocks.size() == mw.fieldOrder.size());
    for (std::size_t i = 0; i < blocks.size(); ++i) CHECK(blocks[i].key == mw.fieldOrder[i]);
    auto block = [&](const std::string& key) {
        for (const auto& b : blocks)
            if (b.key == key) return b;
        return ListingBlock{};
    };
    CHECK(block("title").text == "Test Bracket");
    CHECK(block("tags").text == "bracket, wall");
    CHECK(block("license").text == "CC BY");
    CHECK(block("description").text.find("## Assembly") != std::string::npos);
    CHECK(block("files").text.empty());
}

TEST_CASE("Findings carry a known code and their values; targets have Russian texts", "[publish][i18n]") {
    auto doc = bracket();
    writeProvenance(doc, {provenanceFromJson({{"source", "grabcad"}, {"title", "Motor"}}),
                          provenanceFromJson({{"source", "catalog-remix"}, {"license", "CC-BY-NC-4.0"}, {"title", "Clip"}})});
    const auto reg = registry();
    features::Model model(doc, reg);
    model.recompute();
    Listing l = withDefaults(Listing{}, model, "C:/designs/bracket.mdl");
    l.tags = {"a-very-long-tag-that-no-site-takes-because-it-is-long"};
    l.variants = {{"Wide", {{"nope", "1 mm"}}, ""}};
    std::set<std::string> known;
    for (const auto& [code, meaning] : issueCodes()) known.insert(code);
    for (const auto& t : builtinTargets()) {
        const auto r = checkListing(model, l, t, {{"C:/no/such/picture.png", "view", ""}});
        for (const auto& i : r.issues) {
            INFO(t.id << ": " << i.code);
            CHECK(known.count(i.code) == 1);
            if (i.code != "listing.price" && i.code != "listing.ai" && i.code != "license.missing" &&
                i.code != "files.empty" && i.code != "model.errors" && i.code != "files.step-missing")
                CHECK_FALSE(i.args.empty());
        }
        // Russian texts of the site's notes, one for one.
        const auto& ru = t.raw["i18n"]["ru"];
        REQUIRE(ru.is_object());
        CHECK(ru.value("notes", nlohmann::json::array()).size() == t.notes.size());
        CHECK(ru.value("rules", nlohmann::json::array()).size() == t.images.rules.size());
    }
}

TEST_CASE("Turntable animation goes to media/ where the site takes it; progress and stop", "[publish][package]") {
    auto doc = bracket();
    const auto reg = registry();
    features::Model model(doc, reg);
    model.recompute();
    const fs::path in = modeler::tests::uniqueTemp("publish-media");
    writeBytes(in / "turn.gif", std::string("GIF89a") + std::string(64, '\0'));
    writeBytes(in / "turn.mp4", std::string(64, '\1'));
    PackageOptions po;
    po.targetId = "printables";
    po.outDir = modeler::tests::uniqueTemp("publish-media-out") / "pkg";
    po.images = {{in / "turn.gif", "turntable-gif", ""}, {in / "turn.mp4", "turntable-video", ""}};
    std::vector<std::string> steps;
    int lastTotal = 0;
    po.progress = [&](int done, int total, const std::string& step, const std::string&) {
        CHECK(done <= total);
        lastTotal = total;
        steps.push_back(step);
        return true;
    };
    const auto r = buildPackage(model, po);
    REQUIRE(r.ok());
    CHECK(std::count(steps.begin(), steps.end(), "stl") >= 1);
    CHECK(std::find(steps.begin(), steps.end(), "media") != steps.end());
    CHECK(static_cast<int>(steps.size()) == lastTotal);
    bool gif = false, mp4 = false;
    for (const auto& f : r.files) {
        if (f.kind == "media" && f.path.find(".gif") != std::string::npos) gif = true;
        if (f.path.find(".mp4") != std::string::npos) mp4 = true;
    }
    CHECK(gif);
    CHECK_FALSE(mp4);  // Printables takes no video uploads
    CHECK(hasIssue(r.report, "media.not-allowed", Severity::Warning));
    std::ifstream md(po.outDir / "listing.md");
    const std::string text((std::istreambuf_iterator<char>(md)), {});
    CHECK(text.find("media/") != std::string::npos);

    // Stop at the third step.
    po.outDir = modeler::tests::uniqueTemp("publish-media-stop") / "pkg";
    po.progress = [](int done, int, const std::string&, const std::string&) { return done < 3; };
    const auto stopped = buildPackage(model, po);
    CHECK(stopped.cancelled);
    CHECK(stopped.error == "cancelled");
}
