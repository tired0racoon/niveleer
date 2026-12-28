// Listing metadata: JSON round trip, field editing and defaults from the design.
// SPDX-License-Identifier: MIT
#include "modeler/features/model.h"
#include "modeler/publish/metadata.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace modeler;
using namespace modeler::publish;
using Catch::Approx;

TEST_CASE("Listing round-trips through JSON and the document", "[publish][metadata]") {
    Listing l;
    l.title = "Cable clip";
    l.summary = "Holds 6 mm cables.";
    l.description = "## About\n\nA clip.";
    l.tags = {"clip", "cable"};
    l.category = "household";
    l.license = "CC-BY-4.0";
    l.author = "Me";
    l.print.material = "PETG";
    l.print.layerHeight = 0.16;
    l.print.perimeters = 3;
    l.print.infill = 30;
    l.print.supports = true;
    l.print.supportsWhere = "under the hook";
    l.print.nozzle = 0.6;
    l.print.notes = "Brim helps.";
    l.variants = {{"S", {{"width", "20 mm"}}, ""}, {"L", {{"width", "40 mm"}, {"height", "12 mm"}}, "big"}};
    l.photos = {"photos/a.jpg"};
    l.assemblyNotes = "Press the insert in.";
    l.aiAssisted = true;
    l.paid = true;
    l.price = 2.5;
    l.currency = "EUR";
    l.siteCategories["printables"] = "Household > Organizers";
    CHECK(listingFromJson(toJson(l)) == l);

    core::Document doc;
    CHECK_FALSE(hasListing(doc));
    writeListing(doc, l);
    CHECK(hasListing(doc));
    CHECK(readListing(core::Document::fromJson(doc.toJson())) == l);
}

TEST_CASE("Missing keys keep defaults", "[publish][metadata]") {
    const Listing l = listingFromJson(nlohmann::json{{"title", "X"}, {"print", {{"infill", 40}}}});
    CHECK(l.title == "X");
    CHECK(l.print.infill == 40);
    CHECK(l.print.layerHeight == Approx(0.2));
    CHECK(l.print.material == "PLA");
    CHECK(listingFromJson(nlohmann::json("garbage")) == Listing{});
}

TEST_CASE("setField edits every kind of field", "[publish][metadata]") {
    Listing l;
    CHECK(setField(l, "title", " Hook ").empty());
    CHECK(l.title == "Hook");
    CHECK(setField(l, "license", "cc-by-sa").empty());
    CHECK(l.license == "CC-BY-SA-4.0");
    CHECK_FALSE(setField(l, "license", "nope").empty());
    CHECK(setField(l, "tags", "hook, wall,  Hook , garage").empty());
    CHECK(l.tags == std::vector<std::string>{"hook", "wall", "garage"});
    CHECK(setField(l, "tags+", "tool, wall").empty());
    CHECK(l.tags.size() == 4);
    CHECK(setField(l, "tags-", "WALL").empty());
    CHECK(l.tags == std::vector<std::string>{"hook", "garage", "tool"});
    CHECK(setField(l, "category", "tools").empty());
    CHECK_FALSE(setField(l, "category", "spaceships").empty());
    CHECK(setField(l, "print.infill", "25%").empty());
    CHECK(l.print.infill == 25);
    CHECK(setField(l, "print.layerHeight", "0.12 mm").empty());
    CHECK(l.print.layerHeight == Approx(0.12));
    CHECK_FALSE(setField(l, "print.infill", "150").empty());
    CHECK(setField(l, "print.supports", "under the arm").empty());
    CHECK(l.print.supports);
    CHECK(l.print.supportsWhere == "under the arm");
    CHECK(setField(l, "print.supports", "no").empty());
    CHECK_FALSE(l.print.supports);
    CHECK(setField(l, "print.perimeters", "4").empty());
    CHECK(l.print.perimeters == 4);
    CHECK(setField(l, "variant.M", "width=60 mm; height = 20 mm").empty());
    REQUIRE(l.variants.size() == 1);
    CHECK(l.variants[0].parameters.at("height") == "20 mm");
    CHECK_FALSE(setField(l, "variant.M", "width").empty());
    CHECK(setField(l, "variant.M", "").empty());
    CHECK(l.variants.empty());
    CHECK(setField(l, "paid", "yes").empty());
    CHECK(l.paid);
    CHECK(setField(l, "price", "3.5").empty());
    CHECK(l.price == Approx(3.5));
    CHECK(setField(l, "category.cults3d", "Home").empty());
    CHECK(l.siteCategories.at("cults3d") == "Home");
    CHECK(setField(l, "photos", "a.jpg; b.jpg").empty());
    CHECK(l.photos.size() == 2);
    CHECK_FALSE(setField(l, "colour", "red").empty());
}

TEST_CASE("Defaults come from the document name and geometry", "[publish][metadata]") {
    core::Document doc;
    doc.addFeature("box", {{"width", "40"}, {"depth", "20"}, {"height", "10"}});
    const auto registry = features::FeatureRegistry::withBuiltins();
    features::Model model(doc, registry);
    model.recompute();
    const auto facts = modelFacts(model);
    CHECK(facts.bodyCount == 1);
    CHECK(facts.sizeX == Approx(40).margin(1e-3));
    CHECK(facts.sizeZ == Approx(10).margin(1e-3));
    CHECK(facts.volume == Approx(8000).epsilon(1e-6));

    const Listing l = withDefaults(Listing{}, model, "C:/designs/cable_clip-v2.mdl");
    CHECK(l.title == "Cable Clip V2");
    CHECK(l.summary.find("40 x 20 x 10 mm") != std::string::npos);
    CHECK_FALSE(l.description.empty());
    CHECK(l.license == "CC-BY-4.0");
    CHECK(l.category == "other");

    Listing mine;
    mine.title = "Mine";
    mine.license = "CC0-1.0";
    const Listing kept = withDefaults(mine, model, "x.mdl");
    CHECK(kept.title == "Mine");
    CHECK(kept.license == "CC0-1.0");
}
