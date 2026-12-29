// niveleer-cli commands of the print library:
//
//   niveleer-cli print-layout   <document> [--options <json>]
//   niveleer-cli print-estimate <document> [--options <json>]
//   niveleer-cli print-export   <document> <out.3mf|out.zip> [--options <json>]
//   niveleer-cli slicers
//
// Options (all optional):
//   "printer", "material", "process"  profile ids (override the document's layout)
//   "profiles"       folder with the built-in profiles (default: compiled in)
//   "userProfiles"   folder with the user's profiles
//   "rest"           rest mode for every part that is not pinned:
//                    "auto-flat", "auto-overhang" or "as-designed"
//   "rearrange"      true: arrange every part that is not pinned again
//   "spacing", "margin", "overhangAngle"   arrangement and orientation settings
//   "deflection", "angle"                  mesh quality (mm, rad)
//   "plate"          export only this plate (1-based)
//   "separateFiles"  3MF: one file per plate
//   "slicerMetadata" 3MF: write the slicer metadata files (default true)
//   "designCoordinates", "compensateShrinkage"   see PlanExportOptions
//   "save"           true: store the computed layout in the document file
//
// SPDX-License-Identifier: MIT
#include "cli_command.h"

#include "modeler/io/mdl.h"
#include "modeler/print/print.h"

#include <cctype>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>

namespace fs = std::filesystem;
using namespace modeler;

namespace {

struct PrintSetup {
    print::ProfileLibrary profiles;
    print::PrintLayout layout;
    print::PlanOptions plan;
    print::PlanExportOptions exportOptions;
    bool save = false;
};

// Paths from the command line, read the same way main.cpp reads the document path.
fs::path argPath(const std::string& s) { return fs::path(s); }
std::string show(const fs::path& p) {
    const auto s = p.u8string();
    return {s.begin(), s.end()};
}

// Parses --options; throws std::runtime_error with a message for the user.
PrintSetup setupFrom(cli::CliContext& ctx) {
    const auto opts = core::Json::parse(ctx.options.empty() ? std::string("{}") : ctx.options, nullptr, false);
    if (opts.is_discarded() || !opts.is_object()) throw std::runtime_error("--options must be a JSON object");
    auto str = [&](const char* key) { return opts.contains(key) && opts[key].is_string() ? opts[key].get<std::string>() : std::string(); };
    auto num = [&](const char* key, double def) { return opts.contains(key) && opts[key].is_number() ? opts[key].get<double>() : def; };
    auto flag = [&](const char* key, bool def) { return opts.contains(key) && opts[key].is_boolean() ? opts[key].get<bool>() : def; };

    PrintSetup s;
    const std::string builtin = str("profiles"), user = str("userProfiles");
    s.profiles = print::ProfileLibrary::load(builtin.empty() ? fs::path() : argPath(builtin),
                                             user.empty() ? fs::path() : argPath(user));
    for (const auto& e : s.profiles.errors) std::cerr << "Profile: " << e << "\n";
    s.layout = print::readLayout(ctx.model.document());
    if (!str("printer").empty()) s.layout.printerId = str("printer");
    if (!str("material").empty()) s.layout.materialId = str("material");
    if (!str("process").empty()) s.layout.processId = str("process");
    if (!s.layout.printerId.empty() && !s.profiles.printer(s.layout.printerId))
        throw std::runtime_error("Unknown printer profile '" + s.layout.printerId + "'");
    if (!s.layout.materialId.empty() && !s.profiles.material(s.layout.materialId))
        throw std::runtime_error("Unknown material profile '" + s.layout.materialId + "'");
    if (!s.layout.processId.empty() && !s.profiles.process(s.layout.processId))
        throw std::runtime_error("Unknown process profile '" + s.layout.processId + "'");
    s.layout.spacing = num("spacing", s.layout.spacing);
    s.layout.margin = num("margin", s.layout.margin);
    s.layout.overhangAngle = num("overhangAngle", s.layout.overhangAngle);
    if (!str("rest").empty()) {
        const auto mode = print::restModeFromString(str("rest"));
        if (!mode || *mode == print::RestMode::Face) throw std::runtime_error("'rest' must be auto-flat, auto-overhang or as-designed");
        // Every body, also those not yet in the layout.
        print::syncLayout(s.layout, ctx.model.bodies());
        s.layout.defaultRest = *mode;
        for (auto& b : s.layout.bodies)
            if (!b.pinned) b.rest = *mode;
    }
    s.plan.rearrange = flag("rearrange", false);
    s.plan.tessellation.linearDeflection = num("deflection", s.plan.tessellation.linearDeflection);
    s.plan.tessellation.angularDeflection = num("angle", s.plan.tessellation.angularDeflection);
    const double plate = num("plate", 0);
    s.exportOptions.plate = plate >= 1 ? static_cast<int>(plate) - 1 : -1;
    s.exportOptions.separateFiles = flag("separateFiles", false);
    s.exportOptions.slicerMetadata = flag("slicerMetadata", true);
    s.exportOptions.designCoordinates = flag("designCoordinates", false);
    s.exportOptions.compensateShrinkage = flag("compensateShrinkage", false);
    s.exportOptions.title = show(argPath(ctx.args[1]).stem());
    s.save = flag("save", false);
    return s;
}

print::PrintPlan makePlan(cli::CliContext& ctx, const PrintSetup& s) {
    return print::buildPlan(ctx.model.bodies(), s.layout, s.profiles, s.plan, ctx.model.document().extra("colors"));
}

void printWarnings(const print::PrintPlan& plan) {
    for (const auto& w : plan.warnings) std::fprintf(stderr, "warning: %s\n", w.c_str());
}

bool saveIfAsked(cli::CliContext& ctx, const PrintSetup& s, const print::PrintPlan& plan) {
    if (!s.save) return true;
    print::writeLayout(ctx.model.document(), plan.layout);
    try {
        io::saveDocument(ctx.model.document(), argPath(ctx.args[1]));
    } catch (const std::exception& e) {
        std::cerr << "Cannot save the layout: " << e.what() << "\n";
        return false;
    }
    std::printf("Layout saved to %s\n", ctx.args[1].c_str());
    return true;
}

void printEstimate(const char* label, const print::Estimate& e, const std::string& currency) {
    std::printf("  %-24s solid %9.1f mm3  printed %9.1f mm3  %7.1f g  %7.2f m  cost %.2f%s%s\n", label, e.solidVolume,
                e.printedVolume, e.mass, e.filamentLength / 1000.0, e.cost, currency.empty() ? "" : " ", currency.c_str());
}

int runLayout(cli::CliContext& ctx) {
    PrintSetup s;
    try {
        s = setupFrom(ctx);
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
    const auto plan = makePlan(ctx, s);
    std::printf("Printer: %s (%s bed %g x %g x %g mm), material: %s, process: %s\n", plan.printer.name.c_str(),
                print::toString(plan.printer.bedShape), plan.printer.bedX, plan.printer.bedY, plan.printer.bedZ,
                plan.material.name.c_str(), plan.process.name.c_str());
    for (int p = 0; p < plan.plateCount; ++p) {
        const auto parts = plan.onPlate(p);
        std::printf("Plate %d (%zu parts):\n", p + 1, parts.size());
        for (const auto* b : parts) {
            const auto& sc = b->orientation.score;
            const auto* pl = plan.layout.find(b->id);
            std::printf("  %-8s %-16s at (%.2f, %.2f) turn %g  rest %s%s%s  overhang %.1f mm2  contact %.1f mm2  height %.2f mm%s\n",
                        b->id.c_str(), b->name.c_str(), pl ? pl->x : 0.0, pl ? pl->y : 0.0, pl ? pl->rotationZ : 0.0,
                        print::toString(b->rest), b->orientation.face.empty() ? "" : " on ", b->orientation.face.c_str(),
                        sc.overhangArea, sc.contactArea, sc.height, b->fitsBed ? "" : "  [does not fit]");
        }
    }
    for (const auto& b : plan.bodies)
        if (b.excluded) std::printf("Excluded: %s %s\n", b.id.c_str(), b.name.c_str());
    for (const auto& id : plan.notPlaced) std::printf("Not placed: %s\n", id.c_str());
    printWarnings(plan);
    if (!saveIfAsked(ctx, s, plan)) return 3;
    return plan.notPlaced.empty() ? 0 : 2;
}

int runEstimate(cli::CliContext& ctx) {
    PrintSetup s;
    try {
        s = setupFrom(ctx);
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
    const auto plan = makePlan(ctx, s);
    std::printf("Material: %s (%.2f g/cm3, %.2f mm, %.2f per kg), process: %s\n", plan.material.name.c_str(),
                plan.material.density, plan.material.filamentDiameter, plan.material.costPerKg, plan.process.name.c_str());
    for (const auto& b : plan.bodies)
        if (b.solid && !b.excluded) printEstimate((b.id + " " + b.name).c_str(), b.estimate, plan.material.currency);
    for (int p = 0; p < plan.plateCount; ++p)
        printEstimate(("plate " + std::to_string(p + 1)).c_str(), plan.plateEstimates[static_cast<std::size_t>(p)],
                      plan.material.currency);
    printEstimate("total", plan.total, plan.material.currency);
    printWarnings(plan);
    return 0;
}

int runExport(cli::CliContext& ctx) {
    if (ctx.args.size() < 3) {
        std::cerr << "Usage: niveleer-cli print-export <document> <out.3mf|out.zip> [--options <json>]\n";
        return 1;
    }
    PrintSetup s;
    try {
        s = setupFrom(ctx);
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
    const auto plan = makePlan(ctx, s);
    printWarnings(plan);
    const fs::path out = argPath(ctx.args[2]);
    std::string ext = show(out.extension());
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    print::PlanExportResult r;
    if (ext == ".3mf") r = print::exportThreeMf(plan, out, s.exportOptions);
    else if (ext == ".zip") r = print::exportStlZip(plan, out, s.exportOptions);
    else {
        std::cerr << "The output must be a .3mf or a .zip file\n";
        return 1;
    }
    if (!r.ok()) {
        std::cerr << r.error << "\n";
        return 3;
    }
    for (const auto& f : r.files) std::printf("Wrote %s\n", show(f).c_str());
    std::printf("%zu parts on %d plate(s)\n", r.objectCount, plan.plateCount);
    if (!saveIfAsked(ctx, s, plan)) return 3;
    return 0;
}

int runSlicers(cli::CliContext&) {
    const auto found = print::detectSlicers();
    if (found.empty()) std::printf("No known slicer found.\n");
    for (const auto& s : found) {
        std::printf("%-14s %-16s %s%s%s\n", s.id.c_str(), s.name.c_str(), show(s.executable).c_str(),
                    s.version.empty() ? "" : "  version ", s.version.c_str());
        std::string cmd;
        for (const auto& a : s.openCommand("model.3mf")) cmd += (cmd.empty() ? "" : " ") + ("\"" + a + "\"");
        std::printf("               open: %s\n", cmd.c_str());
    }
    return 0;
}

cli::CliRegistrar regLayout{{"print-layout", "print-layout <document> [--options <json>]", &runLayout}};
cli::CliRegistrar regEstimate{{"print-estimate", "print-estimate <document> [--options <json>]", &runEstimate}};
cli::CliRegistrar regExport{{"print-export", "print-export <document> <out.3mf|out.zip> [--options <json>]", &runExport}};
cli::CliRegistrar regSlicers{{"slicers", "slicers", &runSlicers, false}};

}  // namespace
