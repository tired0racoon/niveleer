// niveleer-cli: the print analyzer.
//
//   niveleer-cli analyze <document> [--options <json>] [--format json|text]
//
// --options takes a JSON object or a path to a JSON file:
//   {"settings": {"nozzle": 0.4, "bedX": 220, ...},
//    "checks": {"thin_walls": {"minWall": 1.0}, "clearance": {"enabled": false}},
//    "bodies": {"<bodyId>": {"placement": [16 numbers], "load": [0, 0, 1]}},
//    "meshes": false}
// Prints one line per issue, or the JSON report with --format json (meshes
// and heat maps only with "meshes": true). Exit code 0 when the analysis ran,
// even if it found problems; 1 for bad options, 2 for document errors.
// SPDX-License-Identifier: MIT
#include "cli_command.h"
#include "modeler/analysis/analysis.h"
#include "modeler/analysis/repair.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace {

using namespace modeler;

nlohmann::json readOptions(const std::string& text) {
    std::string t = text;
    const auto first = t.find_first_not_of(" \t\r\n");
    if (first != std::string::npos && t[first] != '{' && std::filesystem::exists(t)) {
        std::ifstream f(t, std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        t = ss.str();
    }
    return nlohmann::json::parse(t.empty() ? "{}" : t);
}

std::string issueLine(const analysis::Issue& i) {
    std::string s = std::string("[") + analysis::toString(i.severity) + "] " + i.checkId + " " + i.bodyId + ": " + i.message;
    if (!i.faceNames.empty()) {
        s += " (faces:";
        for (std::size_t k = 0; k < i.faceNames.size() && k < 6; ++k) s += " " + i.faceNames[k];
        if (i.faceNames.size() > 6) s += " ...";
        s += ")";
    }
    if (i.fix) s += "\n    fix: " + i.fix->description + (i.fix->featureType.empty() ? "" : " [" + i.fix->featureType + "]");
    return s;
}

int runAnalyze(cli::CliContext& ctx) {
    nlohmann::json options;
    try {
        options = readOptions(ctx.options);
    } catch (const std::exception& e) {
        std::cerr << "Bad --options: " << e.what() << "\n";
        return 1;
    }
    analysis::AnalysisRequest request = analysis::requestFromModel(ctx.model);
    try {
        analysis::applyOptions(request, options);
    } catch (const std::exception& e) {
        std::cerr << "Bad --options: " << e.what() << "\n";
        return 1;
    }
    if (request.bodies.empty()) {
        std::cerr << "The document has no solid bodies to analyze.\n";
        return 2;
    }
    if (ctx.model.hasErrors()) std::cerr << "The document has feature errors; analyzing the current state.\n";
    const analysis::Report report = analysis::analyze(request);

    if (ctx.format == "json") {
        std::cout << analysis::toJson(report, options.value("meshes", false)).dump(2) << "\n";
        return 0;
    }
    if (!ctx.format.empty() && ctx.format != "text") {
        std::cerr << "Unknown format '" << ctx.format << "' (use json or text)\n";
        return 1;
    }
    for (const auto& i : report.issues) std::cout << issueLine(i) << "\n";
    for (const auto& [id, msg] : report.failures) std::cout << "[failed] " << id << ": " << msg << "\n";
    std::printf("%zu error(s), %zu warning(s), %zu note(s) in %zu bod%s\n", report.count(analysis::Severity::Error),
                report.count(analysis::Severity::Warning), report.count(analysis::Severity::Info), report.bodies.size(),
                report.bodies.size() == 1 ? "y" : "ies");
    return 0;
}

const cli::CliRegistrar analyzeCommand{
    {"analyze", "analyze <document> [--options <json|file>] [--format json|text]", &runAnalyze}};
const cli::FeatureRegistrar analysisFeatures{&analysis::registerAnalysisFeatures};
const cli::DescriptorRegistrar analysisDescriptors{&analysis::analysisCommands};

}  // namespace
