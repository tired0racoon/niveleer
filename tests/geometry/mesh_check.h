// Mesh validity checks shared by geometry tests.
// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace test {

struct MeshCheck {
    bool closed = false;                 // every edge shared by exactly two triangles
    bool consistentlyOriented = false;   // each directed edge appears once
    double signedVolume = 0;             // > 0 when normals point outward
};

inline MeshCheck checkMesh(const std::vector<float>& pos, const std::vector<std::uint32_t>& idx) {
    MeshCheck r;
    std::map<std::pair<std::uint32_t, std::uint32_t>, int> directed;
    for (std::size_t t = 0; t + 2 < idx.size(); t += 3) {
        std::array<std::uint32_t, 3> v{idx[t], idx[t + 1], idx[t + 2]};
        for (int k = 0; k < 3; ++k) ++directed[{v[k], v[(k + 1) % 3]}];
        const float* a = &pos[v[0] * 3];
        const float* b = &pos[v[1] * 3];
        const float* c = &pos[v[2] * 3];
        // Signed tetrahedron volume against the origin.
        r.signedVolume += (double(a[0]) * (double(b[1]) * c[2] - double(b[2]) * c[1]) -
                           double(a[1]) * (double(b[0]) * c[2] - double(b[2]) * c[0]) +
                           double(a[2]) * (double(b[0]) * c[1] - double(b[1]) * c[0])) / 6.0;
    }
    r.closed = !directed.empty();
    r.consistentlyOriented = !directed.empty();
    for (const auto& [e, n] : directed) {
        if (n != 1) r.consistentlyOriented = false;
        auto rev = directed.find({e.second, e.first});
        int m = rev == directed.end() ? 0 : rev->second;
        if (n + m != 2) r.closed = false;
    }
    return r;
}

}  // namespace test
