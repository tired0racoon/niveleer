// SPDX-License-Identifier: MIT
#include "modeler/print/profiles.h"
#include "test_util.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace modeler::print;
using Catch::Approx;

TEST_CASE("Built-in presets are compiled in and match the resource folder", "[print][profiles]") {
    const auto lib = ProfileLibrary::builtinPresets();
    INFO((lib.errors.empty() ? std::string() : lib.errors.front()));
    CHECK(lib.errors.empty());
    CHECK(lib.printers.size() >= 6);
    CHECK(lib.materials.size() >= 6);
    CHECK(lib.processes.size() >= 3);

    const auto* p220 = lib.printer("generic-220");
    REQUIRE(p220);
    CHECK(p220->name == "Generic 220 mm");
    CHECK(p220->bedX == 220);
    CHECK(p220->bedShape == BedShape::Rectangular);
    CHECK(p220->builtin);
    const auto* delta = lib.printer("generic-delta-220");
    REQUIRE(delta);
    CHECK(delta->bedShape == BedShape::Circular);
    CHECK(delta->originAtCenter);
    for (const char* id : {"generic-180", "generic-256", "generic-300", "generic-350"}) CHECK(lib.printer(id));

    const auto* pla = lib.material("generic-pla");
    REQUIRE(pla);
    CHECK(pla->family == MaterialFamily::PLA);
    CHECK(pla->density == Approx(1.24));
    const auto* petg = lib.material("generic-petg");
    REQUIRE(petg);
    CHECK(petg->density == Approx(1.27));
    REQUIRE(lib.material("generic-abs"));
    CHECK(lib.material("generic-abs")->density == Approx(1.04));
    CHECK(lib.process(kDefaultProcessId));

    // The folder on disk holds the same presets.
    const auto fromDisk = ProfileLibrary::load(MODELER_PRINT_RESOURCE_DIR);
    CHECK(fromDisk.errors.empty());
    CHECK(fromDisk.printers.size() == lib.printers.size());
    CHECK(fromDisk.materials.size() == lib.materials.size());
    CHECK(fromDisk.processes.size() == lib.processes.size());
    for (std::size_t i = 0; i < lib.printers.size(); ++i) CHECK(toJson(lib.printers[i]) == toJson(fromDisk.printers[i]));
}

TEST_CASE("Profiles round-trip through JSON and files", "[print][profiles]") {
    print_test::TempDir dir("profiles");
    PrinterProfile p;
    p.id = "my-delta";
    p.name = "My delta";
    p.bedShape = BedShape::Circular;
    p.bedX = p.bedY = 180;
    p.bedZ = 320;
    p.nozzleDiameter = 0.6;
    p.maxPlates = 3;
    p.originAtCenter = true;
    saveProfile(dir / "printers/my-delta.json", p);
    const auto back = loadPrinterProfile(dir / "printers/my-delta.json");
    CHECK(toJson(back) == toJson(p));

    MaterialProfile m;
    m.id = "silk";
    m.name = "Silk PLA";
    m.family = MaterialFamily::PLA;
    m.density = 1.3;
    m.costPerKg = 27.5;
    m.currency = "EUR";
    m.shrinkageXY = 0.4;
    m.shrinkageZ = 0.2;
    m.fitClearance = 0.15;
    m.color = "#aa8800";
    saveProfile(dir / "materials/silk.json", m);
    const auto mb = loadMaterialProfile(dir / "materials/silk.json");
    CHECK(mb.color == "#AA8800");
    CHECK(mb.currency == "EUR");
    CHECK(mb.shrinkageZ == Approx(0.2));

    ProcessProfile pr;
    pr.id = "vase";
    pr.name = "Vase";
    pr.wallCount = 1;
    pr.infillPercent = 0;
    pr.topLayers = 0;
    saveProfile(dir / "processes/vase.json", pr);
    CHECK(toJson(loadProcessProfile(dir / "processes/vase.json")) == toJson(pr));
}

TEST_CASE("The user folder adds and overrides presets; bad files are reported", "[print][profiles]") {
    print_test::TempDir dir("user-profiles");
    // Override a built-in printer (same id) and add a new material without an id
    // (the file name gives it).
    print_test::writeText(dir / "printers/generic-220.json",
                          R"({"id": "generic-220", "name": "My 220", "bed": {"x": 220, "y": 230, "z": 200}})");
    print_test::writeText(dir / "materials/my-pla.json", R"({"name": "My PLA", "density": 1.25, "color": "#123456"})");
    print_test::writeText(dir / "materials/broken.json", "{ not json");
    print_test::writeText(dir / "processes/negative.json", R"({"id": "neg", "layerHeight": -1})");

    const auto lib = ProfileLibrary::load({}, dir.path());
    const auto* p = lib.printer("generic-220");
    REQUIRE(p);
    CHECK(p->name == "My 220");
    CHECK(p->bedY == 230);
    CHECK_FALSE(p->builtin);
    const auto* m = lib.material("my-pla");
    REQUIRE(m);
    CHECK(m->name == "My PLA");
    CHECK(lib.material("generic-pla"));  // built-ins stay
    CHECK(lib.errors.size() == 2);
    CHECK_FALSE(lib.process("neg"));

    // Defaults when an id is unknown.
    CHECK(lib.materialOrDefault("nope").id == kDefaultMaterialId);
    ProfileLibrary empty;
    CHECK(empty.printerOrDefault("x").id == kDefaultPrinterId);
    CHECK(empty.printerOrDefault("x").bedX == 220);
}

TEST_CASE("Invalid profile values are rejected", "[print][profiles]") {
    CHECK_THROWS_AS(printerFromJson(Json{{"name", "no id"}}), ProfileError);
    CHECK_THROWS_AS(printerFromJson(Json{{"id", "a"}, {"bed", {{"shape", "hexagonal"}}}}), ProfileError);
    CHECK_THROWS_AS(printerFromJson(Json{{"id", "a"}, {"bed", {{"x", "wide"}}}}), ProfileError);
    CHECK_THROWS_AS(materialFromJson(Json{{"id", "a"}, {"color", "red"}}), ProfileError);
    CHECK_THROWS_AS(processFromJson(Json{{"id", "a"}, {"walls", 2.5}}), ProfileError);
    const auto round = printerFromJson(Json{{"id", "r"}, {"bed", {{"shape", "circular"}, {"diameter", 150}}}});
    CHECK(round.bedX == 150);
    CHECK(round.bedY == 150);
    CHECK(round.originAtCenter);
    CHECK(materialFamilyFromString("Nylon") == MaterialFamily::PA);
    CHECK(lineWidth(ProcessProfile{}, PrinterProfile{}) == Approx(0.45));
}
