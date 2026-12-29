// AI assistance: properties of existing objects. Names, visibility, looks,
// print layout, render and listing settings, sketch dimensions and parameter
// names change through the same all-or-nothing batches as features.
// SPDX-License-Identifier: MIT
#include "modeler/assist/design_settings.h"
#include "modeler/assist/extension.h"
#include "modeler/assist/live.h"

#include "modeler/publish/license.h"
#include "modeler/publish/metadata.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdlib>
#include <mutex>
#if !defined(_WIN32)
#include <unistd.h>
#endif

using namespace modeler;
using assist::Json;
using Catch::Approx;

namespace {

const features::FeatureRegistry& registry() {
    static const features::FeatureRegistry r = features::FeatureRegistry::withBuiltins();
    return r;
}

// Like the window: edits are undo steps, and the hidden set is its own.
class LiveLikeWorkspace final : public assist::Workspace {
public:
    explicit LiveLikeWorkspace(core::Document d = {}) : model_(doc, registry()), settings_(assist::makeDesignSettings({})) {
        doc.restore(d);
    }
    std::string label() const override { return "test"; }
    features::Model& model() override {
        model_.recompute();
        return model_;
    }
    const features::FeatureRegistry& registry() const override { return ::registry(); }
    const std::vector<features::CommandDescriptor>& commands() const override { return none_; }
    std::vector<const assist::Extension*> extensions() const override { return {settings_.get()}; }
    void commit(const core::Document& next, const std::string& l) override {
        core::UndoTransaction t(undo, l);
        doc.restore(next);
        ++commits;
    }
    assist::ToolResult apply(const std::string& ops, bool dry = false) {
        return assist::runTool("apply", {{"ops", Json::parse(ops)}, {"dryRun", dry}}, *this);
    }
    Json body(const std::string& id) {
        const auto r = assist::runTool("inspect", Json::object(), *this);
        for (const auto& b : r.data["bodies"])
            if (b["id"] == id) return b;
        return {};
    }
    core::Document doc;
    core::UndoStack undo{doc};
    int commits = 0;

private:
    features::Model model_;
    std::unique_ptr<assist::Extension> settings_;
    std::vector<features::CommandDescriptor> none_;
};

const char* kTwo = R"J([
  {"op": "parameter", "name": "w", "expression": "40 mm"},
  {"op": "add", "type": "box", "as": "base", "params": {"width": "w", "depth": "30 mm", "height": "10 mm"}},
  {"op": "add", "type": "cylinder", "as": "pin", "params": {"center": ["80 mm", "0 mm", "0 mm"], "radius": "8 mm", "height": "20 mm"}}])J";

// Applies ops that must fail, and checks that nothing changed and what the message says.
void refuses(LiveLikeWorkspace& ws, const std::string& ops, const std::vector<std::string>& says) {
    const Json before = ws.doc.toJson();
    const auto r = ws.apply(ops);
    INFO(ops);
    INFO(r.error);
    CHECK_FALSE(r.ok);
    for (const auto& s : says) CHECK(r.error.find(s) != std::string::npos);
    CHECK(ws.doc.toJson() == before);
}

#define APPLY(ws, ops)             \
    do {                           \
        const auto r_ = ws.apply(ops); \
        INFO(r_.error);            \
        REQUIRE(r_.ok);            \
    } while (false)

}  // namespace

TEST_CASE("bodies get names, also ones made in the same batch, and undo takes them back", "[assist][properties]") {
    LiveLikeWorkspace ws;
    APPLY(ws, kTwo);
    const std::string automatic = ws.body("f1")["name"];
    APPLY(ws, R"J([{"op": "body", "body": "f1", "name": "Base"},
                   {"op": "add", "type": "sphere", "as": "ball", "params": {"radius": "5 mm"}},
                   {"op": "body", "body": "${ball}", "name": "Ball"},
                   {"op": "body", "body": "Ball", "color": "#ff0000"}])J");
    CHECK(ws.body("f1")["name"] == "Base");
    CHECK(ws.body("f3")["name"] == "Ball");
    CHECK(ws.body("f3")["color"] == "#ff0000");
    CHECK(ws.commits == 2);
    CHECK(ws.undo.undoLabel().find("Base") != std::string::npos);
    ws.undo.undo();
    CHECK(ws.body("f1")["name"] == automatic);  // not the name it had a moment ago
    CHECK(ws.body("f3").is_null());
    ws.undo.redo();
    CHECK(ws.body("f1")["name"] == "Base");
    // Reset, by name; several bodies are numbered.
    APPLY(ws, R"J([{"op": "body", "body": "Base", "name": null}])J");
    CHECK(ws.body("f1")["name"] == automatic);
    APPLY(ws, R"J([{"op": "body", "bodies": "all", "name": "Part"}])J");
    CHECK(ws.body("f1")["name"] == "Part 1");
    CHECK(ws.body("f3")["name"] == "Part 3");
    // Names work in selectors and in inspect.
    CHECK(assist::expandSelector("@face(Part 1, +z)", ws.model().current()) == std::vector<std::string>{"f1|f1:zmax"});
    CHECK(assist::runTool("inspect", {{"body", "Part 2"}}, ws).data["detail"]["id"] == "f2");

    refuses(ws, R"J([{"op": "body", "body": "Lid", "name": "X"}])J", {"no body 'Lid'", "f1 (Part 1)", "f3 (Part 3)"});
    refuses(ws, R"J([{"op": "body", "name": "X"}])J", {"needs \"body\"", "f1"});
    refuses(ws, R"J([{"op": "body", "body": "f1", "title": "X"}])J", {"no \"title\"", "color", "material"});
    refuses(ws, R"J([{"op": "body", "body": "f1"}])J", {"changes nothing"});
}

TEST_CASE("a mixed batch is one step, and a bad op keeps none of it", "[assist][properties]") {
    LiveLikeWorkspace ws;
    APPLY(ws, kTwo);
    const Json before = ws.doc.toJson();
    refuses(ws, R"J([{"op": "body", "body": "f1", "name": "Base", "color": "#112233"},
                     {"op": "place", "body": "f2", "plate": 2},
                     {"op": "render", "scene": "moon"}])J",
            {"Op 2", "Unknown scene 'moon'", "workbench"});
    const char* ops = R"J([{"op": "body", "body": "f1", "name": "Base", "color": "#112233", "material": "steel"},
                           {"op": "add", "type": "fillet", "params": {"edges": "@edges(Base, z)", "radius": "2 mm"}},
                           {"op": "visibility", "hide": "f2"},
                           {"op": "print", "printer": "generic-256"},
                           {"op": "publish", "title": "Holder"}])J";
    CHECK(ws.apply(ops, true).ok);  // a dry run changes nothing
    CHECK(ws.doc.toJson() == before);
    APPLY(ws, ops);
    CHECK(ws.doc.features().size() == 3);
    ws.undo.undo();
    Json after = ws.doc.toJson();
    Json was = before;
    after.erase("nextId"), was.erase("nextId");
    CHECK(after == was);
}

TEST_CASE("visibility: hide, show, only, and what pictures leave out", "[assist][properties]") {
    LiveLikeWorkspace ws;
    APPLY(ws, kTwo);
    APPLY(ws, R"J([{"op": "visibility", "hide": ["f1"]}])J");
    CHECK(ws.hidden() == std::set<std::string>{"f1"});
    CHECK(ws.body("f1")["hidden"] == true);
    CHECK_FALSE(ws.body("f2").contains("hidden"));
    CHECK(assist::readHidden(ws.doc).step == 1);
    APPLY(ws, R"J([{"op": "visibility", "only": "f1"}])J");
    CHECK(ws.hidden() == std::set<std::string>{"f2"});
    ws.undo.undo();
    CHECK(ws.hidden() == std::set<std::string>{"f1"});
    APPLY(ws, R"J([{"op": "visibility", "show": "all"}, {"op": "body", "body": "f2", "visible": false}])J");
    CHECK(ws.hidden() == std::set<std::string>{"f2"});
    const auto all = assist::render(ws.model(), {});
    assist::RenderOptions o;
    o.hidden = ws.hidden();
    CHECK(assist::render(ws.model(), o).rgb != all.rgb);
    refuses(ws, R"J([{"op": "visibility", "hide": "f9"}])J", {"f9", "Bodies: f1"});
    refuses(ws, R"J([{"op": "visibility"}])J", {"\"only\""});
    // Saved with the design.
    CHECK(assist::readHidden(core::Document::fromJson(ws.doc.toJson())).ids == std::set<std::string>{"f2"});
}

TEST_CASE("colours, materials and textures of bodies and faces", "[assist][properties]") {
    LiveLikeWorkspace ws;
    APPLY(ws, kTwo);
    APPLY(ws, R"J([{"op": "body", "body": "f1", "color": "#1E90FF", "material": "steel"},
                   {"op": "body", "body": "f2", "material": {"preset": "brass"}},
                   {"op": "face", "faces": "@face(f1, +z)", "color": "#00ff00",
                    "texture": {"pattern": "knurl", "scale": 3, "depth": 0.8}}])J");
    CHECK(ws.doc.extra("colors") == Json{{"f1", "#1e90ff"}, {"f1|f1:zmax", "#00ff00"}});
    CHECK(ws.doc.extra("render")["materials"] ==
          Json{{"f1", {{"preset", "steel"}}}, {"f2", {{"preset", "brass"}}}});
    CHECK(ws.body("f1")["textures"]["f1:zmax"] == "knurl");
    CHECK(ws.body("f1")["colouredFaces"] == 1);
    // The colour is the body's alone; a material carries none.
    const Json materials = ws.doc.extra("render")["materials"];
    APPLY(ws, R"J([{"op": "body", "body": "f1", "color": "#1e90fe"}])J");
    CHECK(ws.doc.extra("colors")["f1"] == "#1e90fe");
    CHECK(ws.doc.extra("render")["materials"] == materials);
    refuses(ws, R"J([{"op": "body", "body": "f1", "material": {"preset": "plastic", "color": "#fff"}}])J", {"beside \"material\""});
    // An edit of a texture keeps what it does not name.
    APPLY(ws, R"J([{"op": "face", "faces": "f1|f1:zmax", "texture": {"rotation": 45}}])J");
    Json t = ws.doc.extra("textures")["f1|f1:zmax"];
    CHECK(t["rotation"] == 45.0);
    CHECK(t["scale"] == 3.0);
    APPLY(ws, R"J([{"op": "face", "faces": "f1|f1:zmax", "texture": null}, {"op": "body", "body": "f2", "material": null}])J");
    CHECK(ws.doc.extra("textures").is_null());
    CHECK(ws.doc.extra("render")["materials"].size() == 1);
    APPLY(ws, R"J([{"op": "body", "body": "all", "look": null}])J");
    CHECK(ws.doc.extra("colors").is_null());
    CHECK(ws.doc.extra("render").is_null());

    refuses(ws, R"J([{"op": "body", "body": "f1", "color": "reddish"}])J", {"#rrggbb"});
    refuses(ws, R"J([{"op": "body", "body": "f1", "material": "wood"}])J", {"'wood'", "aluminium", "glass"});
    refuses(ws, R"J([{"op": "face", "faces": "f1|f1:top", "color": "#fff"}])J", {"no face 'f1:top'", "f1:zmax"});
    refuses(ws, R"J([{"op": "face", "faces": "f1", "color": "#fff"}])J", {"not a face", "@face(f1, +z)"});
    refuses(ws, R"J([{"op": "face", "faces": "@faces(f1)", "texture": "scales"}])J", {"'scales'", "honeycomb"});
    refuses(ws, R"J([{"op": "face", "faces": "@faces(f1)", "texture": {"depth": -1}}])J", {"\"depth\"", "from 0"});
}

TEST_CASE("the print layout: profiles, plates, resting, arranging and the plan", "[assist][properties]") {
    LiveLikeWorkspace ws;
    APPLY(ws, kTwo);
    APPLY(ws, R"J([{"op": "print", "printer": "Generic 256 mm", "material": "generic-petg", "process": "strong-0.20"},
                   {"op": "place", "body": "f2", "plate": 2},
                   {"op": "place", "body": "f1", "face": "@face(f1, -x)", "rotation": 90}])J");
    Json p = assist::runTool("report", {{"about", "print"}, {"choices", true}}, ws).data;
    CHECK(p["printer"]["id"] == "generic-256");
    CHECK(p["material"]["id"] == "generic-petg");
    REQUIRE(p["plates"].size() == 2);
    CHECK(p["plates"][1]["parts"][0]["id"] == "f2");
    const Json f1 = p["plates"][0]["parts"][0];
    CHECK(f1["rest"] == "face");
    CHECK(f1["onFace"] == "f1|f1:xmin");
    CHECK(f1["rotation"] == 90.0);
    CHECK(f1["height"] == 40.0);  // it stands on its end
    CHECK(p["total"]["grams"].get<double>() > 1);
    CHECK(p["choices"]["material"].contains("generic-pla"));
    CHECK(ws.body("f2")["plate"] == 2);

    APPLY(ws, R"J([{"op": "place", "body": "f1", "x": 60, "y": 70, "rest": "auto-flat"}, {"op": "place", "body": "f2", "excluded": true}])J");
    p = assist::runTool("report", {{"about", "print"}}, ws).data;
    CHECK(p["plates"][0]["parts"][0]["x"] == 60.0);
    CHECK(p["plates"][0]["parts"][0]["pinned"] == true);
    CHECK(p["excluded"] == Json::array({"f2"}));
    APPLY(ws, R"J([{"op": "place", "body": "f2", "excluded": false}, {"op": "arrange", "unpin": true}])J");
    p = assist::runTool("report", {{"about", "print"}}, ws).data;
    CHECK(p["plates"].size() == 1);
    CHECK(p["plates"][0]["parts"].size() == 2);
    ws.undo.undo();
    CHECK(ws.body("f2")["print"] == "excluded");

    refuses(ws, R"J([{"op": "print", "printer": "huge"}])J", {"Unknown printer 'huge'", "generic-220"});
    refuses(ws, R"J([{"op": "place", "body": "f2", "face": "@faces(f2, round)"}])J", {"flat face"});
    refuses(ws, R"J([{"op": "place", "body": "f1", "plate": 0}])J", {"\"plate\"", "from 1"});
    refuses(ws, R"J([{"op": "place", "body": "f1", "rest": "sideways"}])J", {"auto-overhang"});
    refuses(ws, R"J([{"op": "place", "bodies": "all", "x": 10}])J", {"one body at a time"});
}

TEST_CASE("the print check runs with the design's own thresholds", "[assist][properties]") {
    LiveLikeWorkspace ws;
    APPLY(ws, R"J([{"op": "add", "type": "box", "params": {"width": "40 mm", "depth": "0.5 mm", "height": "20 mm"}}])J");
    const Json r = assist::runTool("report", {{"about", "check"}}, ws).data;
    bool thin = false;
    for (const auto& i : r["issues"]) thin = thin || i["check"] == "thin_walls";
    CHECK(thin);
    APPLY(ws, R"J([{"op": "check_settings", "minWall": 0.4, "checks": {"stability": {"enabled": false}}}])J");
    const Json q = assist::runTool("report", {{"about", "check"}}, ws).data;
    CHECK(q["thresholds"]["minWall"] == 0.4);
    for (const auto& id : q["checks"]) CHECK(id != "stability");
    for (const auto& i : q["issues"]) CHECK(i["check"] != "thin_walls");
    refuses(ws, R"J([{"op": "check_settings", "checks": {"sharks": {}}}])J", {"'sharks'", "thin_walls"});
    refuses(ws, R"J([{"op": "check_settings", "checks": {"thin_walls": {"min": 1}}}])J", {"no \"min\"", "minWall"});
    APPLY(ws, R"J([{"op": "check_settings", "minWall": null, "checks": {"stability": null}}])J");
    CHECK(ws.doc.extra("analysis").is_null());
}

TEST_CASE("render and listing settings", "[assist][properties]") {
    LiveLikeWorkspace ws;
    APPLY(ws, kTwo);
    APPLY(ws, R"J([{"op": "render", "scene": "kitchen", "brightness": 0.5, "quality": "best", "side": "@face(f1, -z)", "turn": 30}])J");
    Json r = assist::runTool("report", {{"about", "render"}}, ws).data;
    CHECK(r["scene"] == "kitchen");
    CHECK(r["light"] == "soft");  // the scene's own
    CHECK(r["quality"] == "best");
    CHECK(r["placement"]["side"] == Json::array({0.0, 0.0, -1.0}));
    CHECK(ws.doc.extra("render")["quality"] == 4096);
    refuses(ws, R"J([{"op": "render", "light": "neon"}])J", {"'neon'", "sunset"});
    refuses(ws, R"J([{"op": "render", "brightness": 9}])J", {"-3", "3"});

    APPLY(ws, R"J([{"op": "publish", "title": "Cable holder", "tags": ["cable", "desk"], "license": "CC0", "category": "tools",
                    "print": {"infill": 30, "supports": false}, "variants": {"Wide": {"w": "60 mm"}}, "target": "generic"},
                   {"op": "publish", "addTags": ["clip"], "removeTags": ["desk"]}])J");
    const auto l = publish::readListing(ws.doc);
    CHECK(l.title == "Cable holder");
    CHECK(l.tags == std::vector<std::string>{"cable", "clip"});
    CHECK(l.license == publish::findLicense("CC0")->id);
    CHECK(l.print.infill == 30);
    CHECK(l.variants.size() == 1);
    r = assist::runTool("report", {{"about", "publish"}, {"target", "printables"}, {"choices", true}}, ws).data;
    CHECK(r["target"] == "printables");
    CHECK(r["listing"]["title"] == "Cable holder");
    CHECK(r["issues"].is_array());
    CHECK(r["choices"]["license"].size() > 3);
    CHECK(assist::runTool("status", Json::object(), ws).data["setup"]["listing"] == "Cable holder");
    refuses(ws, R"J([{"op": "publish", "license": "mine"}])J", {"'mine'", "CC-BY-4.0"});
    refuses(ws, R"J([{"op": "publish", "category": "spaceships"}])J", {"spaceships", "use one of"});
    refuses(ws, R"J([{"op": "publish", "variants": {"L": {"nope": "1"}}}])J", {"no parameter 'nope'"});
    CHECK_FALSE(assist::runTool("report", {{"about", "weather"}}, ws).ok);
}

TEST_CASE("a sketch's dimensions change without sending the sketch again", "[assist][properties]") {
    LiveLikeWorkspace ws;
    APPLY(ws, R"J([{"op": "parameter", "name": "w", "expression": "30 mm"},
        {"op": "add", "type": "sketch", "as": "sk", "params": {"plane": "XY", "sketch": {
           "points": [{"id": "p1", "x": 0, "y": 0}, {"id": "p2", "x": 30, "y": 0}, {"id": "p3", "x": 30, "y": 20}, {"id": "p4", "x": 0, "y": 20}],
           "curves": [{"id": "l1", "type": "line", "a": "p1", "b": "p2"}, {"id": "l2", "type": "line", "a": "p2", "b": "p3"},
                      {"id": "l3", "type": "line", "a": "p3", "b": "p4"}, {"id": "l4", "type": "line", "a": "p4", "b": "p1"}],
           "constraints": [{"id": "k0", "type": "fix", "refs": ["p1"]}, {"id": "k1", "type": "horizontal", "refs": ["l1"]},
                           {"id": "k2", "type": "vertical", "refs": ["l2"]}, {"id": "k3", "type": "horizontal", "refs": ["l3"]},
                           {"id": "k4", "type": "vertical", "refs": ["l4"]}, {"id": "k5", "type": "length", "refs": ["l1"], "value": "w"},
                           {"id": "k6", "type": "length", "refs": ["l2"], "value": "20 mm"}]}}},
        {"op": "add", "type": "extrude", "params": {"profiles": "@profiles(${sk})", "distance": "2 mm"}}])J");
    auto volume = [&] { return kernel::massProperties(ws.model().bodies().front()).volume; };
    CHECK(volume() == Approx(30 * 20 * 2));
    const auto params = assist::runTool("inspect", {{"feature", "f1"}}, ws).data["features"];
    CHECK(params[0]["params"]["sketch"]["constraints"].size() == 7);
    CHECK_FALSE(params[1].contains("params"));
    APPLY(ws, R"J([{"op": "sketch", "feature": "f1", "set": {"k6": "25 mm"}}])J");
    CHECK(volume() == Approx(30 * 25 * 2));
    // A hole in it, then away with it again.
    APPLY(ws, R"J([{"op": "sketch", "feature": "f1", "add": {"points": [{"id": "p9", "x": 10, "y": 10}], "curves": [{"id": "c9", "type": "circle", "c": "p9", "r": 3}]}},
                   {"op": "edit", "feature": "f2", "params": {"profiles": "@profiles(f1, largest)"}}])J");
    CHECK(volume() == Approx((30 * 25 - 3.14159265 * 9) * 2).epsilon(1e-4));
    refuses(ws, R"J([{"op": "sketch", "feature": "f1", "set": {"k77": "25 mm"}}])J", {"no 'k77'", "k6 length l2 = 25 mm"});
    refuses(ws, R"J([{"op": "sketch", "feature": "f1", "set": {"k1": "25 mm"}}])J", {"'k1' cannot be set"});
    refuses(ws, R"J([{"op": "sketch", "feature": "f2", "set": {"k1": "25 mm"}}])J", {"not a sketch"});

    // The parameter gets another name wherever it is used.
    APPLY(ws, R"J([{"op": "parameter", "name": "half", "expression": "w/2 + 0*w"},
                   {"op": "customize", "parameter": "w", "min": 10, "max": 90, "label": "Width"},
                   {"op": "rename_parameter", "name": "w", "to": "width"}])J");
    CHECK(ws.doc.parameters().all()[0].name == "width");  // it keeps its place
    CHECK(ws.doc.parameters().find("half")->expression == "width/2 + 0*width");
    CHECK(ws.doc.feature("f1")->params["sketch"]["constraints"][5]["value"] == "width");
    CHECK(ws.doc.extra("customize")["width"]["max"] == 90.0);
    CHECK_FALSE(ws.model().hasErrors());
    refuses(ws, R"J([{"op": "rename_parameter", "name": "width", "to": "half"}])J", {"already"});
    refuses(ws, R"J([{"op": "rename_parameter", "name": "width", "to": "mm"}])J", {"cannot be a parameter name"});
    refuses(ws, R"J([{"op": "rename_parameter", "name": "x", "to": "y"}])J", {"Parameters: width, half"});
    refuses(ws, R"J([{"op": "customize", "parameter": "width", "min": 100, "max": 90}])J", {"below"});
    APPLY(ws, R"J([{"op": "customize", "parameter": "width", "on": false}])J");
    CHECK(ws.doc.extra("customize").is_null());
}

TEST_CASE("a parameter keeps its kind and comment, and features can be reordered", "[assist][properties]") {
    LiveLikeWorkspace ws;
    APPLY(ws, R"J([{"op": "parameter", "name": "n", "expression": "4", "kind": "number", "comment": "holes"}])J");
    APPLY(ws, R"J([{"op": "parameter", "name": "n", "expression": 6}])J");
    CHECK(ws.doc.parameters().find("n")->kind == core::ValueKind::Unitless);
    CHECK(ws.doc.parameters().find("n")->comment == "holes");
    APPLY(ws, R"J([{"op": "parameter", "name": "n", "comment": "how many"}])J");
    CHECK(ws.doc.parameters().find("n")->expression == "6");
    APPLY(ws, kTwo);
    APPLY(ws, R"J([{"op": "move", "feature": "f2", "index": 0}])J");
    CHECK(ws.doc.features()[0].id == "f2");
    // Moving a feature before the one it needs breaks it: refused.
    APPLY(ws, R"J([{"op": "add", "type": "fillet", "params": {"edges": "@edges(f1, z)", "radius": "2 mm"}}])J");
    refuses(ws, R"J([{"op": "move", "feature": "f3", "index": 0}])J", {"nothing was changed"});
}

TEST_CASE("properties change through the live link", "[assist][properties]") {
    // An address of its own: never the user's open window.
#if defined(_WIN32)
    const std::string endpoint = "\\\\.\\pipe\\niveleer-test-p" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    _putenv_s("NIVELEER_LIVE", endpoint.c_str());
#else
    const std::string endpoint = "/tmp/niveleer-test-p" + std::to_string(::getpid()) + ".sock";
    ::setenv("NIVELEER_LIVE", endpoint.c_str(), 1);
#endif
    LiveLikeWorkspace ws;
    std::mutex m;
    assist::LiveServer server([&](const std::string& line) {
        std::lock_guard lock(m);
        const Json j = Json::parse(line);
        return assist::runTool(j["tool"].get<std::string>(), j["args"], ws).toJson().dump();
    });
    std::string error;
    REQUIRE(server.start(error));
    const auto ops = [](const char* text) { return assist::callLive("apply", {{"ops", Json::parse(text)}}); };
    REQUIRE(ops(kTwo).ok);
    auto r = ops(R"J([{"op": "body", "body": "f1", "name": "Base"}, {"op": "body", "body": "f2", "name": "Pin", "visible": false}])J");
    INFO(r.error);
    REQUIRE(r.ok);
    r = assist::callLive("inspect", Json::object());
    CHECK(r.data["bodies"][0]["name"] == "Base");
    CHECK(r.data["bodies"][1]["hidden"] == true);
    r = ops(R"J([{"op": "body", "body": "Cover", "name": "Lid"}])J");
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("f2 (Pin)") != std::string::npos);
    CHECK(assist::callLive("report", {{"about", "print"}}).ok);
    server.stop();
}
