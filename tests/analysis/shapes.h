// Test shapes for the analyzer tests.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/analysis/analysis.h"
#include "modeler/analysis/repair.h"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <gp_Vec.hxx>

#include <string>
#include <utility>
#include <vector>

namespace testshapes {

using modeler::kernel::Body;
using modeler::kernel::Vec3;

// A prism from a polygon in the XZ plane (x, z pairs), extruded along +Y.
inline Body prismXZ(const std::string& id, const std::vector<std::pair<double, double>>& xz, double depth) {
    BRepBuilderAPI_MakePolygon poly;
    for (const auto& [x, z] : xz) poly.Add(gp_Pnt(x, 0, z));
    poly.Close();
    BRepBuilderAPI_MakeFace face(poly.Wire(), true);
    BRepPrimAPI_MakePrism prism(face.Face(), gp_Vec(0, depth, 0));
    return modeler::kernel::adoptShape(id, prism.Shape());
}

// Runs only the named checks.
inline modeler::analysis::Report runChecks(std::vector<Body> bodies, const std::vector<std::string>& checks,
                                           const modeler::analysis::PrintSettings& settings = {},
                                           const nlohmann::json& options = nlohmann::json::object()) {
    auto registry = modeler::analysis::CheckRegistry::withBuiltins();
    for (const auto* c : registry.all()) {
        bool keep = false;
        for (const auto& id : checks) keep = keep || id == c->id();
        registry.setEnabled(c->id(), keep);
    }
    modeler::analysis::AnalysisRequest req;
    req.settings = settings;
    for (auto& b : bodies) req.bodies.push_back({std::move(b), std::nullopt, std::nullopt});
    modeler::analysis::applyOptions(req, options);
    return modeler::analysis::analyze(req, registry);
}

inline std::size_t countOf(const modeler::analysis::Report& r, const std::string& check) {
    return r.issuesOf(check).size();
}

}  // namespace testshapes
