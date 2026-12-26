// Face-tagged welded meshes of bodies, mesh checks and STL files.
// SPDX-License-Identifier: MIT
#include "modeler/mesh/trimesh.h"

#include "internal.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Builder.hxx>
#include <ElSLib.hxx>
#include <Geom_Line.hxx>
#include <Geom_Plane.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopLoc_Location.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <gp_Cone.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Pln.hxx>
#include <gp_Sphere.hxx>
#include <gp_Torus.hxx>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <numeric>
#include <optional>
#include <sstream>
#include <unordered_map>

namespace modeler::mesh {

// ----- TriMesh -----

int TriMesh::faceIndex(const std::string& name) const {
    for (std::size_t i = 0; i < faces.size(); ++i)
        if (faces[i].name == name) return static_cast<int>(i);
    return -1;
}

std::size_t TriMesh::trianglesOfFace(int index) const {
    return static_cast<std::size_t>(std::count(triangleFace.begin(), triangleFace.end(), index));
}

void TriMesh::append(const TriMesh& other) {
    const auto vbase = static_cast<std::uint32_t>(positions.size());
    const auto fbase = static_cast<std::int32_t>(faces.size());
    const bool uv = (cornerUV.size() == triangles.size() * 3 || triangles.empty()) &&
                    other.cornerUV.size() == other.triangles.size() * 3;
    if (!uv) cornerUV.clear();
    positions.insert(positions.end(), other.positions.begin(), other.positions.end());
    triangleFace.resize(triangles.size(), -1);
    for (std::size_t t = 0; t < other.triangles.size(); ++t) {
        const auto& tri = other.triangles[t];
        triangles.push_back({tri[0] + vbase, tri[1] + vbase, tri[2] + vbase});
        const std::int32_t f = t < other.triangleFace.size() ? other.triangleFace[t] : -1;
        triangleFace.push_back(f < 0 ? -1 : f + fbase);
    }
    if (uv) cornerUV.insert(cornerUV.end(), other.cornerUV.begin(), other.cornerUV.end());
    faces.insert(faces.end(), other.faces.begin(), other.faces.end());
}

// ----- Welding -----

namespace detail {

std::uint32_t Welder::add(const Vec3d& p, std::vector<Vec3d>& positions) {
    const auto cx = static_cast<long long>(std::floor(p.x / cell_));
    const auto cy = static_cast<long long>(std::floor(p.y / cell_));
    const auto cz = static_cast<long long>(std::floor(p.z / cell_));
    for (long long dx = -1; dx <= 1; ++dx)
        for (long long dy = -1; dy <= 1; ++dy)
            for (long long dz = -1; dz <= 1; ++dz) {
                auto it = grid_.find(key(cx + dx, cy + dy, cz + dz));
                if (it == grid_.end()) continue;
                for (std::uint32_t idx : it->second) {
                    const Vec3d& q = positions[idx];
                    if (std::abs(q.x - p.x) <= tol_ && std::abs(q.y - p.y) <= tol_ && std::abs(q.z - p.z) <= tol_)
                        return idx;
                }
            }
    const auto idx = static_cast<std::uint32_t>(positions.size());
    positions.push_back(p);
    grid_[key(cx, cy, cz)].push_back(idx);
    return idx;
}

std::uint64_t Welder::key(long long x, long long y, long long z) {
    // Mix the three cell coordinates into one key; collisions only cost a
    // few extra comparisons.
    auto mix = [](std::uint64_t h, std::uint64_t v) {
        h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        return h;
    };
    std::uint64_t h = 0;
    h = mix(h, static_cast<std::uint64_t>(x));
    h = mix(h, static_cast<std::uint64_t>(y));
    h = mix(h, static_cast<std::uint64_t>(z));
    return h;
}

double weldTolerance(const std::vector<Vec3d>& pts) {
    if (pts.empty()) return 1e-9;
    Vec3d lo = pts.front(), hi = pts.front();
    for (const auto& p : pts) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    return std::max(1e-9, 1e-7 * length(hi - lo));
}

EdgeMap buildEdgeMap(const TriMesh& m) {
    EdgeMap edges;
    edges.reserve(m.triangles.size() * 2);
    for (std::size_t t = 0; t < m.triangles.size(); ++t) {
        const auto& tri = m.triangles[t];
        for (int k = 0; k < 3; ++k) {
            const std::uint32_t a = tri[static_cast<std::size_t>(k)], b = tri[static_cast<std::size_t>((k + 1) % 3)];
            if (a == b) continue;
            auto& e = edges[edgeKey(a, b)];
            e.count++;
            e.direction += a < b ? 1 : -1;
            if (e.count <= 2) e.tris[static_cast<std::size_t>(e.count - 1)] = static_cast<std::uint32_t>(t);
        }
    }
    return edges;
}

}  // namespace detail

void weld(TriMesh& m, double tolerance) {
    std::vector<Vec3d> old;
    old.swap(m.positions);
    detail::Welder welder(std::max(tolerance, 1e-12));
    std::vector<std::uint32_t> remap(old.size());
    for (std::size_t i = 0; i < old.size(); ++i) remap[i] = welder.add(old[i], m.positions);
    std::vector<std::array<std::uint32_t, 3>> tris;
    std::vector<std::int32_t> faces;
    std::vector<std::array<double, 2>> uv;
    const bool hasUV = m.cornerUV.size() == m.triangles.size() * 3;
    for (std::size_t t = 0; t < m.triangles.size(); ++t) {
        std::array<std::uint32_t, 3> tri{remap[m.triangles[t][0]], remap[m.triangles[t][1]], remap[m.triangles[t][2]]};
        if (tri[0] == tri[1] || tri[1] == tri[2] || tri[0] == tri[2]) continue;
        tris.push_back(tri);
        faces.push_back(t < m.triangleFace.size() ? m.triangleFace[t] : -1);
        if (hasUV) uv.insert(uv.end(), m.cornerUV.begin() + static_cast<std::ptrdiff_t>(3 * t),
                             m.cornerUV.begin() + static_cast<std::ptrdiff_t>(3 * t + 3));
    }
    m.triangles = std::move(tris);
    m.triangleFace = std::move(faces);
    m.cornerUV = std::move(uv);
}

// ----- From a body -----

namespace {

FaceInfo describeFace(const TopoDS_Face& face, const std::string& name) {
    FaceInfo info;
    info.name = name;
    info.face = face;
    const bool reversed = face.Orientation() == TopAbs_REVERSED;
    auto put = [&](const gp_Ax3& ax) {
        info.origin = {ax.Location().X(), ax.Location().Y(), ax.Location().Z()};
        info.xDir = {ax.XDirection().X(), ax.XDirection().Y(), ax.XDirection().Z()};
        info.normal = {ax.Direction().X(), ax.Direction().Y(), ax.Direction().Z()};
        info.yDir = cross(info.normal, info.xDir);
    };
    try {
        BRepAdaptor_Surface s(face, false);
        switch (s.GetType()) {
            case GeomAbs_Plane: {
                info.kind = SurfaceKind::Plane;
                put(s.Plane().Position());
                if (reversed) {
                    info.normal = -info.normal;
                    info.yDir = cross(info.normal, info.xDir);
                }
                break;
            }
            case GeomAbs_Cylinder:
                info.kind = SurfaceKind::Cylinder;
                put(s.Cylinder().Position());
                info.radius = s.Cylinder().Radius();
                break;
            case GeomAbs_Cone:
                info.kind = SurfaceKind::Cone;
                put(s.Cone().Position());
                info.radius = s.Cone().RefRadius();
                break;
            case GeomAbs_Sphere:
                info.kind = SurfaceKind::Sphere;
                put(s.Sphere().Position());
                info.radius = s.Sphere().Radius();
                break;
            case GeomAbs_Torus:
                info.kind = SurfaceKind::Torus;
                put(s.Torus().Position());
                info.radius = s.Torus().MajorRadius();
                break;
            default: info.kind = SurfaceKind::Other; break;
        }
    } catch (const Standard_Failure&) {
        info.kind = SurfaceKind::Other;
    }
    return info;
}

}  // namespace

namespace {

// A planar face bounded by three straight edges: its corners, counter-
// clockwise around the outward normal.
bool flatTriangle(const TopoDS_Face& face, std::array<gp_Pnt, 3>& corners) {
    TopLoc_Location loc;
    const Handle(Geom_Surface)& s = BRep_Tool::Surface(face, loc);
    const Handle(Geom_Plane) plane = Handle(Geom_Plane)::DownCast(s);
    if (plane.IsNull()) return false;
    int wires = 0;
    for (TopoDS_Iterator it(face); it.More(); it.Next()) ++wires;
    if (wires != 1) return false;
    int n = 0;
    for (BRepTools_WireExplorer ex(BRepTools::OuterWire(face), face); ex.More(); ex.Next()) {
        if (n == 3) return false;
        double first = 0, last = 0;
        TopLoc_Location eloc;
        if (Handle(Geom_Line)::DownCast(BRep_Tool::Curve(ex.Current(), eloc, first, last)).IsNull()) return false;
        corners[static_cast<std::size_t>(n++)] = BRep_Tool::Pnt(ex.CurrentVertex());
    }
    if (n != 3) return false;
    const gp_Vec normal = gp_Vec(corners[0], corners[1]).Crossed(gp_Vec(corners[0], corners[2]));
    if (normal.Magnitude() < 1e-24) return false;
    gp_Dir out = plane->Pln().Axis().Direction();
    out.Transform(loc.Transformation());
    if (face.Orientation() == TopAbs_REVERSED) out.Reverse();
    if (normal.Dot(gp_Vec(out)) < 0) std::swap(corners[1], corners[2]);
    return true;
}

// How the faces get their triangles: reuse what the body already carries
// (no copy, nothing written), or mesh a private copy keeping or dropping
// existing triangulations.
enum class Source { Reuse, Copy, Fresh };

std::optional<TriMesh> meshFaces(const kernel::Body& body, const MeshOptions& options, Source source) {
    kernel::Body copy = body;
    if (source != Source::Reuse) {
        // A private copy, so a body drawn by another thread is not touched.
        try {
            copy.shape = BRepBuilderAPI_Copy(body.shape, true, source == Source::Copy).Shape();
        } catch (const Standard_Failure& e) {
            throw MeshError("Copying body '" + body.id + "' failed: " + e.what());
        }
    }
    ShapeIndex faceMap;
    TopExp::MapShapes(copy.shape, TopAbs_FACE, faceMap);

    struct FaceNodes {
        std::vector<Vec3d> pts;
        std::vector<std::array<double, 2>> uv;
        std::vector<std::array<int, 3>> tris;
    };
    std::vector<FaceNodes> perFace(static_cast<std::size_t>(faceMap.Extent()));
    try {
        // Faces that are single flat triangles (bodies imported from STL)
        // are taken as they are; only the other faces go to the mesher.
        std::vector<char> quick(static_cast<std::size_t>(faceMap.Extent()), 0);
        TopoDS_Compound rest;
        BRep_Builder builder;
        builder.MakeCompound(rest);
        bool anyRest = false;
        for (int i = 1; i <= faceMap.Extent(); ++i) {
            const TopoDS_Face& face = TopoDS::Face(faceMap(i));
            std::array<gp_Pnt, 3> corners;
            if (flatTriangle(face, corners)) {
                quick[static_cast<std::size_t>(i - 1)] = 1;
                FaceNodes& fn = perFace[static_cast<std::size_t>(i - 1)];
                const gp_Pln pln = BRepAdaptor_Surface(face, false).Plane();
                for (const auto& p : corners) {
                    fn.pts.push_back({p.X(), p.Y(), p.Z()});
                    double u = 0, v = 0;
                    ElSLib::Parameters(pln, p, u, v);
                    fn.uv.push_back({u, v});
                }
                fn.tris.push_back({0, 1, 2});
            } else {
                builder.Add(rest, face);
                anyRest = true;
            }
        }
        if (anyRest && source == Source::Reuse) {
            // Reuse only when every other face already has fine enough triangles.
            for (int i = 1; i <= faceMap.Extent(); ++i) {
                if (quick[static_cast<std::size_t>(i - 1)]) continue;
                TopLoc_Location loc;
                const Handle(Poly_Triangulation)& tri = BRep_Tool::Triangulation(TopoDS::Face(faceMap(i)), loc);
                if (tri.IsNull() || tri->NbTriangles() == 0 || tri->Deflection() > options.linearDeflection)
                    return std::nullopt;
            }
        } else if (anyRest) {
            BRepMesh_IncrementalMesh mesher(rest, options.linearDeflection, false, options.angularDeflection, true);
            if (!mesher.IsDone()) throw MeshError("Meshing body '" + body.id + "' failed");
        }
        for (int i = 1; i <= faceMap.Extent(); ++i) {
            if (quick[static_cast<std::size_t>(i - 1)]) continue;
            const TopoDS_Face& face = TopoDS::Face(faceMap(i));
            TopLoc_Location loc;
            const Handle(Poly_Triangulation)& tri = BRep_Tool::Triangulation(face, loc);
            if (tri.IsNull()) {
                const std::string name = static_cast<std::size_t>(i - 1) < body.faceNames.size()
                                             ? body.faceNames[static_cast<std::size_t>(i - 1)]
                                             : std::to_string(i);
                throw MeshError("Face '" + name + "' of body '" + body.id + "' could not be meshed");
            }
            const gp_Trsf trsf = loc.Transformation();
            FaceNodes& fn = perFace[static_cast<std::size_t>(i - 1)];
            const bool hasUV = tri->HasUVNodes();
            for (int n = 1; n <= tri->NbNodes(); ++n) {
                const gp_Pnt p = tri->Node(n).Transformed(trsf);
                fn.pts.push_back({p.X(), p.Y(), p.Z()});
                if (hasUV) {
                    const gp_Pnt2d uv = tri->UVNode(n);
                    fn.uv.push_back({uv.X(), uv.Y()});
                } else {
                    fn.uv.push_back({0.0, 0.0});
                }
            }
            const bool reversed = face.Orientation() == TopAbs_REVERSED;
            for (int t = 1; t <= tri->NbTriangles(); ++t) {
                int a, b, c;
                tri->Triangle(t).Get(a, b, c);
                if (reversed) std::swap(b, c);
                fn.tris.push_back({a - 1, b - 1, c - 1});
            }
        }
    } catch (const Standard_Failure& e) {
        throw MeshError("Meshing body '" + body.id + "' failed: " + e.what());
    }

    std::vector<Vec3d> all;
    for (const auto& fn : perFace) all.insert(all.end(), fn.pts.begin(), fn.pts.end());
    detail::Welder welder(detail::weldTolerance(all));

    TriMesh m;
    m.bodyId = body.id;
    for (int i = 1; i <= faceMap.Extent(); ++i) {
        const auto fi = static_cast<std::size_t>(i - 1);
        m.faces.push_back(describeFace(TopoDS::Face(faceMap(i)), fi < body.faceNames.size() ? body.faceNames[fi] : ""));
        const FaceNodes& fn = perFace[fi];
        std::vector<std::uint32_t> local(fn.pts.size());
        for (std::size_t n = 0; n < fn.pts.size(); ++n) local[n] = welder.add(fn.pts[n], m.positions);
        for (const auto& t : fn.tris) {
            const std::array<std::uint32_t, 3> tri{local[static_cast<std::size_t>(t[0])], local[static_cast<std::size_t>(t[1])],
                                                   local[static_cast<std::size_t>(t[2])]};
            if (tri[0] == tri[1] || tri[1] == tri[2] || tri[0] == tri[2]) continue;  // collapsed by welding
            m.triangles.push_back(tri);
            m.triangleFace.push_back(static_cast<std::int32_t>(fi));
            for (int k = 0; k < 3; ++k) m.cornerUV.push_back(fn.uv[static_cast<std::size_t>(t[static_cast<std::size_t>(k)])]);
        }
    }
    return m;
}

}  // namespace

TriMesh weldedMesh(const kernel::Body& body, const MeshOptions& options) {
    if (body.shape.IsNull()) throw MeshError("Body '" + body.id + "' has no geometry");
    // Faces already meshed finely enough (e.g. bodies made from meshes) are
    // reused rather than meshed again. Should old and new triangles not meet
    // along an edge, everything is meshed afresh.
    std::optional<TriMesh> m = meshFaces(body, options, Source::Reuse);
    if (!m) m = meshFaces(body, options, Source::Copy);
    if (checkMesh(*m).openEdges > 0) {
        std::optional<TriMesh> fresh = meshFaces(body, options, Source::Fresh);
        if (checkMesh(*fresh).openEdges < checkMesh(*m).openEdges) m = std::move(fresh);
    }
    return std::move(*m);
}

TriMesh fromKernelMesh(const kernel::Mesh& km) {
    TriMesh m;
    for (std::size_t i = 0; i + 2 < km.positions.size(); i += 3)
        m.positions.push_back({km.positions[i], km.positions[i + 1], km.positions[i + 2]});
    for (std::size_t i = 0; i + 2 < km.indices.size(); i += 3) {
        m.triangles.push_back({km.indices[i], km.indices[i + 1], km.indices[i + 2]});
        m.triangleFace.push_back(-1);
    }
    return m;
}

kernel::Mesh toKernelMesh(const TriMesh& m) {
    kernel::Mesh km;
    km.positions.reserve(m.positions.size() * 3);
    for (const auto& p : m.positions)
        km.positions.insert(km.positions.end(), {static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
    std::vector<Vec3d> normals(m.positions.size());
    for (const auto& t : m.triangles) {
        const Vec3d n = cross(m.positions[t[1]] - m.positions[t[0]], m.positions[t[2]] - m.positions[t[0]]);
        for (auto v : t) normals[v] += n;
        km.indices.insert(km.indices.end(), {t[0], t[1], t[2]});
    }
    km.normals.reserve(normals.size() * 3);
    for (auto n : normals) {
        n = normalized(n);
        km.normals.insert(km.normals.end(), {static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z)});
    }
    return km;
}

// ----- Measurements -----

double signedVolume(const TriMesh& m) {
    double v = 0;
    for (const auto& t : m.triangles)
        v += dot(m.positions[t[0]], cross(m.positions[t[1]], m.positions[t[2]]));
    return v / 6.0;
}

double surfaceArea(const TriMesh& m) {
    double a = 0;
    for (const auto& t : m.triangles)
        a += length(cross(m.positions[t[1]] - m.positions[t[0]], m.positions[t[2]] - m.positions[t[0]]));
    return a / 2.0;
}

std::pair<Vec3d, Vec3d> bounds(const TriMesh& m) {
    if (m.positions.empty()) return {};
    Vec3d lo = m.positions.front(), hi = lo;
    for (const auto& p : m.positions) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    return {lo, hi};
}

Vec3d triangleNormal(const TriMesh& m, std::size_t t) {
    const auto& tri = m.triangles[t];
    return normalized(cross(m.positions[tri[1]] - m.positions[tri[0]], m.positions[tri[2]] - m.positions[tri[0]]));
}

MeshCheck checkMesh(const TriMesh& m) {
    MeshCheck c;
    c.triangles = m.triangles.size();
    c.vertices = m.positions.size();
    const auto [lo, hi] = bounds(m);
    const double diag = length(hi - lo);
    const double areaEps = 1e-14 * diag * diag;
    for (const auto& t : m.triangles) {
        if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2] ||
            length(cross(m.positions[t[1]] - m.positions[t[0]], m.positions[t[2]] - m.positions[t[0]])) <= areaEps)
            ++c.degenerateTriangles;
    }
    const auto edges = detail::buildEdgeMap(m);
    for (const auto& [k, e] : edges) {
        if (e.count == 1) ++c.openEdges;
        else if (e.count > 2) ++c.nonManifoldEdges;
        else if (e.direction != 0) ++c.misorientedEdges;
    }
    // Connected pieces, by triangles sharing vertices.
    std::vector<std::uint32_t> parent(m.positions.size());
    std::iota(parent.begin(), parent.end(), 0u);
    auto find = [&](std::uint32_t x) {
        while (parent[x] != x) x = parent[x] = parent[parent[x]];
        return x;
    };
    std::vector<char> used(m.positions.size(), 0);
    for (const auto& t : m.triangles) {
        for (auto v : t) used[v] = 1;
        parent[find(t[1])] = find(t[0]);
        parent[find(t[2])] = find(t[0]);
    }
    for (std::uint32_t v = 0; v < parent.size(); ++v)
        if (used[v] && find(v) == v) ++c.components;

    c.volume = signedVolume(m);
    c.area = surfaceArea(m);
    c.manifold = !m.triangles.empty() && c.openEdges == 0 && c.nonManifoldEdges == 0;
    c.closed = c.manifold;
    c.oriented = c.manifold && c.misorientedEdges == 0 && c.volume > 0;
    return c;
}

std::string describe(const MeshCheck& c) {
    std::ostringstream os;
    os.setf(std::ios::fixed);
    os.precision(1);
    if (c.ok()) {
        os << "closed, " << c.triangles << " triangles, " << c.volume << " mm^3";
        if (c.components > 1) os << ", " << c.components << " pieces";
        return os.str();
    }
    std::vector<std::string> issues;
    if (c.triangles == 0) issues.push_back("no triangles");
    if (c.openEdges) issues.push_back(std::to_string(c.openEdges) + " open edges");
    if (c.nonManifoldEdges) issues.push_back(std::to_string(c.nonManifoldEdges) + " edges shared by more than two triangles");
    if (c.misorientedEdges) issues.push_back(std::to_string(c.misorientedEdges) + " edges between triangles facing opposite ways");
    if (c.manifold && c.misorientedEdges == 0 && c.volume <= 0) issues.push_back("inside out (negative volume)");
    for (std::size_t i = 0; i < issues.size(); ++i) os << (i ? ", " : "") << issues[i];
    return os.str();
}

void flip(TriMesh& m) {
    for (std::size_t t = 0; t < m.triangles.size(); ++t) {
        std::swap(m.triangles[t][1], m.triangles[t][2]);
        if (m.cornerUV.size() == m.triangles.size() * 3) std::swap(m.cornerUV[3 * t + 1], m.cornerUV[3 * t + 2]);
    }
}

// ----- STL -----

namespace {

void putFloat(char*& p, double v) {
    const float f = static_cast<float>(v);
    std::memcpy(p, &f, 4);
    p += 4;
}

}  // namespace

void writeBinaryStl(const TriMesh& m, std::ostream& out, const std::vector<Rgba>* colors) {
    char header[80] = {};
    const char* title = colors ? "Niveleer binary STL, COLOR per triangle (15-bit, bit 15 = valid)" : "Niveleer binary STL";
    std::memcpy(header, title, std::min<std::size_t>(std::strlen(title), sizeof header));
    out.write(header, sizeof header);
    const auto n = static_cast<std::uint32_t>(m.triangles.size());
    out.write(reinterpret_cast<const char*>(&n), 4);
    std::vector<char> buf(static_cast<std::size_t>(n) * 50);
    char* p = buf.data();
    for (std::size_t t = 0; t < m.triangles.size(); ++t) {
        const Vec3d nrm = triangleNormal(m, t);
        putFloat(p, nrm.x);
        putFloat(p, nrm.y);
        putFloat(p, nrm.z);
        for (auto v : m.triangles[t]) {
            putFloat(p, m.positions[v].x);
            putFloat(p, m.positions[v].y);
            putFloat(p, m.positions[v].z);
        }
        std::uint16_t attr = 0;
        if (colors && t < colors->size()) {
            const Rgba& c = (*colors)[t];
            attr = static_cast<std::uint16_t>(0x8000u | ((c.r >> 3u) << 10u) | ((c.g >> 3u) << 5u) | (c.b >> 3u));
        }
        std::memcpy(p, &attr, 2);
        p += 2;
    }
    out.write(buf.data(), static_cast<std::streamsize>(buf.size()));
    if (!out) throw MeshError("Writing the STL file failed");
}

void writeBinaryStl(const TriMesh& m, const std::string& path, const std::vector<Rgba>* colors) {
    std::ofstream out(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
    if (!out) throw MeshError("Cannot write '" + path + "'");
    writeBinaryStl(m, out, colors);
}

TriMesh readStl(const std::string& path) {
    std::ifstream in(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
    if (!in) throw MeshError("Cannot read '" + path + "'");
    std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    TriMesh m;
    std::uint32_t n = 0;
    if (data.size() >= 84) std::memcpy(&n, data.data() + 80, 4);
    if (data.size() >= 84 && data.size() == 84 + static_cast<std::size_t>(n) * 50) {
        const char* p = data.data() + 84;
        for (std::uint32_t t = 0; t < n; ++t, p += 50) {
            std::array<std::uint32_t, 3> tri{};
            for (int k = 0; k < 3; ++k) {
                float xyz[3];
                std::memcpy(xyz, p + 12 + 12 * k, 12);
                tri[static_cast<std::size_t>(k)] = static_cast<std::uint32_t>(m.positions.size());
                m.positions.push_back({xyz[0], xyz[1], xyz[2]});
            }
            m.triangles.push_back(tri);
            m.triangleFace.push_back(-1);
        }
    } else {
        std::istringstream is(data);
        std::string word;
        std::vector<Vec3d> corner;
        while (is >> word) {
            if (word != "vertex") continue;
            Vec3d v;
            is >> v.x >> v.y >> v.z;
            corner.push_back(v);
            if (corner.size() == 3) {
                const auto base = static_cast<std::uint32_t>(m.positions.size());
                m.positions.insert(m.positions.end(), corner.begin(), corner.end());
                m.triangles.push_back({base, base + 1, base + 2});
                m.triangleFace.push_back(-1);
                corner.clear();
            }
        }
        if (m.triangles.empty()) throw MeshError("'" + path + "' is not a readable STL file");
    }
    weld(m, detail::weldTolerance(m.positions) * 0.01);
    return m;
}

}  // namespace modeler::mesh
