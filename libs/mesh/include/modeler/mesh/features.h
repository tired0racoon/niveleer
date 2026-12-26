// History features and commands of the mesh library.
//
// Feature types (params; lengths and angles are expressions or numbers):
//   mesh_boolean      target, tools[], operation = join|cut|intersect, keepTools = false,
//                     deflection = 0.02 mm (how bodies with curved faces are meshed)
//   lithophane        image (file path) | imageData (base64 of 8-bit grey) + imageWidth + imageHeight,
//                     width = 100, shape = flat|curved, arcAngle = 120 deg, minThickness = 0.8,
//                     maxThickness = 3, negative = false, border = 3, resolution = 0.5,
//                     origin = [0, 0, 0]
//   relief            the same image params, width = 100, baseThickness = 2, height = 2,
//                     invert = false, border = 0, resolution = 0.5, origin = [0, 0, 0]
//   split_connectors  target, plane (plane reference) | origin + normal, offset = 0 (along the normal),
//                     connector = pins|dovetail|none, count = 0 (auto), pinDiameter = 5, pinDepth = 6,
//                     keyWidth = 8, keyDepth = 5, clearance (features::fitClearance), wall = 1.2
//
// Image paths that are relative are looked up in imageDirectory() (set it to
// the document's folder) and then in the working folder. Embedding the
// image (imageData) keeps a document self-contained; the application should
// prefer it.
//
// Commands with fixedParams {"action": ...} do not create a feature; the
// application calls applyMeshAction() with their params instead:
//   "texture"        writes the face textures to the "textures" extra
//   "texture-clear"  removes the textures of the picked faces
//   "color"          writes face or body colours to the "colors" extra
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/document.h"
#include "modeler/features/command_descriptor.h"
#include "modeler/features/model.h"
#include "modeler/mesh/heightmap.h"

#include <string>
#include <vector>

namespace modeler::mesh {

void registerMeshFeatures(features::FeatureRegistry& registry);
std::vector<features::CommandDescriptor> meshCommands();

// Folder for relative image paths (thread-safe; empty = working folder only).
void setImageDirectory(const std::string& dir);
std::string imageDirectory();

// The image of a lithophane/relief/texture params object: imageData +
// imageWidth + imageHeight, or image (a path). Throws MeshError.
HeightMap imageFromParams(const nlohmann::json& params);

// Runs an action command (see above) on the document. `params` holds the
// command inputs, `fixedParams` the descriptor's fixed params. Returns false
// when the action is not known. Throws MeshError on bad input.
bool applyMeshAction(core::Document& doc, const nlohmann::json& fixedParams, const nlohmann::json& params);

}  // namespace modeler::mesh
