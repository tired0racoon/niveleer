// niveleer-cli: headless recompute, inspection and export.
//
//   niveleer-cli info    <document>
//   niveleer-cli export  <document> <output> [--format <id|ext>] [--options <json>]
//   niveleer-cli convert <document> <output.mdl|.json>
//   niveleer-cli plugins
//
// Global option: --plugins <dir>  (default: "plugins" next to the executable)
// Exit codes: 0 ok, 1 usage error, 2 document/feature errors, 3 export failure.
//
// SPDX-License-Identifier: MIT
#include "cli_command.h"
#include "modeler/features/model.h"
#include "modeler/io/mdl.h"
#include "modeler/pluginhost/plugin_manager.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#if defined(_WIN32)
#  include <windows.h>
#endif

namespace fs = std::filesystem;
using namespace modeler;

namespace {

fs::path executableDir(const char* argv0) {
#if defined(_WIN32)
    wchar_t buf[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) return fs::path(buf).parent_path();
#endif
    return fs::absolute(argv0).parent_path();
}

const char* healthName(features::FeatureHealth h) {
    switch (h) {
        case features::FeatureHealth::Ok: return "ok";
        case features::FeatureHealth::Warning: return "warning";
        case features::FeatureHealth::Error: return "ERROR";
        case features::FeatureHealth::Suppressed: return "suppressed";
        case features::FeatureHealth::RolledBack: return "rolled back";
    }
    return "?";
}

int usage() {
    std::cerr << "Usage:\n"
                 "  niveleer-cli info    <document>\n"
                 "  niveleer-cli export  <document> <output> [--format <id|ext>] [--options <json>]\n"
                 "  niveleer-cli convert <document> <output.mdl|.json>\n"
                 "  niveleer-cli plugins\n";
    for (const auto& c : cli::cliCommands())
        if (*c.usage) std::cerr << "  niveleer-cli " << c.usage << "\n";
    std::cerr << "Options: --plugins <dir>\n";
    return 1;
}

void printReport(const features::Model& model) {
    const auto& doc = model.document();
    std::printf("Timeline (%zu features, marker at %zu):\n", doc.features().size(), doc.marker());
    for (const auto& f : doc.features()) {
        auto st = model.status(f.id);
        std::printf("  %-6s %-12s %-14s %s%s%s\n", f.id.c_str(), f.type.c_str(), f.name.c_str(), healthName(st.health),
                    st.message.empty() ? "" : ": ", st.message.c_str());
    }
    std::printf("Bodies:\n");
    for (const auto& b : model.bodies()) {
        auto mp = kernel::massProperties(b);
        auto t = kernel::topology(b);
        std::printf("  %-8s %-8s volume %.4f mm3, area %.4f mm2, %d faces, %d edges%s\n", b.id.c_str(), b.name.c_str(),
                    mp.volume, mp.area, t.faces, t.edges, kernel::isValid(b) ? "" : "  [INVALID]");
    }
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args;
    fs::path pluginDir = executableDir(argv[0]) / "plugins";
    {
        fs::path self = executableDir(argv[0]) / fs::path(argv[0]).filename();
#if defined(_WIN32)
        if (self.extension().empty()) self += ".exe";
#endif
        cli::programPath() = self.generic_string();
    }
    std::string format, options = "{}";
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) throw std::runtime_error("Missing value for " + a);
            return argv[++i];
        };
        try {
            if (a == "--plugins") pluginDir = next();
            else if (a == "--format") format = next();
            else if (a == "--options") options = next();
            else args.push_back(a);
        } catch (const std::exception& e) {
            std::cerr << e.what() << "\n";
            return 1;
        }
    }
    if (args.empty()) return usage();
    const std::string cmd = args[0];

    pluginhost::PluginManager plugins([](sdk::LogLevel level, const std::string& msg) {
        if (level >= sdk::LogLevel::Warning) std::cerr << msg << "\n";
    });
    plugins.loadDirectory(pluginDir);

    if (cmd == "plugins") {
        for (const auto& p : plugins.plugins()) {
            std::printf("%s %s (%s) [%s]\n", p.id.c_str(), p.version.c_str(), p.name.c_str(), p.license.c_str());
            for (auto* e : p.exporters) std::printf("    exporter %s: %s (*.%s)\n", e->id(), e->displayName(), e->fileExtensions());
        }
        for (const auto& e : plugins.errors()) std::printf("FAILED %s: %s\n", e.path.string().c_str(), e.message.c_str());
        return 0;
    }

    for (const auto& c : cli::cliCommands())
        if (cmd == c.name && !c.needsDocument) {
            core::Document empty;
            const auto registry = features::FeatureRegistry::withBuiltins();
            features::Model model(empty, registry);
            cli::CliContext ctx{args, model, plugins, options, format};
            try {
                const int code = c.run(ctx);
                if (code == 1) std::cerr << "Usage: niveleer-cli " << c.usage << "\n";
                return code;
            } catch (const std::exception& e) {
                std::cerr << "Error: " << e.what() << "\n";
                return 2;
            }
        }
    if (args.size() < 2) return usage();
    try {
        core::Document doc = io::loadDocument(args[1]);
        auto registry = features::FeatureRegistry::withBuiltins();
        for (auto fn : cli::featureRegistrars()) fn(registry);
        features::Model model(doc, registry);
        model.recompute();

        if (cmd == "info") {
            printReport(model);
            return model.hasErrors() ? 2 : 0;
        }
        if (cmd == "convert") {
            if (args.size() < 3) return usage();
            fs::path out = args[2];
            if (out.extension() == ".json") {
                std::ofstream f(out, std::ios::binary | std::ios::trunc);
                f << doc.toJson().dump(2);
                if (!f) throw std::runtime_error("Cannot write " + out.string());
            } else {
                io::saveDocument(doc, out);
            }
            return 0;
        }
        if (cmd == "export") {
            if (args.size() < 3) return usage();
            fs::path out = args[2];
            std::string key = format.empty() ? out.extension().string() : format;
            sdk::IExporter* exporter = plugins.findExporter(key);
            if (!exporter) {
                std::cerr << "No exporter for '" << key << "'. Run 'niveleer-cli plugins' to list them.\n";
                return 3;
            }
            if (model.hasErrors()) {
                printReport(model);
                std::cerr << "Document has errors; exporting the current state anyway.\n";
            }
            std::vector<pluginhost::ExportMessage> messages;
            bool ok = pluginhost::exportBodies(*exporter, model.bodies(), fs::path(args[1]).stem().string(), out,
                                               options, messages);
            for (const auto& m : messages) std::cerr << m.text << "\n";
            if (!ok) return 3;
            std::printf("Exported %zu bodies to %s\n", model.bodies().size(), out.string().c_str());
            return 0;
        }
        for (const auto& c : cli::cliCommands())
            if (cmd == c.name) {
                cli::CliContext ctx{args, model, plugins, options, format};
                return c.run(ctx);
            }
        return usage();
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 2;
    }
}
