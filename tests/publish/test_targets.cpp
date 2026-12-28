// Catalogue target files.
// SPDX-License-Identifier: MIT
#include "modeler/publish/targets.h"
#include "unique_temp.h"

#include <catch2/catch_test_macros.hpp>

#include <fstream>

using namespace modeler::publish;
namespace fs = std::filesystem;

TEST_CASE("Every built-in target loads with the essentials", "[publish][targets]") {
    const auto& targets = builtinTargets();
    REQUIRE(targets.size() >= 6);
    CHECK(targets.front().id == "printables");
    for (const char* id : {"printables", "makerworld", "thingiverse", "cults3d", "myminifactory", "generic"}) {
        const Target* t = findBuiltinTarget(id);
        REQUIRE(t);
        INFO(id);
        CHECK_FALSE(t->name.empty());
        CHECK_FALSE(t->checked.empty());
        CHECK_FALSE(t->licenseLabels.empty());
        CHECK_FALSE(t->files.include.empty());
        REQUIRE(t->field("title"));
        CHECK(t->field("title")->required);
        CHECK_FALSE(t->fieldOrder.empty());
        CHECK(t->licenseLabel("CC-BY-4.0").size() > 0);
    }
}

TEST_CASE("Site rules from the target files", "[publish][targets]") {
    const Target* mw = findBuiltinTarget("makerworld");
    REQUIRE(mw);
    CHECK(mw->images.minPhotos >= 3);
    CHECK_FALSE(mw->images.aiImagesAllowed);
    CHECK(mw->files.threeMfProfile);
    CHECK(mw->includes("3mf"));
    const Target* mmf = findBuiltinTarget("MyMiniFactory");
    REQUIRE(mmf);
    CHECK(mmf->files.maxFileMB == 100);
    CHECK(mmf->images.minPhotosAdvice);
    const Target* cults = findBuiltinTarget("cults3d");
    REQUIRE(cults);
    CHECK(cults->paidSupported);
    CHECK(cults->field("price"));
    CHECK_FALSE(cults->licenseLabel("ARR").empty());
    const Target* tv = findBuiltinTarget("thingiverse");
    REQUIRE(tv);
    CHECK_FALSE(tv->licenseLabel("GPL-3.0").empty());
    CHECK(tv->licenseLabel("MIT").empty());
    CHECK(findBuiltinTarget("printables")->markdown);
    CHECK(findBuiltinTarget("nope") == nullptr);
}

TEST_CASE("The resource files are the compiled-in ones", "[publish][targets]") {
    std::vector<std::string> errors;
    const auto loaded = loadTargets(MODELER_PUBLISH_TARGET_DIR, &errors);
    CHECK(errors.empty());
    CHECK(loaded.size() == builtinTargets().size());
}

TEST_CASE("A folder adds and replaces targets", "[publish][targets]") {
    const fs::path dir = modeler::tests::uniqueTemp("publish-targets");
    fs::create_directories(dir);
    std::ofstream(dir / "mine.json") << R"({"id": "mine", "name": "My shop", "licenses": {"CC0-1.0": "Public"}})";
    std::ofstream(dir / "printables.json") << R"({"id": "printables", "name": "Replaced"})";
    std::ofstream(dir / "broken.json") << "{ not json";
    std::vector<std::string> errors;
    const auto t = loadTargets(dir, &errors);
    CHECK(errors.size() == 1);
    REQUIRE(findTarget(t, "mine"));
    CHECK(findTarget(t, "mine")->licenseLabel("CC0-1.0") == "Public");
    CHECK(findTarget(t, "printables")->name == "Replaced");
    CHECK_THROWS(targetFromJson(nlohmann::json{{"name", "no id"}}));
}
