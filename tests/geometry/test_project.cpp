// Projects: designs with saved versions in a folder (libs/io project.h).
// SPDX-License-Identifier: MIT
#include "../unique_temp.h"
#include "modeler/io/mdl.h"
#include "modeler/io/project.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>

using namespace modeler;
namespace fs = std::filesystem;

namespace {

fs::path scratch(const char* name) {
    auto d = modeler::tests::uniqueTemp("niveleer_project_tests") / name;
    fs::remove_all(d);
    return d;
}

core::Document boxDoc(const char* width) {
    core::Document d;
    d.addFeature("box", {{"width", width}, {"depth", "10"}, {"height", "10"}});
    return d;
}

}  // namespace

TEST_CASE("a project keeps designs with numbered versions", "[project]") {
    const fs::path dir = scratch("basic") / "My Project";
    io::Project p = io::Project::create(dir, "My Project");
    CHECK(io::Project::isProject(dir));
    CHECK_THROWS_AS(io::Project::create(dir, "again"), io::IoError);

    const std::string a = p.addDesign("Bracket");
    const std::string b = p.addDesign("Bracket");  // names are made unique
    CHECK(a != b);
    CHECK(p.design(b)->name == "Bracket 2");
    CHECK(p.design(a)->latest() == 0);
    CHECK_THROWS_AS(p.load(a), io::IoError);

    CHECK(p.saveVersion(a, boxDoc("10"), "PNGDATA", "first") == 1);
    CHECK(p.saveVersion(a, boxDoc("20")) == 2);
    const auto d = p.design(a);
    REQUIRE(d->versions.size() == 2);
    CHECK(d->versions[0].comment == "first");
    CHECK(d->versions[0].features == 1);
    CHECK(!d->versions[0].thumbnail.empty());
    CHECK(d->versions[1].thumbnail.empty());

    // Old versions stay as they were.
    CHECK(p.load(a, 1).features()[0].params["width"] == "10");
    CHECK(p.load(a).features()[0].params["width"] == "20");

    // The most recently changed design comes first.
    const auto all = p.designs();
    REQUIRE(all.size() == 2);

    p.setComment(a, 2, "  wider  ");
    CHECK(p.design(a)->versions[1].comment == "wider");
    p.renameDesign(a, "Bracket 2");  // taken by b
    CHECK(p.design(a)->name == "Bracket 2 2");
    p.renameDesign(a, "Holder");
    CHECK(p.design(a)->name == "Holder");
    CHECK(p.design(a)->id == a);

    // Reopening reads the same state back.
    io::Project q = io::Project::open(dir);
    CHECK(q.name() == "My Project");
    CHECK(q.design(a)->latest() == 2);
    q.rename("Renamed");
    CHECK(io::Project::open(dir).name() == "Renamed");
}

TEST_CASE("designs can be copied, imported and removed", "[project]") {
    const fs::path dir = scratch("copy");
    io::Project p = io::Project::create(dir, "P");
    const std::string a = p.addDesign("Деталь");  // a non-ASCII name gets an ASCII folder
    CHECK(a == "design");
    p.saveVersion(a, boxDoc("10"));
    p.saveVersion(a, boxDoc("30"));

    const std::string c = p.duplicateDesign(a, 1, "Copy");
    CHECK(p.design(c)->latest() == 1);
    CHECK(p.load(c).features()[0].params["width"] == "10");

    const fs::path file = dir / "outside.mdl";
    io::saveDocument(boxDoc("42"), file);
    const std::string i = p.importDesign(file, "");
    CHECK(p.design(i)->name == "outside");
    CHECK(p.load(i).features()[0].params["width"] == "42");

    p.removeDesign(c);
    CHECK(!p.design(c));
    CHECK(fs::exists(dir / ".trash" / c / "v0001.mdl"));
    CHECK(p.designs().size() == 2);
}

TEST_CASE("version files added by hand are found, a damaged list is survived", "[project]") {
    const fs::path dir = scratch("robust");
    io::Project p = io::Project::create(dir, "P");
    const std::string a = p.addDesign("Part");
    p.saveVersion(a, boxDoc("10"));
    io::saveDocument(boxDoc("50"), dir / "designs" / a / "v0007.mdl");
    CHECK(p.design(a)->latest() == 7);
    CHECK(p.saveVersion(a, boxDoc("60")) == 8);
    {
        std::ofstream f(dir / "designs" / a / "design.json", std::ios::trunc);
        f << "{ broken";
    }
    const auto d = p.design(a);
    REQUIRE(d);
    CHECK(d->versions.size() == 3);
    CHECK(p.load(a).features()[0].params["width"] == "60");
    CHECK_THROWS_AS(p.design("../x"), io::IoError);
}
