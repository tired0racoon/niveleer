// SPDX-License-Identifier: MIT
#include "modeler/print/orientation.h"

#include "modeler/print/layout.h"

#include <BRepGProp_Face.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <GeomLib_IsPlanarSurface.hxx>
#include <Geom_Surface.hxx>
#include <TopoDS.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <limits>
#include <numbers>

namespace modeler::print {

namespace {

constexpr double kDegree = std::numbers::pi / 180.0;

// Triangle data computed once per mesh and reused for every candidate.
struct ScoringData {
    std::vector<Vec3> vertices;
    struct Tri {
        std::uint32_t a, b, c;
        Vec3 normal;
        double area;
    };
    std::vector<Tri> tris;
    double totalArea = 0;
    double diagonal = 1;
};

ScoringData prepare(const Mesh& mesh) {
    ScoringData d;
    d.vertices.reserve(mesh.positions.size() / 3);
    for (std::size_t i = 0; i + 2 < mesh.positions.size(); i += 3)
        d.vertices.push_back({mesh.positions[i], mesh.positions[i + 1], mesh.positions[i + 2]});
    d.tris.reserve(mesh.triangleCount());
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const std::uint32_t a = mesh.indices[t], b = mesh.indices[t + 1], c = mesh.indices[t + 2];
        const Vec3& pa = d.vertices[a];
        const Vec3& pb = d.vertices[b];
        const Vec3& pc = d.vertices[c];
        const Vec3 n = cross({pb.x - pa.x, pb.y - pa.y, pb.z - pa.z}, {pc.x - pa.x, pc.y - pa.y, pc.z - pa.z});
        const double l = length(n);
        if (l < 1e-14) continue;
        d.tris.push_back({a, b, c, {n.x / l, n.y / l, n.z / l}, l / 2});
        d.totalArea += l / 2;
    }
    const Box3 box = meshBounds(mesh);
    if (!box.empty) d.diagonal = std::max(1e-6, length({box.max.x - box.min.x, box.max.y - box.min.y, box.max.z - box.min.z}));
    return d;
}

OrientationScore score(const ScoringData& d, const Vec3& downIn, const OrientationOptions& o) {
    OrientationScore s;
    s.totalArea = d.totalArea;
    if (d.vertices.empty()) return s;
    const Vec3 down = normalized(downIn);
    const Vec3 up{-down.x, -down.y, -down.z};
    double lo = std::numeric_limits<double>::max(), hi = -lo;
    for (const auto& v : d.vertices) {
        const double h = dot(v, up);
        lo = std::min(lo, h);
        hi = std::max(hi, h);
    }
    s.height = hi - lo;
    const double tol = std::max(1e-3, d.diagonal * 1e-4);
    const double limit = -std::sin(std::clamp(o.overhangAngle, 0.0, 90.0) * kDegree);
    for (const auto& t : d.tris) {
        const double nz = dot(t.normal, up);
        if (nz >= limit && nz > -0.999) continue;  // prints without support
        const bool onBed = dot(d.vertices[t.a], up) < lo + tol && dot(d.vertices[t.b], up) < lo + tol &&
                           dot(d.vertices[t.c], up) < lo + tol;
        if (onBed && nz < -0.999) s.contactArea += t.area;
        else if (nz < limit) s.overhangArea += t.area;
    }
    const double total = std::max(d.totalArea, 1e-9);
    const double good = std::max(o.goodContactShare * total, 1e-9);
    s.score = s.overhangArea + o.heightWeight * total * (s.height / d.diagonal) +
              o.contactWeight * total * (1.0 - std::min(1.0, s.contactArea / good));
    return s;
}

double extentAlong(const ScoringData& d, const Vec3& n) {
    double hi = -std::numeric_limits<double>::max();
    for (const auto& v : d.vertices) hi = std::max(hi, dot(v, n));
    return hi;
}

Orientation make(const ScoringData& d, const Vec3& down, const OrientationOptions& o, std::string face = {}) {
    Orientation r;
    r.down = normalized(down);
    r.rotation = rotationForDown(r.down);
    r.face = std::move(face);
    r.score = score(d, r.down, o);
    return r;
}

std::vector<Vec3> sphereSamples(int n) {
    std::vector<Vec3> out;
    if (n <= 0) return out;
    const double golden = std::numbers::pi * (3.0 - std::sqrt(5.0));
    for (int i = 0; i < n; ++i) {
        const double z = 1.0 - 2.0 * (i + 0.5) / n;
        const double r = std::sqrt(std::max(0.0, 1.0 - z * z));
        const double phi = golden * i;
        out.push_back({r * std::cos(phi), r * std::sin(phi), z});
    }
    return out;
}

// The planar faces lying on the bottom plane when `n` points down, grouped:
// returns their total area and the name of the largest one.
std::pair<double, std::string> bottomFaces(const std::vector<PlanarFace>& faces, const Vec3& n, double support,
                                           double tol) {
    double area = 0, best = -1;
    std::string name;
    for (const auto& f : faces) {
        if (dot(f.normal, n) < 1 - 1e-6) continue;
        if (std::abs(dot(f.origin, n) - support) > tol) continue;
        area += f.area;
        if (f.area > best) {
            best = f.area;
            name = f.name;
        }
    }
    return {area, name};
}

// Directions of the flat areas of the mesh, largest first: triangle normals
// grouped by direction with their total area. They find flat faces that the
// B-rep stores as general surfaces (revolved or imported ones).
std::vector<Vec3> flatDirections(const ScoringData& d, std::size_t maxCount) {
    struct Bucket {
        Vec3 sum{0, 0, 0};
        double area = 0;
    };
    std::map<std::array<long, 3>, Bucket> buckets;
    for (const auto& t : d.tris) {
        const std::array<long, 3> key{std::lround(t.normal.x * 400), std::lround(t.normal.y * 400),
                                      std::lround(t.normal.z * 400)};
        Bucket& b = buckets[key];
        b.sum = {b.sum.x + t.normal.x * t.area, b.sum.y + t.normal.y * t.area, b.sum.z + t.normal.z * t.area};
        b.area += t.area;
    }
    std::vector<std::pair<double, Vec3>> list;
    for (const auto& [key, b] : buckets)
        if (b.area > d.totalArea * 0.002) list.push_back({b.area, normalized(b.sum)});
    std::stable_sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<Vec3> out;
    for (const auto& [area, n] : list) {
        if (out.size() >= maxCount) break;
        out.push_back(n);
    }
    return out;
}

// Snaps a mesh direction to the normal of a planar B-rep face when they agree.
Vec3 snapToFaces(const Vec3& n, const std::vector<PlanarFace>& faces) {
    for (const auto& f : faces)
        if (dot(f.normal, n) > 1 - 1e-5) return f.normal;
    return n;
}

}  // namespace

namespace {

// Outward normal and a point of a face that is flat, also when its surface is
// not stored as a plane (a revolved or imported flat face).
std::optional<std::pair<Vec3, Vec3>> flatFace(const kernel::Body& body, const std::string& name) {
    if (auto frame = kernel::planeOfFace(body, name)) return std::pair{normalized(frame->normal), frame->origin};
    const TopoDS_Shape shape = kernel::findByName(body, name);
    if (shape.IsNull() || shape.ShapeType() != TopAbs_FACE) return std::nullopt;
    const TopoDS_Face& face = TopoDS::Face(shape);
    const Handle(Geom_Surface) surface = BRep_Tool::Surface(face);
    if (surface.IsNull()) return std::nullopt;
    GeomLib_IsPlanarSurface planar(surface, 1e-6);
    if (!planar.IsPlanar()) return std::nullopt;
    double u0, u1, v0, v1;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    BRepGProp_Face props(face);  // the normal follows the face orientation
    gp_Pnt p;
    gp_Vec n;
    props.Normal((u0 + u1) / 2, (v0 + v1) / 2, p, n);
    if (n.Magnitude() < 1e-12) return std::nullopt;
    return std::pair{normalized({n.X(), n.Y(), n.Z()}), Vec3{p.X(), p.Y(), p.Z()}};
}

}  // namespace

std::vector<PlanarFace> planarFaces(const kernel::Body& body) {
    std::vector<PlanarFace> out;
    for (const auto& name : kernel::faceNames(body)) {
        if (name.empty()) continue;
        const auto flat = flatFace(body, name);
        if (!flat) continue;
        const TopoDS_Shape face = kernel::findByName(body, name);
        if (face.IsNull()) continue;
        out.push_back({name, flat->first, flat->second, kernel::measure(face).area});
    }
    return out;
}

Matrix4 rotationForDown(const Vec3& down) { return rotationBetween(normalized(down), {0, 0, -1}); }

Matrix4 restOnBed(const Mesh& mesh, const Matrix4& rotation) {
    double zmin = std::numeric_limits<double>::max();
    for (std::size_t i = 0; i + 2 < mesh.positions.size(); i += 3)
        zmin = std::min(zmin, transformPoint(rotation, {mesh.positions[i], mesh.positions[i + 1], mesh.positions[i + 2]}).z);
    if (mesh.positions.empty()) zmin = 0;
    return multiply(translationMatrix(0, 0, -zmin), rotation);
}

OrientationScore scoreOrientation(const Mesh& mesh, const Vec3& down, const OrientationOptions& options) {
    return score(prepare(mesh), down, options);
}

Mesh scoringMesh(const kernel::Body& body, const OrientationOptions& options) {
    double deflection = options.scoringDeflection;
    if (deflection <= 0) {
        const auto [lo, hi] = kernel::boundingBox(body);
        const double diag = length({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z});
        deflection = std::clamp(diag * 0.002, 0.01, 1.0);
    }
    return kernel::tessellate(body, {deflection, 0.35, false});
}

std::optional<Orientation> restOnFace(const kernel::Body& body, const Mesh& mesh, const std::string& face,
                                      const OrientationOptions& options) {
    auto [bodyId, faceName] = splitFaceRef(face);
    if (!bodyId.empty() && bodyId != body.id) return std::nullopt;
    const auto flat = flatFace(body, faceName);
    if (!flat) return std::nullopt;
    const ScoringData d = prepare(mesh);
    return make(d, flat->first, options, faceName);
}

Orientation largestFlatFace(const kernel::Body& body, const Mesh& mesh, const OrientationOptions& options) {
    const ScoringData d = prepare(mesh);
    const auto faces = planarFaces(body);
    const double tol = std::max(0.01, d.diagonal * 1e-4);
    // Candidates: planar faces, then flat areas of the mesh. The bed contact
    // is measured on the mesh, so coplanar faces count together.
    std::vector<Vec3> candidates;
    auto add = [&](const Vec3& v) {
        const Vec3 n = normalized(v);
        if (std::none_of(candidates.begin(), candidates.end(), [&](const Vec3& c) { return dot(c, n) > 1 - 1e-6; }))
            candidates.push_back(n);
    };
    for (const auto& f : faces) add(f.normal);
    for (const auto& n : flatDirections(d, 48)) add(snapToFaces(n, faces));

    std::optional<Orientation> best;
    for (const auto& c : candidates) {
        const double support = extentAlong(d, c);
        auto [area, name] = bottomFaces(faces, c, support, tol);
        Orientation o = make(d, c, options, area > 0 ? name : std::string());
        if (o.score.contactArea <= d.totalArea * 1e-6) continue;
        const double a = o.score.contactArea, b = best ? best->score.contactArea : 0;
        const bool better = !best || a > b * 1.005 || (a > b * 0.995 && o.score.height < best->score.height - 1e-6);
        if (better) best = std::move(o);
    }
    if (best) return *best;
    return asDesigned(mesh, options);
}

Orientation leastOverhang(const kernel::Body& body, const Mesh& mesh, const OrientationOptions& options) {
    const ScoringData d = prepare(mesh);
    const auto faces = planarFaces(body);
    const double tol = std::max(0.01, d.diagonal * 1e-4);
    std::vector<Vec3> candidates;
    auto add = [&](const Vec3& v) {
        const Vec3 n = normalized(v);
        if (std::none_of(candidates.begin(), candidates.end(), [&](const Vec3& c) { return dot(c, n) > 1 - 1e-9; }))
            candidates.push_back(n);
    };
    // Faces first (largest first), so ties go to a stable face rest.
    std::vector<const PlanarFace*> byArea;
    for (const auto& f : faces) byArea.push_back(&f);
    std::stable_sort(byArea.begin(), byArea.end(), [](const PlanarFace* a, const PlanarFace* b) { return a->area > b->area; });
    for (const auto* f : byArea) add(f->normal);
    for (const auto& n : flatDirections(d, 48)) add(snapToFaces(n, faces));
    add({0, 0, -1});
    for (const auto& s : sphereSamples(options.sampleCount)) add(s);

    std::optional<Orientation> best;
    for (const auto& c : candidates) {
        const double support = extentAlong(d, c);
        auto [area, name] = bottomFaces(faces, c, support, tol);
        Orientation o = make(d, c, options, area > 0 ? name : std::string());
        if (!best || o.score.score < best->score.score - 1e-9 * std::max(1.0, d.totalArea)) best = std::move(o);
    }
    if (best) return *best;
    return asDesigned(mesh, options);
}

Orientation asDesigned(const Mesh& mesh, const OrientationOptions& options) {
    const ScoringData d = prepare(mesh);
    Orientation o = make(d, {0, 0, -1}, options);
    return o;
}

std::optional<Orientation> restOnFace(const kernel::Body& body, const std::string& face, const OrientationOptions& options) {
    return restOnFace(body, scoringMesh(body, options), face, options);
}
Orientation largestFlatFace(const kernel::Body& body, const OrientationOptions& options) {
    return largestFlatFace(body, scoringMesh(body, options), options);
}
Orientation leastOverhang(const kernel::Body& body, const OrientationOptions& options) {
    return leastOverhang(body, scoringMesh(body, options), options);
}
Orientation asDesigned(const kernel::Body& body, const OrientationOptions& options) {
    return asDesigned(scoringMesh(body, options), options);
}

}  // namespace modeler::print
