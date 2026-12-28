// Shared helpers of the assist library (not installed).
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/assist/extension.h"

#include <TopoDS_Shape.hxx>

#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace modeler::assist::detail {

// Rounded for reports: short numbers cost fewer tokens.
inline double round3(double v) {
    if (!std::isfinite(v)) return 0;
    const double r = std::round(v * 1000.0) / 1000.0;
    return r == 0 ? 0 : r;  // no "-0"
}
inline Json vec(const kernel::Vec3& v) { return Json::array({round3(v.x), round3(v.y), round3(v.z)}); }

struct FaceInfo {
    std::string name;
    TopoDS_Shape shape;
    std::string kind;  // plane, cylinder, cone, sphere, torus, surface
    double area = 0;
    kernel::Vec3 center;
    std::optional<kernel::Vec3> normal;  // flat faces, outward
    double radius = 0;
};
struct EdgeInfo {
    std::string name;
    TopoDS_Shape shape;
    std::string kind;  // line, circle, ellipse, curve
    double length = 0;
    kernel::Vec3 mid;
    std::optional<kernel::Vec3> direction;  // lines
    kernel::Vec3 center;                    // circles
    double radius = 0;
    bool seam = false;  // the seam of a closed face (not a real edge)
};

std::vector<FaceInfo> faceInfos(const kernel::Body& body);
std::vector<EdgeInfo> edgeInfos(const kernel::Body& body);

// Bodies named by `arg`: a body id, a feature id standing for all its bodies
// ("f5" for "f5.b1", ...), or the name of a body. Empty when nothing matches.
std::vector<const kernel::Body*> bodiesFor(const features::ModelState& state, const std::string& arg);

// "f1 (Lid), f3.b1 (Base)" for messages, at most 20.
std::string bodyList(const features::ModelState& state);

std::string healthName(features::FeatureHealth h);

// ----- Ops on properties (properties.cpp); each returns words for the undo label -----
std::string runBody(const Json& op, OpContext& ctx, std::set<std::string>& hidden,
                    const std::vector<const Extension*>& extensions);
std::string runVisibility(const Json& op, OpContext& ctx, std::set<std::string>& hidden);
std::string runSketch(const Json& op, const std::string& featureId, OpContext& ctx);
std::string runRenameParameter(const Json& op, OpContext& ctx,
                               const std::function<const features::CommandDescriptor*(const std::string&)>& descriptor);
std::string runCustomize(const Json& op, OpContext& ctx);

// The bodies with names, looks and visibility only.
Json shortBodies(const features::Model& model, const std::vector<const Extension*>& extensions,
                 const std::set<std::string>& hidden);

}  // namespace modeler::assist::detail
