// Surface textures as displacement of the export mesh.
//
// 1. Faces that get a texture are refined: edges longer than the target are
//    split at their middle (new vertices go back onto the true surface).
//    Edges shared with untextured faces are never split, so those faces keep
//    their triangles and the mesh stays closed.
// 2. Each vertex inside a textured face moves into the surface along the
//    face normal by depth * (1 - pattern). Vertices on face edges stay put,
//    and the texture fades out towards the edges and on overhangs.
// SPDX-License-Identifier: MIT
#include "modeler/mesh/texture.h"

#include "internal.h"

#include <BRep_Tool.hxx>
#include <Geom_Surface.hxx>
#include <Standard_Failure.hxx>
#include <TopLoc_Location.hxx>

#include <cmath>
#include <cstdint>
#include <numbers>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace modeler::mesh {

using detail::edgeKey;
using detail::smoothstep;

// ----- JSON -----

nlohmann::json toJson(const TextureSpec& s) {
    nlohmann::json j = {{"pattern", toString(s.pattern)}, {"scale", s.scale},   {"depth", s.depth},
                        {"rotation", s.rotation},         {"seed", s.seed},     {"invert", s.invert}};
    if (s.heightMap && !s.heightMap->empty())
        j["image"] = {{"width", s.heightMap->width}, {"height", s.heightMap->height},
                      {"data", encodeBase64(toGray8(*s.heightMap))}};
    if (!s.imageFile.empty()) j["imageFile"] = s.imageFile;
    return j;
}

TextureSpec textureFromJson(const nlohmann::json& j) {
    if (!j.is_object()) throw MeshError("A texture must be a JSON object");
    TextureSpec s;
    try {
        s.pattern = patternFromString(j.value("pattern", std::string("knurl")));
        s.scale = j.value("scale", s.scale);
        s.depth = j.value("depth", s.depth);
        s.rotation = j.value("rotation", s.rotation);
        s.seed = j.value("seed", s.seed);
        s.invert = j.value("invert", false);
        s.imageFile = j.value("imageFile", std::string());
        if (j.contains("image") && j["image"].is_object()) {
            const auto& im = j["image"];
            s.heightMap = std::make_shared<HeightMap>(heightMapFromGray8(
                im.value("width", 0), im.value("height", 0), decodeBase64(im.value("data", std::string()))));
        }
    } catch (const nlohmann::json::exception& e) {
        throw MeshError(std::string("Bad texture settings: ") + e.what());
    }
    if (!(s.scale > 0)) throw MeshError("The texture scale must be positive");
    if (!(s.depth >= 0)) throw MeshError("The texture depth must not be negative");
    return s;
}

// ----- Document storage -----

std::map<std::string, TextureSpec> readTextures(const core::Document& doc) {
    std::map<std::string, TextureSpec> out;
    const nlohmann::json j = doc.extra(kTexturesExtra);
    if (!j.is_object()) return out;
    for (const auto& [key, value] : j.items()) out[key] = textureFromJson(value);
    return out;
}

void writeTextures(core::Document& doc, const std::map<std::string, TextureSpec>& textures) {
    if (textures.empty()) {
        doc.setExtra(kTexturesExtra, nullptr);
        return;
    }
    nlohmann::json j = nlohmann::json::object();
    for (const auto& [key, spec] : textures) j[key] = toJson(spec);
    doc.setExtra(kTexturesExtra, j);
}

void setFaceTexture(core::Document& doc, const std::string& bodyId, const std::string& faceName,
                    const std::optional<TextureSpec>& spec) {
    nlohmann::json j = doc.extra(kTexturesExtra);
    if (!j.is_object()) j = nlohmann::json::object();
    const std::string key = bodyId + "|" + faceName;
    if (spec) j[key] = toJson(*spec);
    else j.erase(key);
    doc.setExtra(kTexturesExtra, j.empty() ? nlohmann::json() : j);
}

std::map<std::string, TextureSpec> texturesOfBody(const nlohmann::json& textures, const std::string& bodyId) {
    std::map<std::string, TextureSpec> out;
    if (!textures.is_object()) return out;
    const std::string prefix = bodyId + "|";
    for (const auto& [key, value] : textures.items())
        if (key.compare(0, prefix.size(), prefix) == 0) out[key.substr(prefix.size())] = textureFromJson(value);
    return out;
}

// ----- Applying textures -----

namespace {

// Distances to a set of segments, up to a radius (anything farther counts
// as the radius). Segments are cut into pieces no longer than the radius and
// bucketed in a grid, so a query looks at the 27 cells around the point.
class SegmentGrid {
public:
    explicit SegmentGrid(double radius) : radius_(std::max(radius, 1e-9)), cell_(1.5 * radius_ + 1e-12) {}

    void add(const Vec3d& a, const Vec3d& b) {
        const double len = length(b - a);
        const int pieces = std::max(1, static_cast<int>(std::ceil(len / radius_)));
        for (int i = 0; i < pieces; ++i) {
            const Vec3d p = a + (b - a) * (static_cast<double>(i) / pieces);
            const Vec3d q = a + (b - a) * (static_cast<double>(i + 1) / pieces);
            segs_.push_back({p, q});
            const Vec3d mid = (p + q) * 0.5;
            grid_[key(cellOf(mid.x), cellOf(mid.y), cellOf(mid.z))].push_back(static_cast<std::uint32_t>(segs_.size() - 1));
        }
    }
    bool empty() const { return segs_.empty(); }

    double distance(const Vec3d& p) const {
        double best = radius_;
        const auto cx = cellOf(p.x), cy = cellOf(p.y), cz = cellOf(p.z);
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    auto it = grid_.find(key(cx + dx, cy + dy, cz + dz));
                    if (it == grid_.end()) continue;
                    for (auto s : it->second) best = std::min(best, segmentDistance(p, segs_[s].first, segs_[s].second));
                }
        return best;
    }

private:
    static double segmentDistance(const Vec3d& p, const Vec3d& a, const Vec3d& b) {
        const Vec3d ab = b - a;
        const double l2 = dot(ab, ab);
        const double t = l2 > 0 ? std::clamp(dot(p - a, ab) / l2, 0.0, 1.0) : 0.0;
        return length(p - (a + ab * t));
    }
    long long cellOf(double v) const { return static_cast<long long>(std::floor(v / cell_)); }
    static std::uint64_t key(long long x, long long y, long long z) {
        return (static_cast<std::uint64_t>(x & 0x1fffff) << 42u) | (static_cast<std::uint64_t>(y & 0x1fffff) << 21u) |
               static_cast<std::uint64_t>(z & 0x1fffff);
    }
    double radius_, cell_;
    std::vector<std::pair<Vec3d, Vec3d>> segs_;
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> grid_;
};

// Puts a point given by face parameters back on the face's surface.
class SurfaceEval {
public:
    explicit SurfaceEval(const TriMesh& m) {
        surfaces_.resize(m.faces.size());
        locations_.resize(m.faces.size());
        for (std::size_t f = 0; f < m.faces.size(); ++f) {
            if (m.faces[f].face.IsNull()) continue;
            try {
                surfaces_[f] = BRep_Tool::Surface(m.faces[f].face, locations_[f]);
            } catch (const Standard_Failure&) {
                surfaces_[f].Nullify();
            }
        }
    }
    std::optional<Vec3d> value(int face, const std::array<double, 2>& uv) const {
        if (face < 0 || static_cast<std::size_t>(face) >= surfaces_.size()) return std::nullopt;
        const auto& s = surfaces_[static_cast<std::size_t>(face)];
        if (s.IsNull()) return std::nullopt;
        try {
            gp_Pnt p = s->Value(uv[0], uv[1]);
            p.Transform(locations_[static_cast<std::size_t>(face)].Transformation());
            return Vec3d{p.X(), p.Y(), p.Z()};
        } catch (const Standard_Failure&) {
            return std::nullopt;
        }
    }

private:
    std::vector<Handle(Geom_Surface)> surfaces_;
    std::vector<TopLoc_Location> locations_;
};

// A face's texture with everything precomputed for evaluation.
struct FaceTexture {
    TextureSpec spec;
    const HeightMap* image = nullptr;
    double depth = 0;
    double target = 0;  // longest edge after refinement
    double cosR = 1, sinR = 0;
    double scaleAround = 0;  // cylinders: scale adjusted to close around the axis
};

double degToRad(double d) { return d * std::numbers::pi / 180.0; }

// Shortest lattice vector of the pattern pointing along the rotated s axis;
// 0 when none is found among small multiples.
double latticeLengthAlong(double rotationRad, const std::array<double, 2>& period) {
    // Pattern coordinates of the s axis: (cos r, -sin r).
    const double dx = std::cos(rotationRad), dy = -std::sin(rotationRad);
    double best = 0;
    for (int i = -12; i <= 12; ++i)
        for (int j = -12; j <= 12; ++j) {
            if (i == 0 && j == 0) continue;
            const double lx = i * period[0], ly = j * period[1];
            const double l = std::hypot(lx, ly);
            if (lx * dx + ly * dy <= 0) continue;
            if (std::abs(lx * dy - ly * dx) > 1e-9 * l) continue;
            if (best == 0 || l < best) best = l;
        }
    return best;
}

double patternAt(const FaceTexture& ft, double s, double t, double scale) {
    // Rotate the surface coordinates into pattern coordinates.
    const double u = (ft.cosR * s + ft.sinR * t) / scale;
    const double v = (-ft.sinR * s + ft.cosR * t) / scale;
    double h = evaluatePattern(ft.spec.pattern, u, v, ft.spec.seed, ft.image);
    if (ft.spec.invert) h = 1 - h;
    return h;
}

// Pattern value at a vertex of a face, mapped in millimetres on the surface.
double textureValue(const FaceTexture& ft, const FaceInfo& info, const Vec3d& p, const Vec3d& n) {
    const double scale = ft.spec.scale;
    switch (info.kind) {
        case SurfaceKind::Plane: {
            const Vec3d d = p - info.origin;
            return patternAt(ft, dot(d, info.xDir), dot(d, info.yDir), scale);
        }
        case SurfaceKind::Cylinder: {
            const Vec3d d = p - info.origin;
            const double a = std::atan2(dot(d, info.yDir), dot(d, info.xDir));
            // Arc length around the axis and height along it.
            const double sc = ft.scaleAround > 0 ? ft.scaleAround : scale;
            return patternAt(ft, a * info.radius, dot(d, info.normal), sc);
        }
        default: {
            // Triplanar: blend three projections by how much the normal faces them.
            const double wx = std::pow(std::abs(n.x), 4), wy = std::pow(std::abs(n.y), 4), wz = std::pow(std::abs(n.z), 4);
            const double sum = wx + wy + wz;
            if (sum <= 0) return 1.0;
            return (wx * patternAt(ft, p.y, p.z, scale) + wy * patternAt(ft, p.x, p.z, scale) +
                    wz * patternAt(ft, p.x, p.y, scale)) / sum;
        }
    }
}

std::string faceLabel(const TriMesh& m, int f) {
    const std::string& n = m.faces[static_cast<std::size_t>(f)].name;
    return n.empty() ? "face " + std::to_string(f + 1) : "face '" + n + "'";
}

}  // namespace

TextureResult applyTextures(const TriMesh& input, const std::map<int, TextureSpec>& textures, const TextureOptions& options) {
    TextureResult result;
    result.mesh = input;
    TriMesh& m = result.mesh;
    m.triangleFace.resize(m.triangles.size(), -1);
    const bool hasUV = m.cornerUV.size() == m.triangles.size() * 3;
    if (!hasUV) m.cornerUV.clear();
    const std::size_t nf = m.faces.size();
    if (textures.empty() || m.triangles.empty()) return result;

    // ----- Which faces, with which settings -----
    const auto [lo, hi] = bounds(m);
    const double bedTol = std::max(1e-4, 1e-6 * length(hi - lo));
    std::vector<std::optional<FaceTexture>> tex(nf);
    for (const auto& [f, specIn] : textures) {
        if (f < 0 || static_cast<std::size_t>(f) >= nf) continue;
        TextureSpec spec = specIn;
        if (m.trianglesOfFace(f) == 0) continue;
        if (options.keepBedFaceSmooth) {
            bool onBed = true;
            for (std::size_t t = 0; t < m.triangles.size() && onBed; ++t) {
                if (m.triangleFace[t] != f) continue;
                if (triangleNormal(m, t).z > -0.999) onBed = false;
                for (auto v : m.triangles[t])
                    if (m.positions[v].z > lo.z + bedTol) onBed = false;
            }
            if (onBed) {
                result.warnings.push_back("The " + faceLabel(m, f) + " lies on the bed and stays smooth");
                continue;
            }
        }
        if (spec.depth <= 0) continue;
        if (spec.depth < 0.5 * options.nozzle) {
            std::ostringstream os;
            os << "The texture on the " << faceLabel(m, f) << " was " << spec.depth << " mm deep; raised to "
               << 0.5 * options.nozzle << " mm (half the nozzle) so it prints";
            result.warnings.push_back(os.str());
            spec.depth = 0.5 * options.nozzle;
        }
        if (spec.pattern == Pattern::Image && (!spec.heightMap || spec.heightMap->empty())) {
            if (spec.imageFile.empty()) {
                result.warnings.push_back("The image texture on the " + faceLabel(m, f) + " has no image");
                continue;
            }
            try {
                spec.heightMap = std::make_shared<HeightMap>(readHeightMapFile(spec.imageFile));
            } catch (const MeshError& e) {
                result.warnings.push_back("The " + faceLabel(m, f) + ": " + e.what());
                continue;
            }
        }
        FaceTexture ft;
        ft.spec = spec;
        ft.image = spec.heightMap.get();
        ft.depth = spec.depth;
        ft.target = std::max(0.02, std::min(spec.scale / 4, options.maxEdge > 0 ? options.maxEdge : spec.scale / 4));
        ft.cosR = std::cos(degToRad(spec.rotation));
        ft.sinR = std::sin(degToRad(spec.rotation));
        const FaceInfo& info = m.faces[static_cast<std::size_t>(f)];
        if (info.kind == SurfaceKind::Cylinder && info.radius > 0) {
            // Close the pattern around the axis: a whole number of repeats.
            const double l = latticeLengthAlong(degToRad(spec.rotation), patternPeriod(spec.pattern, ft.image));
            if (l > 0) {
                const double around = 2 * std::numbers::pi * info.radius;
                const double n = std::max(1.0, std::round(around / (spec.scale * l)));
                ft.scaleAround = around / (n * l);
            }
        }
        tex[static_cast<std::size_t>(f)] = std::move(ft);
        ++result.texturedFaces;
    }
    if (result.texturedFaces == 0) return result;

    auto texturedTri = [&](std::size_t t) {
        const std::int32_t f = m.triangleFace[t];
        return f >= 0 && static_cast<std::size_t>(f) < nf && tex[static_cast<std::size_t>(f)].has_value();
    };

    // ----- Refinement -----
    std::unordered_set<std::uint64_t> locked;  // edges touching an untextured triangle
    double maxTarget = 0;
    for (const auto& ft : tex)
        if (ft) maxTarget = std::max(maxTarget, ft->target);
    SegmentGrid lockedGrid(maxTarget / 2);
    for (std::size_t t = 0; t < m.triangles.size(); ++t) {
        if (texturedTri(t)) continue;
        const auto& tri = m.triangles[t];
        for (int k = 0; k < 3; ++k) {
            const auto a = tri[static_cast<std::size_t>(k)], b = tri[static_cast<std::size_t>((k + 1) % 3)];
            if (locked.insert(edgeKey(a, b)).second) lockedGrid.add(m.positions[a], m.positions[b]);
        }
    }
    {
        // Open edges of the mesh are locked too.
        const auto edges = detail::buildEdgeMap(m);
        for (const auto& [k, e] : edges)
            if (e.count != 2 && locked.insert(k).second)
                lockedGrid.add(m.positions[detail::edgeLo(k)], m.positions[detail::edgeHi(k)]);
    }
    std::vector<double> lockedDist;  // per vertex, up to maxTarget / 2
    auto distOf = [&](std::uint32_t v) {
        while (lockedDist.size() <= v) lockedDist.push_back(-1);
        if (lockedDist[v] < 0) lockedDist[v] = lockedGrid.empty() ? 1e300 : lockedGrid.distance(m.positions[v]);
        return lockedDist[v];
    };

    const SurfaceEval surface(m);
    bool capped = false;
    int pass = 0;
    for (; pass < 40; ++pass) {
        // Mark long edges. Edges that run along a locked edge (both ends and
        // the middle close to it) are left alone: they are in the band where
        // the texture fades out anyway, and they could never get shorter.
        std::unordered_map<std::uint64_t, std::uint32_t> marked;
        for (std::size_t t = 0; t < m.triangles.size(); ++t) {
            if (!texturedTri(t)) continue;
            const FaceTexture& ft = *tex[static_cast<std::size_t>(m.triangleFace[t])];
            const auto& tri = m.triangles[t];
            for (int k = 0; k < 3; ++k) {
                const auto a = tri[static_cast<std::size_t>(k)], b = tri[static_cast<std::size_t>((k + 1) % 3)];
                const std::uint64_t key = edgeKey(a, b);
                if (locked.count(key) || marked.count(key)) continue;
                const Vec3d& pa = m.positions[a];
                const Vec3d& pb = m.positions[b];
                if (length(pb - pa) <= ft.target) continue;
                const double band = ft.target / 2;
                if (distOf(a) < band && distOf(b) < band && !lockedGrid.empty() &&
                    lockedGrid.distance((pa + pb) * 0.5) < band)
                    continue;
                marked.emplace(key, UINT32_MAX);
            }
        }
        if (marked.empty()) break;
        if (m.triangles.size() + 3 * marked.size() > options.maxTriangles) {
            capped = true;
            break;
        }

        std::vector<std::array<std::uint32_t, 3>> tris;
        std::vector<std::int32_t> faces;
        std::vector<std::array<double, 2>> uvs;
        tris.reserve(m.triangles.size() + 3 * marked.size());
        auto emit = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c, std::int32_t f, const std::array<double, 2>& ua,
                        const std::array<double, 2>& ub, const std::array<double, 2>& uc) {
            tris.push_back({a, b, c});
            faces.push_back(f);
            if (hasUV) uvs.insert(uvs.end(), {ua, ub, uc});
        };
        for (std::size_t t = 0; t < m.triangles.size(); ++t) {
            const auto tri = m.triangles[t];
            const std::int32_t f = m.triangleFace[t];
            std::array<std::array<double, 2>, 3> uv{};
            if (hasUV)
                for (std::size_t k = 0; k < 3; ++k) uv[k] = m.cornerUV[3 * t + k];
            // Midpoint of edge k (from corner k to k+1), or UINT32_MAX.
            std::array<std::uint32_t, 3> mid{UINT32_MAX, UINT32_MAX, UINT32_MAX};
            std::array<std::array<double, 2>, 3> muv{};
            int count = 0;
            for (std::size_t k = 0; k < 3; ++k) {
                const auto a = tri[k], b = tri[(k + 1) % 3];
                auto it = marked.find(edgeKey(a, b));
                if (it == marked.end()) continue;
                ++count;
                if (hasUV) muv[k] = {(uv[k][0] + uv[(k + 1) % 3][0]) / 2, (uv[k][1] + uv[(k + 1) % 3][1]) / 2};
                if (it->second == UINT32_MAX) {
                    Vec3d p = (m.positions[a] + m.positions[b]) * 0.5;
                    if (hasUV) {
                        // Back onto the true surface, unless that moves it oddly far (a seam).
                        if (auto s = surface.value(f, muv[k]); s && length(*s - p) < 0.25 * length(m.positions[b] - m.positions[a]))
                            p = *s;
                    }
                    it->second = static_cast<std::uint32_t>(m.positions.size());
                    m.positions.push_back(p);
                }
                mid[k] = it->second;
            }
            if (count == 0) {
                emit(tri[0], tri[1], tri[2], f, uv[0], uv[1], uv[2]);
            } else if (count == 3) {
                emit(tri[0], mid[0], mid[2], f, uv[0], muv[0], muv[2]);
                emit(mid[0], tri[1], mid[1], f, muv[0], uv[1], muv[1]);
                emit(mid[2], mid[1], tri[2], f, muv[2], muv[1], uv[2]);
                emit(mid[0], mid[1], mid[2], f, muv[0], muv[1], muv[2]);
            } else if (count == 1) {
                std::size_t k = 0;
                while (mid[k] == UINT32_MAX) ++k;
                const std::size_t k1 = (k + 1) % 3, k2 = (k + 2) % 3;
                emit(tri[k], mid[k], tri[k2], f, uv[k], muv[k], uv[k2]);
                emit(mid[k], tri[k1], tri[k2], f, muv[k], uv[k1], uv[k2]);
            } else {
                // Two split edges: k is the one left whole.
                std::size_t k = 0;
                while (mid[k] != UINT32_MAX) ++k;
                const std::size_t k1 = (k + 1) % 3, k2 = (k + 2) % 3;
                // Corners: a = tri[k], b = tri[k1], c = tri[k2]; split edges b-c (mid[k1]) and c-a (mid[k2]).
                emit(mid[k1], tri[k2], mid[k2], f, muv[k1], uv[k2], muv[k2]);
                // The quad a, b, mbc, mca: cut along the shorter diagonal.
                const double d1 = length(m.positions[tri[k]] - m.positions[mid[k1]]);
                const double d2 = length(m.positions[tri[k1]] - m.positions[mid[k2]]);
                if (d1 <= d2) {
                    emit(tri[k], tri[k1], mid[k1], f, uv[k], uv[k1], muv[k1]);
                    emit(tri[k], mid[k1], mid[k2], f, uv[k], muv[k1], muv[k2]);
                } else {
                    emit(tri[k], tri[k1], mid[k2], f, uv[k], uv[k1], muv[k2]);
                    emit(tri[k1], mid[k1], mid[k2], f, uv[k1], muv[k1], muv[k2]);
                }
            }
        }
        m.triangles = std::move(tris);
        m.triangleFace = std::move(faces);
        m.cornerUV = std::move(uvs);
    }
    if (capped)
        result.warnings.push_back("The texture was refined up to " + std::to_string(m.triangles.size()) +
                                  " triangles and stopped there; use a larger scale or fewer textured faces");
    else if (pass == 40)
        result.warnings.push_back("The texture refinement stopped before every edge was short enough");

    // ----- Displacement -----
    const std::size_t nv = m.positions.size();
    constexpr std::int32_t kNone = -2, kPinned = -1;
    std::vector<std::int32_t> vertFace(nv, kNone);
    for (std::size_t t = 0; t < m.triangles.size(); ++t) {
        const std::int32_t f = texturedTri(t) ? m.triangleFace[t] : kPinned;
        for (auto v : m.triangles[t]) {
            if (vertFace[v] == kNone) vertFace[v] = f;
            else if (vertFace[v] != f) vertFace[v] = kPinned;
        }
    }
    for (const auto k : locked) {
        vertFace[detail::edgeLo(k)] = kPinned;
        vertFace[detail::edgeHi(k)] = kPinned;
    }

    // Edges of each textured face (towards other faces), for the fade.
    std::vector<std::unique_ptr<SegmentGrid>> borders(nf);
    if (options.boundaryFade > 0) {
        const auto edges = detail::buildEdgeMap(m);
        for (const auto& [k, e] : edges) {
            const std::uint32_t a = detail::edgeLo(k), b = detail::edgeHi(k);
            std::int32_t f0 = m.triangleFace[e.tris[0]];
            std::int32_t f1 = e.count >= 2 ? m.triangleFace[e.tris[1]] : kNone;
            if (!texturedTri(e.tris[0])) f0 = kNone;
            if (e.count >= 2 && !texturedTri(e.tris[1])) f1 = kNone;
            if (e.count == 2 && f0 == f1) continue;  // inside one face
            for (std::int32_t f : {f0, f1}) {
                if (f < 0) continue;
                auto& g = borders[static_cast<std::size_t>(f)];
                if (!g) g = std::make_unique<SegmentGrid>(options.boundaryFade);
                g->add(m.positions[a], m.positions[b]);
            }
        }
    }

    // Smoothed normals: area-weighted over the face's own triangles.
    std::vector<Vec3d> normals(nv);
    for (std::size_t t = 0; t < m.triangles.size(); ++t) {
        if (!texturedTri(t)) continue;
        const auto& tri = m.triangles[t];
        const Vec3d n = cross(m.positions[tri[1]] - m.positions[tri[0]], m.positions[tri[2]] - m.positions[tri[0]]);
        for (auto v : tri) normals[v] += n;
    }

    const double limit = options.overhangLimitDeg;
    std::vector<Vec3d> moved = m.positions;
    for (std::size_t v = 0; v < nv; ++v) {
        const std::int32_t f = vertFace[v];
        if (f < 0) continue;
        const FaceTexture& ft = *tex[static_cast<std::size_t>(f)];
        const FaceInfo& info = m.faces[static_cast<std::size_t>(f)];
        Vec3d n = info.kind == SurfaceKind::Plane ? info.normal : normalized(normals[v]);
        if (length(n) < 0.5) n = normalized(normals[v]);
        if (length(n) < 0.5) continue;
        double weight = 1.0;
        if (borders[static_cast<std::size_t>(f)])
            weight *= smoothstep(0.0, options.boundaryFade, borders[static_cast<std::size_t>(f)]->distance(m.positions[v]));
        if (n.z < 0) {
            // 0 deg = a vertical wall, 90 deg = a ceiling.
            const double overhang = std::asin(std::min(1.0, -n.z)) * 180.0 / std::numbers::pi;
            weight *= 1.0 - smoothstep(limit, limit + 15.0, overhang);
        }
        if (weight <= 0) continue;
        const double h = textureValue(ft, info, m.positions[v], n);
        moved[v] = m.positions[v] - n * (ft.depth * (1.0 - h) * weight);
    }
    m.positions = std::move(moved);
    return result;
}

TextureResult texturedMesh(const kernel::Body& body, const nlohmann::json& textures, const TextureOptions& options,
                           const MeshOptions& meshing) {
    TriMesh m = weldedMesh(body, meshing);
    std::map<int, TextureSpec> byIndex;
    std::vector<std::string> warnings;
    for (auto& [name, spec] : texturesOfBody(textures, body.id)) {
        const int f = m.faceIndex(name);
        if (f < 0) {
            warnings.push_back("Body '" + body.id + "' has no face '" + name + "' any more; its texture is skipped");
            continue;
        }
        byIndex[f] = std::move(spec);
    }
    TextureResult r = applyTextures(m, byIndex, options);
    r.warnings.insert(r.warnings.begin(), warnings.begin(), warnings.end());
    return r;
}

}  // namespace modeler::mesh
