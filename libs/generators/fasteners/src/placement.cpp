// SPDX-License-Identifier: MIT
#include "placement.h"

#include "modeler/features/fit.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <numbers>
#include <tuple>

namespace modeler::generators::detail {

namespace {

gp_XYZ xyz(const kernel::Vec3& v) { return {v.x, v.y, v.z}; }

}  // namespace

gp_Pnt localPoint(const gp_Ax3& f, double x, double y, double z) {
    return gp_Pnt(f.Location().XYZ() + f.XDirection().XYZ() * x + f.YDirection().XYZ() * y + f.Direction().XYZ() * z);
}

gp_XYZ toLocal(const gp_Ax3& f, const gp_Pnt& p) {
    const gp_XYZ d = p.XYZ() - f.Location().XYZ();
    return {d.Dot(f.XDirection().XYZ()), d.Dot(f.YDirection().XYZ()), d.Dot(f.Direction().XYZ())};
}

gp_Ax3 makeFrame(const kernel::Vec3& origin, const kernel::Vec3& z, const kernel::Vec3& xHint) {
    gp_Vec zv(z.x, z.y, z.z);
    if (zv.Magnitude() < 1e-12) throw features::FeatureError("A direction has zero length");
    zv.Normalize();
    gp_Vec xv(xHint.x, xHint.y, xHint.z);
    xv -= zv * xv.Dot(zv);
    if (xv.Magnitude() < 1e-6) {
        // The hint is along Z: take the world axis least aligned with it.
        const double ax = std::abs(zv.X()), ay = std::abs(zv.Y()), az = std::abs(zv.Z());
        xv = ax <= ay && ax <= az ? gp_Vec(1, 0, 0) : ay <= az ? gp_Vec(0, 1, 0) : gp_Vec(0, 0, 1);
        xv -= zv * xv.Dot(zv);
    }
    return gp_Ax3(gp_Pnt(origin.x, origin.y, origin.z), gp_Dir(zv), gp_Dir(xv));
}

gp_Ax3 rotated(const gp_Ax3& frame, double angle) {
    if (std::abs(angle) < 1e-12) return frame;
    gp_Ax3 out = frame;
    out.Rotate(gp_Ax1(frame.Location(), frame.Direction()), angle);
    return out;
}

FacePlacement facePlacement(features::FeatureContext& ctx) {
    FacePlacement p;
    p.faceRef = ctx.string("face");
    if (p.faceRef.empty()) throw features::FeatureError("Pick a flat face to place the feature on");
    const auto bar = p.faceRef.find('|');
    if (bar == std::string::npos || bar == 0 || bar + 1 >= p.faceRef.size())
        throw features::FeatureError("Face reference '" + p.faceRef + "' is malformed (expected <body>|<face>)");
    const std::string owner = p.faceRef.substr(0, bar);
    const std::string faceName = p.faceRef.substr(bar + 1);
    p.bodyId = ctx.string("body", owner);
    if (p.bodyId != owner)
        throw features::FeatureError("The picked face belongs to '" + owner + "', not to the target body '" + p.bodyId + "'");
    const kernel::Body* body = ctx.state().find(p.bodyId);
    if (!body) throw features::FeatureError("Body '" + p.bodyId + "' no longer exists");

    const TopoDS_Shape faceShape = kernel::findByName(*body, faceName);
    if (faceShape.IsNull() || faceShape.ShapeType() != TopAbs_FACE)
        throw features::FeatureError("Face '" + faceName + "' no longer exists on " + body->name);
    auto plane = kernel::planeOfFace(*body, kernel::nameOf(*body, faceShape));
    if (!plane) throw features::FeatureError("Pick a flat face: '" + faceName + "' is curved");
    p.face = kernel::alignedFrame(*plane);

    const gp_XYZ o = xyz(p.face.origin), n = xyz(p.face.normal);
    gp_XYZ at;
    if (ctx.has("position")) {
        at = xyz(ctx.point("position"));
    } else {
        auto c = kernel::pointOfShape(faceShape);
        at = c ? xyz(*c) : o;
    }
    at -= n * (at - o).Dot(n);  // onto the face plane

    try {
        BRepClass_FaceClassifier cls(TopoDS::Face(faceShape), gp_Pnt(at), 1e-4);
        if (cls.State() == TopAbs_OUT) ctx.warn("The position lies outside the picked face");
    } catch (const Standard_Failure&) {
    }

    const double rotation = ctx.has("rotation") ? ctx.angle("rotation") : 0.0;
    gp_Ax3 frame(gp_Pnt(at), gp_Dir(n.Reversed()), gp_Dir(xyz(p.face.xDir)));
    // Positive rotation turns counter-clockwise seen from outside the face.
    p.frame = rotated(frame, -rotation);
    return p;
}

double throughLength(const kernel::Body& body, const gp_Ax3& frame) {
    Bnd_Box box;
    BRepBndLib::Add(body.shape, box);
    if (box.IsVoid()) return 1.0;
    double x0, y0, z0, x1, y1, z1;
    box.Get(x0, y0, z0, x1, y1, z1);
    double reach = 0;
    for (int i = 0; i < 8; ++i) {
        const gp_Pnt c(i & 1 ? x1 : x0, i & 2 ? y1 : y0, i & 4 ? z1 : z0);
        reach = std::max(reach, toLocal(frame, c).Z());
    }
    return std::max(reach, 0.0) + 1.0;
}

FaceInfo faceInfo(const TopoDS_Face& face, const gp_Ax3& frame) {
    FaceInfo info;
    BRepAdaptor_Surface s(face);
    GProp_GProps props;
    BRepGProp::SurfaceProperties(face, props);
    info.z = toLocal(frame, props.CentreOfMass()).Z();
    switch (s.GetType()) {
        case GeomAbs_Plane: {
            info.kind = FaceInfo::Kind::Plane;
            const gp_Pln pl = s.Plane();
            gp_Dir d = pl.Axis().Direction();
            if (face.Orientation() == TopAbs_REVERSED) d.Reverse();
            info.normal = gp_Dir(d.XYZ().Dot(frame.XDirection().XYZ()), d.XYZ().Dot(frame.YDirection().XYZ()),
                                 d.XYZ().Dot(frame.Direction().XYZ()));
            info.z = toLocal(frame, pl.Location()).Z();
            break;
        }
        case GeomAbs_Cylinder:
            info.kind = FaceInfo::Kind::Cylinder;
            info.radius = s.Cylinder().Radius();
            break;
        case GeomAbs_Cone: info.kind = FaceInfo::Kind::Cone; break;
        default: break;
    }
    return info;
}

kernel::Body namedBody(const std::string& id, const std::string& featureId, const TopoDS_Shape& shape,
                       const FaceRole& role) {
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> faces;
    TopExp::MapShapes(shape, TopAbs_FACE, faces);
    std::vector<std::string> names;
    std::vector<std::tuple<long long, long long, long long>> keys;
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face& f = TopoDS::Face(faces(i));
        names.push_back(featureId + ":" + role(f));
        GProp_GProps props;
        BRepGProp::SurfaceProperties(f, props);
        const gp_Pnt c = props.CentreOfMass();
        auto q = [](double v) { return static_cast<long long>(std::llround(v * 1e4)); };
        keys.emplace_back(q(c.X()), q(c.Y()), q(c.Z()));
    }
    // "#k" for repeated roles, in a stable order by position.
    std::map<std::string, std::vector<std::size_t>> byName;
    for (std::size_t i = 0; i < names.size(); ++i) byName[names[i]].push_back(i);
    std::vector<std::string> finalNames = names;
    for (auto& [name, idx] : byName) {
        if (idx.size() < 2) continue;
        std::stable_sort(idx.begin(), idx.end(), [&](std::size_t a, std::size_t b) { return keys[a] < keys[b]; });
        for (std::size_t k = 0; k < idx.size(); ++k) finalNames[idx[k]] = name + "#" + std::to_string(k + 1);
    }
    kernel::Body b;
    b.id = id;
    b.shape = shape;
    b.faceNames = std::move(finalNames);
    return b;
}

TopoDS_Shape polygonPrism(const gp_Ax3& frame, const std::vector<std::pair<double, double>>& xy, double z0,
                          double height) {
    if (xy.size() < 3 || height <= 0) throw features::FeatureError("A prism needs a polygon and a positive height");
    try {
        BRepBuilderAPI_MakePolygon poly;
        for (const auto& [x, y] : xy) poly.Add(localPoint(frame, x, y, z0));
        poly.Close();
        BRepBuilderAPI_MakeFace face(poly.Wire(), true);
        if (!face.IsDone()) throw features::FeatureError("Could not build a flat outline");
        BRepPrimAPI_MakePrism prism(face.Face(), gp_Vec(frame.Direction()) * height);
        prism.Build();
        if (!prism.IsDone()) throw features::FeatureError("Could not extrude the outline");
        return prism.Shape();
    } catch (const Standard_Failure& e) {
        throw features::FeatureError(std::string("Could not build a prism: ") + e.what());
    }
}

std::vector<std::pair<double, double>> hexagon(double acrossFlats) {
    const double r = acrossFlats / std::sqrt(3.0);  // corner radius
    std::vector<std::pair<double, double>> out;
    for (int i = 0; i < 6; ++i) {
        const double a = i * std::numbers::pi / 3;
        out.emplace_back(r * std::cos(a), r * std::sin(a));
    }
    return out;
}

kernel::Body robustCut(const kernel::Body& target, const std::vector<kernel::Body>& tools, const std::string& featureId) {
    try {
        return kernel::boolean(kernel::BooleanOp::Cut, target, tools, featureId);
    } catch (const kernel::KernelError&) {
        if (tools.size() < 2) throw;
    }
    std::vector<std::pair<std::string, std::vector<kernel::Body>>> groups;
    for (const auto& t : tools) {
        std::string key = t.id;
        while (!key.empty() && std::isdigit(static_cast<unsigned char>(key.back()))) key.pop_back();
        auto it = std::find_if(groups.begin(), groups.end(), [&](const auto& g) { return g.first == key; });
        if (it == groups.end()) groups.push_back({key, {t}});
        else it->second.push_back(t);
    }
    kernel::Body result = target;
    for (const auto& [key, group] : groups) result = kernel::boolean(kernel::BooleanOp::Cut, result, group, featureId);
    return result;
}

void cutBody(features::FeatureContext& ctx, const std::string& bodyId, const std::vector<kernel::Body>& tools) {
    features::ModelState& st = ctx.state();
    const kernel::Body* target = st.find(bodyId);
    if (!target) throw features::FeatureError("Body '" + bodyId + "' no longer exists");
    const double before = kernel::massProperties(*target).volume;
    kernel::Body result;
    try {
        result = robustCut(*target, tools, ctx.featureId());
    } catch (const kernel::KernelError& e) {
        throw features::FeatureError(std::string("Could not cut the feature into the body: ") + e.what());
    }
    const double after = kernel::massProperties(result).volume;
    if (std::abs(before - after) <= 1e-9 * std::max(1.0, before))
        throw features::FeatureError("The feature does not reach the body; check the face and the position");
    if (!kernel::isValid(result)) ctx.warn("The result may have small geometric defects");
    auto pieces = kernel::separateSolids(result, ctx.featureId());
    st.replace(pieces.front());
    for (std::size_t i = 1; i < pieces.size(); ++i) st.add(pieces[i]);
    if (pieces.size() > 1) ctx.warn("The feature split the body into " + std::to_string(pieces.size()) + " pieces");
}

void addOrJoin(features::FeatureContext& ctx, const kernel::Body& body, const std::string& joinTo) {
    features::ModelState& st = ctx.state();
    if (joinTo.empty()) {
        for (auto& b : kernel::separateSolids(body, ctx.featureId())) st.add(b);
        return;
    }
    const kernel::Body* target = st.find(joinTo);
    if (!target) throw features::FeatureError("Body '" + joinTo + "' no longer exists");
    kernel::Body joined = kernel::boolean(kernel::BooleanOp::Join, *target, {body}, ctx.featureId());
    auto pieces = kernel::separateSolids(joined, ctx.featureId());
    st.replace(pieces.front());
    for (std::size_t i = 1; i < pieces.size(); ++i) st.add(pieces[i]);
    if (pieces.size() > 1) ctx.warn("The new part does not touch the body, so it stays separate");
}

double clearance(const features::FeatureContext& ctx) {
    const double c = features::fitClearance(ctx);
    if (!(c >= 0) || c > 2.0) throw features::FeatureError("The fit clearance must be between 0 and 2 mm");
    return c;
}

double lengthIn(const features::FeatureContext& ctx, const std::string& key, double fallback, double min, double max,
                const std::string& label) {
    const double v = ctx.has(key) ? ctx.length(key) : fallback;
    if (!(v >= min - 1e-12) || v > max + 1e-12) {
        char buf[160];
        std::snprintf(buf, sizeof buf, "%s must be between %g and %g mm", label.c_str(), min, max);
        throw features::FeatureError(buf);
    }
    return v;
}

}  // namespace modeler::generators::detail
