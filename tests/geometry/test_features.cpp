// SPDX-License-Identifier: MIT
#include "../unique_temp.h"
#include "modeler/features/model.h"
#include "modeler/io/mdl.h"

#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <numbers>

using namespace modeler;
using core::Json;
using Catch::Approx;
using features::FeatureHealth;

namespace {

constexpr double pi = std::numbers::pi;

double totalVolume(const features::Model& m) {
    double v = 0;
    for (const auto& b : m.bodies()) v += kernel::massProperties(b).volume;
    return v;
}

// Plate with a through hole and a rounded corner, driven by parameters.
struct Plate {
    core::Document doc;
    std::string box, cyl, cut, fillet;

    Plate() {
        doc.setParameter({"width", "40 mm", core::ValueKind::Length, ""});
        doc.setParameter({"hole_r", "width / 10", core::ValueKind::Length, ""});
        box = doc.addFeature("box", {{"width", "width"}, {"depth", "20"}, {"height", "5 mm"}});
        cyl = doc.addFeature("cylinder", {{"center", Json::array({"width / 2", "10", "-1"})},
                                          {"radius", "hole_r"},
                                          {"height", "7"}});
        cut = doc.addFeature("combine", {{"target", box}, {"tools", Json::array({cyl})}, {"operation", "cut"}});
        fillet = doc.addFeature("fillet", {{"body", box},
                                           {"edges", Json::array({box + ":xmax|" + box + ":ymax"})},
                                           {"radius", "3"}});
    }
};

double plateVolume(double width) {
    double r = width / 10;
    return width * 20 * 5 - pi * r * r * 5 - (9 - pi * 9 / 4) * 5;
}

}  // namespace

TEST_CASE("Parametric plate computes", "[features]") {
    Plate p;
    auto reg = features::FeatureRegistry::withBuiltins();
    features::Model m(p.doc, reg);
    m.recompute();
    CHECK_FALSE(m.hasErrors());
    REQUIRE(m.bodies().size() == 1);  // the tool was consumed by the cut
    CHECK(m.bodies()[0].name == "Body1");
    CHECK(totalVolume(m) == Approx(plateVolume(40)).epsilon(1e-6));
}

TEST_CASE("Changing a parameter keeps downstream references", "[features][naming]") {
    Plate p;
    auto reg = features::FeatureRegistry::withBuiltins();
    features::Model m(p.doc, reg);
    m.recompute();

    p.doc.setParameter({"width", "60 mm", core::ValueKind::Length, ""});
    m.recompute();
    CHECK(m.status(p.fillet).health == FeatureHealth::Ok);
    CHECK(totalVolume(m) == Approx(plateVolume(60)).epsilon(1e-6));
}

TEST_CASE("Only features after an edit are recomputed", "[features][timeline]") {
    Plate p;
    auto reg = features::FeatureRegistry::withBuiltins();
    features::Model m(p.doc, reg);
    m.recompute();
    CHECK(m.lastRecomputedCount() == 4);

    p.doc.setFeatureParams(p.fillet, {{"body", p.box},
                                      {"edges", Json::array({p.box + ":xmax|" + p.box + ":ymax"})},
                                      {"radius", "2"}});
    m.recompute();
    CHECK(m.lastRecomputedCount() == 1);
    m.recompute();
    CHECK(m.lastRecomputedCount() == 0);
}

TEST_CASE("Rollback marker and suppression", "[features][timeline]") {
    Plate p;
    auto reg = features::FeatureRegistry::withBuiltins();
    features::Model m(p.doc, reg);

    p.doc.setMarker(1);
    m.recompute();
    CHECK(totalVolume(m) == Approx(40 * 20 * 5));
    CHECK(m.status(p.fillet).health == FeatureHealth::RolledBack);

    p.doc.setMarker(4);
    p.doc.setSuppressed(p.cut, true);
    m.recompute();
    CHECK(m.status(p.cut).health == FeatureHealth::Suppressed);
    CHECK(m.bodies().size() == 2);  // box and the unused cylinder
}

TEST_CASE("A failing feature reports an error and the rest continues", "[features]") {
    Plate p;
    auto reg = features::FeatureRegistry::withBuiltins();
    features::Model m(p.doc, reg);
    p.doc.setFeatureParams(p.fillet, {{"body", p.box},
                                      {"edges", Json::array({p.box + ":xmax|" + p.box + ":ymax"})},
                                      {"radius", "500"}});
    std::string after = p.doc.addFeature("sphere", {{"radius", "1"}, {"center", Json::array({100, 0, 0})}});
    m.recompute();
    CHECK(m.status(p.fillet).health == FeatureHealth::Error);
    CHECK_FALSE(m.status(p.fillet).message.empty());
    CHECK(m.status(after).health == FeatureHealth::Ok);
    CHECK(m.bodies().size() == 2);

    p.doc.addFeature("does_not_exist", {});
    m.recompute();
    CHECK(m.hasErrors());
}

TEST_CASE("Bad expressions are feature errors", "[features]") {
    core::Document doc;
    auto f = doc.addFeature("box", {{"width", "nope * 2"}, {"depth", 1}, {"height", 1}});
    auto reg = features::FeatureRegistry::withBuiltins();
    features::Model m(doc, reg);
    m.recompute();
    CHECK(m.status(f).health == FeatureHealth::Error);
    CHECK(m.status(f).message.find("nope") != std::string::npos);
}

TEST_CASE("Split body feature creates named bodies", "[features][split]") {
    core::Document doc;
    auto box = doc.addFeature("box", {{"width", 10}, {"depth", 10}, {"height", 10}});
    doc.addFeature("split_body", {{"target", box},
                                  {"origin", Json::array({0, 0, 4})},
                                  {"normal", Json::array({0, 0, 1})}});
    auto reg = features::FeatureRegistry::withBuiltins();
    features::Model m(doc, reg);
    m.recompute();
    REQUIRE(m.bodies().size() == 2);
    CHECK(m.bodies()[0].name == "Body1");
    CHECK(m.bodies()[1].name == "Body2");
    CHECK(kernel::massProperties(m.bodies()[0]).volume == Approx(400));
}

TEST_CASE("Undo restores the computed geometry", "[features][undo]") {
    Plate p;
    core::UndoStack undo(p.doc);
    auto reg = features::FeatureRegistry::withBuiltins();
    features::Model m(p.doc, reg);
    m.recompute();
    const double before = totalVolume(m);
    {
        core::UndoTransaction t(undo, "Suppress cut");
        p.doc.setSuppressed(p.cut, true);
    }
    m.recompute();
    CHECK(totalVolume(m) != Approx(before));
    undo.undo();
    m.recompute();
    CHECK(totalVolume(m) == Approx(before));
}

TEST_CASE(".mdl save and load", "[features][io]") {
    Plate p;
    auto dir = modeler::tests::uniqueTemp("modeler_tests");
    std::filesystem::create_directories(dir);
    auto path = dir / u8"пластина.mdl";  // non-ASCII path on purpose
    io::saveDocument(p.doc, path);
    core::Document loaded = io::loadDocument(path);
    CHECK(loaded.toJson() == p.doc.toJson());

    auto bad = dir / "bad.mdl";
    {
        std::ofstream(bad) << "{ not json";
    }
    CHECK_THROWS_AS(io::loadDocument(bad), io::IoError);
    std::filesystem::remove_all(dir);
}

TEST_CASE("Colours of old render settings become the model's", "[features][io]") {
    Plate p;
    p.doc.setExtra("colors", {{"f1", "#111111"}});
    p.doc.setExtra("render", {{"scene", "desk"},
                              {"materials", {{"f1", {{"preset", "paint"}, {"color", "#222222"}}},
                                             {"f2", {{"preset", "plastic"}, {"color", "#333333"}}},
                                             {"f3", {{"preset", "brass"}, {"color", "#444444"}}},
                                             {"f4", {{"preset", "steel"}}}}}});
    const auto dir = modeler::tests::uniqueTemp("modeler_render_colors");
    std::filesystem::create_directories(dir);
    io::saveDocument(p.doc, dir / "old.mdl");
    const core::Document loaded = io::loadDocument(dir / "old.mdl");
    // The model's own colour wins; metals keep theirs.
    CHECK(loaded.extra("colors") == Json{{"f1", "#111111"}, {"f2", "#333333"}});
    CHECK(loaded.extra("render") == Json{{"scene", "desk"},
                                         {"materials", {{"f1", {{"preset", "paint"}}},
                                                        {"f2", {{"preset", "plastic"}}},
                                                        {"f3", {{"preset", "brass"}}},
                                                        {"f4", {{"preset", "steel"}}}}}});
    std::filesystem::remove_all(dir);
}

TEST_CASE("A seeded model previews a change without recomputing the rest", "[features][preview]") {
    auto registry = features::FeatureRegistry::withBuiltins();
    core::Document doc;
    const std::string a = doc.addFeature("box", {{"width", "10"}, {"depth", "10"}, {"height", "10"}});
    doc.addFeature("sphere", {{"center", Json::array({"30", "0", "0"})}, {"radius", "4"}});
    features::Model model(doc, registry);
    model.recompute();
    REQUIRE(model.bodies().size() == 2);

    core::Document scratch = doc;  // copy keeps the clean dirty state
    const std::string f = scratch.addFeature("fillet", {{"body", a}, {"edges", Json::array({"f1:xmax|f1:zmax"})},
                                                        {"radius", "1"}});
    features::Model trial(scratch, model);
    trial.recompute();
    CHECK(trial.lastRecomputedCount() == 1);
    CHECK(trial.status(f).health == FeatureHealth::Ok);
    REQUIRE(trial.bodies().size() == 2);
    // The sphere is untouched and still shares its shape; the box changed.
    const kernel::Body* sphere = trial.body(model.bodies()[1].id);
    REQUIRE(sphere);
    CHECK(sphere->shape.IsSame(model.bodies()[1].shape));
    CHECK_FALSE(trial.body(a)->shape.IsSame(model.body(a)->shape));
    // The original model is unaffected.
    CHECK(model.bodies().size() == 2);
    CHECK(kernel::topology(*model.body(a)).faces == 6);
}

TEST_CASE("Rounding a corner next to a hole: the hole cuts through the rounding", "[features][fillet]") {
    // A 40 x 40 x 10 plate with a 6 mm hole near the corner at (40, 40). An
    // R10 rounding of that corner runs into the hole. The result must be the
    // same as rounding the plain plate and drilling the hole afterwards.
    auto cornerEdge = [](const kernel::Body& b) {
        for (const auto& n : kernel::edgeNames(b)) {
            const TopoDS_Shape e = kernel::findByName(b, n);
            Bnd_Box box;
            BRepBndLib::Add(e, box);
            if (box.CornerMin().X() > 39.9 && box.CornerMin().Y() > 39.9 && box.CornerMax().Z() - box.CornerMin().Z() > 9.9)
                return n;
        }
        return std::string();
    };
    const kernel::Body plate = kernel::makeBox("p", {0, 0, 0}, 40, 40, 10);
    const kernel::Body hole = kernel::makeCylinder("h", {36, 36, -1}, {0, 0, 1}, 3, 12);
    // Hole first, then the rounding.
    const kernel::Body drilled = kernel::boolean(kernel::BooleanOp::Cut, plate, {hole}, "c");
    const std::string e1 = cornerEdge(drilled);
    REQUIRE(!e1.empty());
    const kernel::Body a = kernel::fillet(drilled, {e1}, 10, "f");
    // Rounding first, then the hole.
    const std::string e2 = cornerEdge(plate);
    REQUIRE(!e2.empty());
    const kernel::Body b = kernel::boolean(kernel::BooleanOp::Cut, kernel::fillet(plate, {e2}, 10, "f"), {hole}, "c");
    CHECK(kernel::isValid(a));
    const double va = kernel::massProperties(a).volume, vb = kernel::massProperties(b).volume;
    INFO("hole first " << va << ", rounding first " << vb);
    CHECK(va == Approx(vb).epsilon(1e-4));
    CHECK(kernel::topology(a).faces == kernel::topology(b).faces);
}

TEST_CASE("A rounding follows edges that run on smoothly from the picked one", "[features][fillet]") {
    // A 40 x 40 x 10 plate with its vertical corner at (40, 40) rounded R10.
    // The top edge along y = 40 runs on smoothly into the arc of that rounding
    // and on into the top edge along x = 40: a second rounding on it follows
    // all three. The bottom edges and the other corners are not part of it.
    const kernel::Body plate = kernel::makeBox("p", {0, 0, 0}, 40, 40, 10);
    auto find = [](const kernel::Body& b, auto pred) {
        for (const auto& n : kernel::edgeNames(b)) {
            Bnd_Box box;
            BRepBndLib::Add(kernel::findByName(b, n), box);
            if (pred(box)) return n;
        }
        return std::string();
    };
    const std::string corner = find(plate, [](const Bnd_Box& x) {
        return x.CornerMin().X() > 39.9 && x.CornerMin().Y() > 39.9 && x.CornerMax().Z() - x.CornerMin().Z() > 9.9;
    });
    REQUIRE(!corner.empty());
    const kernel::Body rounded = kernel::fillet(plate, {corner}, 10, "f");
    const std::string topEdge = find(rounded, [](const Bnd_Box& x) {
        return x.CornerMin().Y() > 39.9 && x.CornerMin().Z() > 9.9 && x.CornerMax().X() < 31;
    });
    REQUIRE(!topEdge.empty());
    const auto chain = kernel::tangentChain(rounded, {topEdge});
    CHECK(chain.size() == 3);
    CHECK(chain.front() == topEdge);
    for (const auto& n : chain) {
        Bnd_Box box;
        BRepBndLib::Add(kernel::findByName(rounded, n), box);
        CHECK(box.CornerMin().Z() > 9.9);  // all on top
    }
    // A sharp corner stops the chain: an edge of the plain plate stays alone.
    CHECK(kernel::tangentChain(plate, {corner}).size() == 1);
}

TEST_CASE("The room beside an edge is the width of the narrowest face next to it", "[features][fillet]") {
    // A 60 x 40 x 10 plate: a top edge along x has the 10 mm side face and the
    // 40 mm top beside it, so a rounding there can be at most 10 mm wide.
    const kernel::Body plate = kernel::makeBox("p", {0, 0, 0}, 60, 40, 10);
    std::string edge;
    for (const auto& n : kernel::edgeNames(plate)) {
        Bnd_Box x;
        BRepBndLib::Add(kernel::findByName(plate, n), x);
        if (x.CornerMin().Y() < 0.1 && x.CornerMax().Y() < 0.1 && x.CornerMin().Z() > 9.9) edge = n;
    }
    REQUIRE(!edge.empty());
    const auto room = kernel::roomAroundEdges(plate, {edge});
    REQUIRE(room.has_value());
    CHECK(room->width == Approx(10.0));
    CHECK(room->edge == edge);
    CHECK_THROWS(kernel::fillet(plate, {edge}, 12, "f"));
    CHECK_NOTHROW(kernel::fillet(plate, {edge}, 9, "f"));
}
