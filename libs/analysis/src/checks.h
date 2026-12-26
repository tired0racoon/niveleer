// Factories of the built-in checks and helpers shared by checks and repairs.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/analysis/analysis.h"

#include <TopoDS_Face.hxx>

#include <memory>
#include <string>
#include <vector>

namespace modeler::analysis::detail {

std::unique_ptr<Check> makeThinWallCheck();
std::unique_ptr<Check> makeOverhangCheck();
std::unique_ptr<Check> makeHorizontalHoleCheck();
std::unique_ptr<Check> makeElephantFootCheck();
std::unique_ptr<Check> makeSmallDetailCheck();
std::unique_ptr<Check> makeStabilityCheck();
std::unique_ptr<Check> makeOversizeCheck();
std::unique_ptr<Check> makeClearanceCheck();
std::unique_ptr<Check> makeLoadCheck();

// The faces a body rests on and the sharp edges around them.
struct BedContour {
    std::vector<int> bedFaces;  // indices into body.faceNames (TopExp::MapShapes order, 0-based)
    struct Edge {
        std::string name;  // stable edge name
        int sideFace = -1;  // the face beside the bed face, 0-based
        double normalAngle = 0;  // deg between the two face normals
    };
    std::vector<Edge> edges;  // sharp contour edges only
};
// Bed faces: planar, facing against `up` within 1 degree, at the body's
// lowest level along `up` within `tolerance`. Contour edges: edges between a
// bed face and another face whose normals differ by more than `sharpDeg`.
BedContour findBedContour(const kernel::Body& body, const Vec3& up, double tolerance, double sharpDeg = 50.0);

// "<bodyId>|<faceName>" references.
std::vector<std::string> faceRefs(const std::string& bodyId, const std::vector<std::string>& faces);
// "0.50 mm" style expression for fix params.
std::string lengthExpr(double mm);
std::string angleExpr(double deg);

}  // namespace modeler::analysis::detail
