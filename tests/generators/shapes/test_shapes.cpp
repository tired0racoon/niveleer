// Shape generators: valid solids, expected sizes and volumes, clearance applied.
// SPDX-License-Identifier: MIT
#include "modeler/generators/shapes.h"

#include "../joints/test_helpers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <numbers>

using namespace modeler;
using Catch::Approx;
using core::Json;
using gentest::boxParams;

namespace {

constexpr double pi = std::numbers::pi;

features::FeatureRegistry registry() {
    auto reg = features::FeatureRegistry::withBuiltins();
    generators::registerShapeFeatures(reg);
    return reg;
}

std::string top(const std::string& id) { return id + "|" + id + ":zmax"; }

int countNames(const kernel::Body& b, const std::string& prefix) {
    int n = 0;
    for (const auto& name : b.faceNames) n += name.rfind(prefix, 0) == 0 ? 1 : 0;
    return n;
}

}  // namespace

TEST_CASE("Magnet pocket follows the magnet size and the clearance", "[shapes][magnet]") {
    for (double c : {0.2, 0.3}) {
        const auto reg = registry();
        core::Document doc;
        gentest::setClearance(doc, c);
        const std::string b = doc.addFeature("box", boxParams(0, 0, 0, 20, 20, 10));
        features::Model m(doc, reg);
        m.recompute();
        const double v0 = gentest::volume(m, b);
        const std::string f = doc.addFeature("magnet_pocket", {{"face", top(b)}, {"diameter", "6 mm"}, {"depth", "2 mm"}});
        gentest::requireOk(m, f);
        const double r = 3 + c - 0.1;  // press fit
        CHECK(gentest::volume(m, b) == Approx(v0 - pi * r * r * (2 + c)).epsilon(1e-6));
        CHECK(kernel::isValid(gentest::body(m, b)));
        CHECK(countNames(gentest::body(m, b), f + ":magnet.floor") == 1);
    }
    const auto reg = registry();
    core::Document doc;
    const std::string b = doc.addFeature("box", boxParams(0, 0, 0, 30, 20, 10));
    const std::string f = doc.addFeature(
        "magnet_pocket", {{"face", top(b)}, {"shape", "square"}, {"fit", "slip"}, {"pry", true},
                          {"points", Json::array({Json::array({8, 10, 10}), Json::array({22, 10, 10})})}});
    features::Model m(doc, reg);
    gentest::requireOk(m, f);
    CHECK(kernel::isValid(gentest::body(m, b)));
    const double side = 6 + 2 * 0.2, pry = 1.5 * 2 * (2 + 0.2);  // pry slot: 2 mm beyond the pocket
    CHECK(gentest::volume(m, b) == Approx(30 * 20 * 10 - 2 * (side * side * 2.2 + pry)).epsilon(1e-6));
}

TEST_CASE("Bearing pocket uses the size table", "[shapes][bearing]") {
    REQUIRE(generators::findBearing("608"));
    CHECK(generators::findBearing("608")->outer == 22);
    CHECK(generators::findBearing("nope") == nullptr);
    const auto reg = registry();
    core::Document doc;
    const std::string b = doc.addFeature("box", boxParams(-20, -20, 0, 40, 40, 10));
    const std::string f = doc.addFeature("bearing_pocket", {{"face", top(b)}, {"bearing", "608"}});
    features::Model m(doc, reg);
    gentest::requireOk(m, f);
    const double r = 11 + 0.2 - 0.1, hole = (8 + 22) / 4.0;
    CHECK(gentest::volume(m, b) == Approx(40 * 40 * 10 - pi * r * r * 7 - pi * hole * hole * 3).epsilon(1e-6));
    CHECK(kernel::isValid(gentest::body(m, b)));

    const std::string g = doc.addFeature("bearing_pocket", {{"face", top(b)}, {"bearing", "F625"},
                                                            {"position", Json::array({12, 12, 10})}, {"shaftHole", false}});
    gentest::requireOk(m, g);
    CHECK(kernel::isValid(gentest::body(m, b)));
    const std::string bad = doc.addFeature("bearing_pocket", {{"face", top(b)}, {"bearing", "999"}});
    gentest::requireError(m, bad);
}

TEST_CASE("Box with lid: two bodies, the lid fits with the clearance", "[shapes][box]") {
    for (const char* lid : {"lip", "snap", "slide"}) {
        double gaps[2] = {0, 0};
        int k = 0;
        for (double c : {0.2, 0.4}) {
            const auto reg = registry();
            core::Document doc;
            gentest::setClearance(doc, c);
            const std::string f = doc.addFeature("box_with_lid", {{"lidType", lid}, {"lidPlacement", "assembled"}});
            features::Model m(doc, reg);
            gentest::requireOk(m, f);
            INFO(lid << " clearance " << c);
            REQUIRE(m.bodies().size() == 2);
            const auto& box = gentest::body(m, f);
            const auto& cover = gentest::body(m, f + ".lid");
            CHECK(box.name == "Box");
            CHECK(cover.name == "Lid");
            CHECK(kernel::isValid(box));
            CHECK(kernel::isValid(cover));
            const auto [lo, hi] = kernel::boundingBox(box);
            CHECK(hi.x - lo.x == Approx(60).margin(1e-6));
            CHECK(hi.y - lo.y == Approx(40).margin(1e-6));
            CHECK(hi.z - lo.z == Approx(30).margin(1e-6));
            CHECK_FALSE(kernel::interferes(box, cover));
            gaps[k] = kernel::distance(box, cover);
            CHECK(gaps[k] == Approx(c).margin(1e-5));
            ++k;
        }
        CHECK(gaps[1] > gaps[0]);
    }
    // Beside the box, upside down on the bed.
    const auto reg = registry();
    core::Document doc;
    const std::string f = doc.addFeature("box_with_lid", Json::object());
    features::Model m(doc, reg);
    gentest::requireOk(m, f);
    const auto [lo, hi] = kernel::boundingBox(gentest::body(m, f + ".lid"));
    CHECK(lo.z == Approx(0).margin(1e-6));
    CHECK(hi.z == Approx(2 + 4).margin(1e-6));
    CHECK(lo.x > 30);
}

TEST_CASE("Vent grille cuts whole cells inside the margin", "[shapes][vent]") {
    const auto reg = registry();
    core::Document doc;
    const std::string b = doc.addFeature("box", boxParams(0, 0, 0, 60, 40, 3));
    features::Model m(doc, reg);
    m.recompute();
    const double v0 = gentest::volume(m, b);
    const std::string f = doc.addFeature("vent_grille", {{"face", top(b)}, {"pattern", "hex"}, {"cellSize", "5 mm"}});
    gentest::requireOk(m, f);
    const auto& body = gentest::body(m, b);
    CHECK(kernel::isValid(body));
    const double hexArea = std::sqrt(3.0) / 2 * 5 * 5;  // across flats 5
    const double cells = (v0 - gentest::volume(m, b)) / (hexArea * 3);
    CHECK(cells > 20);
    CHECK(cells == Approx(std::round(cells)).margin(1e-4));
    // The 3 mm border stays solid: a box over the border does not lose volume.
    const auto [lo, hi] = kernel::boundingBox(body);
    CHECK(hi.x - lo.x == Approx(60).margin(1e-6));

    const std::string s = doc.addFeature("box", boxParams(100, 0, 0, 60, 40, 3));
    const std::string g = doc.addFeature("vent_grille", {{"face", top(s)}, {"pattern", "slots"}, {"angle", "30 deg"}});
    const std::string r = doc.addFeature("box", boxParams(200, 0, 0, 60, 40, 3));
    const std::string h = doc.addFeature("vent_grille", {{"face", top(r)}, {"pattern", "round"}, {"margin", "5 mm"}});
    gentest::requireOk(m, g);
    gentest::requireOk(m, h);
    CHECK(kernel::isValid(gentest::body(m, s)));
    CHECK(kernel::isValid(gentest::body(m, r)));
    CHECK(gentest::volume(m, s) < 60 * 40 * 3 - 500);
    CHECK(gentest::volume(m, r) < 60 * 40 * 3 - 500);
}

TEST_CASE("Knurl on a round face", "[shapes][knurl]") {
    const auto reg = registry();
    core::Document doc;
    auto cyl = [](double x) {
        return Json{{"center", Json::array({x, 0, 0})}, {"axis", Json::array({0, 0, 1})}, {"radius", 10}, {"height", 15}};
    };
    const std::string a = doc.addFeature("cylinder", cyl(0));
    const std::string b = doc.addFeature("cylinder", cyl(40));
    const std::string s = doc.addFeature("knurl", {{"face", a + "|" + a + ":side"}, {"pattern", "straight"}, {"pitch", "3 mm"}});
    const std::string d = doc.addFeature("knurl", {{"face", b + "|" + b + ":side"}, {"pattern", "diamond"}, {"pitch", "3 mm"}});
    features::Model m(doc, reg);
    gentest::requireOk(m, s);
    gentest::requireOk(m, d);
    const double v0 = pi * 100 * 15;
    const double vs = gentest::volume(m, a), vd = gentest::volume(m, b);
    CHECK(kernel::isValid(gentest::body(m, a)));
    CHECK(kernel::isValid(gentest::body(m, b)));
    // 21 V grooves 0.5 deep, about 80% of the 3 mm pitch wide at the surface.
    const double groove = 0.5 * 0.8 * 3 / 2;
    CHECK(v0 - vs == Approx(21 * groove * 15).epsilon(0.15));
    CHECK(vd < vs);
    const auto [lo, hi] = kernel::boundingBox(gentest::body(m, a));
    CHECK(hi.z - lo.z == Approx(15).margin(1e-6));

    const std::string flat = doc.addFeature("knurl", {{"face", a + "|" + a + ":top"}});
    gentest::requireError(m, flat);
}

TEST_CASE("Involute gear: tooth count, pitch and tip diameters, meshing", "[shapes][gear]") {
    const auto dims = generators::gearDimensions(1.0, 20, 20 * pi / 180);
    CHECK(dims.pitch == Approx(20));
    CHECK(dims.tip == Approx(22));
    CHECK(dims.root == Approx(17.5));
    CHECK(dims.base == Approx(20 * std::cos(20 * pi / 180)));

    const auto reg = registry();
    core::Document doc;
    const std::string g = doc.addFeature("gear", {{"module", "1 mm"}, {"teeth", 20}, {"width", "5 mm"}});
    // A 10-tooth gear at the working centre distance, turned so a gap faces the first gear's tooth.
    const std::string p = doc.addFeature(
        "gear", {{"module", "1 mm"}, {"teeth", 10}, {"width", "5 mm"}, {"position", Json::array({15, 0, 0})}, {"rotation", "18 deg"}});
    features::Model m(doc, reg);
    gentest::requireOk(m, g);
    gentest::requireOk(m, p);
    const auto& gear = gentest::body(m, g);
    CHECK(kernel::isValid(gear));
    CHECK(countNames(gear, g + ":gear.tip") == 20);
    CHECK(countNames(gentest::body(m, p), p + ":gear.tip") == 10);
    const auto [lo, hi] = kernel::boundingBox(gear);
    CHECK(hi.x - lo.x == Approx(22).margin(1e-4));
    const double v = gentest::volume(m, g);
    CHECK(v > pi * 8.75 * 8.75 * 5);
    CHECK(v < pi * 11 * 11 * 5);
    // About half of the ring between root and tip is tooth.
    CHECK(v == Approx(pi * 8.75 * 8.75 * 5 + 0.5 * pi * (11 * 11 - 8.75 * 8.75) * 5).epsilon(0.1));
    CHECK_FALSE(kernel::interferes(gear, gentest::body(m, p)));
    const double gap = kernel::distance(gear, gentest::body(m, p));
    CHECK(gap > 0.01);
    CHECK(gap < 0.3);

    // More clearance -> thinner teeth.
    core::Document doc2;
    gentest::setClearance(doc2, 0.5);
    const std::string g2 = doc2.addFeature("gear", {{"module", "1 mm"}, {"teeth", 20}, {"width", "5 mm"}});
    features::Model m2(doc2, reg);
    gentest::requireOk(m2, g2);
    CHECK(gentest::volume(m2, g2) < v);
}

TEST_CASE("Helical and herringbone gears with bores", "[shapes][gear]") {
    const auto reg = registry();
    core::Document doc;
    const std::string spur = doc.addFeature("gear", {{"teeth", 16}, {"module", "1.5 mm"}, {"width", "6 mm"}});
    const std::string hel = doc.addFeature(
        "gear", {{"teeth", 16}, {"module", "1.5 mm"}, {"width", "6 mm"}, {"style", "helical"}, {"position", Json::array({40, 0, 0})}});
    const std::string her = doc.addFeature("gear", {{"teeth", 16}, {"module", "1.5 mm"}, {"width", "6 mm"}, {"style", "herringbone"},
                                                    {"position", Json::array({80, 0, 0})}});
    const std::string df = doc.addFeature("gear", {{"teeth", 16}, {"module", "1.5 mm"}, {"width", "6 mm"}, {"bore", "5 mm"},
                                                   {"boreType", "dflat"}, {"position", Json::array({120, 0, 0})}});
    const std::string key = doc.addFeature("gear", {{"teeth", 16}, {"module", "1.5 mm"}, {"width", "6 mm"}, {"bore", "8 mm"},
                                                    {"boreType", "key"}, {"position", Json::array({160, 0, 0})}});
    features::Model m(doc, reg);
    for (const auto& id : {spur, hel, her, df, key}) {
        gentest::requireOk(m, id);
        CHECK(kernel::isValid(gentest::body(m, id)));
        CHECK(kernel::topology(gentest::body(m, id)).solids == 1);
    }
    const double vs = gentest::volume(m, spur);
    // Twisting keeps the cross-section, so the volume stays the same.
    CHECK(gentest::volume(m, hel) == Approx(vs).epsilon(0.005));
    CHECK(gentest::volume(m, her) == Approx(vs).epsilon(0.005));
    CHECK(gentest::volume(m, df) < vs - pi * 2.7 * 2.7 * 6 * 0.8);
    CHECK(gentest::volume(m, key) < vs - pi * 4.2 * 4.2 * 6);
}

TEST_CASE("Text: one solid per glyph, embossed and engraved", "[shapes][text]") {
    CHECK(generators::fontHasGlyph(U'A'));
    CHECK(generators::fontHasGlyph(U'z'));
    CHECK(generators::fontHasGlyph(U'7'));
    CHECK(generators::fontHasGlyph(U'?'));
    for (char32_t c = 0x0410; c <= 0x044F; ++c) CHECK(generators::fontHasGlyph(c));
    CHECK(generators::fontHasGlyph(0x0401));
    CHECK(generators::decodeUtf8("\xD0\x96x") == std::u32string{0x0416, U'x'});

    const auto reg = registry();
    core::Document doc;
    const std::string hello = doc.addFeature("text", {{"text", "HELLO"}, {"mode", "body"}, {"height", "10 mm"}, {"depth", "2 mm"}});
    const std::string cyr = doc.addFeature(
        "text", {{"text", "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82"}, {"mode", "body"}, {"position", Json::array({0, 30, 0})}});
    features::Model m(doc, reg);
    gentest::requireOk(m, hello);
    gentest::requireOk(m, cyr);
    const auto& h = gentest::body(m, hello);
    CHECK(h.name == "Text");
    CHECK(kernel::isValid(h));
    CHECK(kernel::topology(h).solids == 5);
    CHECK(kernel::topology(gentest::body(m, cyr)).solids == 6);
    const auto [lo, hi] = kernel::boundingBox(h);
    CHECK(hi.y - lo.y == Approx(10).margin(1e-3));
    CHECK(hi.z - lo.z == Approx(2).margin(1e-6));
    CHECK((lo.x + hi.x) / 2 == Approx(0).margin(1e-3));  // centred on the position

    // Engraved text takes volume away, embossed text adds it.
    const std::string plate = doc.addFeature("box", boxParams(-40, -60, 0, 80, 30, 5));
    m.recompute();
    const double v0 = gentest::volume(m, plate);
    const double letters = kernel::massProperties(h).volume / 2;  // area of "HELLO"
    const std::string eng = doc.addFeature("text", {{"face", top(plate)}, {"text", "HELLO"}, {"mode", "engrave"},
                                                    {"height", "10 mm"}, {"depth", "1 mm"}});
    gentest::requireOk(m, eng);
    CHECK(gentest::volume(m, plate) == Approx(v0 - letters).epsilon(1e-4));
    const std::string emb = doc.addFeature("text", {{"face", plate + "|" + plate + ":ymin"}, {"text", "Hi!"}, {"height", "3 mm"}});
    gentest::requireOk(m, emb);
    CHECK(gentest::volume(m, plate) > v0 - letters);
    CHECK(kernel::isValid(gentest::body(m, plate)));
    CHECK(kernel::topology(gentest::body(m, plate)).solids == 1);

    const std::string empty = doc.addFeature("text", {{"face", top(plate)}, {"text", "  "}});
    gentest::requireError(m, empty);
}

TEST_CASE("Gridfinity bin footprint and height", "[shapes][gridfinity]") {
    const auto reg = registry();
    for (int n : {1, 2}) {
        core::Document doc;
        const std::string f = doc.addFeature("gridfinity_bin", {{"unitsX", n}, {"unitsY", 1}, {"heightUnits", 3}});
        const std::string g = doc.addFeature(
            "gridfinity_bin", {{"unitsX", n}, {"unitsY", 1}, {"heightUnits", 3}, {"magnets", true}, {"divisionsX", 2},
                               {"position", Json::array({0, 100, 0})}});
        features::Model m(doc, reg);
        gentest::requireOk(m, f);
        gentest::requireOk(m, g);
        const auto& bin = gentest::body(m, f);
        CHECK(kernel::isValid(bin));
        CHECK(kernel::topology(bin).solids == 1);
        const auto [lo, hi] = kernel::boundingBox(bin);
        CHECK(hi.x - lo.x == Approx(42 * n - 0.5).margin(1e-4));
        CHECK(hi.y - lo.y == Approx(41.5).margin(1e-4));
        CHECK(hi.z - lo.z == Approx(21 + 4.4).margin(1e-4));
        CHECK(kernel::isValid(gentest::body(m, g)));
        // Four magnet holes per cell; the divider adds more than it removes.
        const double holes = 4 * n * pi * 3.25 * 3.25 * 2.4;
        CHECK(gentest::volume(m, g) > gentest::volume(m, f) - holes);
    }
    core::Document doc;
    const std::string f = doc.addFeature("gridfinity_bin", {{"unitsX", 2}, {"unitsY", 2}, {"magnets", true}, {"lip", false}});
    const std::string g = doc.addFeature("gridfinity_bin", {{"unitsX", 2}, {"unitsY", 2}, {"lip", false}, {"position", Json::array({0, 100, 0})}});
    features::Model m(doc, reg);
    gentest::requireOk(m, f);
    gentest::requireOk(m, g);
    CHECK(gentest::volume(m, f) == Approx(gentest::volume(m, g) - 16 * pi * 3.25 * 3.25 * 2.4).epsilon(1e-5));
    CHECK(kernel::boundingBox(gentest::body(m, f)).second.z == Approx(21).margin(1e-4));
}

TEST_CASE("Gridfinity baseplate", "[shapes][gridfinity]") {
    const auto reg = registry();
    core::Document doc;
    const std::string f = doc.addFeature("gridfinity_baseplate", {{"unitsX", 2}, {"unitsY", 3}});
    const std::string g = doc.addFeature("gridfinity_baseplate", {{"unitsX", 2}, {"unitsY", 2}, {"magnets", true},
                                                                  {"position", Json::array({200, 0, 0})}});
    // A bin standing in the plate does not collide with it.
    const std::string bin = doc.addFeature("gridfinity_bin", {{"position", Json::array({-21, 0, 0})}});
    features::Model m(doc, reg);
    gentest::requireOk(m, f);
    gentest::requireOk(m, g);
    gentest::requireOk(m, bin);
    const auto& plate = gentest::body(m, f);
    CHECK(kernel::isValid(plate));
    CHECK(kernel::topology(plate).solids == 1);
    const auto [lo, hi] = kernel::boundingBox(plate);
    CHECK(hi.x - lo.x == Approx(84).margin(1e-4));
    CHECK(hi.y - lo.y == Approx(126).margin(1e-4));
    CHECK(hi.z - lo.z == Approx(4.65).margin(1e-3));
    CHECK(kernel::isValid(gentest::body(m, g)));
    CHECK(kernel::boundingBox(gentest::body(m, g)).second.z == Approx(4.65 + 3.2).margin(1e-3));
    CHECK_FALSE(kernel::interferes(plate, gentest::body(m, bin)));
}

TEST_CASE("Shape commands round-trip through JSON", "[shapes][descriptor]") {
    const auto reg = registry();
    const auto cmds = generators::shapeCommands();
    REQUIRE(cmds.size() == 9);
    for (const auto& c : cmds) {
        INFO(c.id);
        CHECK(c.group == "Shapes");
        CHECK(c.tab == "Model");
        CHECK(c.icon.rfind("<svg", 0) == 0);
        CHECK(reg.find(c.featureType) != nullptr);
        const Json j = features::toJson(c);
        const auto back = features::commandFromJson(Json::parse(j.dump()));
        CHECK(features::toJson(back) == j);
        for (const auto& in : c.inputs)
            if (in.kind == features::InputKind::Choice) {
                bool found = false;
                for (const auto& ch : in.choices) found |= ch.value == in.defaultValue.get<std::string>();
                CHECK(found);
            }
        for (const auto& a : c.arrows) {
            bool found = false;
            for (const auto& in : c.inputs) found |= in.key == a.input;
            CHECK(found);
        }
    }
}
