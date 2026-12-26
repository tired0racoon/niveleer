// Mesh booleans through Manifold: fast and robust on triangle meshes, e.g. to
// remix downloaded STL bodies. Triangles keep their source face, so the faces
// of the result are named after the faces they came from.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/mesh/trimesh.h"

#include <string>
#include <vector>

namespace modeler::mesh {

enum class MeshBooleanOp { Union, Difference, Intersection };

// "join"/"union"/"add", "cut"/"difference"/"subtract", "intersect"/"intersection".
// Throws MeshError for anything else.
MeshBooleanOp meshBooleanOpFromString(const std::string& s);

// Combines the tools into the target. Every input must be closed and
// manifold; the error names the input and what is wrong with it. The result
// keeps the target's body id, and its faces list holds the target's faces
// followed by each tool's faces.
TriMesh booleanMeshes(MeshBooleanOp op, const TriMesh& target, const std::vector<TriMesh>& tools);

struct MeshBooleanOptions {
    MeshOptions meshing;           // how bodies are turned into meshes
    MeshToBodyOptions toBody;      // how the result becomes a body again
};

// The same for bodies: each is meshed (a body imported from STL comes out as
// its triangles), combined, and turned back into a solid body with the
// target's id and name.
kernel::Body booleanBodies(MeshBooleanOp op, const kernel::Body& target, const std::vector<kernel::Body>& tools,
                           const MeshBooleanOptions& options = {});

}  // namespace modeler::mesh
