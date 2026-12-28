// The tools an assistant calls, the same for niveleer-cli, MCP and the live link.
// SPDX-License-Identifier: MIT
#include "modeler/assist/assist.h"

#include <Standard_Failure.hxx>

#include <istream>
#include <ostream>
#include <stdexcept>

namespace modeler::assist {

Json ToolResult::toJson() const {
    Json j = {{"ok", ok}, {"data", data}};
    if (!error.empty()) j["error"] = error;
    if (!png.empty()) j["png"] = base64(png);
    return j;
}

ToolResult ToolResult::fromJson(const Json& j) {
    ToolResult r;
    r.ok = j.value("ok", false);
    r.data = j.value("data", Json::object());
    r.error = j.value("error", "");
    if (j.contains("png") && j["png"].is_string()) r.png = unbase64(j["png"].get<std::string>());
    return r;
}

namespace {

std::vector<std::string> stringList(const Json& args, const char* key) {
    std::vector<std::string> out;
    if (!args.contains(key)) return out;
    const Json& v = args[key];
    if (v.is_string()) out.push_back(v.get<std::string>());
    else if (v.is_array())
        for (const auto& x : v)
            if (x.is_string()) out.push_back(x.get<std::string>());
    return out;
}

RenderOptions renderOptions(const Json& args, const char* viewKey = "view") {
    RenderOptions o;
    o.view = args.value(viewKey, o.view);
    if (o.view == "sheet") o.width = 1000, o.height = 800;
    o.width = args.value("width", o.width);
    o.height = args.value("height", o.height);
    o.highlight = stringList(args, "highlight");
    o.labels = args.value("labels", true);
    o.sketches = args.value("sketches", true);
    return o;
}

ToolResult run(const std::string& tool, const Json& args, Workspace& ws) {
    ToolResult r;
    if (tool == "guide") {
        r.data = {{"text", guide()}};
    } else if (tool == "types") {
        r.data = {{"types", catalog(ws.registry(), ws.commands(), args.value("type", ""))}};
    } else if (tool == "status") {
        const auto& m = ws.model();
        r.data = {{"workspace", ws.label()}, {"features", m.document().features().size()}, {"bodies", m.bodies().size()},
                  {"errors", m.hasErrors()}};
        if (const auto sel = ws.selection(); !sel.empty()) r.data["selection"] = sel;
    } else if (tool == "inspect") {
        InspectOptions o;
        o.body = args.value("body", "");
        o.faces = args.value("faces", true);
        o.edges = args.value("edges", true);
        o.limit = args.value("limit", 150);
        o.selection = ws.selection();
        r.data = inspect(ws.model(), o);
        r.data["workspace"] = ws.label();
    } else if (tool == "apply") {
        if (!args.contains("ops")) return ToolResult::failure("apply needs \"ops\": a list of edits (see the guide)");
        ApplyOptions o;
        o.dryRun = args.value("dryRun", false);
        o.keepErrors = args.value("keepErrors", false);
        o.selection = ws.selection();
        o.commands = &ws.commands();
        ApplyResult res = applyOps(ws.model().document(), ws.registry(), args["ops"], o);
        r.data = res.report;
        if (!res.ok) {
            r.ok = false;
            r.error = res.error + " - nothing was changed";
            if (res.failedOp >= 0) r.data["failedOp"] = res.failedOp;
            return r;
        }
        if (!o.dryRun) ws.commit(res.document, res.label);
        r.data["saved"] = !o.dryRun;
        if (args.contains("render") && args["render"].is_string())
            r.png = encodePng(render(ws.model(), renderOptions(args, "render")));
    } else if (tool == "render") {
        r.png = encodePng(render(ws.model(), renderOptions(args)));
        r.data = {{"view", args.value("view", "iso")}};
    } else if (tool == "select") {
        if (!ws.select(stringList(args, "refs"))) return ToolResult::failure("Selecting works only in the open window");
        r.data = {{"selection", ws.selection()}};
    } else if (tool == "screenshot") {
        r.png = ws.screenshot();
        if (r.png.empty()) return ToolResult::failure("Screenshots work only in the open window; use render");
    } else if (tool == "export") {
        const std::string path = args.value("path", "");
        if (path.empty()) return ToolResult::failure("export needs \"path\" (the file to write, e.g. part.stl)");
        const std::string err = ws.exportTo(path, args.value("format", ""));
        if (!err.empty()) return ToolResult::failure(err);
        r.data = {{"written", path}};
    } else {
        return ToolResult::failure("Unknown tool '" + tool + "' (guide, types, status, inspect, apply, render, select, screenshot, export)");
    }
    return r;
}

}  // namespace

ToolResult runTool(const std::string& tool, const Json& args, Workspace& ws) {
    try {
        return run(tool, args.is_object() ? args : Json::object(), ws);
    } catch (const Standard_Failure& e) {
        return ToolResult::failure(std::string("Geometry error: ") + e.what());
    } catch (const std::exception& e) {
        return ToolResult::failure(e.what());
    }
}

Json toolSchemas() {
    const Json doc = {{"type", "string"}, {"description", "Document file (.mdl or .json); omit for the default (the open window when it runs)"}};
    auto tool = [&](const char* name, const char* description, Json props, Json required = Json::array()) {
        props["document"] = doc;
        return Json{{"name", name},
                    {"description", description},
                    {"inputSchema", {{"type", "object"}, {"properties", props}, {"required", required}}}};
    };
    const Json strings = {{"type", "array"}, {"items", {{"type", "string"}}}};
    return Json::array({
        tool("guide", "How models are built here: references, sketches, selectors, the apply format. Read once.", Json::object()),
        tool("types", "Feature types (no type) or the params of one type.", {{"type", {{"type", "string"}}}}),
        tool("status", "What is open, the selection, whether anything fails.", Json::object()),
        tool("inspect", "Timeline health, parameters, bodies, sketch profiles; with body: its faces and edges with references.",
             {{"body", {{"type", "string"}}}, {"faces", {{"type", "boolean"}}}, {"edges", {{"type", "boolean"}}},
              {"limit", {{"type", "integer"}}}}),
        tool("apply", "Edits in one all-or-nothing batch: {\"ops\": [...]} (see guide). Reports health and bodies; render: a view to look at.",
             {{"ops", {{"type", "array"}, {"items", {{"type", "object"}}}}}, {"dryRun", {{"type", "boolean"}}},
              {"keepErrors", {{"type", "boolean"}}}, {"render", {{"type", "string"}}}},
             Json::array({"ops"})),
        tool("render", "Picture of the model: view iso, front, back, left, right, top, bottom or sheet (four views).",
             {{"view", {{"type", "string"}}}, {"width", {{"type", "integer"}}}, {"height", {{"type", "integer"}}},
              {"highlight", strings}}),
        tool("select", "Open window only: pick references to show the user.", {{"refs", strings}}, Json::array({"refs"})),
        tool("screenshot", "Open window only: the 3D view as the user sees it.", Json::object()),
        tool("export", "Writes the bodies to a file (stl, 3mf, step, ...).",
             {{"path", {{"type", "string"}}}, {"format", {{"type", "string"}}}}, Json::array({"path"})),
    });
}

void runMcpServer(std::istream& in, std::ostream& out, const ToolCall& call, const std::string& version) {
    auto send = [&](const Json& msg) {
        out << msg.dump() << "\n";
        out.flush();
    };
    for (std::string line; std::getline(in, line);) {
        if (line.empty() || line == "\r") continue;
        Json msg;
        try {
            msg = Json::parse(line);
        } catch (const std::exception&) {
            send({{"jsonrpc", "2.0"}, {"id", nullptr}, {"error", {{"code", -32700}, {"message", "Parse error"}}}});
            continue;
        }
        if (!msg.contains("id")) continue;  // a notification
        const Json id = msg["id"];
        const std::string method = msg.value("method", "");
        const Json params = msg.value("params", Json::object());
        auto reply = [&](const Json& result) { send({{"jsonrpc", "2.0"}, {"id", id}, {"result", result}}); };
        if (method == "initialize") {
            reply({{"protocolVersion", params.value("protocolVersion", "2025-06-18")},
                   {"capabilities", {{"tools", Json::object()}}},
                   {"serverInfo", {{"name", "niveleer"}, {"version", version}}},
                   {"instructions",
                    "Niveleer builds parametric CAD models from a timeline of features. Call guide once, then inspect, "
                    "apply edits in batches and render to check. Without a document argument the tools work on the "
                    "design open in the Niveleer window."}});
        } else if (method == "ping") {
            reply(Json::object());
        } else if (method == "tools/list") {
            reply({{"tools", toolSchemas()}});
        } else if (method == "tools/call") {
            const ToolResult r = call(params.value("name", ""), params.value("arguments", Json::object()));
            Json content = Json::array();
            if (!r.ok) content.push_back({{"type", "text"}, {"text", "Error: " + r.error}});
            if (r.data.is_object() && r.data.size() == 1 && r.data.contains("text") && r.data["text"].is_string())
                content.push_back({{"type", "text"}, {"text", r.data["text"]}});
            else if (!r.data.empty())
                content.push_back({{"type", "text"}, {"text", r.data.dump()}});
            if (!r.png.empty()) content.push_back({{"type", "image"}, {"data", base64(r.png)}, {"mimeType", "image/png"}});
            if (content.empty()) content.push_back({{"type", "text"}, {"text", "ok"}});
            reply({{"content", content}, {"isError", !r.ok}});
        } else {
            send({{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", -32601}, {"message", "Method not found: " + method}}}});
        }
    }
}

}  // namespace modeler::assist
