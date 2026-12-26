// Sketch curves as OCCT edges, and the closed regions they bound.
//
// Profiles: a large planar face is split by all non-construction curves (the
// OCCT general fuse handles crossings, nesting and holes). Every resulting
// region that does not reach the border of the large face is a profile. A
// profile is named by the curves around it, which stays stable while
// dimensions change.
// SPDX-License-Identifier: MIT
#include "modeler/sketch/sketch.h"

#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBndLib.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepTools.hxx>
#include <Bnd_Box.hxx>
#include <Geom_Surface.hxx>
#include <gp_Pnt2d.hxx>
#include <optional>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepGProp.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GProp_GProps.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <NCollection_HArray1.hxx>
#include <NCollection_List.hxx>
#include <Standard_Failure.hxx>
#include <TColgp_HArray1OfPnt.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>

namespace modeler::sketch {

namespace {

gp_Pnt pnt(const kernel::Vec3& v) { return {v.x, v.y, v.z}; }
gp_Dir dir(const kernel::Vec3& v) { return {v.x, v.y, v.z}; }

}  // namespace

kernel::Vec3 toWorld(const kernel::Frame& f, double x, double y) {
    return {f.origin.x + x * f.xDir.x + y * f.yDir.x, f.origin.y + x * f.xDir.y + y * f.yDir.y,
            f.origin.z + x * f.xDir.z + y * f.yDir.z};
}

std::pair<double, double> toSketch(const kernel::Frame& f, const kernel::Vec3& p) {
    const double dx = p.x - f.origin.x, dy = p.y - f.origin.y, dz = p.z - f.origin.z;
    return {dx * f.xDir.x + dy * f.xDir.y + dz * f.xDir.z, dx * f.yDir.x + dy * f.yDir.y + dz * f.yDir.z};
}

SketchShapes buildShapes(const Sketch& sketch, const kernel::Frame& frame) {
    SketchShapes out;
    BRep_Builder bb;
    TopoDS_Compound curves, construction, points;
    bb.MakeCompound(curves);
    bb.MakeCompound(construction);
    bb.MakeCompound(points);

    auto P = [&](const std::string& id) {
        const Point* p = sketch.point(id);
        if (!p) throw std::runtime_error("Missing sketch point '" + id + "'");
        return pnt(toWorld(frame, p->x, p->y));
    };
    const gp_Dir normal = dir(frame.normal);
    const gp_Dir xdir = dir(frame.xDir);

    std::vector<std::pair<TopoDS_Edge, std::string>> profileEdges;
    try {
        for (const auto& c : sketch.curves) {
            TopoDS_Edge e;
            switch (c.type) {
                case CurveType::Line: {
                    const gp_Pnt a = P(c.a), b = P(c.b);
                    if (a.Distance(b) < 1e-7) continue;  // degenerate while drawing
                    e = BRepBuilderAPI_MakeEdge(a, b).Edge();
                    break;
                }
                case CurveType::Circle: {
                    if (c.r < 1e-7) continue;
                    e = BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(P(c.c), normal, xdir), c.r)).Edge();
                    break;
                }
                case CurveType::Arc: {
                    const gp_Pnt o = P(c.c), a = P(c.a), b = P(c.b);
                    const double r = o.Distance(a);
                    if (r < 1e-7 || a.Distance(b) < 1e-7) continue;
                    gp_Circ circ(gp_Ax2(o, normal, xdir), r);
                    GC_MakeArcOfCircle mk(circ, a, b, true);
                    if (!mk.IsDone()) continue;
                    e = BRepBuilderAPI_MakeEdge(mk.Value()).Edge();
                    break;
                }
                case CurveType::Spline: {
                    std::vector<gp_Pnt> pts;
                    for (const auto& id : c.pts) {
                        gp_Pnt p = P(id);
                        if (pts.empty() || pts.back().Distance(p) > 1e-7) pts.push_back(p);
                    }
                    if (c.closed && pts.size() > 2 && pts.front().Distance(pts.back()) < 1e-7) pts.pop_back();
                    if (pts.size() < 2) continue;
                    occ::handle<TColgp_HArray1OfPnt> arr = new TColgp_HArray1OfPnt(1, static_cast<int>(pts.size()));
                    for (std::size_t i = 0; i < pts.size(); ++i) arr->SetValue(static_cast<int>(i) + 1, pts[i]);
                    GeomAPI_Interpolate interp(arr, c.closed && pts.size() > 2, 1e-7);
                    interp.Perform();
                    if (!interp.IsDone()) continue;
                    e = BRepBuilderAPI_MakeEdge(interp.Curve()).Edge();
                    break;
                }
            }
            if (e.IsNull()) continue;
            out.edges[c.id] = e;
            if (c.construction) {
                bb.Add(construction, e);
            } else {
                bb.Add(curves, e);
                profileEdges.emplace_back(e, c.id);
            }
        }
        for (const auto& p : sketch.points) bb.Add(points, BRepBuilderAPI_MakeVertex(P(p.id)).Vertex());
    } catch (const Standard_Failure& e) {
        throw std::runtime_error(std::string("Sketch geometry failed: ") + e.what());
    }
    out.curves = curves;
    out.construction = construction;
    out.points = points;
    if (profileEdges.empty()) return out;

    // ----- Profiles -----
    auto [bx, by] = sketch.bounds();
    const double size = 4.0 * std::max({bx, by, 1.0}) + 10.0;
    try {
        gp_Ax3 ax(pnt(frame.origin), normal, xdir);
        TopoDS_Face big = BRepBuilderAPI_MakeFace(gp_Pln(ax), -size, size, -size, size).Face();
        BRepAlgoAPI_Splitter splitter;
        NCollection_List<TopoDS_Shape> args, tools;
        args.Append(big);
        for (const auto& [e, id] : profileEdges) tools.Append(e);
        splitter.SetArguments(args);
        splitter.SetTools(tools);
        splitter.SetFuzzyValue(1e-6);
        splitter.Build();
        if (!splitter.IsDone() || splitter.HasErrors()) return out;  // curves only; no profiles

        // Result edge -> curve id.
        std::vector<std::pair<TopoDS_Shape, std::string>> sources;
        for (const auto& [e, id] : profileEdges) {
            const auto& mod = splitter.Modified(e);
            if (mod.IsEmpty()) sources.emplace_back(e, id);
            for (const TopoDS_Shape& m : mod) sources.emplace_back(m, id);
        }
        auto sourceOf = [&](const TopoDS_Shape& e) -> std::string {
            for (const auto& [s, id] : sources)
                if (s.IsSame(e)) return id;
            return {};
        };

        struct Region {
            kernel::Profile profile;
            gp_Pnt centre;
        };
        std::vector<Region> regions;
        for (TopExp_Explorer ex(splitter.Shape(), TopAbs_FACE); ex.More(); ex.Next()) {
            const TopoDS_Face f = TopoDS::Face(ex.Current());
            // Regions reaching the border of the big face are outside.
            bool outside = false;
            for (TopExp_Explorer vx(f, TopAbs_VERTEX); vx.More() && !outside; vx.Next()) {
                const gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(vx.Current()));
                auto [sx, sy] = toSketch(frame, {p.X(), p.Y(), p.Z()});
                if (std::abs(sx) > size * 0.99 || std::abs(sy) > size * 0.99) outside = true;
            }
            if (outside) continue;
            Region r;
            r.profile.face = f;
            std::set<std::string> ids;
            for (TopExp_Explorer exE(f, TopAbs_EDGE); exE.More(); exE.Next()) {
                const std::string id = sourceOf(exE.Current());
                if (id.empty()) continue;
                ids.insert(id);
                r.profile.edgeSources.emplace_back(exE.Current(), id);
            }
            for (const auto& id : ids) r.profile.key += (r.profile.key.empty() ? "" : ",") + id;
            GProp_GProps g;
            BRepGProp::SurfaceProperties(f, g);
            if (g.Mass() < 1e-9) continue;
            r.centre = g.CentreOfMass();
            regions.push_back(std::move(r));
        }
        // Deterministic order and unique names: regions bounded by the same
        // curves get "#k" in order of position.
        auto [ox, oy] = std::pair{0.0, 0.0};
        (void)ox, (void)oy;
        std::stable_sort(regions.begin(), regions.end(), [&](const Region& a, const Region& b) {
            if (a.profile.key != b.profile.key) return a.profile.key < b.profile.key;
            auto [ax_, ay_] = toSketch(frame, {a.centre.X(), a.centre.Y(), a.centre.Z()});
            auto [bx_, by_] = toSketch(frame, {b.centre.X(), b.centre.Y(), b.centre.Z()});
            return std::tie(ax_, ay_) < std::tie(bx_, by_);
        });
        std::map<std::string, int> count, seen;
        for (const auto& r : regions) ++count[r.profile.key];
        for (auto& r : regions) {
            if (count[r.profile.key] > 1) r.profile.key += "#" + std::to_string(++seen[r.profile.key]);
            out.profiles.push_back(std::move(r.profile));
        }
    } catch (const Standard_Failure&) {
        // Leave the profile list empty: the sketch still shows its curves.
    }
    return out;
}

namespace {

// The sketch curves that bound profiles, with their ids.
std::vector<std::pair<TopoDS_Shape, std::string>> profileCurves(const SketchShapes& out) {
    std::vector<std::pair<TopoDS_Shape, std::string>> curveEdges;
    for (TopExp_Explorer ex(out.curves, TopAbs_EDGE); ex.More(); ex.Next())
        for (const auto& [id, e] : out.edges)
            if (e.IsSame(ex.Current())) {
                curveEdges.emplace_back(ex.Current(), id);
                break;
            }
    return curveEdges;
}

// A point strictly inside a planar face (its centre of mass when that is
// inside, else a sample of its parameter range).
std::optional<gp_Pnt> interiorPoint(const TopoDS_Face& f) {
    GProp_GProps g;
    BRepGProp::SurfaceProperties(f, g);
    const gp_Pnt c = g.CentreOfMass();
    if (BRepClass_FaceClassifier(f, c, 1e-7).State() == TopAbs_IN) return c;
    double u0, u1, v0, v1;
    BRepTools::UVBounds(f, u0, u1, v0, v1);
    const occ::handle<Geom_Surface> s = BRep_Tool::Surface(f);
    for (int n = 4; n <= 64; n *= 2)
        for (int i = 1; i < n; ++i)
            for (int j = 1; j < n; ++j) {
                const gp_Pnt2d uv(u0 + (u1 - u0) * i / n, v0 + (v1 - v0) * j / n);
                if (BRepClass_FaceClassifier(f, uv, 1e-7).State() == TopAbs_IN) return s->Value(uv.X(), uv.Y());
            }
    return std::nullopt;
}

// Regions next to the face, outside it: closed by sketch curves together
// with the face's own edges (an "ear" drawn from one corner of the face to
// another). Named "edge:<curve ids>".
void addOutsideRegions(SketchShapes& out, const kernel::Frame& frame, const TopoDS_Face& host,
                       const std::vector<std::pair<TopoDS_Shape, std::string>>& hostEdges) {
    const auto curveEdges = profileCurves(out);
    if (curveEdges.empty() || hostEdges.empty()) return;
    try {
        // A plane big enough for the face and every curve.
        Bnd_Box box;
        BRepBndLib::Add(host, box);
        BRepBndLib::Add(out.curves, box);
        if (box.IsVoid()) return;
        double size = std::sqrt(box.SquareExtent()) + 10.0;
        for (const gp_Pnt& p : {box.CornerMin(), box.CornerMax()}) {
            auto [x, y] = toSketch(frame, {p.X(), p.Y(), p.Z()});
            size = std::max(size, 2.0 * (std::abs(x) + std::abs(y)) + 10.0);
        }
        gp_Ax3 ax(pnt(frame.origin), dir(frame.normal), dir(frame.xDir));
        TopoDS_Face big = BRepBuilderAPI_MakeFace(gp_Pln(ax), -size, size, -size, size).Face();
        BRepAlgoAPI_Splitter splitter;
        NCollection_List<TopoDS_Shape> args, tools;
        args.Append(big);
        for (const auto& [e, id] : curveEdges) tools.Append(e);
        for (const auto& [e, id] : hostEdges) tools.Append(e);
        splitter.SetArguments(args);
        splitter.SetTools(tools);
        splitter.SetFuzzyValue(1e-6);
        splitter.Build();
        if (!splitter.IsDone() || splitter.HasErrors()) return;
        std::vector<std::tuple<TopoDS_Shape, std::string, bool>> sources;  // shape, name, from the sketch
        auto addSources = [&](const std::vector<std::pair<TopoDS_Shape, std::string>>& list, bool sketchCurve) {
            for (const auto& [e, id] : list) {
                const auto& mod = splitter.Modified(e);
                if (mod.IsEmpty()) sources.emplace_back(e, id, sketchCurve);
                for (const TopoDS_Shape& m : mod) sources.emplace_back(m, id, sketchCurve);
            }
        };
        addSources(curveEdges, true);
        addSources(hostEdges, false);
        struct Region {
            kernel::Profile profile;
            double x = 0, y = 0;
        };
        std::vector<Region> regions;
        for (TopExp_Explorer ex(splitter.Shape(), TopAbs_FACE); ex.More(); ex.Next()) {
            const TopoDS_Face f = TopoDS::Face(ex.Current());
            Region r;
            r.profile.face = f;
            std::set<std::string> ids;
            bool byFace = false, open = false;
            for (TopExp_Explorer exE(f, TopAbs_EDGE); exE.More() && !open; exE.Next()) {
                bool found = false;
                for (const auto& [s, id, sketchCurve] : sources)
                    if (s.IsSame(exE.Current())) {
                        found = true;
                        r.profile.edgeSources.emplace_back(exE.Current(), id);
                        if (sketchCurve) ids.insert(id);
                        else byFace = true;
                        break;
                    }
                if (!found) open = true;  // the border of the big plane: not closed
            }
            if (open || !byFace || ids.empty()) continue;
            const auto inside = interiorPoint(f);
            if (!inside || BRepClass_FaceClassifier(host, *inside, 1e-6).State() != TopAbs_OUT) continue;
            GProp_GProps g;
            BRepGProp::SurfaceProperties(f, g);
            if (g.Mass() < 1e-9) continue;
            std::tie(r.x, r.y) = toSketch(frame, {inside->X(), inside->Y(), inside->Z()});
            r.profile.key = "edge";
            for (const auto& id : ids) r.profile.key += (r.profile.key == "edge" ? ":" : ",") + id;
            regions.push_back(std::move(r));
        }
        std::stable_sort(regions.begin(), regions.end(), [](const Region& a, const Region& b) {
            if (a.profile.key != b.profile.key) return a.profile.key < b.profile.key;
            return std::tie(a.x, a.y) < std::tie(b.x, b.y);
        });
        std::map<std::string, int> count, seen;
        for (const auto& r : regions) ++count[r.profile.key];
        for (auto& r : regions) {
            if (count[r.profile.key] > 1) r.profile.key += "#" + std::to_string(++seen[r.profile.key]);
            out.profiles.push_back(std::move(r.profile));
        }
    } catch (const Standard_Failure&) {
        // Only the regions on the face.
    }
}

// Regions of the face itself, split by the curves.
void addInsideRegions(SketchShapes& out, const kernel::Frame& frame, const TopoDS_Face& host,
                      const std::vector<std::pair<TopoDS_Shape, std::string>>& hostEdges) {
    const auto curveEdges = profileCurves(out);
    if (curveEdges.empty()) return;  // the face itself is the only region
    try {
        BRepAlgoAPI_Splitter splitter;
        NCollection_List<TopoDS_Shape> args, tools;
        args.Append(host);
        for (const auto& [e, id] : curveEdges) tools.Append(e);
        splitter.SetArguments(args);
        splitter.SetTools(tools);
        splitter.SetFuzzyValue(1e-6);
        splitter.Build();
        if (!splitter.IsDone() || splitter.HasErrors()) return;

        // Result edge -> what made it: a sketch curve, or an edge of the face.
        std::vector<std::tuple<TopoDS_Shape, std::string, bool>> sources;  // shape, name, from the sketch
        auto addSources = [&](const std::vector<std::pair<TopoDS_Shape, std::string>>& list, bool sketchCurve) {
            for (const auto& [e, id] : list) {
                const auto& mod = splitter.Modified(e);
                if (mod.IsEmpty()) sources.emplace_back(e, id, sketchCurve);
                for (const TopoDS_Shape& m : mod) sources.emplace_back(m, id, sketchCurve);
            }
        };
        addSources(curveEdges, true);
        addSources(hostEdges, false);

        struct Region {
            kernel::Profile profile;
            double x = 0, y = 0;
        };
        std::vector<Region> regions;
        for (TopExp_Explorer ex(splitter.Shape(), TopAbs_FACE); ex.More(); ex.Next()) {
            const TopoDS_Face f = TopoDS::Face(ex.Current());
            Region r;
            r.profile.face = f;
            std::set<std::string> ids;
            bool touchesBorder = false;
            for (TopExp_Explorer exE(f, TopAbs_EDGE); exE.More(); exE.Next()) {
                bool found = false;
                for (const auto& [s, id, sketchCurve] : sources)
                    if (s.IsSame(exE.Current())) {
                        found = true;
                        r.profile.edgeSources.emplace_back(exE.Current(), id);
                        if (sketchCurve) ids.insert(id);
                        else touchesBorder = true;
                        break;
                    }
                if (!found) touchesBorder = true;
            }
            // Regions closed by sketch curves alone are already profiles.
            if (!touchesBorder) continue;
            GProp_GProps g;
            BRepGProp::SurfaceProperties(f, g);
            if (g.Mass() < 1e-9) continue;
            const gp_Pnt c = g.CentreOfMass();
            std::tie(r.x, r.y) = toSketch(frame, {c.X(), c.Y(), c.Z()});
            r.profile.key = "face";
            for (const auto& id : ids) r.profile.key += (r.profile.key == "face" ? ":" : ",") + id;
            regions.push_back(std::move(r));
        }
        if (regions.size() < 2 && std::none_of(regions.begin(), regions.end(), [](const Region& r) {
                return r.profile.key != "face";
            }))
            return;  // the curves do not cut the face: nothing new to pick
        std::stable_sort(regions.begin(), regions.end(), [](const Region& a, const Region& b) {
            if (a.profile.key != b.profile.key) return a.profile.key < b.profile.key;
            return std::tie(a.x, a.y) < std::tie(b.x, b.y);
        });
        std::map<std::string, int> count, seen;
        for (const auto& r : regions) ++count[r.profile.key];
        for (auto& r : regions) {
            if (count[r.profile.key] > 1) r.profile.key += "#" + std::to_string(++seen[r.profile.key]);
            out.profiles.push_back(std::move(r.profile));
        }
    } catch (const Standard_Failure&) {
        // Keep the sketch's own profiles only.
    }
}

}  // namespace

void addFaceRegions(SketchShapes& out, const kernel::Frame& frame, const TopoDS_Face& host,
                    const std::vector<std::pair<TopoDS_Shape, std::string>>& hostEdges) {
    if (host.IsNull()) return;
    addInsideRegions(out, frame, host, hostEdges);
    addOutsideRegions(out, frame, host, hostEdges);
}

}  // namespace modeler::sketch
