// SPDX-License-Identifier: MIT
#include "modeler/mesh/boolean.h"
#include "modeler/mesh/features.h"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <numbers>

using namespace modeler;
using Catch::Approx;

namespace {

// A body made of loose triangle faces, like an imported STL file.
kernel::Body triangleSoup(const std::string& id, const mesh::TriMesh& m) {
    TopoDS_Compound c;
    BRep_Builder bb;
    bb.MakeCompound(c);
    for (const auto& t : m.triangles) {
        auto p = [&](std::uint32_t v) { return gp_Pnt(m.positions[v].x, m.positions[v].y, m.positions[v].z); };
        BRepBuilderAPI_MakePolygon poly(p(t[0]), p(t[1]), p(t[2]), true);
        bb.Add(c, BRepBuilderAPI_MakeFace(poly.Wire(), true).Face());
    }
    return kernel::adoptShape(id, c);
}

}  // namespace

TEST_CASE("Mesh difference of two boxes has the expected volume", "[mesh][boolean]") {
    const kernel::Body a = kernel::makeBox("f1", {0, 0, 0}, 20, 20, 20);
    const kernel::Body b = kernel::makeBox("f2", {5, 5, -5}, 10, 10, 30);
    const mesh::TriMesh r = mesh::booleanMeshes(mesh::MeshBooleanOp::Difference, mesh::weldedMesh(a), {mesh::weldedMesh(b)});
    REQUIRE(mesh::checkMesh(r).ok());
    REQUIRE(mesh::signedVolume(r) == Approx(8000.0 - 2000.0));

    const kernel::Body body = mesh::booleanBodies(mesh::MeshBooleanOp::Difference, a, {b});
    REQUIRE(kernel::isValid(body));
    REQUIRE(body.id == "f1");
    REQUIRE(kernel::massProperties(body).volume == Approx(6000.0));
    // A box with a square hole: 6 outer faces (top and bottom with a hole) and 4 inside.
    REQUIRE(kernel::topology(body).faces == 10);
    // Faces are named after the faces they came from.
    int fromTarget = 0, fromTool = 0;
    for (const auto& n : body.faceNames) {
        if (n.rfind("f1:", 0) == 0) ++fromTarget;
        if (n.rfind("f2:", 0) == 0) ++fromTool;
    }
    REQUIRE(fromTarget == 6);
    REQUIRE(fromTool == 4);
}

TEST_CASE("Mesh union and intersection of overlapping boxes", "[mesh][boolean]") {
    const kernel::Body a = kernel::makeBox("f1", {0, 0, 0}, 10, 10, 10);
    const kernel::Body b = kernel::makeBox("f2", {5, 5, 5}, 10, 10, 10);
    const kernel::Body u = mesh::booleanBodies(mesh::MeshBooleanOp::Union, a, {b});
    REQUIRE(kernel::isValid(u));
    REQUIRE(kernel::massProperties(u).volume == Approx(2000.0 - 125.0));
    const kernel::Body i = mesh::booleanBodies(mesh::MeshBooleanOp::Intersection, a, {b});
    REQUIRE(kernel::isValid(i));
    REQUIRE(kernel::massProperties(i).volume == Approx(125.0));
    REQUIRE(kernel::topology(i).faces == 6);
}

TEST_CASE("Mesh booleans refuse open meshes with a clear message", "[mesh][boolean]") {
    mesh::TriMesh a = mesh::weldedMesh(kernel::makeBox("f1", {0, 0, 0}, 10, 10, 10));
    const mesh::TriMesh b = mesh::weldedMesh(kernel::makeBox("f2", {5, 5, 5}, 10, 10, 10));
    a.triangles.pop_back();
    a.triangleFace.pop_back();
    a.cornerUV.clear();
    REQUIRE_THROWS_WITH(mesh::booleanMeshes(mesh::MeshBooleanOp::Union, a, {b}),
                        Catch::Matchers::ContainsSubstring("target 'f1' is not a closed mesh") &&
                            Catch::Matchers::ContainsSubstring("open edges"));
    REQUIRE_THROWS_AS(mesh::meshBooleanOpFromString("xor"), mesh::MeshError);
}

TEST_CASE("Mesh boolean works on a body imported as loose triangles", "[mesh][boolean]") {
    const mesh::TriMesh cube = mesh::weldedMesh(kernel::makeBox("x", {0, 0, 0}, 20, 20, 20));
    const kernel::Body stl = triangleSoup("f1", cube);
    REQUIRE(kernel::topology(stl).solids == 0);
    const kernel::Body cyl = kernel::makeCylinder("f2", {10, 10, -1}, {0, 0, 1}, 5, 22);
    mesh::MeshBooleanOptions opts;
    opts.meshing.linearDeflection = 0.005;
    const kernel::Body r = mesh::booleanBodies(mesh::MeshBooleanOp::Difference, stl, {cyl}, opts);
    REQUIRE(kernel::isValid(r));
    REQUIRE(kernel::topology(r).solids == 1);
    REQUIRE(kernel::massProperties(r).volume == Approx(8000.0 - std::numbers::pi * 25 * 20).epsilon(0.003));
}

TEST_CASE("mesh_boolean feature combines bodies in the history", "[mesh][boolean][feature]") {
    core::Document doc;
    const auto box = doc.addFeature("box", {{"width", "20"}, {"depth", "20"}, {"height", "20"}});
    const auto box2 = doc.addFeature("box", {{"corner", core::Json::array({5, 5, -5})}, {"width", "10"}, {"depth", "10"}, {"height", "30"}});
    const auto cut = doc.addFeature("mesh_boolean", {{"target", box}, {"tools", core::Json::array({box2})}, {"operation", "cut"}});
    auto registry = features::FeatureRegistry::withBuiltins();
    mesh::registerMeshFeatures(registry);
    features::Model model(doc, registry);
    model.recompute();
    INFO(model.status(cut).message);
    REQUIRE(model.status(cut).health == features::FeatureHealth::Ok);
    REQUIRE(model.bodies().size() == 1);
    REQUIRE(kernel::massProperties(model.bodies()[0]).volume == Approx(6000.0));

    // keepTools leaves the tool; a bad operation is reported on the feature.
    doc.setFeatureParams(cut, {{"target", box}, {"tools", core::Json::array({box2})}, {"operation", "cut"}, {"keepTools", true}});
    model.recompute();
    REQUIRE(model.bodies().size() == 2);
    doc.setFeatureParams(cut, {{"target", box}, {"tools", core::Json::array({box2})}, {"operation", "xor"}});
    model.recompute();
    REQUIRE(model.status(cut).health == features::FeatureHealth::Error);
    REQUIRE(model.status(cut).message.find("Unknown operation") != std::string::npos);
}

#include <chrono>
#include <iostream>

TEST_CASE("Mesh boolean timing on a large triangle soup", "[.][bench]") {
    mesh::MeshOptions fine;
    fine.linearDeflection = 0.002;
    const mesh::TriMesh ball = mesh::weldedMesh(kernel::makeSphere("x", {0, 0, 0}, 30), fine);
    const kernel::Body stl = triangleSoup("f1", ball);
    const kernel::Body box = kernel::makeBox("f2", {0, 0, 0}, 40, 40, 40);
    auto t0 = std::chrono::steady_clock::now();
    const mesh::TriMesh again = mesh::weldedMesh(stl);
    auto t1 = std::chrono::steady_clock::now();
    const kernel::Body r = mesh::booleanBodies(mesh::MeshBooleanOp::Difference, stl, {box});
    auto t2 = std::chrono::steady_clock::now();
    const mesh::TriMesh back = mesh::weldedMesh(r);
    auto t3 = std::chrono::steady_clock::now();
    auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    std::cout << "soup " << ball.triangleCount() << " tris; weld " << ms(t0, t1) << " ms (" << again.triangleCount()
              << "), boolean+body " << ms(t1, t2) << " ms, faces " << kernel::topology(r).faces << ", mesh again "
              << ms(t2, t3) << " ms closed " << mesh::checkMesh(back).ok() << "\n";
}
