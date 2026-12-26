// A triangle mesh as a B-rep body. Neighbouring triangles that lie in one
// plane and come from the same source face become one planar face, so a box
// cut by a box comes back with flat faces instead of a cloud of triangles.
// Every mesh edge between two faces becomes one B-rep edge shared by both, so
// no sewing is needed and the shell is closed exactly when the mesh is.
// SPDX-License-Identifier: MIT
#include "modeler/mesh/trimesh.h"

#include "internal.h"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Poly_PolygonOnTriangulation.hxx>
#include <Poly_Triangulation.hxx>
#include <NCollection_Array1.hxx>
#include <TopLoc_Location.hxx>
#include <GProp_GProps.hxx>
#include <ShapeFix_Shape.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pln.hxx>

#include <cmath>
#include <map>
#include <optional>
#include <unordered_map>

namespace modeler::mesh {

namespace {

struct HalfEdge {
    std::uint32_t tri;
    int k;  // edge k goes from corner k to corner k+1
};

class Topology {
public:
    explicit Topology(const TriMesh& m) : m_(m) {
        for (std::uint32_t t = 0; t < m.triangles.size(); ++t)
            for (int k = 0; k < 3; ++k) {
                const auto [a, b] = ends({t, k});
                auto [it, inserted] = directed_.emplace(key(a, b), HalfEdge{t, k});
                if (!inserted)
                    throw MeshError("The mesh is not manifold: an edge is used twice in the same direction");
            }
    }
    std::pair<std::uint32_t, std::uint32_t> ends(HalfEdge h) const {
        const auto& tri = m_.triangles[h.tri];
        return {tri[static_cast<std::size_t>(h.k)], tri[static_cast<std::size_t>((h.k + 1) % 3)]};
    }
    std::optional<HalfEdge> twin(HalfEdge h) const {
        const auto [a, b] = ends(h);
        auto it = directed_.find(key(b, a));
        if (it == directed_.end()) return std::nullopt;
        return it->second;
    }

private:
    static std::uint64_t key(std::uint32_t a, std::uint32_t b) { return (static_cast<std::uint64_t>(a) << 32) | b; }
    const TriMesh& m_;
    std::unordered_map<std::uint64_t, HalfEdge> directed_;
};

// A name without its trailing "#k" (pieces of one face share a base name).
std::string baseName(const std::string& n) {
    const auto pos = n.rfind('#');
    if (pos == std::string::npos || pos + 1 == n.size()) return n;
    for (std::size_t i = pos + 1; i < n.size(); ++i)
        if (n[i] < '0' || n[i] > '9') return n;
    return n.substr(0, pos);
}

// Stable order for names that repeat: by position, rounded.
bool positionLess(const Vec3d& a, const Vec3d& b) {
    auto r = [](double v) { return std::llround(v * 1e4); };
    if (r(a.x) != r(b.x)) return r(a.x) < r(b.x);
    if (r(a.y) != r(b.y)) return r(a.y) < r(b.y);
    return r(a.z) < r(b.z);
}

}  // namespace

kernel::Body meshToBody(const TriMesh& input, const std::string& bodyId, const MeshToBodyOptions& options) {
    if (input.triangles.empty()) throw MeshError("The mesh is empty");
    const MeshCheck check = checkMesh(input);
    if (check.nonManifoldEdges) throw MeshError("The mesh is not manifold: " + describe(check));
    TriMesh m = input;
    if (check.manifold && check.misorientedEdges == 0 && check.volume < 0) flip(m);
    m.triangleFace.resize(m.triangles.size(), -1);

    const Topology topo(m);
    const auto [lo, hi] = bounds(m);
    const double diag = std::max(length(hi - lo), 1e-6);
    const double distTol = 1e-8 * diag;
    const std::size_t nt = m.triangles.size();

    std::vector<Vec3d> normal(nt);
    std::vector<double> area(nt);
    for (std::size_t t = 0; t < nt; ++t) {
        const auto& tri = m.triangles[t];
        const Vec3d c = cross(m.positions[tri[1]] - m.positions[tri[0]], m.positions[tri[2]] - m.positions[tri[0]]);
        area[t] = length(c) / 2;
        normal[t] = normalized(c);
    }
    const double areaEps = 1e-14 * diag * diag;

    // ----- Regions of coplanar triangles from the same face -----
    std::vector<int> region(nt, -1);
    struct Region {
        Vec3d origin, normal;
        std::int32_t face = -1;
        std::vector<std::uint32_t> tris;
    };
    std::vector<Region> regions;
    std::vector<std::uint32_t> order(nt);
    for (std::uint32_t t = 0; t < nt; ++t) order[t] = t;
    // Seeds: well-shaped triangles first, so slivers join a proper plane.
    std::stable_sort(order.begin(), order.end(), [&](std::uint32_t a, std::uint32_t b) {
        return (area[a] > areaEps) > (area[b] > areaEps);
    });
    for (std::uint32_t seed : order) {
        if (region[seed] >= 0) continue;
        Region r;
        r.origin = m.positions[m.triangles[seed][0]];
        r.normal = normal[seed];
        r.face = m.triangleFace[seed];
        const int id = static_cast<int>(regions.size());
        region[seed] = id;
        r.tris.push_back(seed);
        if (options.mergeCoplanar && area[seed] > areaEps) {
            for (std::size_t q = 0; q < r.tris.size(); ++q) {
                const std::uint32_t t = r.tris[q];
                for (int k = 0; k < 3; ++k) {
                    const auto tw = topo.twin({t, k});
                    if (!tw || region[tw->tri] >= 0) continue;
                    const std::uint32_t u = tw->tri;
                    if (m.triangleFace[u] != r.face) continue;
                    if (area[u] > areaEps && dot(normal[u], r.normal) < 1 - 1e-9) continue;
                    bool flat = true;
                    for (auto v : m.triangles[u])
                        if (std::abs(dot(m.positions[v] - r.origin, r.normal)) > distTol) flat = false;
                    if (!flat) continue;
                    region[u] = id;
                    r.tris.push_back(u);
                }
            }
        }
        regions.push_back(std::move(r));
    }

    // ----- B-rep vertices and edges, shared between faces -----
    BRep_Builder bb;
    const double tol = std::max(1e-7, distTol);
    std::unordered_map<std::uint32_t, TopoDS_Vertex> vertices;
    std::unordered_map<std::uint64_t, TopoDS_Edge> edges;
    auto vertexOf = [&](std::uint32_t v) -> const TopoDS_Vertex& {
        auto it = vertices.find(v);
        if (it != vertices.end()) return it->second;
        TopoDS_Vertex vx;
        const Vec3d& p = m.positions[v];
        bb.MakeVertex(vx, gp_Pnt(p.x, p.y, p.z), tol);
        return vertices.emplace(v, vx).first->second;
    };
    auto edgeOf = [&](std::uint32_t a, std::uint32_t b) -> TopoDS_Edge {
        const std::uint64_t k = detail::edgeKey(a, b);
        auto it = edges.find(k);
        if (it == edges.end()) {
            BRepBuilderAPI_MakeEdge me(vertexOf(detail::edgeLo(k)), vertexOf(detail::edgeHi(k)));
            if (!me.IsDone()) throw MeshError("The mesh has a zero-length edge");
            it = edges.emplace(k, me.Edge()).first;
        }
        return a < b ? it->second : TopoDS::Edge(it->second.Reversed());
    };

    // ----- Faces -----
    TopoDS_Shell shell;
    bb.MakeShell(shell);
    std::vector<TopoDS_Face> builtFaces;
    std::vector<std::string> builtNames;
    std::vector<Vec3d> builtCenters;
    std::size_t skipped = 0;
    try {
        for (std::size_t ri = 0; ri < regions.size(); ++ri) {
            const Region& r = regions[ri];
            // Boundary half-edges of the region, chained into loops.
            std::map<std::pair<std::uint32_t, int>, bool> visited;
            std::vector<std::vector<std::uint32_t>> loops;
            auto isBoundary = [&](HalfEdge h) {
                const auto tw = topo.twin(h);
                return !tw || region[tw->tri] != static_cast<int>(ri);
            };
            for (std::uint32_t t : r.tris)
                for (int k = 0; k < 3; ++k) {
                    HalfEdge h{t, k};
                    if (!isBoundary(h) || visited[{t, k}]) continue;
                    std::vector<std::uint32_t> loop;
                    HalfEdge cur = h;
                    std::size_t guard = 0;
                    while (!visited[{cur.tri, cur.k}]) {
                        visited[{cur.tri, cur.k}] = true;
                        loop.push_back(topo.ends(cur).first);
                        // Turn around the end vertex inside the region to the next boundary half-edge.
                        HalfEdge next{cur.tri, (cur.k + 1) % 3};
                        while (!isBoundary(next)) {
                            const auto tw = *topo.twin(next);
                            next = {tw.tri, (tw.k + 1) % 3};
                            if (++guard > 4 * nt) throw MeshError("The mesh is not manifold around a vertex");
                        }
                        cur = next;
                    }
                    loops.push_back(std::move(loop));
                }
            if (loops.empty()) continue;

            // The outer loop turns counter-clockwise around the normal.
            auto signedArea = [&](const std::vector<std::uint32_t>& loop) {
                Vec3d s;
                for (std::size_t i = 0; i < loop.size(); ++i)
                    s += cross(m.positions[loop[i]], m.positions[loop[(i + 1) % loop.size()]]);
                return dot(s, r.normal) / 2;
            };
            std::size_t outer = 0;
            double best = -1e300;
            for (std::size_t i = 0; i < loops.size(); ++i) {
                const double a = signedArea(loops[i]);
                if (a > best) {
                    best = a;
                    outer = i;
                }
            }
            auto wireOf = [&](const std::vector<std::uint32_t>& loop) {
                TopoDS_Wire w;
                bb.MakeWire(w);
                for (std::size_t i = 0; i < loop.size(); ++i) bb.Add(w, edgeOf(loop[i], loop[(i + 1) % loop.size()]));
                w.Closed(true);
                return w;
            };
            const gp_Pln plane(gp_Pnt(r.origin.x, r.origin.y, r.origin.z),
                               gp_Dir(r.normal.x, r.normal.y, r.normal.z));
            if (length(r.normal) < 0.5) {
                ++skipped;
                continue;
            }
            BRepBuilderAPI_MakeFace mf(plane, wireOf(loops[outer]), false);
            if (!mf.IsDone()) {
                ++skipped;
                continue;
            }
            for (std::size_t i = 0; i < loops.size(); ++i)
                if (i != outer) mf.Add(wireOf(loops[i]));
            TopoDS_Face face = mf.Face();
            // Keep the triangles on the face, so meshing it again for display
            // or export reuses them instead of starting over.
            {
                std::unordered_map<std::uint32_t, int> local;
                std::vector<std::uint32_t> nodes;
                for (std::uint32_t t : r.tris)
                    for (auto v : m.triangles[t])
                        if (local.emplace(v, static_cast<int>(nodes.size()) + 1).second) nodes.push_back(v);
                Handle(Poly_Triangulation) tri =
                    new Poly_Triangulation(static_cast<int>(nodes.size()), static_cast<int>(r.tris.size()), false);
                for (std::size_t i = 0; i < nodes.size(); ++i) {
                    const Vec3d& p = m.positions[nodes[i]];
                    tri->SetNode(static_cast<int>(i) + 1, gp_Pnt(p.x, p.y, p.z));
                }
                for (std::size_t i = 0; i < r.tris.size(); ++i) {
                    const auto& t = m.triangles[r.tris[i]];
                    tri->SetTriangle(static_cast<int>(i) + 1, Poly_Triangle(local[t[0]], local[t[1]], local[t[2]]));
                }
                tri->Deflection(0.0);
                bb.UpdateFace(face, tri);
                for (const auto& loop : loops)
                    for (std::size_t i = 0; i < loop.size(); ++i) {
                        const std::uint64_t k = detail::edgeKey(loop[i], loop[(i + 1) % loop.size()]);
                        const TopoDS_Edge& e = edges.at(k);
                        NCollection_Array1<int> ends(1, 2);
                        ends(1) = local[detail::edgeLo(k)];
                        ends(2) = local[detail::edgeHi(k)];
                        double first = 0, last = 0;
                        BRep_Tool::Range(e, first, last);
                        NCollection_Array1<double> params(1, 2);
                        params(1) = first;
                        params(2) = last;
                        Handle(Poly_PolygonOnTriangulation) poly = new Poly_PolygonOnTriangulation(ends, params);
                        poly->Deflection(0.0);
                        bb.UpdateEdge(e, poly, tri, TopLoc_Location());
                    }
            }
            bb.Add(shell, face);

            Vec3d center;
            double total = 0;
            for (std::uint32_t t : r.tris) {
                const auto& tri = m.triangles[t];
                center += (m.positions[tri[0]] + m.positions[tri[1]] + m.positions[tri[2]]) * (area[t] / 3);
                total += area[t];
            }
            builtFaces.push_back(face);
            builtCenters.push_back(total > 0 ? center / total : m.positions[m.triangles[r.tris[0]][0]]);
            std::string name;
            if (r.face >= 0 && static_cast<std::size_t>(r.face) < m.faces.size()) name = baseName(m.faces[static_cast<std::size_t>(r.face)].name);
            builtNames.push_back(name.empty() ? options.featureId + ":mesh" : name);
        }
    } catch (const Standard_Failure& e) {
        throw MeshError(std::string("Building faces from the mesh failed: ") + e.what());
    }
    if (builtFaces.empty()) throw MeshError("No face could be built from the mesh");

    TopoDS_Shape shape;
    if (check.closed && skipped == 0) {
        shell.Closed(true);
        TopoDS_Solid solid;
        bb.MakeSolid(solid);
        bb.Add(solid, shell);
        shape = solid;
    } else {
        shape = shell;
    }
    try {
        // The topology is built valid by construction; checking a body of
        // many thousand faces costs more than building it, so only small
        // ones are checked (and repaired if needed).
        if (builtFaces.size() <= 4000 && !BRepCheck_Analyzer(shape).IsValid()) {
            ShapeFix_Shape fix(shape);
            fix.Perform();
            shape = fix.Shape();
        }
    } catch (const Standard_Failure& e) {
        throw MeshError(std::string("The body made from the mesh is invalid: ") + e.what());
    }

    // Names in TopExp::MapShapes order, repeated names told apart by "#k".
    ShapeIndex built;
    for (const auto& f : builtFaces) built.Add(f);
    ShapeIndex faces;
    TopExp::MapShapes(shape, TopAbs_FACE, faces);
    kernel::Body body;
    body.id = bodyId;
    body.shape = shape;
    std::vector<Vec3d> centers;
    for (int i = 1; i <= faces.Extent(); ++i) {
        const int idx = built.FindIndex(faces(i));
        if (idx > 0) {
            body.faceNames.push_back(builtNames[static_cast<std::size_t>(idx - 1)]);
            centers.push_back(builtCenters[static_cast<std::size_t>(idx - 1)]);
        } else {
            body.faceNames.push_back(options.featureId + ":mesh");
            centers.push_back({});
        }
    }
    std::map<std::string, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < body.faceNames.size(); ++i) groups[body.faceNames[i]].push_back(i);
    for (auto& [name, idx] : groups) {
        if (idx.size() < 2) continue;
        std::stable_sort(idx.begin(), idx.end(), [&](std::size_t a, std::size_t b) { return positionLess(centers[a], centers[b]); });
        for (std::size_t k = 0; k < idx.size(); ++k) body.faceNames[idx[k]] = name + "#" + std::to_string(k + 1);
    }
    return body;
}

}  // namespace modeler::mesh
