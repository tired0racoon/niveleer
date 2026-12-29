// Sweeps (extrude, revolve, sweep, loft), body modifications (shell, draft,
// split faces, transforms) and helpers built on the OCCT modeling algorithms.
// SPDX-License-Identifier: MIT
#include "internal.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <TopTools_ListOfShape.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Section.hxx>
#include <BRepBndLib.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepFeat_SplitShape.hxx>
#include <BRepGProp.hxx>
#include <BRepOffsetAPI_DraftAngle.hxx>
#include <BRepOffsetAPI_MakeOffset.hxx>
#include <BRepOffsetAPI_MakeOffsetShape.hxx>
#include <BRepOffsetAPI_MakePipe.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepPrimAPI_MakeTorus.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <ShapeFix_Shape.hxx>
#include <ShapeFix_Solid.hxx>
#include <cstdio>
#include <cstdlib>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax1.hxx>
#include <TopLoc_Location.hxx>
#include <gp_Ax2.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <map>
#include <memory>

namespace modeler::kernel {

using namespace detail;

namespace {

using Generators = std::vector<std::pair<TopoDS_Shape, std::string>>;

double volumeOf(const TopoDS_Shape& s) {
    GProp_GProps p;
    BRepGProp::VolumeProperties(s, p);
    return p.Mass();
}

// Solids with inward-facing normals (negative volume) are turned outward.
TopoDS_Shape outward(const TopoDS_Shape& s) {
    TopoDS_Compound out;
    BRep_Builder bb;
    bb.MakeCompound(out);
    int n = 0;
    bool changed = false;
    for (TopExp_Explorer ex(s, TopAbs_SOLID); ex.More(); ex.Next(), ++n) {
        TopoDS_Shape solid = ex.Current();
        if (volumeOf(solid) < 0) {
            solid.Reverse();
            changed = true;
        }
        bb.Add(out, solid);
    }
    if (!changed) return s;
    return n == 1 ? TopoDS_Shape(TopoDS::Solid(TopoDS_Iterator(out).Value())) : TopoDS_Shape(out);
}

Body makeBody(const std::string& id, const TopoDS_Shape& shape, std::vector<std::string> names) {
    Body b;
    b.id = id;
    b.shape = shape;
    b.faceNames = std::move(names);
    return b;
}

// Fuses the solids made from several profiles into one tool body.
Body fuseAll(const std::vector<Body>& parts, const std::string& featureId) {
    if (parts.empty()) throw KernelError("Nothing to build: select at least one profile");
    if (parts.size() == 1) return parts.front();
    BRepAlgoAPI_Fuse fuse;
    ShapeList args, tools;
    args.Append(parts.front().shape);
    for (std::size_t i = 1; i < parts.size(); ++i) tools.Append(parts[i].shape);
    fuse.SetArguments(args);
    fuse.SetTools(tools);
    fuse.Build();
    if (!fuse.IsDone() || fuse.HasErrors()) throw KernelError("Could not merge the profiles");
    fuse.SimplifyResult();
    TopoDS_Shape result = fuse.Shape();
    std::vector<NamedInput> inputs;
    for (const auto& p : parts) inputs.push_back({&p.shape, &p.faceNames});
    std::vector<std::string> names = transferNames(fuse, result, inputs, {}, featureId + ":face");
    TopoDS_Shape simple = simplifyContainer(result);
    return makeBody(featureId, simple, subNames(simple, result, names));
}

Generators sideGenerators(const Profile& p, const std::string& featureId, const char* role) {
    Generators g;
    for (const auto& [edge, source] : p.edgeSources) g.emplace_back(edge, featureId + ":" + role + "[" + source + "]");
    return g;
}

// Names faces of a sweep result: sides from the generating edges, caps from
// the first/last shapes.
template <class Algo>
std::vector<std::string> sweepNames(Algo& algo, const TopoDS_Shape& result, const Generators& generators,
                                    const std::string& featureId, bool caps) {
    ShapeMap faces = mapOf(result, TopAbs_FACE);
    std::vector<std::string> names(static_cast<std::size_t>(faces.Extent()));
    auto assign = [&](const TopoDS_Shape& s, const std::string& name) {
        for (TopExp_Explorer ex(s, TopAbs_FACE); ex.More(); ex.Next()) {
            int idx = faces.FindIndex(ex.Current());
            if (idx > 0 && names[static_cast<std::size_t>(idx - 1)].empty())
                names[static_cast<std::size_t>(idx - 1)] = name;
        }
    };
    if (caps) {
        assign(algo.FirstShape(), featureId + ":start");
        assign(algo.LastShape(), featureId + ":end");
    }
    for (const auto& [edge, name] : generators)
        for (const TopoDS_Shape& g : algo.Generated(edge)) assign(g, name);
    for (auto& n : names)
        if (n.empty()) n = featureId + ":side";
    return finalizeFaceNames(faces, std::move(names));
}

TopoDS_Wire wireFromEdges(const std::vector<TopoDS_Shape>& edges) {
    BRepBuilderAPI_MakeWire mk;
    ShapeList list;
    for (const auto& e : edges) list.Append(e);
    mk.Add(list);
    if (!mk.IsDone()) throw KernelError("The path curves do not connect into one chain");
    return mk.Wire();
}

Body prism(const Profile& p, const gp_Vec& v, const gp_Vec& shift, const std::string& featureId) {
    TopoDS_Shape face = p.face;
    Generators gens = sideGenerators(p, featureId, "side");
    if (shift.Magnitude() > kEps) {
        gp_Trsf t;
        t.SetTranslation(shift);
        BRepBuilderAPI_Transform mv(face, t, true);
        face = mv.Shape();
        for (auto& [edge, name] : gens) {
            const auto& m = mv.Modified(edge);
            if (!m.IsEmpty()) edge = m.First();
        }
    }
    BRepPrimAPI_MakePrism mk(face, v, true);
    mk.Build();
    if (!mk.IsDone()) throw KernelError("Extrude could not be built");
    TopoDS_Shape result = outward(mk.Shape());
    return makeBody(featureId, result, sweepNames(mk, result, gens, featureId, true));
}

// Tapered extrusion: a ruled loft between each boundary wire and its offset.
Body taperedPrism(const Profile& p, const gp_Dir& dir, double distance, double taper, const std::string& featureId) {
    const double inset = distance * std::tan(taper);
    BRepOffsetAPI_MakeOffset off(p.face, GeomAbs_Intersection);
    off.Perform(-inset);
    if (!off.IsDone()) throw KernelError("The taper angle is too large for this profile");
    gp_Trsf t;
    t.SetTranslation(gp_Vec(dir) * distance);
    TopoDS_Shape top = BRepBuilderAPI_Transform(off.Shape(), t, true).Shape();

    std::vector<TopoDS_Wire> bottomWires, topWires;
    const TopoDS_Wire outer = BRepTools::OuterWire(p.face);
    bottomWires.push_back(outer);
    for (TopExp_Explorer ex(p.face, TopAbs_WIRE); ex.More(); ex.Next())
        if (!ex.Current().IsSame(outer)) bottomWires.push_back(TopoDS::Wire(ex.Current()));
    for (TopExp_Explorer ex(top, TopAbs_WIRE); ex.More(); ex.Next()) topWires.push_back(TopoDS::Wire(ex.Current()));
    if (topWires.size() != bottomWires.size()) throw KernelError("The taper angle is too large for this profile");
    // Match each bottom wire with the top wire whose centre is nearest.
    auto centre = [](const TopoDS_Shape& w) {
        GProp_GProps g;
        BRepGProp::LinearProperties(w, g);
        return g.CentreOfMass();
    };
    TopoDS_Shape solid;
    for (std::size_t i = 0; i < bottomWires.size(); ++i) {
        gp_Pnt c = centre(bottomWires[i]).Translated(gp_Vec(dir) * distance);
        std::size_t best = 0;
        double bestD = 1e300;
        for (std::size_t j = 0; j < topWires.size(); ++j) {
            const double d = centre(topWires[j]).Distance(c);
            if (d < bestD) bestD = d, best = j;
        }
        BRepOffsetAPI_ThruSections loft(true, true);
        loft.AddWire(bottomWires[i]);
        loft.AddWire(topWires[best]);
        loft.CheckCompatibility(false);
        loft.Build();
        if (!loft.IsDone()) throw KernelError("Tapered extrude could not be built");
        TopoDS_Shape piece = outward(loft.Shape());
        if (i == 0) solid = piece;
        else solid = BRepAlgoAPI_Cut(solid, piece).Shape();  // holes
    }
    std::vector<std::string> names = nameFaces(solid, [&](const TopoDS_Face& f) {
        BRepAdaptor_Surface s(f);
        if (s.GetType() == GeomAbs_Plane) {
            const gp_Pnt c = faceCentroid(f);
            const gp_Pnt base = faceCentroid(p.face);
            const double along = gp_Vec(base, c).Dot(gp_Vec(dir));
            if (std::abs(along) < 1e-6 * std::max(1.0, distance)) return featureId + ":start";
            if (std::abs(along - distance) < 1e-6 * std::max(1.0, distance)) return featureId + ":end";
        }
        return featureId + ":side";
    });
    return makeBody(featureId, solid, std::move(names));
}

TopoDS_Edge edgeOf(const TopoDS_Shape& s) {
    if (s.ShapeType() != TopAbs_EDGE) throw KernelError("Expected an edge");
    return TopoDS::Edge(s);
}

}  // namespace

// ----- Primitives -----

Body makeCone(const std::string& id, const Vec3& baseCenter, const Vec3& axis, double r1, double r2, double height) {
    if (r1 < 0 || r2 < 0 || (r1 <= kEps && r2 <= kEps)) throw KernelError("Cone radii must be positive");
    if (height <= kEps) throw KernelError("Cone height must be positive");
    if (std::abs(r1 - r2) < kEps) throw KernelError("Equal radii make a cylinder: change one of them");
    return guarded("Cone", [&] {
        gp_Ax2 ax(toPnt(baseCenter), toDir(axis));
        BRepPrimAPI_MakeCone mk(ax, r1, r2, height);
        const gp_Pnt base = toPnt(baseCenter);
        const gp_Dir dir = ax.Direction();
        Body b = makeBody(id, mk.Solid(), {});
        b.faceNames = nameFaces(b.shape, [&](const TopoDS_Face& f) {
            BRepAdaptor_Surface s(f);
            if (s.GetType() != GeomAbs_Plane) return id + ":side";
            return gp_Vec(base, faceCentroid(f)).Dot(gp_Vec(dir)) < 0.5 * height ? id + ":bottom" : id + ":top";
        });
        return b;
    });
}

Body makeTorus(const std::string& id, const Vec3& center, const Vec3& axis, double R, double r) {
    if (R <= kEps || r <= kEps) throw KernelError("Torus radii must be positive");
    if (r >= R) throw KernelError("The tube radius must be smaller than the ring radius");
    return guarded("Torus", [&] {
        BRepPrimAPI_MakeTorus mk(gp_Ax2(toPnt(center), toDir(axis)), R, r);
        Body b = makeBody(id, mk.Solid(), {});
        b.faceNames = nameFaces(b.shape, [&](const TopoDS_Face&) { return id + ":surface"; });
        return b;
    });
}

// ----- Sweeps -----

Body extrude(const std::vector<Profile>& profiles, const Vec3& direction, double forward, double backward,
             double taper, const std::string& featureId) {
    if (forward + backward <= kEps) throw KernelError("Extrude distance must not be zero");
    if (std::abs(taper) > kEps && backward > kEps) throw KernelError("A taper works with one-sided extrudes only");
    if (std::abs(taper) >= M_PI / 2 - 1e-3) throw KernelError("Taper angle must be less than 90 degrees");
    return guarded("Extrude", [&] {
        const gp_Dir d = toDir(direction);
        std::vector<Body> parts;
        for (const auto& p : profiles) {
            if (std::abs(taper) > kEps) {
                // A negative distance extrudes the other way.
                const gp_Dir dd = forward >= 0 ? d : d.Reversed();
                parts.push_back(taperedPrism(p, dd, std::abs(forward), taper, featureId));
            } else {
                parts.push_back(prism(p, gp_Vec(d) * (forward + backward), gp_Vec(d) * -backward, featureId));
            }
        }
        return fuseAll(parts, featureId);
    });
}

Body revolve(const std::vector<Profile>& profiles, const Vec3& axisOrigin, const Vec3& axisDirection, double angle,
             const std::string& featureId) {
    if (std::abs(angle) <= 1e-6) throw KernelError("Revolve angle must not be zero");
    return guarded("Revolve", [&] {
        const gp_Ax1 ax(toPnt(axisOrigin), toDir(axisDirection));
        const bool full = std::abs(angle) >= 2 * M_PI - 1e-9;
        std::vector<Body> parts;
        for (const auto& p : profiles) {
            BRepPrimAPI_MakeRevol mk(p.face, ax, full ? 2 * M_PI : angle, true);
            mk.Build();
            if (!mk.IsDone()) throw KernelError("Revolve could not be built (does the profile cross the axis?)");
            TopoDS_Shape result = outward(mk.Shape());
            if (solidCount(result) == 0) throw KernelError("Revolve did not make a solid");
            parts.push_back(makeBody(featureId, result,
                                     sweepNames(mk, result, sideGenerators(p, featureId, "side"), featureId, !full)));
        }
        return fuseAll(parts, featureId);
    });
}

Body sweep(const std::vector<Profile>& profiles, const std::vector<TopoDS_Shape>& path, const std::string& featureId) {
    if (path.empty()) throw KernelError("Select the path curves");
    return guarded("Sweep", [&] {
        const TopoDS_Wire spine = wireFromEdges(path);
        std::vector<Body> parts;
        for (const auto& p : profiles) {
            BRepOffsetAPI_MakePipe mk(spine, p.face);
            mk.Build();
            if (!mk.IsDone()) throw KernelError("Sweep could not be built (is the profile too big for the path bends?)");
            TopoDS_Shape result = outward(mk.Shape());
            if (solidCount(result) == 0) throw KernelError("Sweep did not make a solid");
            parts.push_back(
                makeBody(featureId, result, sweepNames(mk, result, sideGenerators(p, featureId, "side"), featureId, true)));
        }
        return fuseAll(parts, featureId);
    });
}

Body loft(const std::vector<Profile>& sections, bool ruled, const std::string& featureId) {
    if (sections.size() < 2) throw KernelError("A loft needs at least two profiles");
    return guarded("Loft", [&] {
        BRepOffsetAPI_ThruSections mk(true, ruled);
        Generators gens;
        for (const auto& s : sections) {
            const TopoDS_Wire w = BRepTools::OuterWire(s.face);
            mk.AddWire(w);
        }
        mk.CheckCompatibility(true);
        mk.Build();
        if (!mk.IsDone()) throw KernelError("Loft could not be built");
        TopoDS_Shape result = outward(mk.Shape());
        if (solidCount(result) == 0) throw KernelError("Loft did not make a solid");
        // Sides are named after the first profile's curves.
        for (const auto& [edge, src] : sections.front().edgeSources)
            gens.emplace_back(edge, featureId + ":side[" + src + "]");
        ShapeMap faces = mapOf(result, TopAbs_FACE);
        std::vector<std::string> names(static_cast<std::size_t>(faces.Extent()));
        auto assign = [&](const TopoDS_Shape& sh, const std::string& name) {
            for (TopExp_Explorer ex(sh, TopAbs_FACE); ex.More(); ex.Next()) {
                int idx = faces.FindIndex(ex.Current());
                if (idx > 0 && names[static_cast<std::size_t>(idx - 1)].empty())
                    names[static_cast<std::size_t>(idx - 1)] = name;
            }
        };
        assign(mk.FirstShape(), featureId + ":start");
        assign(mk.LastShape(), featureId + ":end");
        for (const auto& [edge, name] : gens)
            for (const TopoDS_Shape& g : mk.Generated(edge)) assign(g, name);
        for (auto& n : names)
            if (n.empty()) n = featureId + ":side";
        return makeBody(featureId, result, finalizeFaceNames(faces, std::move(names)));
    });
}

std::optional<Frame> planeOfFace(const Body& body, const std::string& faceName) {
    std::vector<TopoDS_Face> f;
    try {
        f = resolveFaces(body, {faceName});
    } catch (const KernelError&) {
        return std::nullopt;
    }
    BRepAdaptor_Surface s(f.front());
    if (s.GetType() != GeomAbs_Plane) return std::nullopt;
    gp_Pln pl = s.Plane();
    gp_Ax3 ax = pl.Position();
    gp_Dir n = ax.Direction();
    gp_Dir x = ax.XDirection();
    if (f.front().Orientation() == TopAbs_REVERSED) {
        n.Reverse();
        x.Reverse();  // keep a right-handed frame
    }
    gp_Dir y = n.Crossed(x);
    // Origin: the plane point nearest to the face centre keeps sketches near the face.
    gp_Pnt c = faceCentroid(f.front());
    Frame fr;
    fr.origin = toVec(c.XYZ());
    fr.xDir = toVec(x.XYZ());
    fr.yDir = toVec(y.XYZ());
    fr.normal = toVec(n.XYZ());
    return fr;
}

Frame alignedFrame(const Frame& f) {
    const gp_Dir n(f.normal.x, f.normal.y, f.normal.z);
    gp_Vec x, y;
    if (std::abs(n.Z()) < 0.99) {
        const gp_Vec z(0, 0, 1);
        y = z - gp_Vec(n) * z.Dot(gp_Vec(n));
        y.Normalize();
        x = y.Crossed(gp_Vec(n));
    } else {
        const gp_Vec wx(1, 0, 0);
        x = wx - gp_Vec(n) * wx.Dot(gp_Vec(n));
        x.Normalize();
        y = gp_Vec(n).Crossed(x);
    }
    Frame out = f;
    out.xDir = toVec(x.XYZ());
    out.yDir = toVec(y.XYZ());
    out.normal = toVec(n.XYZ());
    return out;
}

std::optional<std::pair<Vec3, Vec3>> lineOfEdge(const Body& body, const std::string& edgeName) {
    TopoDS_Shape e = findByName(body, edgeName);
    if (e.IsNull() || e.ShapeType() != TopAbs_EDGE) return std::nullopt;
    BRepAdaptor_Curve c(TopoDS::Edge(e));
    if (c.GetType() != GeomAbs_Line) return std::nullopt;
    gp_Pnt a = c.Value(c.FirstParameter());
    gp_Dir d = c.Line().Direction();
    return std::pair{toVec(a.XYZ()), toVec(d.XYZ())};
}

Profile profileOfFace(const Body& body, const std::string& faceName) {
    std::vector<TopoDS_Face> f = resolveFaces(body, {faceName});
    BRepAdaptor_Surface s(f.front());
    if (s.GetType() != GeomAbs_Plane) throw KernelError("Face '" + faceName + "' is not flat");
    Profile p;
    p.key = faceName;
    p.face = f.front();
    for (const auto& e : namedEdges(body)) {
        for (TopExp_Explorer ex(p.face, TopAbs_EDGE); ex.More(); ex.Next())
            if (ex.Current().IsSame(e.edge)) {
                p.edgeSources.emplace_back(ex.Current(), e.name);
                break;
            }
    }
    return p;
}

// ----- Body modifications -----

Body shell(const Body& body, const std::vector<std::string>& openFaces, double thickness, const std::string& featureId) {
    if (thickness <= kEps) throw KernelError("Wall thickness must be positive");
    return guarded("Shell", [&] {
        if (openFaces.empty()) {
            // Closed void: subtract the body shrunk by the wall thickness.
            BRepOffsetAPI_MakeOffsetShape off;
            off.PerformByJoin(body.shape, -thickness, 1e-4, BRepOffset_Skin, false, false, GeomAbs_Intersection);
            if (!off.IsDone()) throw KernelError("Shell could not be built (wall too thick?)");
            Body inner = makeBody(body.id, off.Shape(), {});
            inner.faceNames = nameFaces(inner.shape, [&](const TopoDS_Face&) { return featureId + ":inner"; });
            BRepAlgoAPI_Cut cut(body.shape, inner.shape);
            if (!cut.IsDone() || cut.HasErrors()) throw KernelError("Shell could not be built");
            TopoDS_Shape result = cut.Shape();
            std::vector<NamedInput> inputs{{&body.shape, &body.faceNames}, {&inner.shape, &inner.faceNames}};
            std::vector<std::string> names = transferNames(cut, result, inputs, {}, featureId + ":inner");
            Body b = body;
            b.shape = simplifyContainer(result);
            b.faceNames = subNames(b.shape, result, names);
            return b;
        }
        // A wall: some material is left, and less than the body had. (The
        // algorithms can return a valid but empty or inside-out solid.)
        auto volumeOf = [](const TopoDS_Shape& sh) {
            GProp_GProps g;
            BRepGProp::VolumeProperties(sh, g);
            return g.Mass();
        };
        const double fullVolume = volumeOf(body.shape);
        auto isWall = [&](const TopoDS_Shape& sh) {
            if (sh.IsNull() || solidCount(sh) == 0) return false;
            const double v = volumeOf(sh);
            return v > 1e-3 * std::abs(fullVolume) && v < std::abs(fullVolume) * (1 - 1e-6);
        };
        std::vector<TopoDS_Face> faces = resolveFaces(body, openFaces);
        ShapeList list;
        for (const auto& f : faces) list.Append(f);
        const bool debugShell = std::getenv("MODELER_DEBUG_SHELL") != nullptr;
        bool thickOk = false;
        BRepOffsetAPI_MakeThickSolid mk;
        // Option sets tried in turn: plain, with intersection of offset faces,
        // removing internal edges, rounded joins.
        struct Variant {
            bool intersection, removeInternal;
            GeomAbs_JoinType join;
        };
        for (const Variant& v : {Variant{false, false, GeomAbs_Intersection}, Variant{true, false, GeomAbs_Intersection},
                                 Variant{false, true, GeomAbs_Intersection}, Variant{true, true, GeomAbs_Intersection},
                                 Variant{false, false, GeomAbs_Arc}}) {
            try {
                mk = BRepOffsetAPI_MakeThickSolid();
                mk.MakeThickSolidByJoin(body.shape, list, -thickness, 1e-4, BRepOffset_Skin, v.intersection, false,
                                        v.join, v.removeInternal);
                mk.Build();
                thickOk = mk.IsDone() && BRepCheck_Analyzer(mk.Shape()).IsValid() && isWall(mk.Shape());
            } catch (const Standard_Failure&) {
                thickOk = false;
            }
            if (debugShell) std::fprintf(stderr, "shell: variant %d %d %d -> %d\n", v.intersection, v.removeInternal, (int)v.join, thickOk);
            if (thickOk) break;
        }
        if (debugShell) std::fprintf(stderr, "shell: thick solid %s\n", thickOk ? "ok" : "failed");
        if (!thickOk) {
            // Fallback for bodies the thick-solid algorithm cannot handle
            // (e.g. a revolved pot joined with a lofted spout): shrink the body
            // by the wall thickness, push the shrunk copies of the open faces
            // out through the wall, and subtract both from the body.
            TopoDS_Shape inner;
            BRepOffsetAPI_MakeOffsetShape off;
            auto tryOffset = [&](bool simple) {
                try {
                    off = BRepOffsetAPI_MakeOffsetShape();
                    if (simple) off.PerformBySimple(body.shape, -thickness);
                    else off.PerformByJoin(body.shape, -thickness, 1e-4, BRepOffset_Skin, false, false, GeomAbs_Intersection);
                    if (off.IsDone() && BRepCheck_Analyzer(off.Shape()).IsValid()) {
                        inner = off.Shape();
                        return true;
                    }
                } catch (const Standard_Failure&) {
                }
                return false;
            };
            if (!tryOffset(false) && !tryOffset(true))
                throw KernelError("Shell could not be built (wall too thick for some detail?)");
            // Solids of the offset (the simple algorithm returns a shell).
            if (mapOf(inner, TopAbs_SOLID).Extent() == 0) {
                BRepBuilderAPI_MakeSolid ms;
                for (TopExp_Explorer ex(inner, TopAbs_SHELL); ex.More(); ex.Next()) ms.Add(TopoDS::Shell(ex.Current()));
                ShapeFix_Solid fix(ms.Solid());
                fix.Perform();
                inner = fix.Solid();
            }
            std::vector<TopoDS_Shape> tools{inner};
            for (const auto& f : faces) {
                TopoDS_Shape shrunk;
                const auto& mod = off.Modified(f);
                if (!mod.IsEmpty()) shrunk = mod.First();
                if (shrunk.IsNull() || shrunk.ShapeType() != TopAbs_FACE) shrunk = f;
                // Outward normal of the open face at its middle.
                BRepAdaptor_Surface s(TopoDS::Face(f));
                const double u = (s.FirstUParameter() + s.LastUParameter()) / 2, v = (s.FirstVParameter() + s.LastVParameter()) / 2;
                gp_Pnt p;
                gp_Vec du, dv;
                s.D1(u, v, p, du, dv);
                gp_Vec n = du.Crossed(dv);
                if (n.Magnitude() < 1e-12) throw KernelError("Shell could not be built (open face has no normal)");
                n.Normalize();
                if (f.Orientation() == TopAbs_REVERSED) n.Reverse();
                tools.push_back(BRepPrimAPI_MakePrism(shrunk, n * (3 * thickness)).Shape());
            }
            BRepAlgoAPI_Cut cut;
            TopTools_ListOfShape args, toolList;
            args.Append(body.shape);
            for (const auto& t : tools) toolList.Append(t);
            cut.SetArguments(args);
            cut.SetTools(toolList);
            cut.SetFuzzyValue(1e-6);
            cut.Build();
            if (!cut.IsDone() || cut.HasErrors()) throw KernelError("Shell could not be built");
            TopoDS_Shape result = cut.Shape();
            if (!BRepCheck_Analyzer(result).IsValid()) {
                ShapeFix_Shape fix(result);
                fix.Perform();
                result = fix.Shape();
                if (!BRepCheck_Analyzer(result).IsValid())
                    throw KernelError("Shell could not be built (wall too thick for some detail?)");
            }
            if (!isWall(result)) throw KernelError("Shell could not be built for this shape; try the shell before joining details");
            std::vector<std::string> innerNames(static_cast<std::size_t>(mapOf(inner, TopAbs_FACE).Extent()),
                                                featureId + ":inner");
            std::vector<NamedInput> inputs{{&body.shape, &body.faceNames}, {&inner, &innerNames}};
            std::vector<std::string> names = transferNames(cut, result, inputs, {}, featureId + ":inner");
            Body b = body;
            b.shape = simplifyContainer(result);
            b.faceNames = subNames(b.shape, result, names);
            return b;
        }
        TopoDS_Shape result = mk.Shape();
        Generators gens;
        ShapeMap all = mapOf(body.shape, TopAbs_FACE);
        for (int i = 1; i <= all.Extent(); ++i)
            gens.emplace_back(all(i), featureId + ":inner[" + baseName(body.faceNames[static_cast<std::size_t>(i - 1)]) + "]");
        std::vector<NamedInput> inputs{{&body.shape, &body.faceNames}};
        Body b = body;
        std::vector<std::string> names = transferNames(mk, result, inputs, gens, featureId + ":inner");
        b.shape = simplifyContainer(result);
        b.faceNames = subNames(b.shape, result, names);
        return b;
    });
}

Body draft(const Body& body, const std::vector<std::string>& faceNames, const Vec3& pull, const Vec3& neutralOrigin,
           double angle, const std::string& featureId) {
    if (std::abs(angle) <= 1e-6) throw KernelError("Draft angle must not be zero");
    return guarded("Draft", [&] {
        std::vector<TopoDS_Face> faces = resolveFaces(body, faceNames);
        if (faces.empty()) throw KernelError("Select the faces to tilt");
        const gp_Dir d = toDir(pull);
        const gp_Pln neutral(toPnt(neutralOrigin), d);
        BRepOffsetAPI_DraftAngle mk(body.shape);
        for (const auto& f : faces) {
            mk.Add(f, d, angle, neutral);
            if (!mk.AddDone()) throw KernelError("This face cannot be tilted (is it parallel to the pull direction?)");
        }
        mk.Build();
        if (!mk.IsDone()) throw KernelError("Draft could not be built");
        TopoDS_Shape result = mk.Shape();
        std::vector<NamedInput> inputs{{&body.shape, &body.faceNames}};
        Body b = body;
        b.faceNames = transferNames(mk, result, inputs, {}, featureId + ":draft");
        b.shape = result;
        return b;
    });
}

Body splitFaces(const Body& body, const std::vector<std::string>& faceNames, const Vec3& origin, const Vec3& normal,
                const std::string& featureId) {
    return guarded("Split face", [&] {
        std::vector<TopoDS_Face> faces = resolveFaces(body, faceNames);
        if (faces.empty()) throw KernelError("Select the faces to split");
        const gp_Pln pl(toPnt(origin), toDir(normal));
        BRepFeat_SplitShape split(body.shape);
        int added = 0;
        for (const auto& f : faces) {
            BRepAlgoAPI_Section sec(f, pl, false);
            sec.ComputePCurveOn1(true);
            sec.Approximation(true);
            sec.Build();
            if (!sec.IsDone()) continue;
            for (TopExp_Explorer ex(sec.Shape(), TopAbs_EDGE); ex.More(); ex.Next()) {
                split.Add(TopoDS::Edge(ex.Current()), f);
                ++added;
            }
        }
        if (added == 0) throw KernelError("The plane does not cross the selected faces");
        split.Build();
        if (!split.IsDone()) throw KernelError("Split face failed");
        TopoDS_Shape result = split.Shape();
        std::vector<NamedInput> inputs{{&body.shape, &body.faceNames}};
        Body b = body;
        b.faceNames = transferNames(split, result, inputs, {}, featureId + ":split");
        b.shape = result;
        return b;
    });
}

Body transformed(const Body& body, const gp_Trsf& trsf) {
    return guarded("Transform", [&] {
        // Moved or turned only: the same geometry (and its triangles) at another
        // place. Copying it took most of the time of a move, and the copy had to
        // be meshed again.
        if (!trsf.IsNegative() && std::abs(trsf.ScaleFactor() - 1.0) < 1e-12) {
            Body b = body;
            b.shape = body.shape.Moved(TopLoc_Location(trsf));
            return b;
        }
        BRepBuilderAPI_Transform mk(body.shape, trsf, true);
        TopoDS_Shape result = mk.Shape();
        std::vector<NamedInput> inputs{{&body.shape, &body.faceNames}};
        Body b = body;
        b.faceNames = transferNames(mk, result, inputs, {}, "?");
        b.shape = result;
        return b;
    });
}

Body adoptShape(const std::string& id, const TopoDS_Shape& shape) {
    if (shape.IsNull()) throw KernelError("The imported geometry is empty");
    return guarded("Import", [&] {
        Body b;
        b.id = id;
        b.shape = outward(shape);
        const ShapeMap faces = mapOf(b.shape, TopAbs_FACE);
        for (int i = 1; i <= faces.Extent(); ++i) b.faceNames.push_back(id + ":face" + std::to_string(i));
        return b;
    });
}

Body makeHoleTool(const std::string& id, const Vec3& center, const Vec3& direction, double diameter, double depth,
                  double cbDiameter, double cbDepth, double csDiameter, double csAngle) {
    if (diameter <= kEps || depth <= kEps) throw KernelError("Hole diameter and depth must be positive");
    if (cbDiameter > kEps && (cbDiameter <= diameter || cbDepth <= kEps || cbDepth >= depth))
        throw KernelError("The counterbore must be wider than the hole and shallower than it");
    if (csDiameter > kEps && (csDiameter <= diameter || csAngle <= 0.1 || csAngle >= M_PI - 0.1))
        throw KernelError("The countersink must be wider than the hole, with an angle between 6 and 174 degrees");
    return guarded("Hole", [&] {
        const gp_Dir d = toDir(direction);
        // Start slightly above the face so the cut never leaves a skin.
        const double lead = 0.05 * diameter + 0.01;
        const gp_Pnt top = toPnt(center).Translated(gp_Vec(d) * -lead);
        TopoDS_Shape tool = BRepPrimAPI_MakeCylinder(gp_Ax2(top, d), diameter / 2, depth + lead).Solid();
        if (cbDiameter > kEps) {
            TopoDS_Shape cb = BRepPrimAPI_MakeCylinder(gp_Ax2(top, d), cbDiameter / 2, cbDepth + lead).Solid();
            tool = BRepAlgoAPI_Fuse(tool, cb).Shape();
        }
        if (csDiameter > kEps) {
            const double h = (csDiameter - diameter) / 2 / std::tan(csAngle / 2);
            // The cone keeps widening above the face, through the lead-in.
            const double rTop = csDiameter / 2 + lead * std::tan(csAngle / 2);
            TopoDS_Shape cs = BRepPrimAPI_MakeCone(gp_Ax2(top, d), rTop, diameter / 2, h + lead).Solid();
            tool = BRepAlgoAPI_Fuse(tool, cs).Shape();
        }
        Body b = makeBody(id, simplifyContainer(tool), {});
        b.faceNames = nameFaces(b.shape, [&](const TopoDS_Face&) { return id + ":hole"; });
        return b;
    });
}

std::vector<Body> separateSolids(const Body& body, const std::string& featureId) {
    std::vector<Body> out;
    std::vector<TopoDS_Shape> solids;
    for (TopExp_Explorer ex(body.shape, TopAbs_SOLID); ex.More(); ex.Next()) solids.push_back(ex.Current());
    if (solids.size() <= 1) return {body};
    // Deterministic order: by centre of mass.
    std::vector<std::pair<std::tuple<long long, long long, long long>, TopoDS_Shape>> keyed;
    for (const auto& s : solids) {
        GProp_GProps p;
        BRepGProp::VolumeProperties(s, p);
        keyed.emplace_back(pointKey(p.CentreOfMass()), s);
    }
    std::stable_sort(keyed.begin(), keyed.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (std::size_t k = 0; k < keyed.size(); ++k) {
        Body b;
        b.id = k == 0 ? body.id : featureId + ".b" + std::to_string(k);
        b.name = k == 0 ? body.name : std::string();
        b.visible = body.visible;
        b.shape = keyed[k].second;
        b.faceNames = subNames(b.shape, body.shape, body.faceNames);
        out.push_back(std::move(b));
    }
    return out;
}

bool boxesOverlap(const Body& a, const Body& b) {
    Bnd_Box ba, bb;
    BRepBndLib::Add(a.shape, ba);
    BRepBndLib::Add(b.shape, bb);
    ba.Enlarge(1e-4);
    return !ba.IsOut(bb);
}

double distance(const Body& a, const Body& b) {
    return guarded("Distance", [&] {
        BRepExtrema_DistShapeShape d(a.shape, b.shape);
        if (!d.IsDone()) throw KernelError("Could not measure the distance");
        return d.Value();
    });
}

bool interferes(const Body& a, const Body& b) {
    if (!boxesOverlap(a, b)) return false;
    try {
        BRepAlgoAPI_Common common(a.shape, b.shape);
        if (!common.IsDone() || common.HasErrors()) return true;  // let the real operation report problems
        return volumeOf(common.Shape()) > 1e-9;
    } catch (const Standard_Failure&) {
        return true;
    }
}

}  // namespace modeler::kernel
