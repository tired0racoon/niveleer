// AI assistance in niveleer-cli: the tools of libs/assist on a document file
// or, with "live" in place of the file, on the design open in the window.
//
//   niveleer-cli guide                         how models are built (read once)
//   niveleer-cli types [type]                  feature types / params of one type
//   niveleer-cli new <doc>                     an empty design (.mdl or .json)
//   niveleer-cli inspect <doc|live> [--options '{"body":"f1"}']
//   niveleer-cli apply <doc|live> <ops.json|-|'{"ops":[...]}'> [--options '{"dryRun":true,"render":"iso","png":"out.png"}']
//   niveleer-cli report <doc|live> <print|check|render|publish> [--options '{"choices":true}']
//   niveleer-cli render <doc|live> <out.png> [--options '{"view":"sheet"}']
//   niveleer-cli live <tool> [out.png] [--options <json args>]   any tool on the open window
//   niveleer-cli mcp [doc]                     MCP server on stdin/stdout
//   niveleer-cli skill [folder]                writes niveleer-modeling/SKILL.md for coding assistants
//
// Output is JSON on stdout (--format pretty indents it). Exit 0 ok, 1 usage, 2 the tool failed.
// SPDX-License-Identifier: MIT
#include "cli_command.h"

#include "modeler/assist/assist.h"
#include "modeler/assist/design_settings.h"
#include "modeler/assist/live.h"
#include "modeler/io/mdl.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <sstream>

namespace fs = std::filesystem;
using namespace modeler;
using assist::Json;

namespace {

std::vector<features::CommandDescriptor> collectCommands(const pluginhost::PluginManager& plugins) {
    std::vector<features::CommandDescriptor> out;
    auto add = [&](const features::CommandDescriptor& d) {
        if (d.featureType.empty()) return;
        for (const auto& e : out)
            if (e.featureType == d.featureType) return;
        out.push_back(d);
    };
    for (auto fn : cli::descriptorSources())
        for (const auto& d : fn()) add(d);
    for (const auto& d : plugins.commands()) add(d);
    return out;
}

void saveAny(const core::Document& doc, const fs::path& path) {
    if (path.extension() == ".json") {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f << doc.toJson().dump(2) << "\n";
        if (!f) throw std::runtime_error("Cannot write " + path.string());
    } else {
        io::saveDocument(doc, path);
    }
}

// The print profiles the user made in the program (where the window keeps them).
fs::path userProfileDir() {
#if defined(_WIN32)
    const char* base = std::getenv("APPDATA");
    return base && *base ? fs::path(base) / "Niveleer" / "Niveleer" / "profiles" : fs::path();
#else
    const char* home = std::getenv("HOME");
    if (!home || !*home) return {};
#  if defined(__APPLE__)
    return fs::path(home) / "Library" / "Application Support" / "Niveleer" / "Niveleer" / "profiles";
#  else
    const char* data = std::getenv("XDG_DATA_HOME");
    return (data && *data ? fs::path(data) : fs::path(home) / ".local" / "share") / "Niveleer" / "Niveleer" / "profiles";
#  endif
#endif
}

class FileWorkspace final : public assist::Workspace {
public:
    // An empty path: a scratch design that is never saved (types without a document).
    FileWorkspace(fs::path path, pluginhost::PluginManager& plugins, bool mayCreate)
        : path_(std::move(path)), plugins_(plugins), registry_(features::FeatureRegistry::withBuiltins()) {
        for (auto fn : cli::featureRegistrars()) fn(registry_);
        commands_ = collectCommands(plugins);
        if (!path_.empty()) {
            if (fs::exists(path_)) doc_ = io::loadDocument(path_);
            else if (!mayCreate) throw std::runtime_error("There is no file " + path_.string() + " (create it with: niveleer-cli new)");
            stamp();
        }
        model_ = std::make_unique<features::Model>(doc_, registry_);
        assist::DesignSettingsHost host;
        host.profiles = [] { return print::ProfileLibrary::load({}, userProfileDir()); };
        host.documentPath = [this] { return path_; };
        settings_ = assist::makeDesignSettings(std::move(host));
    }

    std::string label() const override { return path_.empty() ? "(no document)" : path_.string(); }
    features::Model& model() override {
        model_->recompute();
        return *model_;
    }
    const features::FeatureRegistry& registry() const override { return registry_; }
    const std::vector<features::CommandDescriptor>& commands() const override { return commands_; }
    void commit(const core::Document& next, const std::string&) override {
        if (path_.empty()) throw std::runtime_error("Give a document file to keep the edits");
        doc_.restore(next);
        model_->recompute();
        saveAny(doc_, path_);
        stamp();
    }
    std::vector<const assist::Extension*> extensions() const override { return {settings_.get()}; }
    std::string exportTo(const std::string& path, const std::string& format) override {
        const fs::path out = path;
        const std::string key = format.empty() ? out.extension().string() : format;
        sdk::IExporter* exporter = plugins_.findExporter(key);
        if (!exporter) return "No exporter for '" + key + "'";
        std::vector<pluginhost::ExportMessage> messages;
        std::vector<kernel::Body> bodies = model().bodies();
        for (auto& b : bodies) b.visible = !hidden().count(b.id);  // as in the window
        const bool ok = pluginhost::exportBodies(*exporter, bodies, path_.stem().string(), out, "{}", messages);
        std::string text;
        for (const auto& m : messages) text += (text.empty() ? "" : "; ") + m.text;
        return ok ? std::string() : (text.empty() ? "Export failed" : text);
    }
    // True when the file changed since it was read or written here.
    bool stale() const {
        std::error_code ec;
        return !path_.empty() && fs::exists(path_, ec) && fs::last_write_time(path_, ec) != stamp_;
    }

private:
    void stamp() {
        std::error_code ec;
        if (fs::exists(path_, ec)) stamp_ = fs::last_write_time(path_, ec);
    }
    fs::path path_;
    pluginhost::PluginManager& plugins_;
    features::FeatureRegistry registry_;
    std::vector<features::CommandDescriptor> commands_;
    core::Document doc_;
    std::unique_ptr<features::Model> model_;
    std::unique_ptr<assist::Extension> settings_;
    fs::file_time_type stamp_{};
};

bool isLive(const std::string& doc) { return doc == "live" || doc == "@live"; }

Json parseJson(const std::string& text, const char* what) {
    try {
        return Json::parse(text);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("Bad JSON in ") + what + ": " + e.what());
    }
}

// Ops from a file, from stdin ("-") or written inline.
Json readOps(const std::string& source) {
    if (source == "-") {
        std::string text((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());
        return parseJson(text, "stdin");
    }
    if (!source.empty() && (source[0] == '{' || source[0] == '[')) return parseJson(source, "the ops");
    std::ifstream f(fs::path(source), std::ios::binary);
    if (!f) throw std::runtime_error("Cannot read " + source);
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return parseJson(text, source.c_str());
}

int emit(const assist::ToolResult& r, const cli::CliContext& ctx, const std::string& pngPath) {
    if (!r.png.empty()) {
        if (pngPath.empty()) {
            std::cerr << "The tool made a picture; give a file for it (e.g. out.png)\n";
        } else {
            std::ofstream f(fs::path(pngPath), std::ios::binary | std::ios::trunc);
            f.write(r.png.data(), static_cast<std::streamsize>(r.png.size()));
            if (!f) {
                std::cerr << "Cannot write " << pngPath << "\n";
                return 3;
            }
        }
    }
    Json out = r.data;
    if (!out.is_object()) out = Json{{"data", out}};
    if (!r.ok) out["error"] = r.error;
    if (!r.png.empty() && !pngPath.empty()) out["png"] = pngPath;
    if (out.size() == 1 && out.contains("text") && out["text"].is_string()) std::cout << out["text"].get<std::string>();
    else std::cout << (ctx.format == "pretty" ? out.dump(2) : out.dump()) << "\n";
    return r.ok ? 0 : 2;
}

assist::ToolResult runOn(const std::string& doc, const std::string& tool, Json args, cli::CliContext& ctx, bool mayCreate) {
    try {
        if (isLive(doc)) return assist::callLive(tool, args);
        FileWorkspace ws(doc, ctx.plugins, mayCreate);
        return assist::runTool(tool, args, ws);
    } catch (const std::exception& e) {
        return assist::ToolResult::failure(e.what());
    }
}

Json options(const cli::CliContext& ctx) {
    Json o = parseJson(ctx.options.empty() ? "{}" : ctx.options, "--options");
    if (!o.is_object()) throw std::runtime_error("--options must be a JSON object");
    return o;
}

int runGuide(cli::CliContext& ctx) {
    std::cout << assist::guide();
    (void)ctx;
    return 0;
}

int runTypes(cli::CliContext& ctx) {
    Json args = Json::object();
    if (ctx.args.size() > 1) args["type"] = ctx.args[1];
    FileWorkspace ws({}, ctx.plugins, false);
    return emit(assist::runTool("types", args, ws), ctx, {});
}

int runNew(cli::CliContext& ctx) {
    if (ctx.args.size() < 2) return 1;
    const fs::path path = fs::path(ctx.args[1]);
    if (fs::exists(path)) {
        std::cerr << path.string() << " already exists\n";
        return 2;
    }
    saveAny(core::Document(), path);
    std::cout << Json{{"created", path.string()}}.dump() << "\n";
    return 0;
}

int runInspect(cli::CliContext& ctx) {
    if (ctx.args.size() < 2) return 1;
    return emit(runOn(ctx.args[1], "inspect", options(ctx), ctx, false), ctx, {});
}

int runApply(cli::CliContext& ctx) {
    if (ctx.args.size() < 3) return 1;
    Json args = options(ctx);
    const std::string png = args.value("png", "");
    args.erase("png");
    try {
        args["ops"] = readOps(ctx.args[2]);
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
    if (!png.empty() && !args.contains("render")) args["render"] = "iso";
    return emit(runOn(ctx.args[1], "apply", args, ctx, true), ctx, png);
}

int runRender(cli::CliContext& ctx) {
    if (ctx.args.size() < 3) return 1;
    return emit(runOn(ctx.args[1], "render", options(ctx), ctx, false), ctx, ctx.args[2]);
}

int runReport(cli::CliContext& ctx) {
    if (ctx.args.size() < 3) return 1;
    Json args = options(ctx);
    args["about"] = ctx.args[2];
    return emit(runOn(ctx.args[1], "report", args, ctx, false), ctx, {});
}

int runLive(cli::CliContext& ctx) {
    if (ctx.args.size() < 2) return 1;
    const std::string png = ctx.args.size() > 2 ? ctx.args[2] : std::string();
    return emit(runOn("live", ctx.args[1], options(ctx), ctx, false), ctx, png);
}

int runMcp(cli::CliContext& ctx) {
    const std::string fallback = ctx.args.size() > 1 ? ctx.args[1] : std::string();
    std::map<std::string, std::unique_ptr<FileWorkspace>> open;
    auto call = [&](const std::string& tool, const Json& in) -> assist::ToolResult {
        Json args = in;
        std::string doc = args.value("document", fallback);
        args.erase("document");
        if (tool == "guide") return assist::ToolResult{true, {{"text", assist::guide()}}, {}, {}};
        try {
            if (doc.empty() || isLive(doc)) {
                if (assist::liveAvailable()) return assist::callLive(tool, args);
                if (tool != "types")
                    return assist::ToolResult::failure(
                        "Niveleer is not open, so give \"document\": a .mdl or .json file (it is created on the first apply)");
                FileWorkspace scratch({}, ctx.plugins, false);
                return assist::runTool(tool, args, scratch);
            }
            auto& ws = open[doc];
            if (!ws || ws->stale()) ws = std::make_unique<FileWorkspace>(fs::path(doc), ctx.plugins, tool == "apply");
            return assist::runTool(tool, args, *ws);
        } catch (const std::exception& e) {
            open.erase(doc);
            return assist::ToolResult::failure(e.what());
        }
    };
    std::ios::sync_with_stdio(false);
    assist::runMcpServer(std::cin, std::cout, call, NIVELEER_VERSION_STRING);
    return 0;
}

int runSkill(cli::CliContext& ctx) {
    fs::path dir;
    if (ctx.args.size() > 1) {
        dir = fs::path(ctx.args[1]);
    } else {
        const char* home = std::getenv("HOME");
#if defined(_WIN32)
        if (!home || !*home) home = std::getenv("USERPROFILE");
#endif
        if (!home || !*home) throw std::runtime_error("Give the folder for the skill");
        dir = fs::path(home) / ".claude" / "skills";
    }
    const fs::path file = dir / "niveleer-modeling" / "SKILL.md";
    fs::create_directories(file.parent_path());
    std::ofstream f(file, std::ios::binary | std::ios::trunc);
    f << assist::skillMarkdown(cli::programPath());
    if (!f) throw std::runtime_error("Cannot write " + file.string());
    std::cout << Json{{"written", file.generic_string()}}.dump() << "\n";
    return 0;
}

const cli::CliRegistrar regGuide{{"guide", "guide", &runGuide, false}};
const cli::CliRegistrar regTypes{{"types", "types [type]", &runTypes, false}};
const cli::CliRegistrar regNew{{"new", "new <document>", &runNew, false}};
const cli::CliRegistrar regInspect{{"inspect", "inspect <document|live> [--options <json>]", &runInspect, false}};
const cli::CliRegistrar regApply{{"apply", "apply <document|live> <ops.json|-|json> [--options <json>]", &runApply, false}};
const cli::CliRegistrar regRender{{"render", "render <document|live> <out.png> [--options <json>]", &runRender, false}};
const cli::CliRegistrar regReport{{"report", "report <document|live> <print|check|render|publish> [--options <json>]", &runReport, false}};
const cli::CliRegistrar regLive{{"live", "live <tool> [out.png] [--options <json>]", &runLive, false}};
const cli::CliRegistrar regMcp{{"mcp", "mcp [document]", &runMcp, false}};
const cli::CliRegistrar regSkill{{"skill", "skill [folder]   (default: ~/.claude/skills)", &runSkill, false}};

}  // namespace
