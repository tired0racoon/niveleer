// AI assistance: what an assistant (a language model driving niveleer-cli, an
// MCP client, or the open window through the live link) needs to build and
// change models in few, cheap calls.
//
//   catalog   every feature type with its parameters, as JSON (from command
//             descriptors; built-in features have descriptors here too)
//   guide     a short text on references, sketches, selectors and the workflow
//   apply     a batch of edits in one call, all or nothing, with aliases
//             ("${plate}") and selectors ("@edges(f1, z)") resolved on the
//             geometry as it is at that point of the batch
//   inspect   a compact report: timeline health, bodies, sketch profiles, and
//             on request the faces and edges of one body with their references
//   report    print plan, print check, render and listing settings (extension.h)
//   render    a picture of the model drawn in software (no GPU needed), PNG
//
// The same tools run on a document file and on the design open in the window
// (see live.h); Workspace hides which one it is.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/document.h"
#include "modeler/features/command_descriptor.h"
#include "modeler/features/model.h"

#include <cstdint>
#include <functional>
#include <iosfwd>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace modeler::assist {

using core::Json;
class Extension;  // extension.h: ops and reports of other libraries

// ----- Catalogue -----

// Descriptors of the built-in feature types (box, extrude, fillet, ...), in the
// same form generators and plugins use for their commands.
const std::vector<features::CommandDescriptor>& builtinDescriptors();

// Every type of `registry` that has a descriptor among builtinDescriptors() and
// `extra` (generators, plugins). With `type` empty: a compact list
// [{type, name, group, summary}]; otherwise the full description of that type
// (inputs with kinds, defaults, ranges, choices). Throws std::runtime_error for
// an unknown type.
Json catalog(const features::FeatureRegistry& registry, const std::vector<features::CommandDescriptor>& extra,
             const std::string& type = {});
// Registered types that have no descriptor anywhere (should stay empty).
std::vector<std::string> undescribedTypes(const features::FeatureRegistry& registry,
                                          const std::vector<features::CommandDescriptor>& extra);

// Markdown: references, sketch format, selectors, the edit format and a worked
// example. Short enough to read once per session.
const std::string& guide();
// SKILL.md for coding assistants that read skills (Claude Code and others):
// how to drive niveleer-cli at `cliPath`, followed by the guide.
std::string skillMarkdown(const std::string& cliPath);

// ----- Selection references -----

// Expands one selector string against a model state; throws std::runtime_error
// on a malformed selector or an unknown body. Not a selector: returns {s}.
//   @profiles(<sketch>[, largest|smallest])   profile references of a sketch
//   @faces(<body>[, all|+x|-x|+y|-y|+z|-z|plane|cylinder|round])
//   @face(<body>, +x|...|-z)                  the outermost flat face that way
//   @edges(<body>[, all|x|y|z|line|circle|+x|...|-z])  (+z: edges of @face(+z))
//   @selection[(bodies|faces|edges|profiles)]  what the user picked (live only)
// <body> is an id, the name of a body, or a feature standing for all its
// bodies ("f5" for "f5.b1", "f5.b2", ...).
std::vector<std::string> expandSelector(const std::string& s, const features::ModelState& state,
                                        const std::vector<std::string>& selection = {});
bool isSelector(const std::string& s);

// ----- Edits -----

struct ApplyOptions {
    bool dryRun = false;      // compute and report, change nothing
    bool keepErrors = false;  // keep the edits even when a feature they touch fails
    std::vector<std::string> selection;  // for @selection
    // Descriptors of generator and plugin types: their defaults and fixed params
    // fill what an "add" leaves out (built-in types always have theirs).
    const std::vector<features::CommandDescriptor>* commands = nullptr;
    std::vector<const Extension*> extensions;    // looks, print, render, publishing
    // What is hidden now; empty optional: as stored with the design.
    std::optional<std::set<std::string>> hidden;
};

struct ApplyResult {
    bool ok = false;           // false: nothing changed (see error / report)
    std::string error;         // the first problem, in plain words
    int failedOp = -1;         // index of the op that failed, -1 for none
    core::Document document;   // the edited document (valid when ok)
    Json report;               // {added: {alias|index: id}, features: [...], bodies: [...], ...}
    std::string label;         // one line for an undo entry, e.g. "Add Box1, Fillet1"
};

// Applies `ops` ({"ops": [...]} or a bare array) to a copy of `doc`.
ApplyResult applyOps(const core::Document& doc, const features::FeatureRegistry& registry, const Json& ops,
                     const ApplyOptions& options = {});

// ----- Inspection -----

struct InspectOptions {
    std::string body;          // list this body's faces and edges ("" = none)
    bool faces = true, edges = true;
    std::size_t limit = 150;   // most faces / edges listed
    std::string feature;       // give this feature's params ("all": every feature's)
    std::vector<const Extension*> extensions;
    std::set<std::string> hidden;
    std::vector<std::string> selection;  // reported as "selection" when not empty
};

Json inspect(const features::Model& model, const InspectOptions& options = {});
// Health of every feature and the bodies: the short form used in apply reports.
Json summary(const features::Model& model, const std::vector<const Extension*>& extensions = {},
             const std::set<std::string>& hidden = {});

// ----- Pictures -----

struct Image {
    int width = 0, height = 0;
    std::vector<std::uint8_t> rgb;  // width * height * 3
};

struct RenderOptions {
    // iso, front, back, left, right, top, bottom, or "sheet" (iso, front,
    // right and top in a 2x2 grid).
    std::string view = "iso";
    int width = 900, height = 700;
    std::vector<std::string> highlight;  // body ids and "<body>|<face or edge>" refs, drawn orange
    bool labels = true;                  // body ids and axis letters
    bool sketches = true;                // curves of sketches no feature uses yet
    std::set<std::string> hidden;        // ids left out
};

// Draws the visible bodies of the model. Throws std::runtime_error on bad options.
Image render(const features::Model& model, const RenderOptions& options = {});
std::string encodePng(const Image& image);  // PNG file bytes
std::string base64(const std::string& bytes);
std::string unbase64(const std::string& text);

// ----- Tools: one entry point for the CLI, MCP and the live link -----

struct ToolResult {
    bool ok = true;
    Json data = Json::object();
    std::string error;
    std::string png;  // image bytes, when the tool made a picture

    Json toJson() const;  // png as base64
    static ToolResult fromJson(const Json& j);
    static ToolResult failure(std::string message) {
        ToolResult r;
        r.ok = false;
        r.error = std::move(message);
        return r;
    }
};

// What the tools work on: a document file, or the design open in the window.
class Workspace {
public:
    virtual ~Workspace() = default;
    virtual std::string label() const = 0;  // file path, or "open window: <title>"
    virtual features::Model& model() = 0;   // recomputed
    virtual const features::FeatureRegistry& registry() const = 0;
    virtual const std::vector<features::CommandDescriptor>& commands() const = 0;  // generators, plugins
    // Takes the edited document: a file saves it, the window records an undo step.
    virtual void commit(const core::Document& next, const std::string& label) = 0;
    virtual std::vector<const Extension*> extensions() const { return {}; }
    // Ids of hidden bodies, sketches and construction; a file keeps them in the design.
    virtual std::set<std::string> hidden();
    virtual std::vector<std::string> selection() const { return {}; }
    // Live only: picks references in the window (empty clears). False: not supported.
    virtual bool select(const std::vector<std::string>&) { return false; }
    // Live only: turns the camera (iso, front, ..., fit) and switches between
    // the model, print and render views; empty strings leave them. Error text, empty on success.
    virtual std::string setView(const std::string& view, const std::string& mode) {
        (void)view, (void)mode;
        return "The view can be changed only in the open window; for a file, use render";
    }
    // Live only: the 3D view as the user sees it, PNG. Empty: not supported.
    virtual std::string screenshot() { return {}; }
    // Writes the bodies to a file through an exporter plugin; empty on success.
    virtual std::string exportTo(const std::string& path, const std::string& format) {
        (void)path, (void)format;
        return "Export is not available here";
    }
};

// Runs a tool: guide, types, status, inspect, report, apply, render, select, view, screenshot, export.
// Never throws; problems come back as ToolResult::failure.
ToolResult runTool(const std::string& tool, const Json& args, Workspace& ws);

// The tools for MCP tools/list: name, description and JSON schema of the
// arguments. Every tool takes an optional "document" (a file path); without
// it the tool works on the default document of the server.
Json toolSchemas();

// A Model Context Protocol server over stdio (JSON-RPC 2.0, one message per
// line) for clients that speak only MCP. `call` runs a tool; the server adds
// nothing of its own besides the protocol. Returns when the input ends.
using ToolCall = std::function<ToolResult(const std::string& tool, const Json& args)>;
void runMcpServer(std::istream& in, std::ostream& out, const ToolCall& call, const std::string& version);

}  // namespace modeler::assist
