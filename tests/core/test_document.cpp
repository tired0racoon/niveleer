// SPDX-License-Identifier: MIT
#include "modeler/core/document.h"

#include <catch2/catch_test_macros.hpp>

using namespace modeler::core;

namespace {
std::vector<std::string> names(const Document& d) {
    std::vector<std::string> out;
    for (const auto& f : d.features()) out.push_back(f.name);
    return out;
}
}  // namespace

TEST_CASE("Adding features advances the marker and names them", "[document]") {
    Document d;
    auto a = d.addFeature("box", {{"width", "10"}});
    auto b = d.addFeature("box", {});
    auto c = d.addFeature("fillet", {});
    CHECK(names(d) == std::vector<std::string>{"Box1", "Box2", "Fillet1"});
    CHECK(d.marker() == 3);
    CHECK(a != b);
    CHECK(d.indexOf(c) == 2u);
}

TEST_CASE("Rollback marker inserts features in the middle", "[document][timeline]") {
    Document d;
    d.addFeature("box", {});
    d.addFeature("fillet", {});
    d.setMarker(1);
    d.clearDirty();
    d.addFeature("cylinder", {});
    CHECK(names(d) == std::vector<std::string>{"Box1", "Cylinder1", "Fillet1"});
    CHECK(d.marker() == 2);
    CHECK(d.firstDirty() == 1);
}

TEST_CASE("Dirty tracking points at the earliest change", "[document][timeline]") {
    Document d;
    auto a = d.addFeature("box", {});
    auto b = d.addFeature("box", {});
    auto c = d.addFeature("box", {});
    d.clearDirty();
    CHECK(d.firstDirty() == 3);

    d.setFeatureParams(c, {{"width", "5"}});
    CHECK(d.firstDirty() == 2);
    d.setFeatureParams(b, {{"width", "5"}});
    CHECK(d.firstDirty() == 1);
    d.clearDirty();

    d.setFeatureParams(b, {{"width", "5"}});  // no change
    CHECK(d.firstDirty() == 3);
    d.renameFeature(a, "Base");  // cosmetic
    CHECK(d.firstDirty() == 3);
    d.setSuppressed(a, true);
    CHECK(d.firstDirty() == 0);

    d.clearDirty();
    d.setParameter({"w", "10", ValueKind::Length, ""});
    CHECK(d.firstDirty() == 0);
}

TEST_CASE("Moving and removing features keeps the marker consistent", "[document][timeline]") {
    Document d;
    auto a = d.addFeature("box", {});
    auto b = d.addFeature("cylinder", {});
    auto c = d.addFeature("sphere", {});
    d.setMarker(2);  // a, b active; c rolled back

    d.moveFeature(a, 1);
    CHECK(names(d) == std::vector<std::string>{"Cylinder1", "Box1", "Sphere1"});
    CHECK(d.marker() == 2);

    d.removeFeature(b);
    CHECK(names(d) == std::vector<std::string>{"Box1", "Sphere1"});
    CHECK(d.marker() == 1);
    d.removeFeature(c);
    CHECK(d.marker() == 1);
}

TEST_CASE("Document JSON round trip", "[document][io]") {
    Document d;
    d.setParameter({"width", "40 mm", ValueKind::Length, "Overall width"});
    d.setParameter({"angle", "30", ValueKind::Angle, ""});
    auto a = d.addFeature("box", {{"width", "width"}, {"height", "10"}});
    d.addFeature("fillet", {{"edges", Json::array({"x|y"})}, {"radius", "1"}});
    d.setSuppressed(a, true);
    d.setMarker(1);

    Json j = d.toJson();
    Document e = Document::fromJson(j);
    CHECK(e.toJson() == j);
    CHECK(e.marker() == 1);
    CHECK(e.features()[0].suppressed);
    CHECK(e.parameters().find("width")->comment == "Overall width");

    // New ids never collide with loaded ones.
    auto n = e.addFeature("box", {});
    CHECK_FALSE(n == a);
}

TEST_CASE("Malformed documents are rejected", "[document][io]") {
    CHECK_THROWS(Document::fromJson(Json::object()));
    CHECK_THROWS(Document::fromJson({{"format", "modeler-document"}, {"version", 999}}));
    Json dup = {{"format", "modeler-document"},
                {"version", 1},
                {"features", Json::array({{{"id", "f1"}, {"type", "box"}}, {{"id", "f1"}, {"type", "box"}}})}};
    CHECK_THROWS(Document::fromJson(dup));
}

TEST_CASE("Undo and redo restore exact states", "[document][undo]") {
    Document d;
    UndoStack undo(d);
    std::string a;
    {
        UndoTransaction t(undo, "Add box");
        a = d.addFeature("box", {{"width", "10"}});
    }
    {
        UndoTransaction t(undo, "Edit box");
        d.setFeatureParams(a, {{"width", "20"}});
    }
    {
        UndoTransaction t(undo, "No-op");  // must not create an entry
        d.setFeatureParams(a, {{"width", "20"}});
    }
    CHECK(undo.undoLabel() == "Edit box");

    REQUIRE(undo.undo());
    CHECK(d.feature(a)->params["width"] == "10");
    REQUIRE(undo.undo());
    CHECK(d.features().empty());
    CHECK_FALSE(undo.canUndo());

    REQUIRE(undo.redo());
    REQUIRE(undo.redo());
    CHECK(d.feature(a)->params["width"] == "20");
    CHECK_FALSE(undo.canRedo());

    // A new action clears the redo history.
    undo.undo();
    {
        UndoTransaction t(undo, "Add cylinder");
        d.addFeature("cylinder", {});
    }
    CHECK_FALSE(undo.canRedo());
}

TEST_CASE("A failing transaction rolls back", "[document][undo]") {
    Document d;
    UndoStack undo(d);
    d.addFeature("box", {});
    Json before = d.toJson();
    try {
        UndoTransaction t(undo, "Broken");
        d.addFeature("cylinder", {});
        d.setFeatureParams("does-not-exist", {});  // throws
    } catch (const std::out_of_range&) {
    }
    before.erase("nextId");
    Json after = d.toJson();
    after.erase("nextId");
    CHECK(after == before);
    CHECK_FALSE(undo.canUndo());
}

TEST_CASE("Undo marks only the changed tail dirty", "[document][undo]") {
    Document d;
    UndoStack undo(d);
    d.addFeature("box", {});
    d.addFeature("box", {});
    std::string c = d.addFeature("box", {});
    d.clearDirty();
    {
        UndoTransaction t(undo, "Edit");
        d.setFeatureParams(c, {{"width", "3"}});
    }
    d.clearDirty();
    undo.undo();
    CHECK(d.firstDirty() == 2);
}

TEST_CASE("A step of the undo history can be found again by its number") {
    Document d;
    UndoStack undo(d);
    auto add = [&](const char* label) {
        UndoTransaction t(undo, label);
        d.addFeature("box", {{"width", "10"}});
    };
    CHECK(undo.undoId() == 0);
    add("one");
    const auto one = undo.undoId();
    CHECK(undo.stepsAfter(one) == 0);
    add("two");
    CHECK(undo.undoId() != one);
    CHECK(undo.stepsAfter(one) == 1);
    undo.undo();
    undo.undo();
    CHECK(undo.stepsAfter(one) == -1);
    CHECK(undo.isUndone(one));
    undo.redo();
    CHECK(undo.undoId() == one);
    undo.undo();
    add("three");  // the undone steps are gone
    CHECK(!undo.isUndone(one));
    CHECK(undo.stepsAfter(one) == -1);
}
