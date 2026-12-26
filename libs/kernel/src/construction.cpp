// Extrude up to a face, construction geometry (axes, points, planes across
// curves) and edge corners for interactive handles.
// SPDX-License-Identifier: MIT
#include "internal.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepIntCurveSurface_Inter.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GProp_GProps.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <Geom_Surface.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Vertex.hxx>
#include <BRep_Builder.hxx>
#include <gp_Ax3.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <limits>

namespace modeler::kernel {

using namespace detail;

namespace {

double boxDiagonal(const TopoDS_Shape& s) {
    Bnd_Box b;
    BRepBndLib::Add(s, b);
    if (b.IsVoid()) return 0;
    return b.CornerMin().Distance(b.CornerMax());
}

}  // namespace

TopoDS_Shape firstFaceHit(const TopoDS_Shape& body, const Vec3& origin, const Vec3& direction) {
    return guarded("Ray test", [&]() -> TopoDS_Shape {
        BRepIntCurveSurface_Inter inter;
        inter.Init(body, gp_Lin(toPnt(origin), toDir(direction)), 1e-6);
        double best = std::numeric_limits<double>::max();
        TopoDS_Shape hit;
        for (; inter.More(); inter.Next()) {
            const double w = inter.W();
            if (w > 1e-6 && w < best) {
                best = w;
                hit = inter.Face();
            }
        }
        return hit;
    });
}

Body extrudeToFace(const std::vector<Profile>& profiles, const Vec3& direction, const TopoDS_Shape& target,
                   const std::string& featureId) {
    if (profiles.empty()) throw KernelError("Select at least one profile");
    if (target.IsNull() || target.ShapeType() != TopAbs_FACE) throw KernelError("Select the face to extrude up to");
    return guarded("Extrude", [&] {
        BRep_Builder bb;
        TopoDS_Compound all;
        bb.MakeCompound(all);
        for (const auto& p : profiles) bb.Add(all, p.face);
        bb.Add(all, target);
        const double size = 2.0 * boxDiagonal(all) + 10.0;

        // Long enough to pass the target, then cut back at the face.
        Body far = extrude(profiles, direction, size, 0.0, 0.0, featureId);
        TopoDS_Shape cutter = target;
        BRepAdaptor_Surface surf(TopoDS::Face(target));
        if (surf.GetType() == GeomAbs_Plane)
            cutter = BRepBuilderAPI_MakeFace(surf.Plane(), -2 * size, 2 * size, -2 * size, 2 * size).Face();

        BRepAlgoAPI_Splitter split;
        ShapeList args, tools;
        args.Append(far.shape);
        tools.Append(cutter);
        split.SetArguments(args);
        split.SetTools(tools);
        split.Build();
        if (!split.IsDone() || split.HasErrors()) throw KernelError("Could not cut the extrusion at the face");
        const TopoDS_Shape pieces = split.Shape();

        // Keep the pieces that start at a profile.
        TopoDS_Compound kept;
        bb.MakeCompound(kept);
        int n = 0, total = 0;
        double keptVolume = 0;
        for (TopExp_Explorer ex(pieces, TopAbs_SOLID); ex.More(); ex.Next()) {
            ++total;
            bool touches = false;
            for (const auto& p : profiles) {
                BRepExtrema_DistShapeShape d(ex.Current(), p.face);
                if (d.IsDone() && d.Value() < 1e-5) touches = true;
            }
            if (!touches) continue;
            bb.Add(kept, ex.Current());
            GProp_GProps g;
            BRepGProp::VolumeProperties(ex.Current(), g);
            keptVolume += g.Mass();
            ++n;
        }
        GProp_GProps whole;
        BRepGProp::VolumeProperties(far.shape, whole);
        if (n == 0 || total <= n || keptVolume > whole.Mass() * (1 - 1e-9))
            throw KernelError("The extrusion does not reach the selected face");

        std::vector<std::string> names =
            transferNames(split, kept, {{&far.shape, &far.faceNames}}, {}, featureId + ":end");
        const TopoDS_Shape simple = simplifyContainer(kept);
        Body b;
        b.id = featureId;
        b.shape = simple;
        b.faceNames = subNames(simple, kept, names);
        return b;
    });
}

std::optional<std::pair<Vec3, Vec3>> axisOfShape(const TopoDS_Shape& s) {
    if (s.IsNull()) return std::nullopt;
    try {
        if (s.ShapeType() == TopAbs_EDGE) {
            BRepAdaptor_Curve c(TopoDS::Edge(s));
            if (c.GetType() == GeomAbs_Line)
                return std::pair{toVec(c.Value(c.FirstParameter()).XYZ()), toVec(c.Line().Direction().XYZ())};
            if (c.GetType() == GeomAbs_Circle)
                return std::pair{toVec(c.Circle().Location().XYZ()), toVec(c.Circle().Axis().Direction().XYZ())};
            return std::nullopt;
        }
        if (s.ShapeType() == TopAbs_FACE) {
            BRepAdaptor_Surface f(TopoDS::Face(s));
            gp_Ax1 ax;
            switch (f.GetType()) {
                case GeomAbs_Cylinder: ax = f.Cylinder().Axis(); break;
                case GeomAbs_Cone: ax = f.Cone().Axis(); break;
                case GeomAbs_Sphere: ax = f.Sphere().Position().Axis(); break;
                case GeomAbs_Torus: ax = f.Torus().Axis(); break;
                default: return std::nullopt;
            }
            return std::pair{toVec(ax.Location().XYZ()), toVec(ax.Direction().XYZ())};
        }
    } catch (const Standard_Failure&) {
    }
    return std::nullopt;
}

std::optional<Frame> frameAcrossCurve(const TopoDS_Shape& s, double fraction) {
    if (s.IsNull() || s.ShapeType() != TopAbs_EDGE) return std::nullopt;
    try {
        BRepAdaptor_Curve c(TopoDS::Edge(s));
        const double len = GCPnts_AbscissaPoint::Length(c);
        if (len < kEps) return std::nullopt;
        fraction = std::clamp(fraction, 0.0, 1.0);
        GCPnts_AbscissaPoint ap(c, fraction * len, c.FirstParameter());
        const double u = ap.IsDone() ? ap.Parameter() : c.FirstParameter() + fraction * (c.LastParameter() - c.FirstParameter());
        gp_Pnt p;
        gp_Vec t;
        c.D1(u, p, t);
        if (t.Magnitude() < kEps) return std::nullopt;
        if (s.Orientation() == TopAbs_REVERSED) t.Reverse();
        const gp_Dir n(t);
        // x: the world axis least aligned with the normal, made perpendicular.
        gp_Vec ref = std::abs(n.Z()) < 0.9 ? gp_Vec(0, 0, 1) : gp_Vec(1, 0, 0);
        gp_Vec y = ref - gp_Vec(n) * ref.Dot(gp_Vec(n));
        y.Normalize();
        const gp_Vec x = y.Crossed(gp_Vec(n));
        Frame f;
        f.origin = toVec(p.XYZ());
        f.xDir = toVec(x.XYZ());
        f.yDir = toVec(y.XYZ());
        f.normal = toVec(n.XYZ());
        return f;
    } catch (const Standard_Failure&) {
        return std::nullopt;
    }
}

std::optional<Frame> frameAcrossRoundFace(const TopoDS_Shape& s) {
    if (s.IsNull() || s.ShapeType() != TopAbs_FACE) return std::nullopt;
    const auto axis = axisOfShape(s);
    const auto mid = pointOfShape(s);
    if (!axis || !mid) return std::nullopt;
    try {
        gp_Vec n(axis->second.x, axis->second.y, axis->second.z);
        if (n.Magnitude() < kEps) return std::nullopt;
        n.Normalize();
        // Up where there is an up; otherwise towards +X, then +Y.
        const double lead = std::abs(n.Z()) > 1e-9 ? n.Z() : std::abs(n.X()) > 1e-9 ? n.X() : n.Y();
        if (lead < 0) n.Reverse();
        const gp_XYZ o(axis->first.x, axis->first.y, axis->first.z);
        const gp_XYZ m(mid->x, mid->y, mid->z);
        const gp_XYZ at = o + n.XYZ() * (m - o).Dot(n.XYZ());  // the middle of the face, on the axis
        const gp_Ax3 ax{gp_Pnt(at), gp_Dir(n)};
        Frame f;
        f.origin = toVec(at);
        f.xDir = toVec(ax.XDirection().XYZ());
        f.yDir = toVec(ax.YDirection().XYZ());
        f.normal = toVec(n.XYZ());
        return f;
    } catch (const Standard_Failure&) {
        return std::nullopt;
    }
}

std::optional<Vec3> pointOfShape(const TopoDS_Shape& s) {
    if (s.IsNull()) return std::nullopt;
    try {
        switch (s.ShapeType()) {
            case TopAbs_VERTEX: return toVec(BRep_Tool::Pnt(TopoDS::Vertex(s)).XYZ());
            case TopAbs_EDGE: {
                BRepAdaptor_Curve c(TopoDS::Edge(s));
                if (c.GetType() == GeomAbs_Circle) return toVec(c.Circle().Location().XYZ());
                const double len = GCPnts_AbscissaPoint::Length(c);
                GCPnts_AbscissaPoint ap(c, len / 2, c.FirstParameter());
                const double u = ap.IsDone() ? ap.Parameter() : (c.FirstParameter() + c.LastParameter()) / 2;
                return toVec(c.Value(u).XYZ());
            }
            case TopAbs_FACE: return toVec(faceCentroid(s).XYZ());
            default: break;
        }
    } catch (const Standard_Failure&) {
    }
    return std::nullopt;
}

std::optional<EdgeCorner> edgeCorner(const Body& body, const std::string& edgeName) {
    const TopoDS_Shape e = findByName(body, edgeName);
    if (e.IsNull() || e.ShapeType() != TopAbs_EDGE) return std::nullopt;
    try {
        EdgeFaceMap map;
        TopExp::MapShapesAndAncestors(body.shape, TopAbs_EDGE, TopAbs_FACE, map);
        const int idx = map.FindIndex(e);
        if (idx <= 0) return std::nullopt;
        std::vector<TopoDS_Face> faces;
        for (const auto& f : map.FindFromIndex(idx))
            if (std::none_of(faces.begin(), faces.end(), [&](const TopoDS_Face& g) { return g.IsSame(f); }))
                faces.push_back(TopoDS::Face(f));
        BRepAdaptor_Curve c(TopoDS::Edge(e));
        const double len = GCPnts_AbscissaPoint::Length(c);
        GCPnts_AbscissaPoint ap(c, len / 2, c.FirstParameter());
        const double u = ap.IsDone() ? ap.Parameter() : (c.FirstParameter() + c.LastParameter()) / 2;
        const gp_Pnt mid = c.Value(u);
        gp_Vec sum(0, 0, 0);
        std::vector<gp_Vec> normals;
        for (const auto& f : faces) {
            occ::handle<Geom_Surface> surf = BRep_Tool::Surface(f);
            GeomAPI_ProjectPointOnSurf proj(mid, surf);
            if (proj.NbPoints() == 0) continue;
            double pu = 0, pv = 0;
            proj.LowerDistanceParameters(pu, pv);
            BRepAdaptor_Surface as(f);
            BRepLProp_SLProps props(as, pu, pv, 1, 1e-7);
            if (!props.IsNormalDefined()) continue;
            gp_Vec n(props.Normal());
            if (f.Orientation() == TopAbs_REVERSED) n.Reverse();
            normals.push_back(n);
            sum += n;
        }
        if (normals.empty()) return std::nullopt;
        EdgeCorner out;
        out.point = toVec(mid.XYZ());
        if (sum.Magnitude() < 1e-9) return std::nullopt;
        sum.Normalize();
        out.inward = toVec((-sum).XYZ());
        out.normalAngle = normals.size() >= 2 ? normals[0].Angle(normals[1]) : 0.0;
        return out;
    } catch (const Standard_Failure&) {
        return std::nullopt;
    }
}

}  // namespace modeler::kernel
