// The analyzer on the example designs: every check runs, and every suggested
// repair feature applies as a history step and leaves a valid body.
// SPDX-License-Identifier: MIT
#include "shapes.h"

#include "modeler/io/mdl.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <set>

using namespace modeler;

namespace {

// allFixes = false skips thicken fixes (slow on the big teapots and tried by
// the analyzer itself under a time budget).
void checkDesign(const std::string& relPath, bool allFixes = true) {
    const std::filesystem::path path = std::filesystem::path(MODELER_EXAMPLES_DIR) / relPath;
    INFO(relPath);
    core::Document doc = io::loadDocument(path);
    auto reg = features::FeatureRegistry::withBuiltins();
    analysis::registerAnalysisFeatures(reg);
    features::Model model(doc, reg);
    model.recompute();
    REQUIRE_FALSE(model.hasErrors());

    const auto report = analysis::analyze(analysis::requestFromModel(model));
    CHECK(report.failures.empty());
    for (const auto& [id, msg] : report.failures) UNSCOPED_INFO(id << ": " << msg);

    std::set<std::string> tried;
    for (const auto& issue : report.issues) {
        if (!issue.fix || issue.fix->kind != analysis::FixKind::Feature) continue;
        if (!allFixes && issue.fix->featureType == "thicken_faces") continue;
        const std::string key = issue.fix->featureType + issue.fix->params.dump();
        if (!tried.insert(key).second) continue;
        core::Document copy = doc;
        const std::string fid = copy.addFeature(issue.fix->featureType, issue.fix->params);
        features::Model m(copy, model);  // recomputes only the new feature
        m.recompute();
        const auto st = m.status(fid);
        INFO(issue.checkId << " fix " << issue.fix->featureType << ": " << st.message);
        CHECK(st.health != features::FeatureHealth::Error);
        for (const auto& b : m.bodies()) CHECK(kernel::isValid(b));
    }
}

}  // namespace

TEST_CASE("Analyzer runs on the regression designs and its fixes apply", "[analysis][designs]") {
    for (const char* f : {"regression/bracket.json", "regression/ring.json", "regression/split.json",
                          "regression/tray.json", "plate.json"})
        checkDesign(f);
}

TEST_CASE("Analyzer runs on the teapots and its fixes apply", "[analysis][designs][teapot]") {
    checkDesign("teapot/teapot.mdl");
    checkDesign("teapot2/teapot2.mdl", false);
    checkDesign("teapot3/teapot3.mdl", false);
}
