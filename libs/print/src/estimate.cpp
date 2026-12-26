// SPDX-License-Identifier: MIT
#include "modeler/print/estimate.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace modeler::print {

Estimate& Estimate::operator+=(const Estimate& o) {
    solidVolume += o.solidVolume;
    shellVolume += o.shellVolume;
    infillVolume += o.infillVolume;
    printedVolume += o.printedVolume;
    mass += o.mass;
    filamentLength += o.filamentLength;
    cost += o.cost;
    return *this;
}

void fillFromVolume(Estimate& e, const MaterialProfile& material) {
    e.mass = e.printedVolume * material.density / 1000.0;  // g/cm^3 * mm^3 / 1000 = g
    const double r = material.filamentDiameter / 2;
    e.filamentLength = r > 0 ? e.printedVolume / (std::numbers::pi * r * r) : 0;
    e.cost = e.mass / 1000.0 * material.costPerKg;
}

Estimate estimateMesh(const Mesh& mesh, const PrinterProfile& printer, const MaterialProfile& material,
                      const ProcessProfile& process) {
    Estimate e;
    e.solidVolume = std::abs(meshVolume(mesh));
    const double wall = process.wallCount * lineWidth(process, printer);
    const double top = process.topLayers * process.layerHeight;
    const double bottom = process.bottomLayers * process.layerHeight;
    // Faces within 45 degrees of horizontal get top or bottom layers, the
    // others get walls.
    double shell = 0;
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const float* a = &mesh.positions[mesh.indices[t] * 3];
        const float* b = &mesh.positions[mesh.indices[t + 1] * 3];
        const float* c = &mesh.positions[mesh.indices[t + 2] * 3];
        const Vec3 n = cross({b[0] - a[0], b[1] - a[1], b[2] - a[2]}, {c[0] - a[0], c[1] - a[1], c[2] - a[2]});
        const double l = length(n);
        if (l <= 0) continue;
        const double area = l / 2, nz = n.z / l;
        const double thickness = nz > std::numbers::sqrt2 / 2 ? top : nz < -std::numbers::sqrt2 / 2 ? bottom : wall;
        shell += area * thickness;
    }
    e.shellVolume = std::min(shell, e.solidVolume);
    e.infillVolume = (e.solidVolume - e.shellVolume) * std::clamp(process.infillPercent, 0.0, 100.0) / 100.0;
    e.printedVolume = e.shellVolume + e.infillVolume;
    fillFromVolume(e, material);
    return e;
}

}  // namespace modeler::print
