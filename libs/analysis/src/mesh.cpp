// Analysis mesh: tessellation with face ids, refinement, adjacency, BVH.
// SPDX-License-Identifier: MIT
#include "modeler/analysis/mesh.h"

#include "geometry.h"

#include <BRepBndLib.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Poly_Triangulation.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace modeler::analysis {

using namespace detail;

namespace {

// Merges vertices closer than `tol` with a hash grid.
class Welder {
public:
    explicit Welder(double tol) : tol_(tol), cell_(2 * tol) {}

    std::uint32_t add(const gp_Pnt& p, std::vector<double>& positions) {
        const long long cx = cellOf(p.X()), cy = cellOf(p.Y()), cz = cellOf(p.Z());
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    auto it = grid_.find(key(cx + dx, cy + dy, cz + dz));
                    if (it == grid_.end()) continue;
                    for (std::uint32_t idx : it->second) {
                        const double* q = &positions[3 * static_cast<std::size_t>(idx)];
                        if (std::abs(q[0] - p.X()) <= tol_ && std::abs(q[1] - p.Y()) <= tol_ &&
                            std::abs(q[2] - p.Z()) <= tol_)
                            return idx;
                    }
                }
        const auto idx = static_cast<std::uint32_t>(positions.size() / 3);
        positions.insert(positions.end(), {p.X(), p.Y(), p.Z()});
        grid_[key(cx, cy, cz)].push_back(idx);
        return idx;
    }

private:
    long long cellOf(double v) const { return static_cast<long long>(std::floor(v / cell_)); }
    static std::uint64_t key(long long x, long long y, long long z) {
        return static_cast<std::uint64_t>(x * 73856093LL) ^ static_cast<std::uint64_t>(y * 19349663LL) ^
               static_cast<std::uint64_t>(z * 83492791LL);
    }
    double tol_, cell_;
    // Collisions of the hash only cost a few extra comparisons.
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> grid_;
};

std::uint64_t edgeKey(std::uint32_t a, std::uint32_t b) {
    if (a > b) std::swap(a, b);
    return (static_cast<std::uint64_t>(a) << 32) | b;
}

double edgeLength2(const std::vector<double>& p, std::uint32_t a, std::uint32_t b) {
    const double dx = p[3 * std::size_t(a)] - p[3 * std::size_t(b)];
    const double dy = p[3 * std::size_t(a) + 1] - p[3 * std::size_t(b) + 1];
    const double dz = p[3 * std::size_t(a) + 2] - p[3 * std::size_t(b) + 2];
    return dx * dx + dy * dy + dz * dz;
}

// Splits every edge longer than maxEdge at its midpoint, in rounds. Edges are
// shared between triangles, so both sides of an edge split the same way and
// the mesh stays free of cracks. A triangle with one, two or three split edges
// becomes two, three or four triangles.
void refine(AnalysisMesh& m, double maxEdge, std::size_t maxTriangles) {
    const double max2 = maxEdge * maxEdge;
    for (int round = 0; round < 16; ++round) {
        std::unordered_map<std::uint64_t, std::uint32_t> mids;
        const std::size_t nt = m.triangleCount();
        for (std::size_t t = 0; t < nt; ++t)
            for (int k = 0; k < 3; ++k) {
                const std::uint32_t a = m.indices[3 * t + std::size_t(k)], b = m.indices[3 * t + std::size_t((k + 1) % 3)];
                if (edgeLength2(m.positions, a, b) > max2) mids.emplace(edgeKey(a, b), 0);
            }
        if (mids.empty()) return;
        // Estimate the growth: each split edge adds about two triangles.
        if (nt + 2 * mids.size() > maxTriangles) return;
        for (auto& [k, idx] : mids) {
            const auto a = static_cast<std::uint32_t>(k >> 32), b = static_cast<std::uint32_t>(k & 0xffffffffu);
            idx = static_cast<std::uint32_t>(m.positions.size() / 3);
            for (int c = 0; c < 3; ++c)
                m.positions.push_back(0.5 * (m.positions[3 * std::size_t(a) + std::size_t(c)] +
                                             m.positions[3 * std::size_t(b) + std::size_t(c)]));
        }
        std::vector<std::uint32_t> idx;
        std::vector<std::uint32_t> faces;
        idx.reserve(m.indices.size() * 2);
        faces.reserve(m.triangleFace.size() * 2);
        auto emit = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t f) {
            idx.insert(idx.end(), {a, b, c});
            faces.push_back(f);
        };
        for (std::size_t t = 0; t < nt; ++t) {
            const std::uint32_t v[3] = {m.indices[3 * t], m.indices[3 * t + 1], m.indices[3 * t + 2]};
            const std::uint32_t f = m.triangleFace[t];
            std::int64_t mid[3];
            int splits = 0;
            for (int k = 0; k < 3; ++k) {
                auto it = mids.find(edgeKey(v[k], v[(k + 1) % 3]));
                mid[k] = it == mids.end() ? -1 : static_cast<std::int64_t>(it->second);
                splits += mid[k] >= 0;
            }
            if (splits == 0) {
                emit(v[0], v[1], v[2], f);
            } else if (splits == 3) {
                const auto m0 = std::uint32_t(mid[0]), m1 = std::uint32_t(mid[1]), m2 = std::uint32_t(mid[2]);
                emit(v[0], m0, m2, f);
                emit(m0, v[1], m1, f);
                emit(m2, m1, v[2], f);
                emit(m0, m1, m2, f);
            } else if (splits == 1) {
                int k = mid[0] >= 0 ? 0 : (mid[1] >= 0 ? 1 : 2);
                const std::uint32_t a = v[k], b = v[(k + 1) % 3], c = v[(k + 2) % 3], mm = std::uint32_t(mid[k]);
                emit(a, mm, c, f);
                emit(mm, b, c, f);
            } else {
                // Two split edges: the unsplit one is k; cut the corner opposite to it off first.
                int k = mid[0] < 0 ? 0 : (mid[1] < 0 ? 1 : 2);
                const std::uint32_t a = v[k], b = v[(k + 1) % 3], c = v[(k + 2) % 3];
                const auto mbc = std::uint32_t(mid[(k + 1) % 3]), mca = std::uint32_t(mid[(k + 2) % 3]);
                emit(mca, mbc, c, f);
                // Split the quad a-b-mbc-mca along its shorter diagonal.
                if (edgeLength2(m.positions, a, mbc) < edgeLength2(m.positions, b, mca)) {
                    emit(a, b, mbc, f);
                    emit(a, mbc, mca, f);
                } else {
                    emit(a, b, mca, f);
                    emit(b, mbc, mca, f);
                }
            }
        }
        m.indices = std::move(idx);
        m.triangleFace = std::move(faces);
    }
}

}  // namespace

Vec3 AnalysisMesh::centroid(std::size_t tri) const {
    return (corner(tri, 0) + corner(tri, 1) + corner(tri, 2)) * (1.0 / 3.0);
}

double AnalysisMesh::area() const {
    double a = 0;
    for (double t : triangleAreas) a += t;
    return a;
}

void AnalysisMesh::updateDerived() {
    const std::size_t nt = triangleCount();
    triangleNormals.assign(3 * nt, 0.0);
    triangleAreas.assign(nt, 0.0);
    for (std::size_t t = 0; t < nt; ++t) {
        const Vec3 n = cross(corner(t, 1) - corner(t, 0), corner(t, 2) - corner(t, 0));
        const double l = length(n);
        triangleAreas[t] = l / 2;
        if (l > 0) {
            triangleNormals[3 * t] = n.x / l;
            triangleNormals[3 * t + 1] = n.y / l;
            triangleNormals[3 * t + 2] = n.z / l;
        }
    }
    // Edge -> the triangles on it; an edge with exactly two is manifold.
    neighbors.assign(3 * nt, -1);
    std::unordered_map<std::uint64_t, std::int64_t> firstOn;  // edge -> 3*tri+k, or -2 when used up
    firstOn.reserve(3 * nt);
    for (std::size_t t = 0; t < nt; ++t)
        for (int k = 0; k < 3; ++k) {
            const std::uint64_t key = edgeKey(indices[3 * t + std::size_t(k)], indices[3 * t + std::size_t((k + 1) % 3)]);
            auto [it, fresh] = firstOn.emplace(key, static_cast<std::int64_t>(3 * t + std::size_t(k)));
            if (fresh) continue;
            if (it->second >= 0) {
                const auto other = static_cast<std::size_t>(it->second);
                neighbors[other] = static_cast<std::int32_t>(t);
                neighbors[3 * t + std::size_t(k)] = static_cast<std::int32_t>(other / 3);
                it->second = -2;
            } else if (it->second == -2) {
                // Third triangle on an edge: not manifold, cut all links there.
                it->second = -3;
            }
        }
    // Undo links across non-manifold edges.
    for (std::size_t t = 0; t < nt; ++t)
        for (int k = 0; k < 3; ++k) {
            const std::uint64_t key = edgeKey(indices[3 * t + std::size_t(k)], indices[3 * t + std::size_t((k + 1) % 3)]);
            if (firstOn[key] == -3) neighbors[3 * t + std::size_t(k)] = -1;
        }
}

AnalysisMesh AnalysisMesh::transformed(const gp_Trsf& trsf) const {
    AnalysisMesh m = *this;
    for (std::size_t i = 0; i < vertexCount(); ++i) {
        gp_Pnt p(positions[3 * i], positions[3 * i + 1], positions[3 * i + 2]);
        p.Transform(trsf);
        m.positions[3 * i] = p.X();
        m.positions[3 * i + 1] = p.Y();
        m.positions[3 * i + 2] = p.Z();
    }
    for (std::size_t t = 0; t < triangleCount(); ++t) {
        gp_Vec n(triangleNormals[3 * t], triangleNormals[3 * t + 1], triangleNormals[3 * t + 2]);
        n.Transform(trsf);
        m.triangleNormals[3 * t] = n.X();
        m.triangleNormals[3 * t + 1] = n.Y();
        m.triangleNormals[3 * t + 2] = n.Z();
    }
    return m;
}

AnalysisMesh buildAnalysisMesh(const kernel::Body& body, const MeshOptions& options) {
    if (body.shape.IsNull()) throw kernel::KernelError("The body has no geometry");
    try {
        Bnd_Box box;
        BRepBndLib::Add(body.shape, box);
        if (box.IsVoid()) throw kernel::KernelError("The body has no geometry");
        const double diag = std::sqrt(box.SquareExtent());
        const double lin = options.linearDeflection > 0 ? options.linearDeflection
                                                       : std::clamp(diag * 5e-4, 0.005, 0.05);
        BRepMesh_IncrementalMesh mesher(body.shape, lin, false, options.angularDeflection, true);
        if (!mesher.IsDone()) throw kernel::KernelError("Meshing failed");

        AnalysisMesh m;
        m.faceNames = body.faceNames;
        ShapeMap faces;
        TopExp::MapShapes(body.shape, TopAbs_FACE, faces);
        if (m.faceNames.size() < static_cast<std::size_t>(faces.Extent()))
            for (int i = static_cast<int>(m.faceNames.size()) + 1; i <= faces.Extent(); ++i)
                m.faceNames.push_back("face" + std::to_string(i));
        Welder welder(1e-5 * std::max(1.0, diag / 100));
        std::vector<std::uint32_t> local;
        for (int fi = 1; fi <= faces.Extent(); ++fi) {
            const TopoDS_Face& face = TopoDS::Face(faces(fi));
            TopLoc_Location loc;
            const auto& tri = BRep_Tool::Triangulation(face, loc);
            if (tri.IsNull()) throw kernel::KernelError("Face '" + m.faceNames[std::size_t(fi - 1)] + "' could not be meshed");
            const gp_Trsf trsf = loc.Transformation();
            local.assign(static_cast<std::size_t>(tri->NbNodes()) + 1, 0);
            for (int i = 1; i <= tri->NbNodes(); ++i)
                local[static_cast<std::size_t>(i)] = welder.add(tri->Node(i).Transformed(trsf), m.positions);
            const bool reversed = face.Orientation() == TopAbs_REVERSED;
            for (int i = 1; i <= tri->NbTriangles(); ++i) {
                int n1, n2, n3;
                tri->Triangle(i).Get(n1, n2, n3);
                if (reversed) std::swap(n2, n3);
                const std::uint32_t a = local[std::size_t(n1)], b = local[std::size_t(n2)], c = local[std::size_t(n3)];
                if (a == b || b == c || a == c) continue;
                m.indices.insert(m.indices.end(), {a, b, c});
                m.triangleFace.push_back(static_cast<std::uint32_t>(fi - 1));
            }
        }
        m.coarseVertexCount = m.vertexCount();

        double area = 0;
        for (std::size_t t = 0; t < m.triangleCount(); ++t)
            area += length(cross(m.corner(t, 1) - m.corner(t, 0), m.corner(t, 2) - m.corner(t, 0))) / 2;
        double maxEdge = options.maxEdgeLength > 0 ? options.maxEdgeLength : std::clamp(diag / 100, 0.5, 5.0);
        // Keep within the triangle budget: an equilateral-ish triangle of edge
        // L covers about L^2 / 2.
        const double budgetEdge = std::sqrt(2.0 * area / static_cast<double>(std::max<std::size_t>(options.maxTriangles, 1000)));
        maxEdge = std::max(maxEdge, budgetEdge);
        refine(m, maxEdge, options.maxTriangles);
        m.updateDerived();
        return m;
    } catch (const kernel::KernelError&) {
        throw;
    } catch (const Standard_Failure& e) {
        throw kernel::KernelError(std::string("Meshing failed: ") + e.what());
    }
}

// ----- BVH -----

namespace {

constexpr int kLeafSize = 4;
constexpr int kBins = 12;

struct Box3 {
    float lo[3] = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                   std::numeric_limits<float>::max()};
    float hi[3] = {-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(),
                   -std::numeric_limits<float>::max()};
    void grow(const float* b) {
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], b[k]);
            hi[k] = std::max(hi[k], b[3 + k]);
        }
    }
    void merge(const Box3& o) {
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], o.lo[k]);
            hi[k] = std::max(hi[k], o.hi[k]);
        }
    }
    float area() const {
        const float dx = hi[0] - lo[0], dy = hi[1] - lo[1], dz = hi[2] - lo[2];
        if (dx < 0) return 0;
        return 2 * (dx * dy + dy * dz + dz * dx);
    }
};

// Slab test; returns the entry distance or +inf.
double rayBox(const std::array<float, 3>& lo, const std::array<float, 3>& hi, const double* o, const double* inv,
              double tmin, double tmax) {
    for (int k = 0; k < 3; ++k) {
        // Pad by a float ulp-ish margin so triangles on the box face are not missed.
        const double pad = 1e-6 * (1.0 + std::abs(static_cast<double>(lo[k])) + std::abs(static_cast<double>(hi[k])));
        double t0 = (lo[k] - pad - o[k]) * inv[k];
        double t1 = (hi[k] + pad - o[k]) * inv[k];
        if (t0 > t1) std::swap(t0, t1);
        if (std::isnan(t0) || std::isnan(t1)) {
            // Ray parallel to the slab and on its plane.
            if (o[k] < lo[k] - pad || o[k] > hi[k] + pad) return std::numeric_limits<double>::infinity();
            continue;
        }
        tmin = std::max(tmin, t0);
        tmax = std::min(tmax, t1);
        if (tmin > tmax) return std::numeric_limits<double>::infinity();
    }
    return tmin;
}

double boxDistance2(const std::array<float, 3>& lo, const std::array<float, 3>& hi, const Vec3& p) {
    const double q[3] = {p.x, p.y, p.z};
    double d2 = 0;
    for (int k = 0; k < 3; ++k) {
        double d = 0;
        if (q[k] < lo[k]) d = lo[k] - q[k];
        else if (q[k] > hi[k]) d = q[k] - hi[k];
        d2 += d * d;
    }
    return d2;
}

// Closest point on triangle abc to p (Ericson, Real-Time Collision Detection, 5.1.5).
Vec3 closestOnTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c) {
    const Vec3 ab = b - a, ac = c - a, ap = p - a;
    const double d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    const Vec3 bp = p - b;
    const double d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    const Vec3 cp = p - c;
    const double d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const double denom = 1.0 / (va + vb + vc);
    return a + ab * (vb * denom) + ac * (vc * denom);
}

}  // namespace

Bvh::Bvh(const AnalysisMesh& mesh) : mesh_(&mesh) {
    const auto nt = static_cast<std::uint32_t>(mesh.triangleCount());
    if (nt == 0) return;
    std::vector<std::array<float, 3>> centers(nt);
    std::vector<std::array<float, 6>> boxes(nt);
    order_.resize(nt);
    for (std::uint32_t t = 0; t < nt; ++t) {
        order_[t] = t;
        std::array<float, 6> b{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                               std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(),
                               -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
        for (int k = 0; k < 3; ++k) {
            const Vec3 p = mesh.corner(t, k);
            const float c[3] = {static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
            for (int j = 0; j < 3; ++j) {
                b[std::size_t(j)] = std::min(b[std::size_t(j)], c[j]);
                b[std::size_t(3 + j)] = std::max(b[std::size_t(3 + j)], c[j]);
            }
        }
        boxes[t] = b;
        for (int j = 0; j < 3; ++j) centers[t][std::size_t(j)] = 0.5f * (b[std::size_t(j)] + b[std::size_t(3 + j)]);
    }
    nodes_.reserve(2 * nt / kLeafSize + 1);
    build(0, nt, centers, boxes, 0);
}

std::uint32_t Bvh::build(std::uint32_t begin, std::uint32_t end, std::vector<std::array<float, 3>>& centers,
                         std::vector<std::array<float, 6>>& boxes, int depth) {
    const auto index = static_cast<std::uint32_t>(nodes_.size());
    nodes_.push_back({});
    Box3 bounds, cbounds;
    for (std::uint32_t i = begin; i < end; ++i) {
        bounds.grow(boxes[order_[i]].data());
        const float* c = centers[order_[i]].data();
        const float cc[6] = {c[0], c[1], c[2], c[0], c[1], c[2]};
        cbounds.grow(cc);
    }
    for (int k = 0; k < 3; ++k) {
        nodes_[index].lo[std::size_t(k)] = bounds.lo[k];
        nodes_[index].hi[std::size_t(k)] = bounds.hi[k];
    }
    const std::uint32_t count = end - begin;
    if (count <= kLeafSize || depth > 60) {
        nodes_[index].first = begin;
        nodes_[index].count = count;
        return index;
    }
    // Binned SAH over the axis with the largest centroid spread.
    int axis = 0;
    float spread = cbounds.hi[0] - cbounds.lo[0];
    for (int k = 1; k < 3; ++k)
        if (cbounds.hi[k] - cbounds.lo[k] > spread) axis = k, spread = cbounds.hi[k] - cbounds.lo[k];
    std::uint32_t mid = begin + count / 2;
    if (spread <= 0) {
        // All centres coincide: split by order.
    } else {
        Box3 binBox[kBins];
        std::uint32_t binCount[kBins] = {};
        const float scale = kBins / spread;
        auto binOf = [&](std::uint32_t t) {
            int b = static_cast<int>((centers[t][std::size_t(axis)] - cbounds.lo[axis]) * scale);
            return std::clamp(b, 0, kBins - 1);
        };
        for (std::uint32_t i = begin; i < end; ++i) {
            const int b = binOf(order_[i]);
            binBox[b].grow(boxes[order_[i]].data());
            ++binCount[b];
        }
        float leftArea[kBins - 1], rightArea[kBins - 1];
        std::uint32_t leftCount[kBins - 1], rightCount[kBins - 1];
        Box3 acc;
        std::uint32_t n = 0;
        for (int i = 0; i < kBins - 1; ++i) {
            if (binCount[i]) acc.merge(binBox[i]);
            n += binCount[i];
            leftCount[i] = n;
            leftArea[i] = acc.area();
        }
        acc = Box3{};
        n = 0;
        for (int i = kBins - 1; i > 0; --i) {
            if (binCount[i]) acc.merge(binBox[i]);
            n += binCount[i];
            rightCount[i - 1] = n;
            rightArea[i - 1] = acc.area();
        }
        int best = -1;
        float bestCost = std::numeric_limits<float>::max();
        for (int i = 0; i < kBins - 1; ++i) {
            if (leftCount[i] == 0 || rightCount[i] == 0) continue;
            const float cost = leftArea[i] * static_cast<float>(leftCount[i]) + rightArea[i] * static_cast<float>(rightCount[i]);
            if (cost < bestCost) bestCost = cost, best = i;
        }
        if (best >= 0) {
            auto it = std::partition(order_.begin() + begin, order_.begin() + end,
                                     [&](std::uint32_t t) { return binOf(t) <= best; });
            mid = static_cast<std::uint32_t>(it - order_.begin());
        }
        if (mid == begin || mid == end) {
            mid = begin + count / 2;
            std::nth_element(order_.begin() + begin, order_.begin() + mid, order_.begin() + end,
                             [&](std::uint32_t a, std::uint32_t b) {
                                 return centers[a][std::size_t(axis)] < centers[b][std::size_t(axis)];
                             });
        }
    }
    build(begin, mid, centers, boxes, depth + 1);  // left child is index + 1
    const std::uint32_t right = build(mid, end, centers, boxes, depth + 1);
    nodes_[index].first = right;
    nodes_[index].count = 0;
    return index;
}

std::optional<RayHit> Bvh::raycast(const Vec3& origin, const Vec3& dir, double minDistance, double maxDistance,
                                   std::int64_t skip) const {
    if (nodes_.empty()) return std::nullopt;
    const double o[3] = {origin.x, origin.y, origin.z};
    const double inv[3] = {1.0 / dir.x, 1.0 / dir.y, 1.0 / dir.z};
    std::optional<RayHit> best;
    double tBest = maxDistance;
    std::uint32_t stack[128];
    int sp = 0;
    stack[sp++] = 0;
    while (sp > 0) {
        const Node& node = nodes_[stack[--sp]];
        if (rayBox(node.lo, node.hi, o, inv, minDistance, tBest) == std::numeric_limits<double>::infinity()) continue;
        if (node.count > 0) {
            for (std::uint32_t i = node.first; i < node.first + node.count; ++i) {
                const std::uint32_t t = order_[i];
                if (static_cast<std::int64_t>(t) == skip) continue;
                // Möller–Trumbore.
                const Vec3 a = mesh_->corner(t, 0), b = mesh_->corner(t, 1), c = mesh_->corner(t, 2);
                const Vec3 e1 = b - a, e2 = c - a;
                const Vec3 pv = cross(dir, e2);
                const double det = dot(e1, pv);
                if (std::abs(det) < 1e-18) continue;
                const double invDet = 1.0 / det;
                const Vec3 tv = origin - a;
                const double u = dot(tv, pv) * invDet;
                if (u < -1e-9 || u > 1 + 1e-9) continue;
                const Vec3 qv = cross(tv, e1);
                const double v = dot(dir, qv) * invDet;
                if (v < -1e-9 || u + v > 1 + 1e-9) continue;
                const double tt = dot(e2, qv) * invDet;
                if (tt <= minDistance || tt >= tBest) continue;
                tBest = tt;
                best = RayHit{tt, t, origin + dir * tt};
            }
        } else {
            const std::uint32_t left = static_cast<std::uint32_t>(&node - nodes_.data()) + 1;
            if (sp + 2 > 128) continue;  // pathological depth; skip
            stack[sp++] = node.first;
            stack[sp++] = left;
        }
    }
    return best;
}

std::optional<NearestPoint> Bvh::nearest(const Vec3& p, double maxDistance) const {
    if (nodes_.empty()) return std::nullopt;
    std::optional<NearestPoint> best;
    double best2 = maxDistance >= 1e150 ? std::numeric_limits<double>::infinity() : maxDistance * maxDistance;
    std::uint32_t stack[128];
    int sp = 0;
    stack[sp++] = 0;
    while (sp > 0) {
        const Node& node = nodes_[stack[--sp]];
        if (boxDistance2(node.lo, node.hi, p) > best2) continue;
        if (node.count > 0) {
            for (std::uint32_t i = node.first; i < node.first + node.count; ++i) {
                const std::uint32_t t = order_[i];
                const Vec3 q = closestOnTriangle(p, mesh_->corner(t, 0), mesh_->corner(t, 1), mesh_->corner(t, 2));
                const double d2 = dot(q - p, q - p);
                if (d2 < best2) {
                    best2 = d2;
                    best = NearestPoint{std::sqrt(d2), t, q};
                }
            }
        } else {
            const std::uint32_t left = static_cast<std::uint32_t>(&node - nodes_.data()) + 1;
            if (sp + 2 > 128) continue;
            const double dl = boxDistance2(nodes_[left].lo, nodes_[left].hi, p);
            const double dr = boxDistance2(nodes_[node.first].lo, nodes_[node.first].hi, p);
            // Visit the nearer child first (pushed last).
            if (dl < dr) {
                stack[sp++] = node.first;
                stack[sp++] = left;
            } else {
                stack[sp++] = left;
                stack[sp++] = node.first;
            }
        }
    }
    return best;
}

}  // namespace modeler::analysis
