// SPDX-License-Identifier: MIT
#include "modeler/print/layout.h"

#include <catch2/catch_test_macros.hpp>

using namespace modeler;
using namespace modeler::print;

namespace {

std::vector<kernel::Body> bodiesWithIds(std::initializer_list<const char*> ids) {
    std::vector<kernel::Body> out;
    double x = 0;
    for (const char* id : ids) {
        out.push_back(kernel::makeBox(id, {x, 0, 0}, 5, 5, 5));
        x += 10;
    }
    return out;
}

}  // namespace

TEST_CASE("The print layout round-trips through JSON and the document extras", "[print][layout]") {
    PrintLayout l;
    l.printerId = "generic-256";
    l.materialId = "generic-petg";
    l.processId = "fine-0.12";
    l.defaultRest = RestMode::AutoOverhang;
    l.spacing = 4;
    l.margin = 2;
    l.overhangAngle = 50;
    BodyPlacement a;
    a.bodyId = "f9";
    a.plate = 1;
    a.rest = RestMode::Face;
    a.restFace = makeFaceRef("f9", "f4:fillet[f1:xmax|f1:zmax]");
    a.rotationZ = 90;
    a.x = 12.5;
    a.y = 40;
    a.placed = true;
    a.pinned = true;
    a.color = "#FF0000";
    BodyPlacement b;
    b.bodyId = "f1";
    b.excluded = true;
    b.rest = RestMode::AsDesigned;
    l.bodies = {a, b};  // not sorted by id: the order must survive
    BodyPlacement s;
    s.bodyId = "f7";
    s.placed = true;
    s.x = 3;
    l.stale = {s};

    const PrintLayout back = layoutFromJson(toJson(l));
    CHECK(back == l);
    CHECK(back.bodies[0].bodyId == "f9");

    auto [bodyId, face] = splitFaceRef(back.bodies[0].restFace);
    CHECK(bodyId == "f9");
    CHECK(face == "f4:fillet[f1:xmax|f1:zmax]");

    core::Document doc;
    writeLayout(doc, l);
    CHECK(doc.extra(kLayoutExtraKey).is_object());
    CHECK(readLayout(doc) == l);
    // The layout survives saving the document as JSON.
    const core::Document copy = core::Document::fromJson(doc.toJson());
    CHECK(readLayout(copy) == l);
}

TEST_CASE("Reading a damaged layout never throws", "[print][layout]") {
    CHECK(layoutFromJson(Json()).bodies.empty());
    CHECK(layoutFromJson(Json::array({1, 2})).bodies.empty());
    const Json j = {{"printer", 7},
                    {"spacing", "wide"},
                    {"overhangAngle", 400},
                    {"bodies", {{"f1", {{"rest", "sideways"}, {"plate", -3}, {"x", "a"}}}, {"f2", 5}, {"", {}}}},
                    {"order", {"f2", 3, "f1", "f1"}},
                    {"stale", {1, {{"id", "f3"}}}}};
    const PrintLayout l = layoutFromJson(j);
    CHECK(l.printerId.empty());
    CHECK(l.spacing == 5);
    CHECK(l.overhangAngle == 90);
    REQUIRE(l.bodies.size() == 1);
    CHECK(l.bodies[0].bodyId == "f1");
    CHECK(l.bodies[0].rest == RestMode::AutoFlat);
    CHECK(l.bodies[0].plate == 0);
    CHECK_FALSE(l.bodies[0].placed);
    REQUIRE(l.stale.size() == 1);
    CHECK(l.stale[0].bodyId == "f3");
    // A face rest without a face falls back to the default rest.
    const PrintLayout f = layoutFromJson(Json{{"bodies", {{"f1", {{"rest", "face"}}}}}});
    CHECK(f.bodies[0].rest == RestMode::AutoFlat);
}

TEST_CASE("Syncing the layout follows bodies that disappear, appear and come back", "[print][layout]") {
    PrintLayout l;
    l.defaultRest = RestMode::AutoOverhang;
    auto rep = syncLayout(l, bodiesWithIds({"f1", "f2", "f3"}));
    CHECK(rep.added == std::vector<std::string>{"f1", "f2", "f3"});
    REQUIRE(l.bodies.size() == 3);
    CHECK(l.bodies[1].rest == RestMode::AutoOverhang);
    CHECK_FALSE(l.bodies[1].placed);

    l.find("f2")->placed = true;
    l.find("f2")->x = 77;
    l.find("f2")->rotationZ = 90;
    l.find("f3")->excluded = true;

    rep = syncLayout(l, bodiesWithIds({"f3", "f1"}));
    CHECK(rep.removed == std::vector<std::string>{"f2"});
    CHECK(rep.added.empty());
    REQUIRE(l.bodies.size() == 2);
    CHECK(l.bodies[0].bodyId == "f3");  // design order
    CHECK(l.bodies[0].excluded);
    REQUIRE(l.stale.size() == 1);
    CHECK(l.stale[0].x == 77);

    rep = syncLayout(l, bodiesWithIds({"f1", "f2", "f4", "f3"}));
    CHECK(rep.restored == std::vector<std::string>{"f2"});
    CHECK(rep.added == std::vector<std::string>{"f4"});
    CHECK(l.stale.empty());
    REQUIRE(l.find("f2"));
    CHECK(l.find("f2")->x == 77);
    CHECK(l.find("f2")->rotationZ == 90);
    CHECK(l.find("f2")->placed);
    CHECK_FALSE(l.find("f4")->placed);
    CHECK(l.bodies[2].bodyId == "f4");
}
