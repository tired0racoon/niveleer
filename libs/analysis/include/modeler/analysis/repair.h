// Repair features suggested by the analyzer. They are ordinary history
// features, so a fix is undoable and stays parametric:
//
//   teardrop_hole  params: face ("<bodyId>|<faceName>" of a horizontal round
//                  hole), angle ("45 deg"), up ([x,y,z], default [0,0,1]),
//                  flatTop (bool), body (optional, for bare face names)
//   thicken_faces  params: faces (["<bodyId>|<faceName>", ...]), distance
//                  (length; negative thins), body (optional)
//   bed_chamfer    params: body, size ("0.5 mm"), tolerance ("0.05 mm"),
//                  up ([x,y,z], default [0,0,1]) or placement (16 numbers,
//                  row-major model -> print layout)
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/command_descriptor.h"
#include "modeler/features/model.h"

#include <string>
#include <vector>

namespace modeler::analysis {

void registerAnalysisFeatures(features::FeatureRegistry& registry);
std::vector<features::CommandDescriptor> analysisCommands();

// The geometry behind the features. Each returns the changed body (same id,
// name and the names of untouched faces) and throws features::FeatureError
// with a message for the user when it cannot.

// Turns the top of a horizontal cylindrical hole into a pointed (or, with
// flatTop, a flat bridged) roof whose sides rise at `angle` (rad) from the
// vertical, so the hole prints without support.
kernel::Body teardropHole(const kernel::Body& body, const std::string& faceName, const kernel::Vec3& up,
                          double angle, bool flatTop, const std::string& featureId);
// Moves faces along their outward normals by `distance` (mm; negative moves
// them inwards).
kernel::Body thickenFaces(const kernel::Body& body, const std::vector<std::string>& faceNames, double distance,
                          const std::string& featureId);
// The faces the body rests on when `up` points up: flat faces facing down at
// its lowest level (within `tolerance`).
std::vector<std::string> bedFaces(const kernel::Body& body, const kernel::Vec3& up, double tolerance);
// The edges around the bed faces that a bed chamfer bevels (sharp edges
// between a bed face and a side face).
std::vector<std::string> bedContourEdges(const kernel::Body& body, const kernel::Vec3& up, double tolerance);
// Chamfers the bed contour by `size`.
kernel::Body bedChamfer(const kernel::Body& body, const kernel::Vec3& up, double size, double tolerance,
                        const std::string& featureId, std::vector<std::string>* skippedEdges = nullptr);

}  // namespace modeler::analysis
