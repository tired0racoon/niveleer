// SPDX-License-Identifier: MIT
#include "modeler/features/model.h"
#include "modeler/print/plan.h"
#include "modeler/print/stl_zip.h"
#include "modeler/print/threemf.h"
#include "test_util.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <map>

using namespace modeler;
using namespace modeler::print;
using Catch::Approx;

namespace {

const ProfileLibrary& library() {
    static const ProfileLibrary lib = ProfileLibrary::builtinPresets();
    return lib;
}

std::vector<kernel::Body> tenBodies() {
    std::vector<kernel::Body> out;
    for (int i = 0; i < 10; ++i) {
        // Spread out and stacked in design space: the plan must not care.
        auto b = kernel::makeBox("f" + std::to_string(i + 1), {i * 7.0, -i * 3.0, i * 11.0}, 20.0 + 4 * i, 30.0 - 2 * i, 5.0 + i);
        b.name = "Part" + std::to_string(i + 1);
        out.push_back(b);
    }
    return out;
}

void checkNoOverlaps(const PrintPlan& plan) {
    for (std::size_t i = 0; i < plan.bodies.size(); ++i)
        for (std::size_t j = i + 1; j < plan.bodies.size(); ++j) {
            const auto& a = plan.bodies[i];
            const auto& b = plan.bodies[j];
            if (!a.placed || !b.placed || a.plate != b.plate) continue;
            INFO(a.id << " / " << b.id);
            // Measured on the meshes on the bed, not on the arrangement's own data.
            CHECK(convexDistance(meshFootprint(a.mesh), meshFootprint(b.mesh)) >= plan.layout.spacing - 1e-3);
        }
}

}  // namespace

TEST_CASE("A plan lays parts flat on the bed without overlaps", "[print][plan]") {
    PrintLayout layout;
    layout.printerId = "generic-220";
    PlanOptions opts;
    opts.tessellation = {0.05, 0.5, false};
    const auto source = tenBodies();
    const auto plan = buildPlan(source, layout, library(), opts);
    CHECK(plan.printer.id == "generic-220");
    CHECK(plan.material.id == kDefaultMaterialId);
    REQUIRE(plan.bodies.size() == 10);
    CHECK(plan.notPlaced.empty());
    CHECK(plan.plateCount == 1);
    CHECK(plan.sync.added.size() == 10);
    for (const auto& b : plan.bodies) {
        INFO(b.id);
        CHECK(b.placed);
        CHECK(b.fitsBed);
        const Box3 box = meshBounds(b.mesh);
        CHECK(box.min.z == Approx(0).margin(1e-4));
        // Lying on the largest face: the smallest box dimension is the height.
        const auto* src = &source[static_cast<std::size_t>(std::stoi(b.id.substr(1)) - 1)];
        const auto [lo, hi] = kernel::boundingBox(*src);
        const double smallest = std::min({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z});
        CHECK(box.max.z == Approx(smallest).margin(1e-3));
        // The transform maps the design onto the mesh on the bed.
        const Box3 moved = meshBounds(transformedMesh(kernel::tessellate(*src, {0.05, 0.5, false}), b.transform));
        CHECK(moved.min.x == Approx(box.min.x).margin(1e-3));
        CHECK(moved.max.y == Approx(box.max.y).margin(1e-3));
        CHECK(b.estimate.solidVolume == Approx(kernel::massProperties(*src).volume).epsilon(0.01));
    }
    checkNoOverlaps(plan);
    CHECK(plan.total.mass > 0);
    CHECK(plan.plateEstimates.size() == 1);
    CHECK(plan.plateEstimates[0].mass == Approx(plan.total.mass));
    // Every new part got a place in the layout.
    for (const auto& p : plan.layout.bodies) CHECK(p.placed);

    // A small bed needs a second plate.
    layout.printerId = "generic-180";
    PrintLayout small = layout;
    small.printerId = "generic-180";
    const auto tight = [&] {
        ProfileLibrary lib = library();
        PrinterProfile p = lib.printerOrDefault("generic-180");
        p.id = "tiny";
        p.bedX = p.bedY = 90;
        lib.printers.push_back(p);
        small.printerId = "tiny";
        return buildPlan(tenBodies(), small, lib, opts);
    }();
    CHECK(tight.notPlaced.empty());
    CHECK(tight.plateCount >= 2);
    checkNoOverlaps(tight);
    CHECK(tight.plateEstimates.size() == static_cast<std::size_t>(tight.plateCount));
}

TEST_CASE("Rest modes, pinned and excluded parts", "[print][plan]") {
    std::vector<kernel::Body> bodies = {kernel::makeBox("f1", {0, 0, 0}, 10, 20, 30), print_test::overhangingBracket("f2"),
                                        kernel::makeBox("f3", {0, 0, 0}, 5, 5, 5)};
    PrintLayout layout;
    BodyPlacement face;
    face.bodyId = "f1";
    face.rest = RestMode::Face;
    face.restFace = "f1|f1:ymax";
    face.rotationZ = 45;
    face.pinned = true;
    face.placed = true;
    face.x = 60;
    face.y = 70;
    BodyPlacement over;
    over.bodyId = "f2";
    over.rest = RestMode::AutoOverhang;
    BodyPlacement gone;
    gone.bodyId = "f3";
    gone.excluded = true;
    layout.bodies = {face, over, gone};
    PlanOptions opts;
    opts.tessellation = {0.05, 0.5, false};
    opts.rearrange = true;  // the pinned part must still stay
    const auto plan = buildPlan(bodies, layout, library(), opts);
    const auto* f1 = plan.find("f1");
    REQUIRE(f1);
    const Box3 b1 = meshBounds(f1->mesh);
    CHECK(b1.max.z == Approx(20).margin(1e-4));  // on its 10 x 30 side
    CHECK((b1.min.x + b1.max.x) / 2 == Approx(60).margin(1e-4));
    CHECK((b1.min.y + b1.max.y) / 2 == Approx(70).margin(1e-4));
    CHECK(plan.layout.find("f1")->rotationZ == 45);
    const auto* f2 = plan.find("f2");
    REQUIRE(f2);
    CHECK(f2->orientation.score.overhangArea < 1);
    CHECK(meshBounds(f2->mesh).max.z == Approx(10).margin(1e-3));
    const auto* f3 = plan.find("f3");
    REQUIRE(f3);
    CHECK(f3->excluded);
    CHECK(plan.onPlate(0).size() == 2);
    checkNoOverlaps(plan);

    // A rest face that no longer exists falls back with a warning.
    layout.bodies[0].restFace = "f1|f1:gone";
    const auto fallback = buildPlan(bodies, layout, library(), opts);
    CHECK_FALSE(fallback.find("f1")->warnings.empty());
    CHECK(meshBounds(fallback.find("f1")->mesh).max.z == Approx(10).margin(1e-4));  // largest face down
}

TEST_CASE("Plan exports: 3MF per plate and ZIP of STL", "[print][plan]") {
    print_test::TempDir dir("plan-export");
    auto bodies = tenBodies();
    ProfileLibrary lib = library();
    PrinterProfile p = lib.printerOrDefault("generic-180");
    p.id = "tiny";
    p.bedX = p.bedY = 100;
    lib.printers.push_back(p);
    PrintLayout layout;
    layout.printerId = "tiny";
    PlanOptions opts;
    opts.tessellation = {0.05, 0.5, false};
    core::Json render = {{"materials", {{"f2", {{"preset", "plastic"}, {"color", "#123456"}}}}}};
    const auto plan = buildPlan(bodies, layout, lib, opts, render);
    REQUIRE(plan.plateCount >= 2);
    CHECK(plan.find("f2")->color == "#123456");
    CHECK(plan.find("f1")->color == plan.material.color);

    // All plates in one file, side by side.
    const auto all = exportThreeMf(plan, dir / "all.3mf");
    REQUIRE(all.ok());
    const auto r = readThreeMf(dir / "all.3mf");
    REQUIRE(r.objects.size() == 10);
    std::map<std::string, const ThreeMfReadObject*> byName;
    for (const auto& o : r.objects) byName[o.name] = &o;
    for (std::size_t i = 0; i < r.objects.size(); ++i) {
        const auto& o = r.objects[i];
        const PlannedBody* b = nullptr;
        for (const auto& pb : plan.bodies)
            if (pb.name == o.name) b = &pb;
        REQUIRE(b);
        CHECK(o.triangleCount == b->mesh.triangleCount());
        // Without the plate offset, the object lands exactly on the planned mesh.
        const int cols = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(plan.plateCount))));
        const double dx = 1.2 * p.bedX * (b->plate % cols), dy = -1.2 * p.bedY * (b->plate / cols);
        const Box3 got = meshBounds(transformedMesh(o.mesh, r.items[i].transform));
        const Box3 want = meshBounds(b->mesh);
        CHECK(got.min.x == Approx(want.min.x + dx).margin(1e-3));
        CHECK(got.min.y == Approx(want.min.y + dy).margin(1e-3));
        CHECK(got.min.z == Approx(0).margin(1e-4));
        CHECK(meshBounds(o.mesh).min.z == Approx(0).margin(1e-4));  // the object itself lies flat
    }
    CHECK(byName.at("Part2")->color == "#123456FF");

    // One file per plate.
    PlanExportOptions per;
    per.separateFiles = true;
    const auto files = exportThreeMf(plan, dir / "plates.3mf", per);
    REQUIRE(files.ok());
    CHECK(files.files.size() == static_cast<std::size_t>(plan.plateCount));
    CHECK(files.files[0].filename() == "plates-plate1.3mf");
    std::size_t total = 0;
    for (const auto& f : files.files) total += readThreeMf(f).objects.size();
    CHECK(total == 10);

    // A single plate, in design coordinates.
    PlanExportOptions one;
    one.plate = 1;
    one.designCoordinates = true;
    const auto second = exportThreeMf(plan, dir / "second.3mf", one);
    REQUIRE(second.ok());
    const auto r2 = readThreeMf(dir / "second.3mf");
    CHECK(r2.objects.size() == plan.onPlate(1).size());
    for (std::size_t i = 0; i < r2.objects.size(); ++i) {
        const PlannedBody* b = nullptr;
        for (const auto& pb : plan.bodies)
            if (pb.name == r2.objects[i].name) b = &pb;
        REQUIRE(b);
        CHECK(nearlyEqual(r2.items[i].transform, b->transform, 1e-6));
    }

    // ZIP of STL files.
    const auto zip = exportStlZip(plan, dir / "parts.zip");
    REQUIRE(zip.ok());
    const auto entries = readZipEntries(dir / "parts.zip");
    CHECK(entries.size() == 11);
    for (const auto& [name, data] : entries) {
        if (name == "README.txt") continue;
        INFO(name);
        CHECK(name.rfind("plate", 0) == 0);
        CHECK(meshBounds(readBinaryStl(data)).min.z == Approx(0).margin(1e-5));
    }

    // Shrinkage compensation scales the parts.
    PrintPlan shrink = plan;
    shrink.material.shrinkageXY = 1;
    shrink.material.shrinkageZ = 2;
    PlanExportOptions comp;
    comp.compensateShrinkage = true;
    comp.plate = 0;
    REQUIRE(exportStlZip(shrink, dir / "comp.zip", comp).ok());
    const auto compEntries = readZipEntries(dir / "comp.zip");
    const auto* first = plan.onPlate(0).front();
    const Box3 orig = meshBounds(first->mesh);
    bool seen = false;
    for (const auto& [name, data] : compEntries)
        if (name == first->name + ".stl") {
            const Box3 c = meshBounds(readBinaryStl(data));
            CHECK(c.max.z == Approx(orig.max.z * 1.02).epsilon(1e-4));
            CHECK(c.max.x - c.min.x == Approx((orig.max.x - orig.min.x) * 1.01).epsilon(1e-4));
            seen = true;
        }
    CHECK(seen);
}

TEST_CASE("The layout in the document survives bodies being removed and added", "[print][plan]") {
    core::Document doc;
    const auto a = doc.addFeature("box", {{"width", "30"}, {"depth", "20"}, {"height", "10"}});
    const auto b = doc.addFeature("box", {{"corner", core::Json::array({"50", "0", "0"})}, {"width", "15"}, {"depth", "15"}, {"height", "15"}});
    const auto registry = features::FeatureRegistry::withBuiltins();
    features::Model model(doc, registry);
    model.recompute();
    REQUIRE(model.bodies().size() == 2);

    PlanOptions opts;
    opts.tessellation = {0.05, 0.5, false};
    auto plan = planDocument(model, library(), opts);
    REQUIRE(plan.notPlaced.empty());
    writeLayout(doc, plan.layout);
    const PrintLayout saved = readLayout(doc);
    REQUIRE(saved.find(a));
    const BodyPlacement placedA = *saved.find(a);
    CHECK(placedA.placed);

    // The second box goes away: the first one keeps its place.
    doc.setSuppressed(b, true);
    model.recompute();
    REQUIRE(model.bodies().size() == 1);
    plan = planDocument(model, library(), opts);
    CHECK(plan.sync.removed == std::vector<std::string>{b});
    CHECK(plan.layout.find(a)->x == placedA.x);
    CHECK(plan.layout.find(a)->y == placedA.y);
    writeLayout(doc, plan.layout);

    CHECK(readLayout(doc).stale.size() == 1);

    // The second box comes back with its old place.
    const BodyPlacement oldB = *saved.find(b);
    doc.setSuppressed(b, false);
    model.recompute();
    plan = planDocument(model, library(), opts);
    CHECK(plan.sync.restored == std::vector<std::string>{b});
    CHECK(plan.layout.find(b)->x == oldB.x);
    CHECK(plan.layout.find(b)->y == oldB.y);
    writeLayout(doc, plan.layout);

    // A new body gets a free place; the others stay.
    const auto c = doc.addFeature("cylinder", {{"radius", "8"}, {"height", "12"}});
    model.recompute();
    plan = planDocument(model, library(), opts);
    CHECK(plan.sync.added == std::vector<std::string>{c});
    CHECK(plan.layout.find(a)->x == placedA.x);
    CHECK(plan.layout.find(b)->x == oldB.x);
    REQUIRE(plan.find(c));
    CHECK(plan.find(c)->placed);
    checkNoOverlaps(plan);
    writeLayout(doc, plan.layout);

    // Remove the second box, add a part that may take its spot, bring the box
    // back: it never overlaps.
    doc.setSuppressed(b, true);
    model.recompute();
    writeLayout(doc, planDocument(model, library(), opts).layout);
    doc.addFeature("box", {{"width", "15"}, {"depth", "15"}, {"height", "15"}});
    model.recompute();
    writeLayout(doc, planDocument(model, library(), opts).layout);
    doc.setSuppressed(b, false);
    model.recompute();
    plan = planDocument(model, library(), opts);
    CHECK(plan.notPlaced.empty());
    checkNoOverlaps(plan);
    // The document still parses after all this.
    writeLayout(doc, plan.layout);
    const auto copy = core::Document::fromJson(doc.toJson());
    CHECK(readLayout(copy).bodies.size() == 4);
}
