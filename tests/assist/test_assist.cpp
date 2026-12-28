// AI assistance: the catalogue is complete, batches are all or nothing,
// selectors find what they say, pictures show the model, MCP and the live
// link carry the tools.
// SPDX-License-Identifier: MIT
#include "modeler/assist/assist.h"
#include "modeler/assist/live.h"

#ifdef HAVE_MODELER_ANALYSIS
#  include "modeler/analysis/repair.h"
#endif
#ifdef HAVE_MODELER_MESH
#  include "modeler/mesh/features.h"
#endif
#ifdef HAVE_MODELER_GEN_FASTENERS
#  include "modeler/generators/fasteners.h"
#endif
#ifdef HAVE_MODELER_GEN_JOINTS
#  include "modeler/generators/joints.h"
#endif
#ifdef HAVE_MODELER_GEN_SHAPES
#  include "modeler/generators/shapes.h"
#endif
#ifdef HAVE_MODELER_GEN_PARTS
#  include "modeler/generators/parts.h"
#endif

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <mutex>
#include <set>
#include <cstdlib>
#include <sstream>
#include <thread>
#if !defined(_WIN32)
#  include <unistd.h>
#endif

using namespace modeler;
using assist::Json;
using Catch::Approx;

namespace {

const features::FeatureRegistry& registry() {
    static const features::FeatureRegistry r = features::FeatureRegistry::withBuiltins();
    return r;
}

assist::ApplyResult apply(const core::Document& doc, const char* ops, assist::ApplyOptions o = {}) {
    return assist::applyOps(doc, registry(), Json::parse(ops), o);
}

double volumeOf(core::Document& doc, const std::string& body) {
    features::Model m(doc, registry());
    m.recompute();
    const kernel::Body* b = m.body(body);
    REQUIRE(b);
    return kernel::massProperties(*b).volume;
}

// The guide's example, so the guide stays true.
const char* kPlate = R"J({"ops": [
 {"op": "parameter", "name": "t", "expression": "4 mm"},
 {"op": "add", "type": "box", "as": "plate", "params": {"width": "60 mm", "depth": "40 mm", "height": "t"}},
 {"op": "add", "type": "hole", "params": {"center": ["30 mm", "20 mm", "t"], "diameter": "6 mm", "depth": "t + 1 mm"}},
 {"op": "add", "type": "fillet", "params": {"edges": "@edges(${plate}, z)", "radius": "3 mm"}}]})J";

// A workspace over a document in memory.
class MemoryWorkspace final : public assist::Workspace {
public:
    MemoryWorkspace() : model_(doc_, registry()) {}
    std::string label() const override { return "memory"; }
    features::Model& model() override {
        model_.recompute();
        return model_;
    }
    const features::FeatureRegistry& registry() const override { return ::registry(); }
    const std::vector<features::CommandDescriptor>& commands() const override { return none_; }
    void commit(const core::Document& next, const std::string& label) override {
        doc_.restore(next);
        lastLabel = label;
    }
    std::string lastLabel;

private:
    core::Document doc_;
    features::Model model_;
    std::vector<features::CommandDescriptor> none_;
};

}  // namespace

TEST_CASE("every feature type an assistant can meet is described", "[assist]") {
    features::FeatureRegistry r = features::FeatureRegistry::withBuiltins();
    std::vector<features::CommandDescriptor> extra;
    auto take = [&](const std::vector<features::CommandDescriptor>& v) { extra.insert(extra.end(), v.begin(), v.end()); };
#ifdef HAVE_MODELER_ANALYSIS
    analysis::registerAnalysisFeatures(r);
    take(analysis::analysisCommands());
#endif
#ifdef HAVE_MODELER_MESH
    mesh::registerMeshFeatures(r);
    take(mesh::meshCommands());
#endif
#ifdef HAVE_MODELER_GEN_FASTENERS
    generators::registerFastenerFeatures(r);
    take(generators::fastenerCommands());
#endif
#ifdef HAVE_MODELER_GEN_JOINTS
    generators::registerJointFeatures(r);
    take(generators::jointCommands());
#endif
#ifdef HAVE_MODELER_GEN_SHAPES
    generators::registerShapeFeatures(r);
    take(generators::shapeCommands());
#endif
#ifdef HAVE_MODELER_GEN_PARTS
    generators::parts::registerPartFeatures(r);
    take(generators::parts::partCommands());
#endif
    const auto missing = assist::undescribedTypes(r, extra);
    std::string list;
    for (const auto& t : missing) list += t + " ";
    INFO("not described: " << list);
    CHECK(missing.empty());

    // Built-in descriptors name only registered types, and the keys the features read.
    for (const auto& d : assist::builtinDescriptors()) CHECK(registry().find(d.featureType));
    const Json fillet = assist::catalog(registry(), {}, "fillet");
    std::set<std::string> keys;
    for (const auto& p : fillet["params"]) keys.insert(p["key"].get<std::string>());
    CHECK(keys == std::set<std::string>{"edges", "radius"});
    CHECK_THROWS(assist::catalog(registry(), {}, "no_such_type"));
    CHECK(assist::catalog(registry(), {}).size() == registry().types().size());
}

TEST_CASE("a batch builds the guide's plate in one call", "[assist]") {
    const auto res = apply(core::Document(), kPlate);
    INFO(res.error);
    REQUIRE(res.ok);
    core::Document doc = res.document;
    CHECK(res.report["added"]["plate"] == "f1");
    CHECK(doc.features().size() == 3);
    CHECK(doc.parameters().find("t"));
    // The fillet took the four vertical edges, not the seam of the hole.
    CHECK(doc.features()[2].params["edges"].size() == 4);
    const double v = volumeOf(doc, "f1");
    CHECK(v < 60 * 40 * 4 - 100);
    CHECK(v > 60 * 40 * 4 - 200);
    CHECK(res.label.find("Box1") != std::string::npos);
}

TEST_CASE("a failing batch changes nothing and says which op failed", "[assist]") {
    const auto ok = apply(core::Document(), kPlate);
    REQUIRE(ok.ok);
    // A bad op: nothing is kept.
    auto bad = apply(ok.document, R"({"ops": [{"op": "edit", "feature": "f3", "params": {"radius": "1 mm"}},
                                              {"op": "add", "type": "no_such"}]})");
    CHECK_FALSE(bad.ok);
    CHECK(bad.failedOp == 1);
    CHECK(bad.error.find("no_such") != std::string::npos);
    // Geometry that fails: reported and not kept, unless asked.
    const char* tooBig = R"({"ops": [{"op": "edit", "feature": "f3", "params": {"radius": "30 mm"}}]})";
    bad = apply(ok.document, tooBig);
    CHECK_FALSE(bad.ok);
    CHECK(bad.failedOp == 0);
    CHECK(bad.report.contains("failed"));
    assist::ApplyOptions keep;
    keep.keepErrors = true;
    CHECK(apply(ok.document, tooBig, keep).ok);
    // Unknown aliases and malformed selectors are errors, not silent strings.
    CHECK_FALSE(apply(ok.document, R"([{"op": "add", "type": "fillet", "params": {"edges": "${nope}|x", "radius": "1"}}])").ok);
    CHECK_FALSE(apply(ok.document, R"J([{"op": "add", "type": "fillet", "params": {"edges": "@edges(f1, sideways)", "radius": "1"}}])J").ok);
}

TEST_CASE("edits merge params and other ops change the timeline", "[assist]") {
    auto res = apply(core::Document(), kPlate);
    REQUIRE(res.ok);
    res = apply(res.document, R"({"ops": [
        {"op": "edit", "feature": "Fillet1", "params": {"radius": "5 mm"}},
        {"op": "parameter", "name": "t", "expression": "6 mm"},
        {"op": "suppress", "feature": "f2"},
        {"op": "rename", "feature": "f1", "name": "Base"}]})");
    INFO(res.error);
    REQUIRE(res.ok);
    const core::Document& d = res.document;
    CHECK(d.features()[2].params["radius"] == "5 mm");
    CHECK(d.features()[2].params["edges"].size() == 4);  // kept
    CHECK(d.features()[1].suppressed);
    CHECK(d.features()[0].name == "Base");
    core::Document copy = d;
    CHECK(volumeOf(copy, "f1") > 60 * 40 * 6 - 200);  // thicker, no hole
    // dryRun computes without changing
    assist::ApplyOptions dry;
    dry.dryRun = true;
    const auto preview = apply(d, R"([{"op": "remove", "feature": "f3"}])", dry);
    CHECK(preview.ok);
}

TEST_CASE("selectors find faces, edges and profiles", "[assist]") {
    auto res = apply(core::Document(), R"J({"ops": [
        {"op": "add", "type": "box", "params": {"width": "20", "depth": "10", "height": "5"}},
        {"op": "add", "type": "sketch", "as": "sk", "params": {"plane": "XY", "sketch": {
           "points": [{"id": "p1", "x": 0, "y": 0}, {"id": "p2", "x": 30, "y": 0}, {"id": "p3", "x": 30, "y": 20},
                      {"id": "p4", "x": 0, "y": 20}, {"id": "p5", "x": 15, "y": 10}],
           "curves": [{"id": "l1", "type": "line", "a": "p1", "b": "p2"}, {"id": "l2", "type": "line", "a": "p2", "b": "p3"},
                      {"id": "l3", "type": "line", "a": "p3", "b": "p4"}, {"id": "l4", "type": "line", "a": "p4", "b": "p1"},
                      {"id": "c1", "type": "circle", "c": "p5", "r": 4}]}}},
        {"op": "add", "type": "extrude", "as": "plate", "params": {"profiles": "@profiles(${sk}, largest)", "distance": "3 mm"}}]})J");
    INFO(res.error);
    REQUIRE(res.ok);
    core::Document doc = res.document;
    features::Model m(doc, registry());
    m.recompute();
    const auto& st = m.current();
    CHECK(assist::expandSelector("@face(f1, +z)", st) == std::vector<std::string>{"f1|f1:zmax"});
    CHECK(assist::expandSelector("@faces(f1, -y)", st) == std::vector<std::string>{"f1|f1:ymin"});
    CHECK(assist::expandSelector("@edges(f1, z)", st).size() == 4);
    CHECK(assist::expandSelector("@edges(f1, +z)", st).size() == 4);
    CHECK(assist::expandSelector("@faces(f1)", st).size() == 6);
    CHECK(assist::expandSelector("@profiles(f2)", st).size() == 2);
    CHECK(assist::expandSelector("@profiles(f2, c1)", st).size() == 2);  // the disc and the ring both touch c1
    CHECK(assist::expandSelector("@profiles(f2, l1)", st).size() == 1);
    // The extrusion of the ring has a hole: less than the full rectangle.
    const double v = kernel::massProperties(*m.body("f3")).volume;
    CHECK(v == Approx(30 * 20 * 3 - 3.14159265 * 16 * 3).epsilon(0.01));
    CHECK(res.report["sketches"][0]["profiles"].size() == 2);
    CHECK_THROWS(assist::expandSelector("@edges(f9, z)", st));
    CHECK_THROWS(assist::expandSelector("@selection", st));
    CHECK(assist::expandSelector("@selection(faces)", st, {"f1", "f1|f1:zmax", "f1|f1:xmin|f1:ymin"}) ==
          std::vector<std::string>{"f1|f1:zmax"});
    CHECK(assist::expandSelector("plain text", st) == std::vector<std::string>{"plain text"});
}

TEST_CASE("inspect lists bodies, profiles, faces and edges with references", "[assist]") {
    const auto res = apply(core::Document(), kPlate);
    REQUIRE(res.ok);
    core::Document doc = res.document;
    features::Model m(doc, registry());
    m.recompute();
    assist::InspectOptions o;
    o.body = "f1";
    const Json j = assist::inspect(m, o);
    CHECK(j["features"].size() == 3);
    CHECK(j["parameters"][0]["value"] == 4.0);
    CHECK(j["bodies"][0]["size"] == Json::array({60.0, 40.0, 4.0}));
    bool top = false;
    for (const auto& f : j["detail"]["faces"])
        if (f["ref"] == "f1|f1:zmax") top = f["normal"] == Json::array({0.0, 0.0, 1.0});
    CHECK(top);
    CHECK(j["detail"]["edges"].size() > 10);
    o.limit = 3;
    CHECK(assist::inspect(m, o)["detail"]["faces"].size() == 3);
}

TEST_CASE("pictures show the model", "[assist]") {
    const auto res = apply(core::Document(), kPlate);
    REQUIRE(res.ok);
    core::Document doc = res.document;
    features::Model m(doc, registry());
    m.recompute();
    assist::RenderOptions o;
    o.width = 300;
    o.height = 200;
    const assist::Image img = assist::render(m, o);
    REQUIRE(img.rgb.size() == 300u * 200 * 3);
    // The middle is the plate (shaded blue-grey), a corner is the light background.
    const auto at = [&](int x, int y) { return &img.rgb[(static_cast<std::size_t>(y) * 300 + x) * 3]; };
    CHECK(at(100, 100)[2] > at(100, 100)[0]);
    CHECK(at(2, 199)[0] > 200);
    const std::string png = assist::encodePng(img);
    CHECK(png.rfind("\x89PNG", 0) == 0);
    CHECK(assist::unbase64(assist::base64(png)) == png);
    o.view = "sheet";
    CHECK(assist::render(m, o).width == 300);
    o.view = "sideways";
    CHECK_THROWS(assist::render(m, o));
    o.view = "top";
    o.highlight = {"f1|f1:zmax"};
    const assist::Image hot = assist::render(m, o);
    const std::uint8_t* c = &hot.rgb[(static_cast<std::size_t>(100) * 300 + 120) * 3];
    CHECK(c[0] > c[2]);  // orange
}

TEST_CASE("tools run through one entry point", "[assist]") {
    MemoryWorkspace ws;
    auto r = assist::runTool("apply", Json::parse(std::string("{\"render\": \"iso\", \"ops\": ") + Json::parse(kPlate)["ops"].dump() + "}"), ws);
    INFO(r.error);
    REQUIRE(r.ok);
    CHECK(r.png.size() > 1000);
    CHECK(ws.lastLabel.rfind("AI: ", 0) == 0);
    r = assist::runTool("inspect", {{"body", "f1"}}, ws);
    CHECK(r.ok);
    CHECK(r.data["bodies"].size() == 1);
    CHECK(assist::runTool("types", {{"type", "extrude"}}, ws).data["types"]["type"] == "extrude");
    CHECK_FALSE(assist::runTool("screenshot", Json::object(), ws).ok);
    CHECK_FALSE(assist::runTool("nonsense", Json::object(), ws).ok);
    CHECK_FALSE(assist::runTool("apply", Json::object(), ws).ok);
    const auto bad = assist::runTool("apply", Json::parse(R"({"ops": [{"op": "edit", "feature": "f3", "params": {"radius": "50 mm"}}]})"), ws);
    CHECK_FALSE(bad.ok);
    CHECK(bad.data["failedOp"] == 0);
    // ToolResult survives the wire.
    const auto back = assist::ToolResult::fromJson(Json::parse(r.toJson().dump()));
    CHECK(back.ok == r.ok);
    CHECK(back.data == r.data);
}

TEST_CASE("the MCP server answers the protocol", "[assist]") {
    std::stringstream in, out;
    in << R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18"}})" << "\n"
       << R"({"jsonrpc":"2.0","method":"notifications/initialized"})" << "\n"
       << R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})" << "\n"
       << R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"guide","arguments":{}}})" << "\n"
       << R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"render","arguments":{}}})" << "\n"
       << R"({"jsonrpc":"2.0","id":5,"method":"nope"})" << "\n";
    MemoryWorkspace ws;
    assist::runMcpServer(in, out, [&](const std::string& t, const Json& a) { return assist::runTool(t, a, ws); }, "0.0.0");
    std::vector<Json> replies;
    for (std::string line; std::getline(out, line);) replies.push_back(Json::parse(line));
    REQUIRE(replies.size() == 5);  // the notification gets no answer
    CHECK(replies[0]["result"]["serverInfo"]["name"] == "niveleer");
    CHECK(replies[1]["result"]["tools"].size() >= 8);
    CHECK(replies[2]["result"]["content"][0]["text"].get<std::string>().rfind("# Building models", 0) == 0);
    CHECK(replies[3]["result"]["content"].back()["type"] == "image");
    CHECK(replies[4]["error"]["code"] == -32601);
}

TEST_CASE("the live link carries requests to the window and back", "[assist]") {
#if defined(_WIN32)
    const std::string endpoint = "\\\\.\\pipe\\niveleer-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    _putenv_s("NIVELEER_LIVE", endpoint.c_str());
#else
    const std::string endpoint = "/tmp/niveleer-test-" + std::to_string(::getpid()) + ".sock";
    ::setenv("NIVELEER_LIVE", endpoint.c_str(), 1);
#endif
    CHECK_FALSE(assist::liveAvailable());
    MemoryWorkspace ws;
    std::mutex m;  // the window runs one request at a time
    assist::LiveServer server([&](const std::string& line) {
        std::lock_guard lock(m);
        const Json j = Json::parse(line);
        return assist::runTool(j["tool"].get<std::string>(), j["args"], ws).toJson().dump();
    });
    std::string error;
    REQUIRE(server.start(error));
    // A second window cannot take the same link.
    assist::LiveServer second([](const std::string&) { return std::string("{}"); });
    std::string error2;
    CHECK_FALSE(second.start(error2));
    CHECK_FALSE(error2.empty());

    CHECK(assist::liveAvailable());
    auto r = assist::callLive("apply", Json::parse(kPlate));
    INFO(r.error);
    CHECK(r.ok);
    r = assist::callLive("render", {{"view", "top"}, {"width", 200}, {"height", 150}});
    CHECK(r.png.rfind("\x89PNG", 0) == 0);  // a picture crosses intact
    for (int i = 0; i < 3; ++i) CHECK(assist::callLive("inspect", Json::object()).data["bodies"].size() == 1);
    server.stop();
    CHECK_THROWS(assist::callLive("inspect", Json::object(), 2000));
}
