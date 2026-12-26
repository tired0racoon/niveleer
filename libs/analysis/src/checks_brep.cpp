// Checks that look at the exact geometry: horizontal holes, sharp bottom
// edges, oversize parts and clearance between parts. Also the registry of
// built-in checks.
// SPDX-License-Identifier: MIT
#include "checks.h"
#include "modeler/analysis/repair.h"
#include "geometry.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepBndLib.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <ElSLib.hxx>
#include <GProp_GProps.hxx>
#include <Geom2d_Curve.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <gp_Ax1.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Quaternion.hxx>

#include <algorithm>
#include <cmath>
#include <limits>

namespace modeler::analysis::detail {

using nlohmann::json;

namespace {

// Outward normal of a face at (u, v).
std::optional<Vec3> faceNormal(const TopoDS_Face& face, const BRepAdaptor_Surface& s, double u, double v) {
    gp_Pnt p;
    gp_Vec du, dv;
    s.D1(u, v, p, du, dv);
    gp_Vec n = du.Crossed(dv);
    if (n.Magnitude() < 1e-12) return std::nullopt;
    n.Normalize();
    if (face.Orientation() == TopAbs_REVERSED) n.Reverse();
    return toVec(n);
}

// Lowest level of a shape along `up`, from its exact geometry.
double lowestLevel(const TopoDS_Shape& shape, const Vec3& up) {
    gp_Trsf toZ;
    const Vec3 d = normalized(up);
    if (!sameDirection(d, {0, 0, 1}, 1e-6)) {
        if (sameDirection(d, {0, 0, -1}, 1e-6)) toZ.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)), std::numbers::pi);
        else toZ.SetRotation(gp_Quaternion(toGpVec(d), gp_Vec(0, 0, 1)));
    }
    Bnd_Box box;
    BRepBndLib::AddOptimal(shape.Moved(TopLoc_Location(toZ)), box, false, false);
    if (box.IsVoid()) return 0;
    double x0, y0, z0, x1, y1, z1;
    box.Get(x0, y0, z0, x1, y1, z1);
    return z0;
}

}  // namespace

BedContour findBedContour(const kernel::Body& body, const Vec3& upIn, double tolerance, double sharpDeg) {
    BedContour out;
    const Vec3 up = normalized(upIn);
    if (length(up) < 0.5) throw std::invalid_argument("The up direction must not be zero");
    ShapeMap faces;
    TopExp::MapShapes(body.shape, TopAbs_FACE, faces);
    const double lowest = lowestLevel(body.shape, up);
    std::vector<char> isBed(static_cast<std::size_t>(faces.Extent()), 0);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face& f = TopoDS::Face(faces(i));
        BRepAdaptor_Surface s(f, false);
        if (s.GetType() != GeomAbs_Plane) continue;
        const gp_Pln pl = s.Plane();
        Vec3 n = toVec(pl.Axis().Direction());
        if (f.Orientation() == TopAbs_REVERSED) n = -n;
        if (!sameDirection(n, -up, 1.0)) continue;
        if (std::abs(dot(toVec(pl.Location()), up) - lowest) > tolerance) continue;
        isBed[std::size_t(i - 1)] = 1;
        out.bedFaces.push_back(i - 1);
    }
    if (out.bedFaces.empty()) return out;

    EdgeFaceMap edgeFaces;
    TopExp::MapShapesAndAncestors(body.shape, TopAbs_EDGE, TopAbs_FACE, edgeFaces);
    ShapeMap done;
    for (int bf : out.bedFaces) {
        const TopoDS_Face& bed = TopoDS::Face(faces(bf + 1));
        for (TopExp_Explorer ex(bed, TopAbs_EDGE); ex.More(); ex.Next()) {
            const TopoDS_Edge& e = TopoDS::Edge(ex.Current());
            if (BRep_Tool::Degenerated(e) || done.Contains(e)) continue;
            done.Add(e);
            const int k = edgeFaces.FindIndex(e);
            if (k == 0) continue;
            for (const TopoDS_Shape& other : edgeFaces.FindFromIndex(k)) {
                const int oi = faces.FindIndex(other);
                if (oi == 0 || isBed[std::size_t(oi - 1)]) continue;
                const TopoDS_Face& side = TopoDS::Face(other);
                double first = 0, last = 0;
                Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(e, side, first, last);
                if (pc.IsNull()) continue;
                const gp_Pnt2d uv = pc->Value(0.5 * (first + last));
                BRepAdaptor_Surface ss(side, false);
                const auto n = faceNormal(side, ss, uv.X(), uv.Y());
                if (!n) continue;
                const double angle = degrees(std::acos(std::clamp(dot(*n, -up), -1.0, 1.0)));
                if (angle <= sharpDeg) continue;
                const std::string name = kernel::nameOf(body, e);
                if (name.empty()) continue;
                out.edges.push_back({name, oi - 1, angle});
                break;
            }
        }
    }
    return out;
}

namespace {

constexpr const char* kHoles = "horizontal_holes";
constexpr const char* kElephant = "elephant_foot";
constexpr const char* kOversize = "oversize";
constexpr const char* kClearance = "clearance";

// ----- Horizontal holes -----

class HorizontalHoleCheck final : public Check {
public:
    std::string id() const override { return kHoles; }
    std::string name() const override { return "Horizontal holes"; }
    std::string description() const override {
        return "The top of a round hole lying on its side is a flat ceiling that sags; a teardrop shape prints clean.";
    }
    json defaultOptions(const PrintSettings& s) const override {
        return {{"minDiameter", 2.0}, {"maxTilt", 15.0}, {"angle", s.overhangAngle}};
    }
    void run(const AnalysisInput& in, Report& report) const override {
        const double minDiameter = in.option(id(), "minDiameter");
        const double maxTilt = in.option(id(), "maxTilt");
        const double angle = in.option(id(), "angle");
        for (const auto& pbp : in.bodies()) {
            const PreparedBody& pb = *pbp;
            ShapeMap faces;
            TopExp::MapShapes(pb.placed.shape, TopAbs_FACE, faces);
            auto& heat = report.heat(pb.id, id());
            struct Seen {
                Vec3 point, dir;
                double r;
            };
            std::vector<Seen> seen;
            for (int fi = 1; fi <= faces.Extent(); ++fi) {
                const TopoDS_Face& face = TopoDS::Face(faces(fi));
                BRepAdaptor_Surface s(face, true);
                if (s.GetType() != GeomAbs_Cylinder) continue;
                const gp_Cylinder cyl = s.Cylinder();
                const double r = cyl.Radius();
                if (2 * r < minDiameter) continue;
                const Vec3 axis = toVec(cyl.Axis().Direction());
                if (std::abs(axis.z) > std::sin(radians(maxTilt))) continue;
                const Vec3 origin = toVec(cyl.Location());

                double u0, u1, v0, v1;
                BRepTools::UVBounds(face, u0, u1, v0, v1);
                // A hole: the face's outward normal points towards the axis.
                const double um = 0.5 * (u0 + u1), vm = 0.5 * (v0 + v1);
                const auto n = faceNormal(face, s, um, vm);
                if (!n) continue;
                const Vec3 p = toVec(s.Value(um, vm));
                const Vec3 radial = (p - origin) - axis * dot(p - origin, axis);
                if (dot(*n, radial) >= 0) continue;

                // Is the top of the hole still a round ceiling? Sample along its length.
                const Vec3 upPerp = normalized(Vec3{0, 0, 1} - axis * axis.z);
                bool topPresent = false;
                Vec3 topPoint;
                for (int k = 0; k < 5 && !topPresent; ++k) {
                    const double v = v0 + (v1 - v0) * (0.1 + 0.2 * k);
                    const Vec3 onAxis = origin + axis * v;
                    const Vec3 t = onAxis + upPerp * r;
                    double u = 0, vv = 0;
                    ElSLib::Parameters(cyl, toPnt(t), u, vv);
                    const double period = 2 * std::numbers::pi;
                    while (u < u0 - 1e-9) u += period;
                    while (u > u1 + 1e-9) u -= period;
                    BRepClass_FaceClassifier cls(face, gp_Pnt2d(u, vv), 1e-7);
                    if (cls.State() == TopAbs_IN || cls.State() == TopAbs_ON) {
                        topPresent = true;
                        topPoint = t;
                    }
                }
                if (!topPresent) continue;
                // One issue per hole even when it is split into several faces.
                bool dup = false;
                for (const auto& sn : seen)
                    if (std::abs(sn.r - r) < 1e-6 && std::abs(std::abs(dot(sn.dir, axis)) - 1) < 1e-9 &&
                        length(cross(origin - sn.point, sn.dir)) < 1e-6)
                        dup = true;
                if (dup) continue;
                seen.push_back({origin, axis, r});

                for (std::size_t t = 0; t < pb.mesh.triangleCount(); ++t) {
                    if (pb.mesh.triangleFace[t] != static_cast<std::uint32_t>(fi - 1)) continue;
                    const double down = -pb.mesh.normal(t).z;
                    if (down <= 0) continue;
                    const double a = degrees(std::asin(std::min(1.0, down)));
                    if (a > angle) heat[t] = static_cast<float>(std::clamp((a - angle) / std::max(1e-6, 90.0 - angle), 0.25, 1.0));
                }

                const std::string faceName = pb.placed.faceNames[std::size_t(fi - 1)];
                Issue issue;
                issue.checkId = id();
                issue.severity = Severity::Warning;
                issue.bodyId = pb.id;
                issue.faceNames = {faceName};
                issue.location = pb.toModelPoint(topPoint);
                issue.value = 2 * r;
                issue.unit = "mm";
                issue.message = "Horizontal hole of " + mm(2 * r) +
                                " diameter: its top is a flat ceiling that sags without support";
                Fix fix;
                fix.kind = FixKind::Feature;
                fix.commandId = "analysis.teardrop_hole";
                fix.featureType = "teardrop_hole";
                fix.params = {{"body", pb.id},
                              {"face", pb.id + "|" + faceName},
                              {"angle", angleExpr(angle)},
                              {"up", vecJson(normalized(pb.toModelDirection({0, 0, 1})))},
                              {"flatTop", false}};
                fix.description = "Give the hole a pointed teardrop top that prints without support";
                issue.fix = fix;
                Fix flat = fix;
                flat.params["flatTop"] = true;
                flat.description = "Give the hole a teardrop top cut flat, a short bridge";
                issue.alternatives.push_back(flat);
                report.issues.push_back(std::move(issue));
            }
        }
    }
};

// ----- Elephant foot -----

class ElephantFootCheck final : public Check {
public:
    std::string id() const override { return kElephant; }
    std::string name() const override { return "Sharp bottom edges"; }
    std::string description() const override {
        return "The first layers are squashed and bulge out (\"elephant foot\"); a small chamfer along the bed "
               "contour hides it.";
    }
    json defaultOptions(const PrintSettings&) const override {
        return {{"chamfer", 0.5}, {"bedTolerance", 0.05}, {"sharpAngle", 50.0}};
    }
    void run(const AnalysisInput& in, Report& report) const override {
        const double size = std::clamp(in.option(id(), "chamfer"), 0.1, 5.0);
        const double tol = in.option(id(), "bedTolerance");
        const double sharp = in.option(id(), "sharpAngle");
        for (const auto& pbp : in.bodies()) {
            const PreparedBody& pb = *pbp;
            if (pb.box.first.z > in.bedLevel() + std::max(tol, 1e-3)) continue;  // not on the bed
            const BedContour bc = findBedContour(pb.placed, {0, 0, 1}, tol, sharp);
            if (bc.edges.empty()) continue;
            auto& heat = report.heat(pb.id, id());
            std::vector<char> side(pb.placed.faceNames.size(), 0);
            for (const auto& e : bc.edges) side[std::size_t(e.sideFace)] = 1;
            const double bedZ = pb.box.first.z;
            const double reach = std::max(3 * size, 1.0);
            std::vector<std::uint32_t> bedTris;
            std::vector<char> bed(pb.placed.faceNames.size(), 0);
            for (int f : bc.bedFaces) bed[std::size_t(f)] = 1;
            for (std::size_t t = 0; t < pb.mesh.triangleCount(); ++t) {
                const std::uint32_t f = pb.mesh.triangleFace[t];
                if (bed[f]) bedTris.push_back(static_cast<std::uint32_t>(t));
                if (!side[f]) continue;
                double lowZ = 1e300;
                for (int k = 0; k < 3; ++k) lowZ = std::min(lowZ, pb.mesh.corner(t, k).z);
                if (lowZ <= bedZ + tol) heat[t] = 1.0f;
                else if (lowZ <= bedZ + reach) heat[t] = std::max(heat[t], static_cast<float>(1.0 - (lowZ - bedZ) / reach));
            }
            Issue issue;
            issue.checkId = id();
            issue.severity = Severity::Info;
            issue.bodyId = pb.id;
            for (int f : bc.bedFaces) issue.faceNames.push_back(pb.placed.faceNames[std::size_t(f)]);
            issue.location = pb.toModelPoint(areaCentroid(pb.mesh, bedTris));
            issue.value = static_cast<double>(bc.edges.size());
            issue.unit = "edges";
            issue.message = std::to_string(bc.edges.size()) +
                            " sharp edges along the bed contour; the first layers bulge out there "
                            "(\"elephant foot\")";
            Fix fix;
            fix.kind = FixKind::Feature;
            fix.commandId = "analysis.bed_chamfer";
            fix.featureType = "bed_chamfer";
            fix.params = {{"body", pb.id},
                          {"size", lengthExpr(size)},
                          {"tolerance", lengthExpr(tol)},
                          {"up", vecJson(normalized(pb.toModelDirection({0, 0, 1})))}};
            fix.description = "Chamfer the bed contour by " + mm(size);
            issue.fix = fix;
            report.issues.push_back(std::move(issue));
        }
    }
};

// ----- Oversize -----

struct Fit {
    bool fits = false;
    double rotateZ = 0;  // deg
};

class OversizeCheck final : public Check {
public:
    std::string id() const override { return kOversize; }
    std::string name() const override { return "Larger than the bed"; }
    std::string description() const override {
        return "The part does not fit in the printer's build volume; turn it or split it.";
    }
    json defaultOptions(const PrintSettings&) const override { return {{"margin", 0.0}, {"minTipAngle", 10.0}}; }
    void run(const AnalysisInput& in, Report& report) const override {
        const PrintSettings& s = in.settings();
        const double margin = in.option(id(), "margin");
        const double minTip = in.option(id(), "minTipAngle");
        const double bx = s.bedX - 2 * margin, by = s.bedY - 2 * margin, bz = s.bedZ;
        for (const auto& pbp : in.bodies()) {
            const PreparedBody& pb = *pbp;
            const AnalysisMesh& m = pb.mesh;
            const std::size_t nv = m.coarseVertexCount ? m.coarseVertexCount : m.vertexCount();
            std::vector<Vec3> pts;
            pts.reserve(nv);
            for (std::size_t i = 0; i < nv; ++i) pts.push_back(m.vertex(i));
            const double height = pb.box.second.z - pb.box.first.z;
            const double ex = pb.box.second.x - pb.box.first.x, ey = pb.box.second.y - pb.box.first.y;
            const Fit asIs = fitsBed(project(pts, {0, 0, 1}), height, s, bx, by, bz, false);
            if (asIs.fits) continue;

            Issue issue;
            issue.checkId = id();
            issue.severity = Severity::Error;
            issue.bodyId = pb.id;
            const Vec3 centre = (pb.box.first + pb.box.second) * 0.5;
            issue.location = pb.toModelPoint(centre);
            const double over = s.roundBed
                                    ? std::max(2 * enclosingCircle(project(pts, {0, 0, 1})).second - bx, height - bz)
                                    : std::max({ex - bx, ey - by, height - bz});
            issue.value = std::max(over, 0.0);
            issue.unit = "mm";
            issue.message = "The part (" + fmt(ex, 0) + " x " + fmt(ey, 0) + " x " + fmt(height, 0) +
                            " mm) is larger than the build volume (" +
                            (s.roundBed ? "diameter " + fmt(s.bedX, 0) : fmt(s.bedX, 0) + " x " + fmt(s.bedY, 0)) + " x " +
                            fmt(s.bedZ, 0) + " mm)";
            paintOutside(pb, report.heat(pb.id, id()), s, bx, by, bz);

            const Fit turned = fitsBed(project(pts, {0, 0, 1}), height, s, bx, by, bz, true);
            if (turned.fits) {
                Fix f;
                f.kind = FixKind::Layout;
                f.commandId = "print.orient";
                f.params = {{"body", pb.id}, {"rotateZ", turned.rotateZ}};
                f.description = "Turn the part by " + fmt(turned.rotateZ, 0) + "° on the bed so it fits";
                issue.fix = f;
            } else {
                // Lay it another way.
                const Vec3 com = kernel::massProperties(pb.placed).centroid;
                std::optional<std::pair<OrientationScore, Fit>> best;
                for (const Vec3& up : candidateUps(m, 64)) {
                    const auto proj = project(pts, up);
                    double lo = 1e300, hi = -1e300;
                    for (const auto& p : pts) lo = std::min(lo, dot(p, up)), hi = std::max(hi, dot(p, up));
                    const Fit fit = fitsBed(proj, hi - lo, s, bx, by, bz, true);
                    if (!fit.fits) continue;
                    const OrientationScore sc = scoreOrientation(m, up, com, s.overhangAngle, std::max(0.05, s.layer / 2));
                    if (sc.tipAngle < minTip) continue;  // standing on an edge or a corner
                    if (!best || sc.overhangArea < best->first.overhangArea - 1e-6 ||
                        (std::abs(sc.overhangArea - best->first.overhangArea) <= 1e-6 &&
                         sc.contactArea > best->first.contactArea))
                        best = std::make_pair(sc, fit);
                }
                if (best) {
                    Fix f;
                    f.kind = FixKind::Layout;
                    f.commandId = "print.orient";
                    f.params = {{"body", pb.id},
                                {"up", vecJson(normalized(pb.toModelDirection(best->first.up)))},
                                {"rotateZ", best->second.rotateZ}};
                    f.description = "Lay the part another way so it fits";
                    issue.fix = f;
                } else {
                    // Too big in every orientation: split it (stage D).
                    Vec3 axis{1, 0, 0};
                    double longest = ex;
                    if (ey > longest) axis = {0, 1, 0}, longest = ey;
                    if (height > longest) axis = {0, 0, 1}, longest = height;
                    const double fitLen = axis.z > 0.5 ? bz : (s.roundBed ? bx : std::hypot(bx, by));
                    const int pieces = static_cast<int>(std::ceil(longest / std::max(fitLen, 1e-6)));
                    Fix f;
                    f.kind = FixKind::Advice;
                    f.commandId = "print.split";
                    f.params = {{"body", pb.id},
                                {"axis", vecJson(normalized(pb.toModelDirection(axis)))},
                                {"pieces", std::max(pieces, 2)}};
                    f.description = "Split the part into " + std::to_string(std::max(pieces, 2)) +
                                    " pieces with connectors and print them separately";
                    issue.fix = f;
                }
            }
            report.issues.push_back(std::move(issue));
        }
    }

private:
    static std::vector<P2> project(const std::vector<Vec3>& pts, const Vec3& up) {
        // The minimal rotation that brings `up` onto +Z, then x and y.
        gp_Trsf r;
        const Vec3 d = normalized(up);
        if (!sameDirection(d, {0, 0, 1}, 1e-6)) {
            if (sameDirection(d, {0, 0, -1}, 1e-6)) r.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)), std::numbers::pi);
            else r.SetRotation(gp_Quaternion(toGpVec(d), gp_Vec(0, 0, 1)));
        }
        std::vector<P2> out;
        out.reserve(pts.size());
        for (const auto& p : pts) {
            gp_Pnt q = toPnt(p);
            q.Transform(r);
            out.push_back({q.X(), q.Y()});
        }
        return convexHull(std::move(out));
    }

    static Fit fitsBed(const std::vector<P2>& hull, double height, const PrintSettings& s, double bx, double by,
                       double bz, bool allowTurn) {
        Fit f;
        if (height > bz + 1e-6) return f;
        if (s.roundBed) {
            f.fits = 2 * enclosingCircle(hull).second <= bx + 1e-6;
            return f;
        }
        auto ok = [&](double a) {
            const auto [w, h] = rotatedExtent(hull, a);
            return w <= bx + 1e-6 && h <= by + 1e-6;
        };
        if (ok(0)) {
            f.fits = true;
            return f;
        }
        if (!allowTurn) return f;
        // Smallest turn that fits, in half-degree steps either way.
        for (int i = 1; i <= 360; ++i) {
            for (int sign : {1, -1}) {
                const double deg = sign * 0.5 * i;
                if (ok(radians(deg))) {
                    f.fits = true;
                    f.rotateZ = deg;
                    return f;
                }
            }
        }
        return f;
    }

    static void paintOutside(const PreparedBody& pb, std::vector<float>& heat, const PrintSettings& s, double bx,
                             double by, double bz) {
        const Vec3 c = (pb.box.first + pb.box.second) * 0.5;
        const double z0 = pb.box.first.z;
        for (std::size_t t = 0; t < pb.mesh.triangleCount(); ++t) {
            bool out = false;
            for (int k = 0; k < 3 && !out; ++k) {
                const Vec3 p = pb.mesh.corner(t, k);
                const double dx = p.x - c.x, dy = p.y - c.y;
                if (p.z - z0 > bz) out = true;
                else if (s.roundBed) out = std::hypot(dx, dy) > bx / 2;
                else out = std::abs(dx) > bx / 2 || std::abs(dy) > by / 2;
            }
            if (out) heat[t] = 1.0f;
        }
    }
};

// ----- Clearance between bodies -----

class ClearanceCheck final : public Check {
public:
    std::string id() const override { return kClearance; }
    std::string name() const override { return "Clearance between parts"; }
    std::string description() const override {
        return "Parts printed in place need a gap of a few tenths of a millimetre, or they fuse together.";
    }
    json defaultOptions(const PrintSettings& s) const override { return {{"minClearance", s.minClearance}}; }
    void run(const AnalysisInput& in, Report& report) const override {
        const double minGap = in.option(id(), "minClearance");
        const auto& bodies = in.bodies();
        for (std::size_t i = 0; i < bodies.size(); ++i)
            for (std::size_t j = i + 1; j < bodies.size(); ++j) checkPair(*bodies[i], *bodies[j], minGap, report);
    }

private:
    static bool boxesNear(const PreparedBody& a, const PreparedBody& b, double gap) {
        return a.box.first.x <= b.box.second.x + gap && b.box.first.x <= a.box.second.x + gap &&
               a.box.first.y <= b.box.second.y + gap && b.box.first.y <= a.box.second.y + gap &&
               a.box.first.z <= b.box.second.z + gap && b.box.first.z <= a.box.second.z + gap;
    }

    static double commonVolume(const TopoDS_Shape& a, const TopoDS_Shape& b) {
        try {
            BRepAlgoAPI_Common common(a, b);
            if (!common.IsDone() || common.HasErrors()) return 0;
            GProp_GProps g;
            BRepGProp::VolumeProperties(common.Shape(), g);
            return std::abs(g.Mass());
        } catch (const Standard_Failure&) {
            return 0;
        }
    }

    // Faces of `a` closer than `gap` to body `b` and facing it there (a face
    // that only comes close along its border, a side face, is left out).
    static std::vector<std::string> facesNear(const PreparedBody& a, const PreparedBody& b, double gap) {
        std::vector<std::string> out;
        ShapeMap faces;
        TopExp::MapShapes(a.placed.shape, TopAbs_FACE, faces);
        Bnd_Box other;
        BRepBndLib::Add(b.placed.shape, other);
        other.Enlarge(gap + 1e-6);
        for (int i = 1; i <= faces.Extent(); ++i) {
            Bnd_Box fb;
            BRepBndLib::Add(faces(i), fb);
            if (fb.IsOut(other)) continue;
            BRepExtrema_DistShapeShape d(faces(i), b.placed.shape);
            if (!d.IsDone() || d.Value() >= gap - 1e-9) continue;
            bool facing = d.Value() < 1e-6;
            const TopoDS_Face& face = TopoDS::Face(faces(i));
            BRepAdaptor_Surface surf(face, false);
            ShapeAnalysis_Surface sas(BRep_Tool::Surface(face));
            for (int s = 1; s <= d.NbSolution() && !facing; ++s) {
                const gp_Pnt2d uv = sas.ValueOfUV(d.PointOnShape1(s), 1e-6);
                const auto n = faceNormal(face, surf, uv.X(), uv.Y());
                const Vec3 w = toVec(d.PointOnShape2(s)) - toVec(d.PointOnShape1(s));
                facing = n && dot(*n, normalized(w)) > 0.5;
            }
            if (facing) out.push_back(a.placed.faceNames[std::size_t(i - 1)]);
        }
        return out;
    }

    static void paint(const PreparedBody& a, const PreparedBody& b, double gap, std::vector<float>& heat) {
        for (std::size_t t = 0; t < a.mesh.triangleCount(); ++t) {
            const auto near = b.bvh().nearest(a.mesh.centroid(t), gap);
            if (!near) continue;
            heat[t] = std::max(heat[t], static_cast<float>(std::clamp(1.0 - near->distance / gap, 0.0, 1.0)));
        }
    }

    static void checkPair(const PreparedBody& a, const PreparedBody& b, double gap, Report& report) {
        if (!boxesNear(a, b, gap)) return;
        BRepExtrema_DistShapeShape dist(a.placed.shape, b.placed.shape);
        if (!dist.IsDone()) return;
        const double d = dist.Value();
        if (d >= gap - 1e-9) return;
        // Fix the smaller part (usually the pin, not the frame around it).
        const bool aSmaller = kernel::massProperties(a.placed).volume <= kernel::massProperties(b.placed).volume;
        const PreparedBody& small = aSmaller ? a : b;
        const PreparedBody& large = aSmaller ? b : a;
        paint(a, b, std::max(gap, 1e-3), report.heat(a.id, kClearance));
        paint(b, a, std::max(gap, 1e-3), report.heat(b.id, kClearance));

        Issue issue;
        issue.checkId = kClearance;
        issue.bodyId = small.id;
        issue.relatedBodies = {large.id};
        issue.faceNames = facesNear(small, large, std::max(gap, 1e-3));
        Vec3 mid{};
        if (dist.NbSolution() > 0) mid = (toVec(dist.PointOnShape1(1)) + toVec(dist.PointOnShape2(1))) * 0.5;
        issue.location = small.toModelPoint(mid);
        issue.unit = "mm";
        const std::string names = "'" + (small.name.empty() ? small.id : small.name) + "' and '" +
                                  (large.name.empty() ? large.id : large.name) + "'";
        if (d < 1e-6) {
            const double overlap = commonVolume(a.placed.shape, b.placed.shape);
            issue.severity = Severity::Error;
            issue.value = overlap > 1e-9 ? -overlap : 0;
            issue.unit = overlap > 1e-9 ? "mm3" : "mm";
            issue.message = overlap > 1e-9
                                ? "Parts " + names + " overlap by " + fmt(overlap, 2) + " mm³; printed in place they become one"
                                : "Parts " + names + " touch; printed in place they fuse together";
            Fix f;
            f.kind = FixKind::Advice;
            f.description = "Move the parts apart or cut one with the other plus a " + mm(gap) + " gap";
            issue.fix = f;
        } else {
            issue.severity = Severity::Warning;
            issue.value = d;
            issue.message = "Parts " + names + " are only " + mmDown(d) + " apart; printed in place they need at least " +
                            mm(gap) + " to move freely";
            if (!issue.faceNames.empty()) {
                const double shrink = roundUp(gap - d + 0.02, 0.05);
                Fix f;
                f.kind = FixKind::Feature;
                f.commandId = "analysis.thicken_faces";
                f.featureType = "thicken_faces";
                f.params = {{"body", small.id}, {"faces", faceRefs(small.id, issue.faceNames)}, {"distance", lengthExpr(-shrink)}};
                f.description = "Move the close faces of '" + (small.name.empty() ? small.id : small.name) + "' inwards by " +
                                mm(shrink);
                bool works = true;
                try {
                    thickenFaces(small.model, issue.faceNames, -shrink, "verify");
                } catch (const std::exception&) {
                    works = false;
                }
                if (works) {
                    issue.fix = f;
                } else {
                    Fix adv;
                    adv.kind = FixKind::Advice;
                    adv.description = "Open the gap to at least " + mm(gap) + " where the parts are made";
                    issue.fix = adv;
                }
            }
        }
        report.issues.push_back(std::move(issue));
    }
};

}  // namespace

std::unique_ptr<Check> makeHorizontalHoleCheck() { return std::make_unique<HorizontalHoleCheck>(); }
std::unique_ptr<Check> makeElephantFootCheck() { return std::make_unique<ElephantFootCheck>(); }
std::unique_ptr<Check> makeOversizeCheck() { return std::make_unique<OversizeCheck>(); }
std::unique_ptr<Check> makeClearanceCheck() { return std::make_unique<ClearanceCheck>(); }

}  // namespace modeler::analysis::detail

namespace modeler::analysis {

void registerBuiltinChecks(CheckRegistry& r) {
    r.add(detail::makeThinWallCheck());
    r.add(detail::makeOverhangCheck());
    r.add(detail::makeHorizontalHoleCheck());
    r.add(detail::makeElephantFootCheck());
    r.add(detail::makeSmallDetailCheck());
    r.add(detail::makeStabilityCheck());
    r.add(detail::makeOversizeCheck());
    r.add(detail::makeClearanceCheck());
    r.add(detail::makeLoadCheck());
}

}  // namespace modeler::analysis
