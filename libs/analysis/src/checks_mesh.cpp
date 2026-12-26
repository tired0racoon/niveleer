// Checks that work on the analysis mesh: thin walls, small details,
// overhangs, stability on the bed and loads across the layers.
// SPDX-License-Identifier: MIT
#include "checks.h"
#include "geometry.h"
#include "modeler/analysis/repair.h"

#include <BRepAdaptor_Surface.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>

namespace modeler::analysis::detail {

using nlohmann::json;

std::vector<std::string> faceRefs(const std::string& bodyId, const std::vector<std::string>& faces) {
    std::vector<std::string> out;
    for (const auto& f : faces) out.push_back(bodyId + "|" + f);
    return out;
}

std::string lengthExpr(double v) { return fmt(v, 2) + " mm"; }
std::string angleExpr(double v) { return fmt(v, 1) + " deg"; }

namespace {

constexpr const char* kThinWalls = "thin_walls";
constexpr const char* kSmallDetails = "small_details";
constexpr const char* kOverhangs = "overhangs";
constexpr const char* kStability = "stability";
constexpr const char* kLoad = "load_direction";

double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }

// The overhang angle of a triangle (deg from vertical; 90 = a flat ceiling,
// 0 or less = a wall or an upward face).
double overhangDeg(const Vec3& n) {
    const double down = -n.z;
    if (down <= 0) return 0;
    return degrees(std::asin(std::min(1.0, down)));
}

double topOf(const AnalysisMesh& m, std::size_t t) {
    return std::max({m.corner(t, 0).z, m.corner(t, 1).z, m.corner(t, 2).z});
}

// The best orientation among the candidates: least overhang among those that
// stand stably (tip angle of at least minTip).
std::optional<OrientationScore> bestOrientation(const PreparedBody& pb, const Vec3& com, double overhangAngle,
                                                double bedTol, double minTip,
                                                const std::vector<Vec3>& candidates) {
    std::optional<OrientationScore> best;
    for (const Vec3& up : candidates) {
        OrientationScore s = scoreOrientation(pb.mesh, up, com, overhangAngle, bedTol);
        if (s.tipAngle < minTip) continue;
        if (!best || s.overhangArea < best->overhangArea - 1e-6 ||
            (std::abs(s.overhangArea - best->overhangArea) <= 1e-6 && s.contactArea > best->contactArea))
            best = s;
    }
    return best;
}

Fix layoutFix(const PreparedBody& pb, const Vec3& upPrint, const std::string& description) {
    Fix f;
    f.kind = FixKind::Layout;
    f.commandId = "print.orient";
    f.params = {{"body", pb.id}, {"up", vecJson(normalized(pb.toModelDirection(upPrint)))}};
    f.description = description;
    return f;
}

// ----- Thin walls -----

struct ThinRegion {
    std::vector<std::uint32_t> tris;
    double minThickness = 0;
    std::uint32_t thinnest = 0;
    double area = 0;
};

// Thin triangles grouped into walls: neighbours across edges, and the two
// sides of a wall (a triangle and the one its thickness ray hit) join.
std::vector<ThinRegion> thinRegions(const PreparedBody& pb, double limit) {
    const auto& th = pb.thickness();
    const auto& hits = pb.thicknessHits();
    const std::size_t nt = th.size();
    std::vector<std::uint32_t> parent(nt);
    for (std::size_t t = 0; t < nt; ++t) parent[t] = static_cast<std::uint32_t>(t);
    auto find = [&](std::uint32_t x) {
        while (parent[x] != x) x = parent[x] = parent[parent[x]];
        return x;
    };
    auto unite = [&](std::size_t a, std::size_t b) {
        const std::uint32_t ra = find(static_cast<std::uint32_t>(a)), rb = find(static_cast<std::uint32_t>(b));
        if (ra != rb) parent[std::max(ra, rb)] = std::min(ra, rb);
    };
    for (std::size_t t = 0; t < nt; ++t) {
        if (!(th[t] < limit)) continue;
        for (int k = 0; k < 3; ++k) {
            const std::int32_t nb = pb.mesh.neighbors[3 * t + std::size_t(k)];
            if (nb >= 0 && th[std::size_t(nb)] < limit) unite(t, std::size_t(nb));
        }
        if (hits[t] >= 0 && th[std::size_t(hits[t])] < limit) unite(t, std::size_t(hits[t]));
    }
    std::map<std::uint32_t, std::vector<std::uint32_t>> groups;
    for (std::size_t t = 0; t < nt; ++t)
        if (th[t] < limit) groups[find(static_cast<std::uint32_t>(t))].push_back(static_cast<std::uint32_t>(t));
    // Pieces of one thin strip often come apart where the mesh is coarse;
    // pieces on the same faces are one problem, reported once.
    std::map<std::vector<std::string>, std::vector<std::uint32_t>> byFaces;
    for (auto& [root, tris] : groups) {
        std::vector<std::string> faces = facesOf(pb.mesh, tris);
        std::sort(faces.begin(), faces.end());
        auto& dst = byFaces[faces];
        dst.insert(dst.end(), tris.begin(), tris.end());
    }
    std::vector<ThinRegion> out;
    for (auto& [faces, tris] : byFaces) {
        ThinRegion r;
        r.minThickness = std::numeric_limits<double>::infinity();
        for (auto t : tris)
            if (th[t] < r.minThickness) r.minThickness = th[t], r.thinnest = t;
        r.area = areaOf(pb.mesh, tris);
        r.tris = std::move(tris);
        out.push_back(std::move(r));
    }
    std::sort(out.begin(), out.end(), [](const ThinRegion& a, const ThinRegion& b) { return a.minThickness < b.minThickness; });
    return out;
}

// Time allowed for trying fixes on curved faces, per check run.
struct VerifyBudget {
    std::chrono::steady_clock::time_point end;
    explicit VerifyBudget(double seconds)
        : end(std::chrono::steady_clock::now() +
              std::chrono::milliseconds(static_cast<long long>(std::max(0.0, seconds) * 1000))) {}
    bool left() const { return std::chrono::steady_clock::now() < end; }
};

bool allPlanar(const kernel::Body& body, const std::vector<std::string>& faces) {
    for (const auto& n : faces) {
        const TopoDS_Shape s = kernel::findByName(body, n);
        if (s.IsNull() || s.ShapeType() != TopAbs_FACE) return false;
        if (BRepAdaptor_Surface(TopoDS::Face(s), false).GetType() != GeomAbs_Plane) return false;
    }
    return true;
}

// The thicken fix, tried on the body first while the time budget lasts and
// offered only when it works (otherwise the issue gets advice). Past the
// budget, flat faces (which move reliably) still get the fix, curved ones advice.
Fix thickenFix(const PreparedBody& pb, const std::vector<std::string>& faces, double grow, const std::string& what,
               const VerifyBudget& budget) {
    Fix f;
    f.kind = FixKind::Feature;
    f.commandId = "analysis.thicken_faces";
    f.featureType = "thicken_faces";
    f.params = {{"body", pb.id}, {"faces", faceRefs(pb.id, faces)}, {"distance", lengthExpr(grow)}};
    f.description = "Move the faces of the " + what + " outwards by " + mm(grow) + " each";
    if (budget.left()) {
        try {
            thickenFaces(pb.model, faces, grow, "verify");
            return f;
        } catch (const std::exception&) {
        }
    } else if (allPlanar(pb.model, faces)) {
        return f;
    }
    Fix a;
    a.kind = FixKind::Advice;
    a.description = "Make the " + what + " at least " + mm(2 * grow) + " thicker where it is made (sketch or feature)";
    return a;
}

class ThinWallCheck final : public Check {
public:
    std::string id() const override { return kThinWalls; }
    std::string name() const override { return "Thin walls"; }
    std::string description() const override {
        return "Walls thinner than two nozzle widths print weak or not at all.";
    }
    json defaultOptions(const PrintSettings& s) const override {
        return {{"minWall", s.minWall}, {"detailArea", 25 * s.minWall * s.minWall}, {"maxIssues", 25}, {"verifySeconds", 4.0}};
    }
    void run(const AnalysisInput& in, Report& report) const override {
        const double minWall = in.option(id(), "minWall");
        const double detailArea = in.option(id(), "detailArea");
        const auto maxIssues = static_cast<std::size_t>(in.option(id(), "maxIssues"));
        const VerifyBudget budget(in.options(id()).value("verifySeconds", 0.0));
        const double nozzle = in.settings().nozzle;
        for (const auto& pbp : in.bodies()) {
            const PreparedBody& pb = *pbp;
            const auto& th = pb.thickness();
            auto& heat = report.heat(pb.id, id());
            for (std::size_t t = 0; t < th.size(); ++t)
                if (th[t] < minWall) heat[t] = static_cast<float>(clamp01(1.0 - th[t] / minWall));
            std::size_t reported = 0;
            for (const auto& r : thinRegions(pb, minWall)) {
                if (r.area < detailArea) continue;  // a small detail, see small_details
                if (reported++ >= maxIssues) break;
                Issue issue;
                issue.checkId = id();
                issue.severity = r.minThickness < nozzle ? Severity::Error : Severity::Warning;
                issue.bodyId = pb.id;
                issue.faceNames = facesOf(pb.mesh, r.tris);
                issue.location = pb.toModelPoint(pb.mesh.centroid(r.thinnest));
                issue.value = r.minThickness;
                issue.unit = "mm";
                issue.message = "Wall is " + mmDown(r.minThickness) + " thick; at least " + mm(minWall) +
                                " (two nozzle widths) is needed" +
                                (r.minThickness < nozzle ? ", and below the nozzle width it will not print at all"
                                                         : " for a solid wall");
                const double grow = roundUp((minWall - r.minThickness) / 2 + 1e-3, 0.05);
                issue.fix = thickenFix(pb, issue.faceNames, grow, "thin wall", budget);
                report.issues.push_back(std::move(issue));
            }
        }
    }
};

class SmallDetailCheck final : public Check {
public:
    std::string id() const override { return kSmallDetails; }
    std::string name() const override { return "Small details"; }
    std::string description() const override {
        return "Details and text thinner than the nozzle are lost or come out blobby.";
    }
    json defaultOptions(const PrintSettings& s) const override {
        return {{"minDetail", s.minDetail},
                {"minWall", s.minWall},
                {"detailArea", 25 * s.minWall * s.minWall},
                {"maxIssues", 25},
                {"verifySeconds", 4.0}};
    }
    void run(const AnalysisInput& in, Report& report) const override {
        const double minDetail = in.option(id(), "minDetail");
        const double minWall = std::max(minDetail, in.option(id(), "minWall"));
        const double detailArea = in.option(id(), "detailArea");
        const auto maxIssues = static_cast<std::size_t>(in.option(id(), "maxIssues"));
        const VerifyBudget budget(in.options(id()).value("verifySeconds", 0.0));
        for (const auto& pbp : in.bodies()) {
            const PreparedBody& pb = *pbp;
            const auto& th = pb.thickness();
            auto& heat = report.heat(pb.id, id());
            std::size_t reported = 0;
            // Thin areas are found at the wall limit, so a thin spot inside a
            // thin wall counts as part of the wall (reported by thin_walls).
            for (const auto& r : thinRegions(pb, minWall)) {
                if (r.area >= detailArea || r.minThickness >= minDetail) continue;
                for (auto t : r.tris)
                    if (th[t] < minDetail) heat[t] = static_cast<float>(clamp01(1.0 - th[t] / minDetail));
                if (reported++ >= maxIssues) continue;
                Issue issue;
                issue.checkId = id();
                issue.severity = Severity::Warning;
                issue.bodyId = pb.id;
                issue.faceNames = facesOf(pb.mesh, r.tris);
                issue.location = pb.toModelPoint(pb.mesh.centroid(r.thinnest));
                issue.value = r.minThickness;
                issue.unit = "mm";
                issue.message = "Detail is " + mmDown(r.minThickness) + " thin, below the " + mm(minDetail) +
                                " nozzle; it may not print. Enlarge it";
                const double grow = roundUp((minDetail - r.minThickness) / 2 + 1e-3, 0.05);
                issue.fix = thickenFix(pb, issue.faceNames, grow, "detail", budget);
                report.issues.push_back(std::move(issue));
            }
        }
    }
};

// ----- Overhangs -----

class OverhangCheck final : public Check {
public:
    std::string id() const override { return kOverhangs; }
    std::string name() const override { return "Overhangs"; }
    std::string description() const override {
        return "Downward faces steeper than the overhang angle need support; short bridges and the bed are fine.";
    }
    json defaultOptions(const PrintSettings& s) const override {
        return {{"angle", s.overhangAngle},
                {"bridgeLength", 5.0},
                {"bedTolerance", s.layer},
                {"minArea", 5.0},
                {"suggestOrientation", true},
                {"orientationGain", 0.25},
                {"minTipAngle", 10.0},
                {"maxIssues", 25}};
    }
    void run(const AnalysisInput& in, Report& report) const override {
        const double angle = in.option(id(), "angle");
        const double bridge = in.option(id(), "bridgeLength");
        const double bedTol = in.option(id(), "bedTolerance");
        const double minArea = in.option(id(), "minArea");
        const double gain = in.option(id(), "orientationGain");
        const double minTip = in.option(id(), "minTipAngle");
        const auto maxIssues = static_cast<std::size_t>(in.option(id(), "maxIssues"));
        const bool suggest = in.options(id()).value("suggestOrientation", true);
        const double bed = in.bedLevel();

        for (const auto& pbp : in.bodies()) {
            const PreparedBody& pb = *pbp;
            const AnalysisMesh& m = pb.mesh;
            const std::size_t nt = m.triangleCount();
            std::vector<double> ang(nt, 0.0);
            std::vector<char> over(nt, 0);
            for (std::size_t t = 0; t < nt; ++t) {
                ang[t] = overhangDeg(m.normal(t));
                over[t] = ang[t] > angle + 1e-6 && topOf(m, t) > bed + bedTol;
            }
            removeBridges(m, ang, over, bridge);
            auto& heat = report.heat(pb.id, id());
            double totalArea = 0;
            std::vector<std::vector<std::uint32_t>> regions =
                triangleRegions(m, [&](std::size_t t) { return over[t] != 0; });
            std::sort(regions.begin(), regions.end(),
                      [&](const auto& a, const auto& b) { return areaOf(m, a) > areaOf(m, b); });
            std::size_t reported = 0;
            for (const auto& region : regions) {
                const double area = areaOf(m, region);
                if (area < minArea) continue;
                totalArea += area;
                double worst = 0;
                for (auto t : region) {
                    heat[t] = static_cast<float>(clamp01((ang[t] - angle) / std::max(1e-6, 90.0 - angle)));
                    worst = std::max(worst, ang[t]);
                }
                if (reported++ >= maxIssues) continue;
                Issue issue;
                issue.checkId = id();
                issue.severity = Severity::Warning;
                issue.bodyId = pb.id;
                issue.faceNames = facesOf(m, region);
                issue.location = pb.toModelPoint(areaCentroid(m, region));
                issue.value = worst;
                issue.unit = "deg";
                issue.message = "Overhang of " + fmt(worst, 0) + "° (limit " + fmt(angle, 0) + "°) over " +
                                fmt(area, 1) + " mm² needs support";
                // A rounded bottom edge prints badly; a chamfer prints clean.
                for (const auto& f : issue.faceNames)
                    if (f.find(":fillet[") != std::string::npos) {
                        Fix fix;
                        fix.kind = FixKind::EditFeature;
                        fix.commandId = "analysis.fillet_to_chamfer";
                        fix.featureType = "chamfer";
                        fix.params = {{"feature", featureOfFace(f)},
                                      {"type", "chamfer"},
                                      {"renameParams", {{"radius", "distance"}}}};
                        fix.description = "Replace the rounded bottom edge with a chamfer, which prints without support";
                        issue.fix = fix;
                        break;
                    }
                report.issues.push_back(std::move(issue));
            }

            if (!suggest || totalArea < minArea) continue;
            const Vec3 com = kernel::massProperties(pb.placed).centroid;
            const OrientationScore current = scoreOrientation(m, {0, 0, 1}, com, angle, bedTol);
            const auto best = bestOrientation(pb, com, angle, bedTol, minTip, candidateUps(m, 96));
            if (!best || sameDirection(best->up, {0, 0, 1}, 3.0)) continue;
            if (best->overhangArea > current.overhangArea * (1 - gain) || current.overhangArea - best->overhangArea < minArea)
                continue;
            Issue issue;
            issue.checkId = id();
            issue.severity = Severity::Info;
            issue.bodyId = pb.id;
            issue.location = pb.toModelPoint(com);
            issue.value = best->overhangArea;
            issue.unit = "mm2";
            issue.message = "Turning the part would cut the overhangs from " + fmt(current.overhangArea, 0) + " mm² to " +
                            fmt(best->overhangArea, 0) + " mm²";
            issue.fix = layoutFix(pb, best->up, "Turn the part to print with less support");
            report.issues.push_back(std::move(issue));
        }
    }

private:
    // Clears near-horizontal overhang triangles that span a short gap between
    // two supported edges (a bridge): the printer pulls the strands across.
    static void removeBridges(const AnalysisMesh& m, const std::vector<double>& ang, std::vector<char>& over,
                              double bridge) {
        if (bridge <= 0) return;
        const double flatDeg = 80.0;
        auto regions = triangleRegions(m, [&](std::size_t t) { return over[t] && ang[t] >= flatDeg; });
        for (const auto& region : regions) {
            // Supported boundary edges: the face beyond goes down from the edge.
            std::vector<std::uint32_t> sorted = region;
            std::sort(sorted.begin(), sorted.end());
            auto member = [&](std::int32_t t) {
                return t >= 0 && std::binary_search(sorted.begin(), sorted.end(), static_cast<std::uint32_t>(t));
            };
            struct Seg {
                P2 a, b;
            };
            std::vector<Seg> supported;
            for (auto t : region)
                for (int k = 0; k < 3; ++k) {
                    const std::int32_t nb = m.neighbors[3 * t + std::size_t(k)];
                    if (member(nb) || nb < 0) continue;
                    const std::uint32_t ia = m.indices[3 * t + std::size_t(k)];
                    const std::uint32_t ib = m.indices[3 * t + std::size_t((k + 1) % 3)];
                    const auto nbu = static_cast<std::size_t>(nb);
                    std::uint32_t third = m.indices[3 * nbu];
                    for (int j = 0; j < 3; ++j) {
                        const std::uint32_t v = m.indices[3 * nbu + std::size_t(j)];
                        if (v != ia && v != ib) third = v;
                    }
                    const Vec3 a = m.vertex(ia), b = m.vertex(ib), c = m.vertex(third);
                    if (over[nbu] && ang[nbu] >= flatDeg) continue;
                    if (c.z < std::min(a.z, b.z) - 1e-6) supported.push_back({{a.x, a.y}, {b.x, b.y}});
                }
            if (supported.size() < 2) continue;
            if (static_cast<double>(region.size()) * static_cast<double>(supported.size()) > 4e7) continue;  // too costly
            for (auto t : region) {
                const Vec3 c3 = m.centroid(t);
                const P2 c{c3.x, c3.y};
                // Nearest supported edge and the nearest one on the opposite side.
                double d1 = 1e300;
                P2 dir1{0, 0};
                std::vector<std::pair<double, P2>> hits;
                hits.reserve(supported.size());
                for (const auto& s : supported) {
                    const double dx = s.b.x - s.a.x, dy = s.b.y - s.a.y;
                    const double len2 = dx * dx + dy * dy;
                    double u = len2 > 0 ? ((c.x - s.a.x) * dx + (c.y - s.a.y) * dy) / len2 : 0;
                    u = std::clamp(u, 0.0, 1.0);
                    const P2 q{s.a.x + u * dx - c.x, s.a.y + u * dy - c.y};
                    const double d = std::hypot(q.x, q.y);
                    hits.push_back({d, q});
                    if (d < d1) d1 = d, dir1 = q;
                }
                if (d1 > bridge) continue;
                const double l1 = std::max(1e-12, std::hypot(dir1.x, dir1.y));
                double d2 = 1e300;
                for (const auto& [d, q] : hits) {
                    const double l = std::max(1e-12, std::hypot(q.x, q.y));
                    if ((q.x * dir1.x + q.y * dir1.y) / (l * l1) < -0.5) d2 = std::min(d2, d);
                }
                if (d1 + d2 <= bridge) over[t] = 0;
            }
        }
    }
};

// ----- Stability -----

class StabilityCheck final : public Check {
public:
    std::string id() const override { return kStability; }
    std::string name() const override { return "Bed contact and stability"; }
    std::string description() const override {
        return "Parts with a small footprint or a high centre of mass come loose or tip over while printing.";
    }
    json defaultOptions(const PrintSettings& s) const override {
        return {{"minTipAngle", 10.0},
                {"minContactArea", 20.0},
                {"bedTolerance", std::max(0.05, s.layer / 2)},
                {"suggestOrientation", true},
                {"maxBrim", 20.0}};
    }
    void run(const AnalysisInput& in, Report& report) const override {
        const double minTip = in.option(id(), "minTipAngle");
        const double minContact = in.option(id(), "minContactArea");
        const double bedTol = in.option(id(), "bedTolerance");
        const double maxBrim = in.option(id(), "maxBrim");
        const bool suggest = in.options(id()).value("suggestOrientation", true);
        const double overhang = in.settings().overhangAngle;
        for (const auto& pbp : in.bodies()) {
            const PreparedBody& pb = *pbp;
            const AnalysisMesh& m = pb.mesh;
            const Vec3 com = kernel::massProperties(pb.placed).centroid;
            if (pb.box.first.z > in.bedLevel() + bedTol) {
                Issue issue;
                issue.checkId = id();
                issue.severity = Severity::Warning;
                issue.bodyId = pb.id;
                issue.location = pb.toModelPoint({com.x, com.y, pb.box.first.z});
                issue.value = pb.box.first.z - in.bedLevel();
                issue.unit = "mm";
                issue.message = "The part does not touch the bed (" + mm(issue.value) +
                                " above it); it rests on other parts or needs support";
                report.issues.push_back(std::move(issue));
                continue;
            }
            const OrientationScore s = scoreOrientation(m, {0, 0, 1}, com, overhang, bedTol);
            auto& heat = report.heat(pb.id, id());
            const double height = s.height;
            const bool smallContact = s.contactArea < minContact && height > 2 * std::sqrt(std::max(s.contactArea, 1e-6));
            const bool tips = s.tipAngle < minTip;
            if (!smallContact && !tips) continue;
            for (std::size_t t = 0; t < m.triangleCount(); ++t)
                if (topOf(m, t) <= pb.box.first.z + bedTol && m.normal(t).z < -0.9) heat[t] = 1.0f;

            Issue issue;
            issue.checkId = id();
            issue.severity = s.tipAngle <= 0 ? Severity::Error : Severity::Warning;
            issue.bodyId = pb.id;
            issue.location = pb.toModelPoint({com.x, com.y, pb.box.first.z});
            issue.value = s.tipAngle;
            issue.unit = "deg";
            if (s.tipAngle <= 0)
                issue.message = "The centre of mass is outside the bed contact: the part falls over";
            else if (tips)
                issue.message = "Tall, thin part: it stands on " + fmt(s.contactArea, 1) + " mm² and tips over when it leans " +
                                fmt(s.tipAngle, 1) + "°";
            else
                issue.message = "Small bed contact (" + fmt(s.contactArea, 1) + " mm² for a " + mm(height) +
                                " tall part); it may come loose";
            for (std::size_t t = 0; t < m.triangleCount(); ++t)
                if (topOf(m, t) <= pb.box.first.z + bedTol && m.normal(t).z < -0.9) {
                    issue.faceNames.push_back(m.faceName(t));
                }
            std::sort(issue.faceNames.begin(), issue.faceNames.end());
            issue.faceNames.erase(std::unique(issue.faceNames.begin(), issue.faceNames.end()), issue.faceNames.end());

            if (suggest) {
                std::optional<OrientationScore> best;
                for (const Vec3& up : candidateUps(m, 64)) {
                    OrientationScore c = scoreOrientation(m, up, com, overhang, bedTol);
                    if (c.tipAngle < minTip || c.contactArea < std::min(minContact, 4 * s.contactArea + 1)) continue;
                    if (!best || c.overhangArea < best->overhangArea - 1e-6 ||
                        (std::abs(c.overhangArea - best->overhangArea) <= 1e-6 && c.tipAngle > best->tipAngle))
                        best = c;
                }
                if (best && !sameDirection(best->up, {0, 0, 1}, 3.0))
                    issue.fix = layoutFix(pb, best->up,
                                          "Lay the part down so it stands on " + fmt(best->contactArea, 0) + " mm²");
            }
            // Brim: widen the footprint until the part can lean minTip.
            const double h = std::max(com.z - pb.box.first.z, 1e-6);
            double brim = h * (std::tan(radians(minTip)) - std::tan(radians(std::max(s.tipAngle, -80.0))));
            brim = std::clamp(roundUp(std::max(brim, 3.0), 1.0), 3.0, maxBrim);
            Fix b;
            b.kind = FixKind::Slicer;
            b.commandId = "print.brim";
            b.params = {{"body", pb.id}, {"brimWidth", brim}};
            b.description = "Print a " + mm(brim) + " brim to hold the part on the bed";
            if (issue.fix) issue.alternatives.push_back(b);
            else issue.fix = b;
            report.issues.push_back(std::move(issue));
        }
    }
};

// ----- Load across the layers -----

class LoadCheck final : public Check {
public:
    std::string id() const override { return kLoad; }
    std::string name() const override { return "Load across layers"; }
    std::string description() const override {
        return "Printed parts are weakest when a load pulls the layers apart; orient them so loads run along the layers.";
    }
    json defaultOptions(const PrintSettings&) const override { return {{"maxAngle", 30.0}, {"minTipAngle", 10.0}}; }
    void run(const AnalysisInput& in, Report& report) const override {
        const double maxAngle = in.option(id(), "maxAngle");
        const double minTip = in.option(id(), "minTipAngle");
        const double overhang = in.settings().overhangAngle;
        const double bedTol = std::max(0.05, in.settings().layer / 2);
        for (const auto& pbp : in.bodies()) {
            const PreparedBody& pb = *pbp;
            if (!pb.load) continue;
            const Vec3 d = *pb.load;
            const double across = degrees(std::asin(std::min(1.0, std::abs(d.z))));
            if (across <= maxAngle) continue;
            auto& heat = report.heat(pb.id, id());
            const float v = static_cast<float>(clamp01((across - maxAngle) / std::max(1e-6, 90.0 - maxAngle)));
            std::fill(heat.begin(), heat.end(), v);

            Issue issue;
            issue.checkId = id();
            issue.severity = Severity::Warning;
            issue.bodyId = pb.id;
            const Vec3 com = kernel::massProperties(pb.placed).centroid;
            issue.location = pb.toModelPoint(com);
            issue.value = across;
            issue.unit = "deg";
            issue.message = "The load pulls across the layers (" + fmt(across, 0) +
                            "° to the layer plane); layers come apart much more easily than they break";
            // Up directions perpendicular to the load keep it along the layers.
            const auto [u, w] = planeAxes(d);
            std::vector<Vec3> ups;
            for (int i = 0; i < 72; ++i) {
                const double a = 2 * std::numbers::pi * i / 72;
                ups.push_back(u * std::cos(a) + w * std::sin(a));
            }
            for (const Vec3& c : candidateUps(pb.mesh, 0))
                if (std::abs(dot(c, d)) < std::sin(radians(maxAngle / 2))) ups.push_back(c);
            std::optional<OrientationScore> best = bestOrientation(pb, com, overhang, bedTol, minTip, ups);
            if (!best) best = bestOrientation(pb, com, overhang, bedTol, -90.0, ups);
            if (best)
                issue.fix = layoutFix(pb, best->up, "Turn the part so the load runs along the layers");
            report.issues.push_back(std::move(issue));
        }
    }
};

}  // namespace

std::unique_ptr<Check> makeThinWallCheck() { return std::make_unique<ThinWallCheck>(); }
std::unique_ptr<Check> makeSmallDetailCheck() { return std::make_unique<SmallDetailCheck>(); }
std::unique_ptr<Check> makeOverhangCheck() { return std::make_unique<OverhangCheck>(); }
std::unique_ptr<Check> makeStabilityCheck() { return std::make_unique<StabilityCheck>(); }
std::unique_ptr<Check> makeLoadCheck() { return std::make_unique<LoadCheck>(); }

}  // namespace modeler::analysis::detail
