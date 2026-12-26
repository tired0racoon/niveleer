// Split with connectors. The cut is made on the B-rep (kernel::splitByPlane);
// the meshes of the parts are only used to find where connectors fit: inside
// the cut face, away from its edges, and with enough material on both sides.
// SPDX-License-Identifier: MIT
#include "modeler/mesh/connectors.h"

#include "internal.h"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <Standard_Failure.hxx>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <sstream>
#include <unordered_map>

namespace modeler::mesh {

ConnectorKind connectorKindFromString(const std::string& s) {
    if (s == "none") return ConnectorKind::None;
    if (s == "pins" || s == "pin") return ConnectorKind::Pins;
    if (s == "dovetail" || s == "key") return ConnectorKind::Dovetail;
    throw MeshError("Unknown connector '" + s + "' (use pins, dovetail or none)");
}

const char* toString(ConnectorKind k) {
    switch (k) {
        case ConnectorKind::None: return "none";
        case ConnectorKind::Pins: return "pins";
        case ConnectorKind::Dovetail: return "dovetail";
    }
    return "none";
}

namespace {

std::string baseName(const std::string& n) {
    const auto pos = n.rfind('#');
    if (pos == std::string::npos || pos + 1 == n.size()) return n;
    for (std::size_t i = pos + 1; i < n.size(); ++i)
        if (n[i] < '0' || n[i] > '9') return n;
    return n.substr(0, pos);
}

struct V2 {
    double x = 0, y = 0;
};

double cross2(const V2& a, const V2& b, const V2& c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }

double segDist2(const V2& p, const V2& a, const V2& b) {
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double l2 = dx * dx + dy * dy;
    const double t = l2 > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / l2, 0.0, 1.0) : 0.0;
    return std::hypot(p.x - (a.x + dx * t), p.y - (a.y + dy * t));
}

// Distance along a ray to the first triangle hit beyond `minT`; infinity when none.
double rayHit(const TriMesh& m, const Vec3d& o, const Vec3d& d, double minT) {
    double best = std::numeric_limits<double>::infinity();
    for (const auto& t : m.triangles) {
        const Vec3d& a = m.positions[t[0]];
        const Vec3d e1 = m.positions[t[1]] - a, e2 = m.positions[t[2]] - a;
        const Vec3d p = cross(d, e2);
        const double det = dot(e1, p);
        if (std::abs(det) < 1e-14) continue;
        const double inv = 1.0 / det;
        const Vec3d s = o - a;
        const double u = dot(s, p) * inv;
        if (u < -1e-9 || u > 1 + 1e-9) continue;
        const Vec3d q = cross(s, e1);
        const double v = dot(d, q) * inv;
        if (v < -1e-9 || u + v > 1 + 1e-9) continue;
        const double dist = dot(e2, q) * inv;
        if (dist > minT && dist < best) best = dist;
    }
    return best;
}

// One planar region of the cut, in 2D coordinates of the cut plane.
struct CutRegion {
    std::vector<std::array<V2, 3>> tris;
    std::vector<std::pair<V2, V2>> boundary;
    V2 lo{1e300, 1e300}, hi{-1e300, -1e300};
    double area = 0;
    V2 centroid;

    bool inside(const V2& p) const {
        for (const auto& t : tris) {
            const double a = cross2(t[0], t[1], p), b = cross2(t[1], t[2], p), c = cross2(t[2], t[0], p);
            if ((a >= -1e-12 && b >= -1e-12 && c >= -1e-12) || (a <= 1e-12 && b <= 1e-12 && c <= 1e-12)) return true;
        }
        return false;
    }
    double edgeDistance(const V2& p) const {
        double best = 1e300;
        for (const auto& [a, b] : boundary) best = std::min(best, segDist2(p, a, b));
        return best;
    }
};

struct Plane {
    Vec3d origin, n, e1, e2;
    V2 to2(const Vec3d& p) const { return {dot(p - origin, e1), dot(p - origin, e2)}; }
    Vec3d to3(const V2& p) const { return origin + e1 * p.x + e2 * p.y; }
};

std::vector<CutRegion> cutRegions(const TriMesh& m, const std::string& cutName, const Plane& pl) {
    std::map<int, CutRegion> byFace;
    std::map<int, std::unordered_map<std::uint64_t, int>> edgeUse;
    for (std::size_t t = 0; t < m.triangles.size(); ++t) {
        const int f = m.triangleFace[t];
        if (f < 0 || baseName(m.faces[static_cast<std::size_t>(f)].name) != cutName) continue;
        CutRegion& r = byFace[f];
        std::array<V2, 3> tri;
        for (std::size_t k = 0; k < 3; ++k) {
            tri[k] = pl.to2(m.positions[m.triangles[t][k]]);
            r.lo = {std::min(r.lo.x, tri[k].x), std::min(r.lo.y, tri[k].y)};
            r.hi = {std::max(r.hi.x, tri[k].x), std::max(r.hi.y, tri[k].y)};
        }
        const double a = std::abs(cross2(tri[0], tri[1], tri[2])) / 2;
        r.centroid.x += a * (tri[0].x + tri[1].x + tri[2].x) / 3;
        r.centroid.y += a * (tri[0].y + tri[1].y + tri[2].y) / 3;
        r.area += a;
        r.tris.push_back(tri);
        for (std::size_t k = 0; k < 3; ++k) edgeUse[f][detail::edgeKey(m.triangles[t][k], m.triangles[t][(k + 1) % 3])]++;
    }
    std::vector<CutRegion> out;
    for (auto& [f, r] : byFace) {
        if (r.area <= 0) continue;
        r.centroid = {r.centroid.x / r.area, r.centroid.y / r.area};
        for (const auto& [k, n] : edgeUse[f])
            if (n == 1) r.boundary.push_back({pl.to2(m.positions[detail::edgeLo(k)]), pl.to2(m.positions[detail::edgeHi(k)])});
        out.push_back(std::move(r));
    }
    return out;
}

struct Candidate {
    V2 p;
    double edge = 0;   // distance to the edge of the cut
    double depth = 0;  // material along the normal, the smaller side
};

double depthAt(const Plane& pl, const V2& p, const std::vector<const TriMesh*>& below, const std::vector<const TriMesh*>& above) {
    const Vec3d o = pl.to3(p);
    double down = std::numeric_limits<double>::infinity(), up = down;
    for (const auto* m : below) down = std::min(down, rayHit(*m, o, -pl.n, 1e-4));
    for (const auto* m : above) up = std::min(up, rayHit(*m, o, pl.n, 1e-4));
    return std::min(down, up);
}

std::vector<Candidate> candidates(const CutRegion& r, const Plane& pl, double edgeNeeded,
                                  const std::vector<const TriMesh*>& below, const std::vector<const TriMesh*>& above) {
    std::vector<Candidate> out;
    const double w = r.hi.x - r.lo.x, h = r.hi.y - r.lo.y;
    const double step = std::max({w, h}) / 40.0;
    if (step <= 0) return out;
    for (double y = r.lo.y + step / 2; y < r.hi.y; y += step)
        for (double x = r.lo.x + step / 2; x < r.hi.x; x += step) {
            const V2 p{x, y};
            if (!r.inside(p)) continue;
            const double e = r.edgeDistance(p);
            if (e < edgeNeeded) continue;
            out.push_back({p, e, 0});
        }
    for (auto& c : out) c.depth = depthAt(pl, c.p, below, above);
    return out;
}

double dist(const V2& a, const V2& b) { return std::hypot(a.x - b.x, a.y - b.y); }

std::string mm(double v) {
    std::ostringstream os;
    os.precision(1);
    os << std::fixed << v << " mm";
    return os.str();
}

kernel::Body prismBody(const std::string& id, const Plane& pl, const V2& center, const V2& along, double halfNarrow,
                       double halfWide, double depth, double length) {
    // Bow-tie section across the cut: narrow at the cut plane, wide at depth on both sides.
    const Vec3d c = pl.to3(center);
    const Vec3d s = normalized(pl.e1 * along.x + pl.e2 * along.y);
    const Vec3d t = normalized(cross(pl.n, s));
    const std::array<std::pair<double, double>, 6> prof{{{-halfWide, -depth}, {halfWide, -depth}, {halfNarrow, 0},
                                                         {halfWide, depth},   {-halfWide, depth}, {-halfNarrow, 0}}};
    try {
        BRepBuilderAPI_MakePolygon poly;
        for (const auto& [tv, nv] : prof) {
            const Vec3d p = c + t * tv + pl.n * nv - s * (length / 2);
            poly.Add(gp_Pnt(p.x, p.y, p.z));
        }
        poly.Close();
        BRepBuilderAPI_MakeFace face(poly.Wire(), true);
        const Vec3d dir = s * length;
        BRepPrimAPI_MakePrism prism(face.Face(), gp_Vec(dir.x, dir.y, dir.z));
        return kernel::adoptShape(id, prism.Shape());
    } catch (const Standard_Failure& e) {
        throw MeshError(std::string("Building the dovetail key failed: ") + e.what());
    }
}

}  // namespace

SplitResult splitWithConnectors(const kernel::Body& target, const Vec3d& origin, const Vec3d& normalIn,
                                const ConnectorOptions& o, const std::string& featureId) {
    const Vec3d n = normalized(normalIn);
    if (length(n) < 0.5) throw MeshError("The split plane needs a normal");
    if (o.clearance < 0) throw MeshError("The clearance must not be negative");
    SplitResult result;
    std::vector<kernel::Body> pieces = kernel::splitByPlane(target, toKernel(origin), toKernel(n), featureId);
    if (pieces.size() < 2) throw MeshError("The plane does not cut the body");
    result.parts = pieces;
    if (o.kind == ConnectorKind::None) return result;

    Plane pl;
    pl.origin = origin;
    pl.n = n;
    pl.e1 = normalized(std::abs(n.x) < 0.9 ? cross(n, Vec3d{1, 0, 0}) : cross(n, Vec3d{0, 1, 0}));
    pl.e2 = cross(n, pl.e1);

    // Meshes of the parts, and which side of the plane each lies on.
    MeshOptions meshing;
    meshing.linearDeflection = 0.05;
    std::vector<TriMesh> meshes;
    std::vector<bool> isBelow;
    for (const auto& p : pieces) {
        meshes.push_back(weldedMesh(p, meshing));
        isBelow.push_back(dot(toVec3d(kernel::massProperties(p).centroid) - origin, n) < 0);
    }
    std::vector<const TriMesh*> below, above;
    for (std::size_t i = 0; i < meshes.size(); ++i) (isBelow[i] ? below : above).push_back(&meshes[i]);
    if (below.empty() || above.empty()) throw MeshError("The plane does not cut the body");

    const std::string cutName = featureId + ":cut";
    std::vector<kernel::Body> holeTools;  // cut from every part they reach
    int connectorNo = 0;
    for (std::size_t pi = 0; pi < meshes.size(); ++pi) {
        if (!isBelow[pi]) continue;
        for (const CutRegion& region : cutRegions(meshes[pi], cutName, pl)) {
            if (o.kind == ConnectorKind::Pins) {
                const double holeR = o.pinDiameter / 2 + o.clearance;
                std::vector<Candidate> cands = candidates(region, pl, holeR + o.wall, below, above);
                const double minDepth = std::min(o.pinDepth, 2.0);
                std::erase_if(cands, [&](const Candidate& c) { return c.depth - o.wall - o.clearance < minDepth; });
                if (cands.empty()) {
                    result.warnings.push_back("No room for a " + mm(o.pinDiameter) +
                                              " pin on a cut face; that part is left without connectors");
                    continue;
                }
                const double minGap = 2 * holeR + 2 * o.wall;
                // The farthest pair first, then the points farthest from those chosen.
                std::vector<Candidate> chosen;
                double far = 0;
                std::size_t bi = 0, bj = 0;
                for (std::size_t i = 0; i < cands.size(); ++i)
                    for (std::size_t j = i + 1; j < cands.size(); ++j)
                        if (const double d = dist(cands[i].p, cands[j].p); d > far) {
                            far = d;
                            bi = i;
                            bj = j;
                        }
                int want = o.count;
                if (want <= 0) want = far < 3 * o.pinDiameter ? 1 : far < 12 * o.pinDiameter ? 2 : 3;
                if (want == 1 || far < minGap) {
                    // The single pin goes where there is most material around it.
                    std::size_t best = 0;
                    for (std::size_t i = 1; i < cands.size(); ++i)
                        if (cands[i].edge > cands[best].edge) best = i;
                    chosen.push_back(cands[best]);
                } else {
                    chosen.push_back(cands[bi]);
                    chosen.push_back(cands[bj]);
                    while (static_cast<int>(chosen.size()) < want) {
                        double bestD = 0;
                        std::size_t best = 0;
                        for (std::size_t i = 0; i < cands.size(); ++i) {
                            double d = 1e300;
                            for (const auto& c : chosen) d = std::min(d, dist(cands[i].p, c.p));
                            if (d > bestD) {
                                bestD = d;
                                best = i;
                            }
                        }
                        if (bestD < minGap) break;
                        chosen.push_back(cands[best]);
                    }
                }
                if (static_cast<int>(chosen.size()) < want && o.count > 0)
                    result.warnings.push_back("Only " + std::to_string(chosen.size()) + " of " + std::to_string(want) +
                                              " pins fit on a cut face");
                double depth = o.pinDepth;
                for (const auto& c : chosen) depth = std::min(depth, c.depth - o.wall - o.clearance);
                if (depth < o.pinDepth - 1e-9)
                    result.warnings.push_back("The pins were shortened to " + mm(depth) + " in each part to stay inside");
                for (const auto& c : chosen) {
                    ++connectorNo;
                    const Vec3d p = pl.to3(c.p);
                    holeTools.push_back(kernel::makeCylinder(featureId + ".hole" + std::to_string(connectorNo),
                                                             toKernel(p - n * (depth + o.clearance)), toKernel(n), holeR,
                                                             2 * (depth + o.clearance)));
                    kernel::Body pin = kernel::makeCylinder(featureId + ".pin" + std::to_string(connectorNo), toKernel(p - n * depth),
                                                            toKernel(n), o.pinDiameter / 2, 2 * depth);
                    result.connectors.push_back(std::move(pin));
                }
            } else {
                // Dovetail key along the long direction of the cut face (its
                // principal axis of inertia), through it.
                double sxx = 0, syy = 0, sxy = 0;
                for (const auto& t : region.tris) {
                    const double a = std::abs(cross2(t[0], t[1], t[2])) / 2;
                    double x[3], y[3];
                    for (int k = 0; k < 3; ++k) {
                        x[k] = t[static_cast<std::size_t>(k)].x - region.centroid.x;
                        y[k] = t[static_cast<std::size_t>(k)].y - region.centroid.y;
                    }
                    // Exact second moments of a triangle.
                    sxx += a / 6 * (x[0] * x[0] + x[1] * x[1] + x[2] * x[2] + x[0] * x[1] + x[1] * x[2] + x[2] * x[0]);
                    syy += a / 6 * (y[0] * y[0] + y[1] * y[1] + y[2] * y[2] + y[0] * y[1] + y[1] * y[2] + y[2] * y[0]);
                    sxy += a / 12 * (2 * (x[0] * y[0] + x[1] * y[1] + x[2] * y[2]) + x[0] * y[1] + x[1] * y[0] +
                                     x[1] * y[2] + x[2] * y[1] + x[2] * y[0] + x[0] * y[2]);
                }
                const double angle = 0.5 * std::atan2(2 * sxy, sxx - syy);
                const V2 along{std::cos(angle), std::sin(angle)};
                double halfNarrow = o.keyWidth / 2;
                double keyDepth = o.keyDepth;
                V2 center = region.centroid;
                double room = region.inside(center) ? region.edgeDistance(center) : 0;
                if (room < halfNarrow + keyDepth * 0.5 + o.clearance + o.wall) {
                    // Off-centre shapes: the point with most room.
                    for (const auto& c : candidates(region, pl, 0, {}, {}))
                        if (c.edge > room) {
                            room = c.edge;
                            center = c.p;
                        }
                }
                double available = depthAt(pl, center, below, above) - o.wall - o.clearance;
                if (available < keyDepth) keyDepth = available;
                double halfWide = halfNarrow + keyDepth * 0.5;
                const double widthRoom = room - o.clearance - o.wall;
                if (halfWide > widthRoom) {
                    const double k = widthRoom / halfWide;
                    halfNarrow *= k;
                    halfWide *= k;
                }
                if (keyDepth < 1.5 || halfNarrow < 1.0) {
                    result.warnings.push_back("No room for a dovetail key on a cut face; that part is left without connectors");
                    continue;
                }
                if (keyDepth < o.keyDepth - 1e-9 || halfNarrow < o.keyWidth / 2 - 1e-9)
                    result.warnings.push_back("The dovetail key was made smaller to fit: " + mm(2 * halfNarrow) + " wide, " +
                                              mm(keyDepth) + " deep");
                const auto [bl, bh] = kernel::boundingBox(target);
                const double len = 2 * length(toVec3d(bh) - toVec3d(bl)) + 10;
                ++connectorNo;
                const std::string keyId = featureId + ".key" + std::to_string(connectorNo);
                kernel::Body keyPrism = prismBody(keyId, pl, center, along, halfNarrow, halfWide, keyDepth, len);
                kernel::Body key = kernel::boolean(kernel::BooleanOp::Intersect, keyPrism, {target}, featureId);
                key.id = keyId;
                result.connectors.push_back(std::move(key));
                holeTools.push_back(prismBody(featureId + ".slot" + std::to_string(connectorNo), pl, center, along,
                                              halfNarrow + o.clearance, halfWide + o.clearance, keyDepth + o.clearance, len));
            }
        }
    }
    // Holes and slots in every part they reach.
    for (auto& part : result.parts) {
        std::vector<kernel::Body> tools;
        for (const auto& t : holeTools)
            if (kernel::boxesOverlap(part, t)) tools.push_back(t);
        if (!tools.empty()) part = kernel::boolean(kernel::BooleanOp::Cut, part, tools, featureId);
    }
    return result;
}

}  // namespace modeler::mesh
