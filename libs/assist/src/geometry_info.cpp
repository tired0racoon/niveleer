// Faces and edges of a body described for an assistant: kind, size, where
// they are and which way they face.
// SPDX-License-Identifier: MIT
#include "detail.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <BRepLProp_SLProps.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>

namespace modeler::assist::detail {

namespace {

kernel::Vec3 v3(const gp_XYZ& p) { return {p.X(), p.Y(), p.Z()}; }

const char* surfaceKind(GeomAbs_SurfaceType t) {
    switch (t) {
        case GeomAbs_Plane: return "plane";
        case GeomAbs_Cylinder: return "cylinder";
        case GeomAbs_Cone: return "cone";
        case GeomAbs_Sphere: return "sphere";
        case GeomAbs_Torus: return "torus";
        default: return "surface";
    }
}

}  // namespace

std::vector<FaceInfo> faceInfos(const kernel::Body& body) {
    std::vector<FaceInfo> out;
    if (body.shape.IsNull()) return out;
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(body.shape, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent() && i <= static_cast<int>(body.faceNames.size()); ++i) {
        FaceInfo fi;
        fi.name = body.faceNames[static_cast<std::size_t>(i - 1)];
        fi.shape = faces(i);
        const TopoDS_Face& f = TopoDS::Face(faces(i));
        try {
            BRepAdaptor_Surface s(f);
            fi.kind = surfaceKind(s.GetType());
            GProp_GProps g;
            BRepGProp::SurfaceProperties(f, g);
            fi.area = g.Mass();
            fi.center = v3(g.CentreOfMass().XYZ());
            if (s.GetType() == GeomAbs_Plane) {
                gp_Dir n = s.Plane().Axis().Direction();
                if (f.Orientation() == TopAbs_REVERSED) n.Reverse();
                fi.normal = v3(n.XYZ());
            } else if (s.GetType() == GeomAbs_Cylinder) {
                fi.radius = s.Cylinder().Radius();
            } else if (s.GetType() == GeomAbs_Sphere) {
                fi.radius = s.Sphere().Radius();
            } else if (s.GetType() == GeomAbs_Torus) {
                fi.radius = s.Torus().MajorRadius();
            }
        } catch (const Standard_Failure&) {
            fi.kind = "surface";
        }
        out.push_back(std::move(fi));
    }
    return out;
}

std::vector<EdgeInfo> edgeInfos(const kernel::Body& body) {
    std::vector<EdgeInfo> out;
    if (body.shape.IsNull()) return out;
    // Seams: edges a face meets on both sides.
    TopTools_IndexedMapOfShape seams;
    for (TopExp_Explorer fx(body.shape, TopAbs_FACE); fx.More(); fx.Next())
        for (TopExp_Explorer ex(fx.Current(), TopAbs_EDGE); ex.More(); ex.Next())
            if (BRep_Tool::IsClosed(TopoDS::Edge(ex.Current()), TopoDS::Face(fx.Current()))) seams.Add(ex.Current());
    for (auto& [shape, name] : kernel::namedEdgeList(body)) {
        EdgeInfo ei;
        ei.name = name;
        ei.shape = shape;
        ei.seam = seams.Contains(shape);
        const TopoDS_Edge& e = TopoDS::Edge(shape);
        try {
            BRepAdaptor_Curve c(e);
            const double a = c.FirstParameter(), b = c.LastParameter();
            ei.length = GCPnts_AbscissaPoint::Length(c);
            ei.mid = v3(c.Value((a + b) / 2).XYZ());
            switch (c.GetType()) {
                case GeomAbs_Line: {
                    ei.kind = "line";
                    gp_Vec d(c.Value(a), c.Value(b));
                    if (d.Magnitude() > 1e-12) ei.direction = v3(d.Normalized().XYZ());
                    break;
                }
                case GeomAbs_Circle:
                    ei.kind = "circle";
                    ei.center = v3(c.Circle().Location().XYZ());
                    ei.radius = c.Circle().Radius();
                    break;
                case GeomAbs_Ellipse: ei.kind = "ellipse"; break;
                default: ei.kind = "curve"; break;
            }
        } catch (const Standard_Failure&) {
            ei.kind = "curve";
        }
        out.push_back(std::move(ei));
    }
    return out;
}

std::vector<const kernel::Body*> bodiesFor(const features::ModelState& state, const std::string& arg) {
    std::vector<const kernel::Body*> out;
    if (const kernel::Body* b = state.find(arg)) {
        out.push_back(b);
        return out;
    }
    std::string prefix = arg;
    if (prefix.size() > 2 && prefix.ends_with(".*")) prefix.resize(prefix.size() - 2);
    for (const auto& b : state.bodies)
        if (b.id.rfind(prefix + ".", 0) == 0) out.push_back(&b);
    if (out.empty())
        for (const auto& b : state.bodies)
            if (b.name == arg) out.push_back(&b);
    return out;
}

std::string bodyList(const features::ModelState& state) {
    if (state.bodies.empty()) return "none";
    std::string out;
    for (std::size_t i = 0; i < state.bodies.size() && i < 20; ++i)
        out += (i ? ", " : "") + state.bodies[i].id + " (" + state.bodies[i].name + ")";
    if (state.bodies.size() > 20) out += " and " + std::to_string(state.bodies.size() - 20) + " more";
    return out;
}

std::string healthName(features::FeatureHealth h) {
    switch (h) {
        case features::FeatureHealth::Ok: return "ok";
        case features::FeatureHealth::Warning: return "warning";
        case features::FeatureHealth::Error: return "error";
        case features::FeatureHealth::Suppressed: return "suppressed";
        case features::FeatureHealth::RolledBack: return "rolled back";
    }
    return "?";
}

}  // namespace modeler::assist::detail
