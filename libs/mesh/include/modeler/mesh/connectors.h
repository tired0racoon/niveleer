// Splitting a part that is too large for the printer, with connectors that
// line the halves up again: round pins in matching holes, or a double
// dovetail key that slides into a slot across the cut.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/mesh/trimesh.h"

#include <string>
#include <vector>

namespace modeler::mesh {

enum class ConnectorKind { None, Pins, Dovetail };

ConnectorKind connectorKindFromString(const std::string& s);  // "none", "pins", "dovetail"; throws MeshError
const char* toString(ConnectorKind k);

struct ConnectorOptions {
    ConnectorKind kind = ConnectorKind::Pins;
    int count = 0;              // pins per cut region; 0 = as many as fit, up to 2 (or 3 on long cuts)
    double pinDiameter = 5;     // mm
    double pinDepth = 6;        // mm into each half
    double keyWidth = 8;        // mm, the narrow middle of the dovetail key (at the cut)
    double keyDepth = 5;        // mm into each half
    double clearance = 0.2;     // mm gap per side between connector and hole
    double wall = 1.2;          // mm of material kept around holes and slots
};

struct SplitResult {
    std::vector<kernel::Body> parts;       // parts[0] keeps the target id
    std::vector<kernel::Body> connectors;  // pins or keys, printed separately, placed where they go
    std::vector<std::string> warnings;
};

// Splits `target` by the plane through `origin` with `normal` and adds the
// connectors. Part ids follow kernel::splitByPlane ("<featureId>.b<k>");
// connectors are "<featureId>.pin<k>" / "<featureId>.key<k>". Throws
// MeshError when the plane misses the body.
SplitResult splitWithConnectors(const kernel::Body& target, const Vec3d& origin, const Vec3d& normal,
                                const ConnectorOptions& options, const std::string& featureId);

}  // namespace modeler::mesh
