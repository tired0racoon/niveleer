// Surface bodies (open shells and faces) and meshes: surfaces swept from
// curves, patches, stitching, thickening, offsets, extension, trimming, and
// turning triangle meshes into B-rep.
// SPDX-License-Identifier: MIT
#include "internal.h"

#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepFill_Filling.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRepOffsetAPI_MakeOffsetShape.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <ShapeFix_Shape.hxx>
#include <ShapeFix_Solid.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_HSequenceOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shell.hxx>
#include <gp_Ax1.hxx>
#include <gp_Pln.hxx>

#include <algorithm>

namespace modeler::kernel {

using namespace detail;

namespace {

Body bodyOf(const std::string& id, const TopoDS_Shape& shape, const std::string& faceName) {
    Body b;
    b.id = id;
    b.shape = shape;
    b.faceNames = nameFaces(shape, [&](const TopoDS_Face&) { return faceName; });
    return b;
}

// Edges of the given shapes joined into wires (in a connected order).
std::vector<TopoDS_Wire> wiresOf(const std::vector<TopoDS_Shape>& shapes) {
    occ::handle<TopTools_HSequenceOfShape> edges = new TopTools_HSequenceOfShape;
    for (const auto& s : shapes)
        for (TopExp_Explorer ex(s, TopAbs_EDGE); ex.More(); ex.Next()) edges->Append(ex.Current());
    if (edges->IsEmpty()) throw KernelError("Select curves or edges");
    occ::handle<TopTools_HSequenceOfShape> wires;
    ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1e-5, false, wires);
    std::vector<TopoDS_Wire> out;
    for (int i = 1; i <= wires->Length(); ++i) out.push_back(TopoDS::Wire(wires->Value(i)));
    return out;
}

TopoDS_Shape compoundOf(const std::vector<TopoDS_Shape>& shapes) {
    if (shapes.size() == 1) return shapes.front();
    TopoDS_Compound c;
    BRep_Builder bb;
    bb.MakeCompound(c);
    for (const auto& s : shapes) bb.Add(c, s);
    return c;
}

// Faces of a shape sewn into shells; closed shells become solids.
TopoDS_Shape sewFaces(const TopoDS_Shape& faces, double tolerance, bool makeSolids) {
    BRepBuilderAPI_Sewing sew(tolerance);
    sew.Add(faces);
    sew.Perform();
    TopoDS_Shape sewn = sew.SewedShape();
    if (!makeSolids) return sewn;
    std::vector<TopoDS_Shape> parts;
    bool anySolid = false;
    for (TopExp_Explorer ex(sewn, TopAbs_SHELL); ex.More(); ex.Next()) {
        const TopoDS_Shell sh = TopoDS::Shell(ex.Current());
        if (BRep_Tool::IsClosed(sh)) {
            BRepBuilderAPI_MakeSolid ms(sh);
            ShapeFix_Solid fix(ms.Solid());
            fix.Perform();
            TopoDS_Shape solid = fix.Solid();
            GProp_GProps g;
            BRepGProp::VolumeProperties(solid, g);
            if (g.Mass() < 0) solid.Reverse();
            parts.push_back(solid);
            anySolid = true;
        } else {
            parts.push_back(sh);
        }
    }
    if (!anySolid) return sewn;
    // Loose faces the sewing left over stay as they are.
    for (TopExp_Explorer ex(sewn, TopAbs_FACE, TopAbs_SHELL); ex.More(); ex.Next()) parts.push_back(ex.Current());
    return compoundOf(parts);
}

}  // namespace

bool isSurface(const Body& body) {
    return !body.shape.IsNull() && mapOf(body.shape, TopAbs_SOLID).Extent() == 0 &&
           mapOf(body.shape, TopAbs_FACE).Extent() > 0;
}

Body extrudeSurface(const std::vector<std::pair<TopoDS_Shape, std::string>>& curves, const Vec3& vector,
                    const std::string& id) {
    if (curves.empty()) throw KernelError("Select curves to extrude");
    const gp_Vec v(vector.x, vector.y, vector.z);
    if (v.Magnitude() < kEps) throw KernelError("Distance must not be zero");
    return guarded("Surface extrude", [&] {
        std::vector<TopoDS_Shape> faces;
        std::vector<std::string> names;
        for (const auto& [curve, name] : curves) {
            BRepPrimAPI_MakePrism mk(curve, v);
            mk.Build();
            if (!mk.IsDone()) throw KernelError("Surface extrude failed");
            for (TopExp_Explorer ex(mk.Shape(), TopAbs_FACE); ex.More(); ex.Next()) {
                faces.push_back(ex.Current());
                names.push_back(id + ":side[" + name + "]");
            }
        }
        // Faces from joined curves meet along edges: sew them into one sheet.
        TopoDS_Shape shape = faces.size() > 1 ? sewFaces(compoundOf(faces), 1e-6, false) : faces.front();
        Body b;
        b.id = id;
        b.shape = shape;
        const ShapeMap all = mapOf(shape, TopAbs_FACE);
        for (int i = 1; i <= all.Extent(); ++i) {
            // The sewing may rebuild faces; match them back by centre.
            const gp_Pnt c = faceCentroid(all(i));
            std::string n = id + ":side";
            double best = 1e300;
            for (std::size_t k = 0; k < faces.size(); ++k)
                if (const double d = faceCentroid(faces[k]).Distance(c); d < best) best = d, n = names[k];
            b.faceNames.push_back(n);
        }
        b.faceNames = finalizeFaceNames(all, b.faceNames);
        return b;
    });
}

Body revolveSurface(const std::vector<std::pair<TopoDS_Shape, std::string>>& curves, const Vec3& origin,
                    const Vec3& axis, double angle, const std::string& id) {
    if (curves.empty()) throw KernelError("Select curves to revolve");
    if (std::abs(angle) < 1e-9) throw KernelError("Angle must not be zero");
    return guarded("Surface revolve", [&] {
        const gp_Ax1 ax(toPnt(origin), toDir(axis));
        std::vector<TopoDS_Shape> faces;
        std::vector<std::string> names;
        for (const auto& [curve, name] : curves) {
            BRepPrimAPI_MakeRevol mk(curve, ax, std::min(std::abs(angle), 2 * M_PI) * (angle < 0 ? -1 : 1));
            mk.Build();
            if (!mk.IsDone()) throw KernelError("Surface revolve failed");
            for (TopExp_Explorer ex(mk.Shape(), TopAbs_FACE); ex.More(); ex.Next()) {
                faces.push_back(ex.Current());
                names.push_back(id + ":side[" + name + "]");
            }
        }
        if (faces.empty()) throw KernelError("The curves lie on the axis");
        TopoDS_Shape shape = faces.size() > 1 ? sewFaces(compoundOf(faces), 1e-6, false) : faces.front();
        Body b;
        b.id = id;
        b.shape = shape;
        const ShapeMap all = mapOf(shape, TopAbs_FACE);
        for (int i = 1; i <= all.Extent(); ++i) {
            const gp_Pnt c = faceCentroid(all(i));
            std::string n = id + ":side";
            double best = 1e300;
            for (std::size_t k = 0; k < faces.size(); ++k)
                if (const double d = faceCentroid(faces[k]).Distance(c); d < best) best = d, n = names[k];
            b.faceNames.push_back(n);
        }
        b.faceNames = finalizeFaceNames(all, b.faceNames);
        return b;
    });
}

Body loftSurface(const std::vector<std::vector<TopoDS_Shape>>& sections, const std::string& id) {
    if (sections.size() < 2) throw KernelError("Select at least two sections");
    return guarded("Surface loft", [&] {
        BRepOffsetAPI_ThruSections mk(false, false, 1e-6);
        for (const auto& sec : sections) {
            const auto wires = wiresOf(sec);
            if (wires.size() != 1) throw KernelError("Each section must be one connected chain of curves");
            mk.AddWire(wires.front());
        }
        mk.CheckCompatibility(true);
        mk.Build();
        if (!mk.IsDone()) throw KernelError("Surface loft failed: are the sections compatible?");
        Body b = bodyOf(id, mk.Shape(), id + ":loft");
        b.faceNames = finalizeFaceNames(mapOf(b.shape, TopAbs_FACE), b.faceNames);
        return b;
    });
}

Body patch(const std::vector<TopoDS_Shape>& boundary, const std::string& id) {
    return guarded("Patch", [&] {
        const auto wires = wiresOf(boundary);
        if (wires.size() != 1 || !BRep_Tool::IsClosed(wires.front()))
            throw KernelError("The boundary must be one closed chain of curves or edges");
        // Flat boundaries get a plane; others a smooth filling surface.
        BRepBuilderAPI_MakeFace flat(wires.front(), true);
        TopoDS_Shape face;
        if (flat.IsDone()) {
            face = flat.Face();
        } else {
            BRepFill_Filling fill;
            for (TopExp_Explorer ex(wires.front(), TopAbs_EDGE); ex.More(); ex.Next())
                fill.Add(TopoDS::Edge(ex.Current()), GeomAbs_C0);
            fill.Build();
            if (!fill.IsDone()) throw KernelError("Patch could not fill the boundary");
            face = fill.Face();
        }
        return bodyOf(id, face, id + ":patch");
    });
}

Body stitch(const std::vector<Body>& bodies, double tolerance, const std::string& id) {
    if (bodies.size() < 1) throw KernelError("Select the surfaces to stitch");
    return guarded("Stitch", [&] {
        std::vector<TopoDS_Shape> shapes;
        std::vector<NamedInput> inputs;
        for (const auto& b : bodies) shapes.push_back(b.shape);
        const TopoDS_Shape all = compoundOf(shapes);
        BRepBuilderAPI_Sewing sew(tolerance);
        sew.Add(all);
        sew.Perform();
        TopoDS_Shape result = sewFaces(sew.SewedShape(), tolerance, true);
        // Names: faces keep the name of the input face they came from.
        Body out;
        out.id = id;
        out.shape = simplifyContainer(result);
        const ShapeMap faces = mapOf(out.shape, TopAbs_FACE);
        for (int i = 1; i <= faces.Extent(); ++i) {
            const gp_Pnt c = faceCentroid(faces(i));
            std::string n = id + ":face";
            double best = 1e300;
            for (const auto& b : bodies) {
                const ShapeMap bf = mapOf(b.shape, TopAbs_FACE);
                for (int k = 1; k <= bf.Extent() && k <= static_cast<int>(b.faceNames.size()); ++k)
                    if (const double d = faceCentroid(bf(k)).Distance(c); d < best)
                        best = d, n = b.faceNames[static_cast<std::size_t>(k - 1)];
            }
            out.faceNames.push_back(baseName(n));
        }
        out.faceNames = finalizeFaceNames(faces, out.faceNames);
        return out;
    });
}

Body thicken(const Body& body, double thickness, bool bothSides, const std::string& featureId) {
    if (std::abs(thickness) < kEps) throw KernelError("Thickness must not be zero");
    return guarded("Thicken", [&] {
        TopoDS_Shape source = body.shape;
        double t = thickness;
        if (bothSides) {
            // Move the sheet back by half the thickness, then thicken forward.
            BRepOffsetAPI_MakeOffsetShape back;
            back.PerformBySimple(body.shape, -thickness / 2);
            if (!back.IsDone()) throw KernelError("Thicken could not offset the surface");
            source = back.Shape();
        }
        BRepOffsetAPI_MakeThickSolid mk;
        mk.MakeThickSolidBySimple(source, t);
        mk.Build();
        if (!mk.IsDone()) throw KernelError("Thicken failed (is the thickness larger than a curvature radius?)");
        TopoDS_Shape result = mk.Shape();
        if (!BRepCheck_Analyzer(result).IsValid()) {
            ShapeFix_Shape fix(result);
            fix.Perform();
            result = fix.Shape();
        }
        {
            // Solids facing inwards (negative volume) are turned outwards.
            GProp_GProps g;
            BRepGProp::VolumeProperties(result, g);
            if (g.Mass() < 0) result.Reverse();
        }
        Body b = body;
        b.shape = simplifyContainer(result);
        const ShapeMap faces = mapOf(b.shape, TopAbs_FACE);
        const ShapeMap orig = mapOf(body.shape, TopAbs_FACE);
        b.faceNames.clear();
        for (int i = 1; i <= faces.Extent(); ++i) {
            // Faces lying on the original sheet keep its names; the others
            // are the offset side or the rim.
            const gp_Pnt c = faceCentroid(faces(i));
            std::string n = featureId + ":rim";
            for (int k = 1; k <= orig.Extent() && k <= static_cast<int>(body.faceNames.size()); ++k) {
                const double d = faceCentroid(orig(k)).Distance(c);
                if (d < 1e-6) n = body.faceNames[static_cast<std::size_t>(k - 1)];
                else if (std::abs(d - std::abs(thickness)) < 1e-3 * std::max(1.0, std::abs(thickness)) && n == featureId + ":rim")
                    n = featureId + ":offset[" + baseName(body.faceNames[static_cast<std::size_t>(k - 1)]) + "]";
            }
            b.faceNames.push_back(n);
        }
        b.faceNames = finalizeFaceNames(faces, b.faceNames);
        return b;
    });
}

Body offsetSurface(const Body& body, double distance, const std::string& id) {
    if (std::abs(distance) < kEps) throw KernelError("Distance must not be zero");
    return guarded("Offset surface", [&] {
        BRepOffsetAPI_MakeOffsetShape mk;
        mk.PerformBySimple(body.shape, distance);
        if (!mk.IsDone()) {
            mk = BRepOffsetAPI_MakeOffsetShape();
            mk.PerformByJoin(body.shape, distance, 1e-5, BRepOffset_Skin, false, false, GeomAbs_Arc);
        }
        if (!mk.IsDone()) throw KernelError("Offset failed (distance larger than a curvature radius?)");
        Body b;
        b.id = id;
        b.shape = simplifyContainer(mk.Shape());
        const ShapeMap faces = mapOf(b.shape, TopAbs_FACE);
        const ShapeMap orig = mapOf(body.shape, TopAbs_FACE);
        for (int i = 1; i <= faces.Extent(); ++i) {
            std::string n = id + ":offset";
            for (int k = 1; k <= orig.Extent() && k <= static_cast<int>(body.faceNames.size()); ++k) {
                const auto& mod = mk.Modified(orig(k));
                for (const auto& m : mod)
                    if (m.IsSame(faces(i))) n = id + ":offset[" + baseName(body.faceNames[static_cast<std::size_t>(k - 1)]) + "]";
            }
            b.faceNames.push_back(n);
        }
        b.faceNames = finalizeFaceNames(faces, b.faceNames);
        return b;
    });
}

Body extendSurface(const Body& body, double distance, const std::string& featureId) {
    if (distance <= kEps) throw KernelError("Distance must be positive");
    return guarded("Extend surface", [&] {
        const ShapeMap faces = mapOf(body.shape, TopAbs_FACE);
        if (faces.Extent() != 1) throw KernelError("Extend works on a surface made of one face");
        TopoDS_Face extended;
        BRepLib::ExtendFace(TopoDS::Face(faces(1)), distance, true, true, true, true, extended);
        if (extended.IsNull()) throw KernelError("This surface cannot be extended");
        Body b = body;
        b.shape = extended;
        b.faceNames = {body.faceNames.empty() ? featureId + ":extended" : body.faceNames.front()};
        return b;
    });
}

namespace {

// Splits the faces of `body` with `tool` and keeps those `keep` accepts.
Body trimWith(const Body& body, const TopoDS_Shape& tool, const std::function<bool(const gp_Pnt&)>& keep,
              const std::string& featureId) {
    BRepAlgoAPI_Splitter split;
    ShapeList args, tools;
    args.Append(body.shape);
    tools.Append(tool);
    split.SetArguments(args);
    split.SetTools(tools);
    split.Build();
    if (!split.IsDone() || split.HasErrors()) throw KernelError("Trim could not split the surface");
    const TopoDS_Shape result = split.Shape();
    std::vector<NamedInput> inputs{{&body.shape, &body.faceNames}};
    const std::vector<std::string> names = transferNames(split, result, inputs, {}, featureId + ":trimmed");
    const ShapeMap faces = mapOf(result, TopAbs_FACE);
    std::vector<TopoDS_Shape> kept;
    std::vector<std::string> keptNames;
    for (int i = 1; i <= faces.Extent(); ++i)
        if (keep(faceCentroid(faces(i)))) {
            kept.push_back(faces(i));
            keptNames.push_back(names[static_cast<std::size_t>(i - 1)]);
        }
    if (kept.empty()) throw KernelError("Nothing is left on that side");
    if (kept.size() == static_cast<std::size_t>(faces.Extent()) && faces.Extent() == mapOf(body.shape, TopAbs_FACE).Extent())
        throw KernelError("The tool does not cross the surface");
    Body b = body;
    b.shape = compoundOf(kept);
    if (kept.size() > 1) b.shape = sewFaces(b.shape, 1e-6, false);
    const ShapeMap out = mapOf(b.shape, TopAbs_FACE);
    b.faceNames.clear();
    for (int i = 1; i <= out.Extent(); ++i) {
        const gp_Pnt c = faceCentroid(out(i));
        std::string n = featureId + ":trimmed";
        double best = 1e300;
        for (std::size_t k = 0; k < kept.size(); ++k)
            if (const double d = faceCentroid(kept[k]).Distance(c); d < best) best = d, n = keptNames[k];
        b.faceNames.push_back(baseName(n));
    }
    b.faceNames = finalizeFaceNames(out, b.faceNames);
    return b;
}

}  // namespace

Body trimByPlane(const Body& body, const Vec3& origin, const Vec3& normal, const std::string& featureId) {
    return guarded("Trim", [&] {
        const gp_Pnt o = toPnt(origin);
        const gp_Dir n = toDir(normal);
        Bnd_Box box;
        BRepBndLib::Add(body.shape, box);
        const double size = box.IsVoid() ? 1000 : 4 * std::sqrt(box.SquareExtent()) + 100;
        const TopoDS_Face plane = BRepBuilderAPI_MakeFace(gp_Pln(o, n), -size, size, -size, size).Face();
        return trimWith(body, plane, [&](const gp_Pnt& c) { return gp_Vec(o, c).Dot(gp_Vec(n)) > 0; }, featureId);
    });
}

Body trimByBody(const Body& body, const Body& tool, bool keepInside, const std::string& featureId) {
    return guarded("Trim", [&] {
        const bool solidTool = mapOf(tool.shape, TopAbs_SOLID).Extent() > 0;
        if (!solidTool) throw KernelError("Trim with a solid body, or with a plane");
        return trimWith(body, tool.shape, [&](const gp_Pnt& c) {
            BRepClass3d_SolidClassifier cls(tool.shape, c, 1e-6);
            const bool inside = cls.State() == TopAbs_IN;
            return inside == keepInside;
        }, featureId);
    });
}

Body meshToBrep(const Body& body, const std::string& featureId) {
    return guarded("Mesh to B-rep", [&] {
        // Sew the triangles, merge those that lie in one plane, and close the
        // result into a solid when it has no holes.
        TopoDS_Shape shape = sewFaces(body.shape, 1e-5, true);
        ShapeUpgrade_UnifySameDomain unify(shape, true, true, true);
        unify.SetLinearTolerance(1e-5);
        unify.SetAngularTolerance(1e-4);
        unify.Build();
        shape = unify.Shape();
        if (!BRepCheck_Analyzer(shape).IsValid()) {
            ShapeFix_Shape fix(shape);
            fix.Perform();
            shape = fix.Shape();
        }
        Body b = body;
        b.shape = simplifyContainer(shape);
        b.faceNames = nameFaces(b.shape, [&](const TopoDS_Face&) { return featureId + ":face"; });
        b.faceNames = finalizeFaceNames(mapOf(b.shape, TopAbs_FACE), b.faceNames);
        return b;
    });
}

}  // namespace modeler::kernel
