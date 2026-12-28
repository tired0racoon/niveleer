// SPDX-License-Identifier: MIT
#include "modeler/kernel/kernel.h"
#include "internal.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_BooleanOperation.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Defeaturing.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeShape.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepLib_ToolTriangulatedShape.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Poly_Triangulation.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopExp_Explorer.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_IndexedMap.hxx>
#include <NCollection_List.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Ax2.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>

namespace modeler::kernel {

namespace detail {

ShapeMap mapOf(const TopoDS_Shape& s, TopAbs_ShapeEnum type) {
    ShapeMap m;
    if (!s.IsNull()) TopExp::MapShapes(s, type, m);
    return m;
}

gp_Pnt faceCentroid(const TopoDS_Shape& face) {
    GProp_GProps p;
    BRepGProp::SurfaceProperties(face, p);
    return p.CentreOfMass();
}

gp_Pnt edgeMidpoint(const TopoDS_Edge& e) {
    BRepAdaptor_Curve c(e);
    return c.Value(0.5 * (c.FirstParameter() + c.LastParameter()));
}

// Deterministic ordering key for geometrically distinct pieces.
std::tuple<long long, long long, long long> pointKey(const gp_Pnt& p) {
    auto q = [](double v) { return std::llround(v * 1e5); };
    return {q(p.X()), q(p.Y()), q(p.Z())};
}

// Assigns "#k" suffixes to names used more than once, ordering by position.
std::vector<std::string> disambiguate(std::vector<std::string> names, const std::vector<gp_Pnt>& positions) {
    std::map<std::string, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < names.size(); ++i) groups[names[i]].push_back(i);
    for (auto& [name, idx] : groups) {
        if (idx.size() < 2) continue;
        std::stable_sort(idx.begin(), idx.end(),
                         [&](std::size_t a, std::size_t b) { return pointKey(positions[a]) < pointKey(positions[b]); });
        for (std::size_t k = 0; k < idx.size(); ++k) names[idx[k]] = name + "#" + std::to_string(k + 1);
    }
    return names;
}

std::vector<std::string> finalizeFaceNames(const ShapeMap& faces, std::vector<std::string> names) {
    std::vector<gp_Pnt> centers;
    centers.reserve(static_cast<std::size_t>(faces.Extent()));
    for (int i = 1; i <= faces.Extent(); ++i) centers.push_back(faceCentroid(faces(i)));
    return disambiguate(std::move(names), centers);
}

// Strips a trailing "#k" so that pieces of an already split face share a base name.
std::string baseName(const std::string& n) {
    auto pos = n.rfind('#');
    if (pos == std::string::npos) return n;
    if (pos + 1 < n.size() && std::all_of(n.begin() + static_cast<std::ptrdiff_t>(pos) + 1, n.end(), ::isdigit))
        return n.substr(0, pos);
    return n;
}

// ----- Fallback matching of stable names -----
//
// A reference can outlive its exact name: editing an earlier feature may
// split a face ("A" -> "A#1", "A#2"), merge pieces back ("A#2" -> "A"), or
// renumber the "#k" of edges between the same faces. The fallback compares
// names with every "#k" removed and takes the k-th candidate (by position)
// when the wanted name had a k. Each substitution is recorded so the model
// can warn and offer to rewrite the reference.

thread_local std::vector<std::pair<std::string, std::string>> g_repairs;

std::string normalizedName(const std::string& n) {
    std::string out, part;
    std::size_t start = 0;
    while (true) {
        const std::size_t bar = n.find('|', start);
        part = baseName(n.substr(start, bar == std::string::npos ? std::string::npos : bar - start));
        out += (out.empty() && start == 0 ? "" : "|") + part;
        if (bar == std::string::npos) break;
        start = bar + 1;
    }
    return out;
}

int suffixOf(const std::string& n) {
    const auto pos = n.rfind('#');
    if (pos == std::string::npos || pos + 1 >= n.size()) return 0;
    for (std::size_t i = pos + 1; i < n.size(); ++i)
        if (!std::isdigit(static_cast<unsigned char>(n[i]))) return 0;
    return std::atoi(n.c_str() + pos + 1);
}

// Index into `names` of the best match for `wanted`, or -1.
int matchName(const std::vector<std::string>& names, const std::string& wanted) {
    for (std::size_t i = 0; i < names.size(); ++i)
        if (names[i] == wanted) return static_cast<int>(i);
    const std::string key = normalizedName(wanted);
    std::vector<int> cands;
    for (std::size_t i = 0; i < names.size(); ++i)
        if (normalizedName(names[i]) == key) cands.push_back(static_cast<int>(i));
    if (cands.empty()) return -1;
    // Candidates keep the order of `names`; order them by their own "#k".
    std::stable_sort(cands.begin(), cands.end(),
                     [&](int a, int b) { return suffixOf(names[static_cast<std::size_t>(a)]) < suffixOf(names[static_cast<std::size_t>(b)]); });
    const int k = std::max(1, suffixOf(wanted));
    const int pick = cands[static_cast<std::size_t>(std::min<int>(k, static_cast<int>(cands.size())) - 1)];
    g_repairs.emplace_back(wanted, names[static_cast<std::size_t>(pick)]);
    return pick;
}

// Names the faces of `result` from the names of input faces, following the
// modification history of `algo`.
std::vector<std::string> transferNames(BRepBuilderAPI_MakeShape& algo, const TopoDS_Shape& result,
                                       const std::vector<NamedInput>& inputs,
                                       const std::vector<std::pair<TopoDS_Shape, std::string>>& generators,
                                       const std::string& fallback) {
    ShapeMap resultFaces = mapOf(result, TopAbs_FACE);
    std::vector<std::set<std::string>> candidates(static_cast<std::size_t>(resultFaces.Extent()));

    auto assign = [&](const TopoDS_Shape& s, const std::string& name) {
        int idx = resultFaces.FindIndex(s);
        if (idx > 0) candidates[static_cast<std::size_t>(idx - 1)].insert(name);
    };

    for (const auto& in : inputs) {
        ShapeMap faces = mapOf(*in.shape, TopAbs_FACE);
        for (int i = 1; i <= faces.Extent(); ++i) {
            const std::string name = baseName(in.faceNames->at(static_cast<std::size_t>(i - 1)));
            const TopoDS_Shape& f = faces(i);
            assign(f, name);  // unchanged face
            for (const TopoDS_Shape& m : algo.Modified(f)) assign(m, name);
        }
    }
    for (const auto& [shape, name] : generators)
        for (const TopoDS_Shape& g : algo.Generated(shape)) assign(g, name);

    std::vector<std::string> names;
    names.reserve(candidates.size());
    for (auto& c : candidates) names.push_back(c.empty() ? fallback : *c.begin());
    return finalizeFaceNames(resultFaces, std::move(names));
}

std::vector<std::string> nameFaces(const TopoDS_Shape& shape, const FaceNamer& namer) {
    ShapeMap faces = mapOf(shape, TopAbs_FACE);
    std::vector<std::string> names;
    for (int i = 1; i <= faces.Extent(); ++i) names.push_back(namer(TopoDS::Face(faces(i))));
    return finalizeFaceNames(faces, std::move(names));
}

// Unwraps a compound holding exactly one solid; keeps anything else as is.
TopoDS_Shape simplifyContainer(const TopoDS_Shape& s) {
    if (s.ShapeType() != TopAbs_COMPOUND) return s;
    ShapeMap solids = mapOf(s, TopAbs_SOLID);
    if (solids.Extent() == 1) return solids(1);
    return s;
}

int solidCount(const TopoDS_Shape& s) { return mapOf(s, TopAbs_SOLID).Extent(); }

// Faces of a sub-shape named by lookup in a parent's naming.
std::vector<std::string> subNames(const TopoDS_Shape& sub, const TopoDS_Shape& parent,
                                  const std::vector<std::string>& parentNames) {
    ShapeMap parentFaces = mapOf(parent, TopAbs_FACE);
    ShapeMap faces = mapOf(sub, TopAbs_FACE);
    std::vector<std::string> names;
    for (int i = 1; i <= faces.Extent(); ++i) {
        int idx = parentFaces.FindIndex(faces(i));
        names.push_back(idx > 0 ? parentNames[static_cast<std::size_t>(idx - 1)] : std::string("?"));
    }
    return names;
}

std::vector<NamedEdge> namedEdges(const Body& body) {
    ShapeMap faces = mapOf(body.shape, TopAbs_FACE);
    EdgeFaceMap edgeFaces;
    TopExp::MapShapesAndAncestors(body.shape, TopAbs_EDGE, TopAbs_FACE, edgeFaces);

    std::vector<NamedEdge> out;
    std::vector<std::string> names;
    std::vector<gp_Pnt> mids;
    for (int i = 1; i <= edgeFaces.Extent(); ++i) {
        const TopoDS_Edge& e = TopoDS::Edge(edgeFaces.FindKey(i));
        if (BRep_Tool::Degenerated(e)) continue;
        std::vector<std::string> adj;
        std::set<int> seen;
        for (const TopoDS_Shape& f : edgeFaces(i)) {
            int idx = faces.FindIndex(f);
            if (idx <= 0) continue;
            // A seam edge lists its face twice; keep both so the name shows it.
            adj.push_back(body.faceNames[static_cast<std::size_t>(idx - 1)]);
            seen.insert(idx);
        }
        if (seen.size() == 1 && adj.size() == 1) adj.push_back(adj.front() + "~free");
        std::sort(adj.begin(), adj.end());
        std::string name;
        for (std::size_t k = 0; k < adj.size(); ++k) name += (k ? "|" : "") + adj[k];
        out.push_back({e, name});
        names.push_back(name);
        mids.push_back(edgeMidpoint(e));
    }
    names = disambiguate(std::move(names), mids);
    for (std::size_t i = 0; i < out.size(); ++i) out[i].name = names[i];
    return out;
}

std::vector<NamedEdge> resolveEdges(const Body& body, const std::vector<std::string>& wanted) {
    std::vector<NamedEdge> all = namedEdges(body);
    std::vector<NamedEdge> found;
    for (const auto& w : wanted) {
        std::vector<std::string> names;
        for (const auto& e : all) names.push_back(e.name);
        const int idx = matchName(names, w);
        if (idx < 0) throw KernelError("Edge '" + w + "' not found on body " + body.name);
        found.push_back(all[static_cast<std::size_t>(idx)]);
    }
    if (found.empty()) throw KernelError("No edges selected");
    return found;
}

std::vector<TopoDS_Face> resolveFaces(const Body& body, const std::vector<std::string>& wanted) {
    ShapeMap faces = mapOf(body.shape, TopAbs_FACE);
    std::vector<TopoDS_Face> found;
    for (const auto& w : wanted) {
        const int idx = faces.Extent() == static_cast<int>(body.faceNames.size()) ? matchName(body.faceNames, w) : -1;
        if (idx >= 0) found.push_back(TopoDS::Face(faces(idx + 1)));
        if (idx < 0) throw KernelError("Face '" + w + "' not found on body " + body.name);
    }
    return found;
}

}  // namespace detail

using namespace detail;

// ----- Primitives -----

Body makeBox(const std::string& id, const Vec3& corner, double dx, double dy, double dz) {
    if (dx <= kEps || dy <= kEps || dz <= kEps) throw KernelError("Box dimensions must be positive");
    return guarded("Box", [&] {
        BRepPrimAPI_MakeBox mk(toPnt(corner), dx, dy, dz);
        Body b;
        b.id = id;
        b.shape = mk.Solid();
        const double tol = 1e-6 * std::max({dx, dy, dz});
        b.faceNames = nameFaces(b.shape, [&](const TopoDS_Face& f) {
            gp_Pnt c = faceCentroid(f);
            if (std::abs(c.X() - corner.x) < tol) return id + ":xmin";
            if (std::abs(c.X() - corner.x - dx) < tol) return id + ":xmax";
            if (std::abs(c.Y() - corner.y) < tol) return id + ":ymin";
            if (std::abs(c.Y() - corner.y - dy) < tol) return id + ":ymax";
            if (std::abs(c.Z() - corner.z) < tol) return id + ":zmin";
            return id + ":zmax";
        });
        return b;
    });
}

Body makeCylinder(const std::string& id, const Vec3& baseCenter, const Vec3& axis, double radius, double height) {
    if (radius <= kEps || height <= kEps) throw KernelError("Cylinder radius and height must be positive");
    return guarded("Cylinder", [&] {
        gp_Ax2 ax(toPnt(baseCenter), toDir(axis));
        BRepPrimAPI_MakeCylinder mk(ax, radius, height);
        Body b;
        b.id = id;
        b.shape = mk.Solid();
        const gp_Pnt base = toPnt(baseCenter);
        const gp_Dir dir = ax.Direction();
        b.faceNames = nameFaces(b.shape, [&](const TopoDS_Face& f) {
            BRepAdaptor_Surface s(f);
            if (s.GetType() != GeomAbs_Plane) return id + ":side";
            gp_Vec v(base, faceCentroid(f));
            return v.Dot(gp_Vec(dir)) < 0.5 * height ? id + ":bottom" : id + ":top";
        });
        return b;
    });
}

Body makeSphere(const std::string& id, const Vec3& center, double radius) {
    if (radius <= kEps) throw KernelError("Sphere radius must be positive");
    return guarded("Sphere", [&] {
        BRepPrimAPI_MakeSphere mk(toPnt(center), radius);
        Body b;
        b.id = id;
        b.shape = mk.Solid();
        b.faceNames = nameFaces(b.shape, [&](const TopoDS_Face&) { return id + ":surface"; });
        return b;
    });
}

// ----- Booleans -----

Body boolean(BooleanOp op, const Body& target, const std::vector<Body>& tools, const std::string& featureId) {
    if (tools.empty()) throw KernelError("No tool bodies selected");
    return guarded("Combine", [&] {
        std::unique_ptr<BRepAlgoAPI_BooleanOperation> algo;
        switch (op) {
            case BooleanOp::Join: algo = std::make_unique<BRepAlgoAPI_Fuse>(); break;
            case BooleanOp::Cut: algo = std::make_unique<BRepAlgoAPI_Cut>(); break;
            case BooleanOp::Intersect: algo = std::make_unique<BRepAlgoAPI_Common>(); break;
        }
        ShapeList args, toolShapes;
        args.Append(target.shape);
        for (const auto& t : tools) toolShapes.Append(t.shape);
        algo->SetArguments(args);
        algo->SetTools(toolShapes);
        algo->SetRunParallel(true);
        algo->Build();
        if (!algo->IsDone() || algo->HasErrors()) throw KernelError("Boolean operation failed");
        if (op == BooleanOp::Join) algo->SimplifyResult();  // merge coplanar faces

        TopoDS_Shape result = algo->Shape();
        if (result.IsNull() || solidCount(result) == 0) throw KernelError("Result is empty");

        std::vector<NamedInput> inputs{{&target.shape, &target.faceNames}};
        for (const auto& t : tools) inputs.push_back({&t.shape, &t.faceNames});
        std::vector<std::string> names = transferNames(*algo, result, inputs, {}, featureId + ":face");

        Body b;
        b.id = target.id;
        b.name = target.name;
        b.visible = target.visible;
        b.shape = simplifyContainer(result);
        b.faceNames = subNames(b.shape, result, names);
        return b;
    });
}

// ----- Splitting -----

namespace {

std::vector<Body> splitWith(const Body& target, const TopoDS_Shape& tool, const std::vector<std::string>& toolNames,
                            const std::string& featureId, const std::function<double(const gp_Pnt&)>& order) {
    BRepAlgoAPI_Splitter splitter;
    ShapeList args, tools;
    args.Append(target.shape);
    tools.Append(tool);
    splitter.SetArguments(args);
    splitter.SetTools(tools);
    splitter.Build();
    if (!splitter.IsDone() || splitter.HasErrors()) throw KernelError("Split failed");
    TopoDS_Shape result = splitter.Shape();

    std::vector<NamedInput> inputs{{&target.shape, &target.faceNames}, {&tool, &toolNames}};
    std::vector<std::string> names = transferNames(splitter, result, inputs, {}, featureId + ":cut");

    struct Piece {
        TopoDS_Shape solid;
        double key;
        gp_Pnt center;
    };
    std::vector<Piece> pieces;
    for (TopExp_Explorer ex(result, TopAbs_SOLID); ex.More(); ex.Next()) {
        GProp_GProps p;
        BRepGProp::VolumeProperties(ex.Current(), p);
        pieces.push_back({ex.Current(), order(p.CentreOfMass()), p.CentreOfMass()});
    }
    if (pieces.size() < 2) throw KernelError("The splitting tool does not divide the body");
    std::stable_sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) {
        if (std::abs(a.key - b.key) > 1e-6) return a.key < b.key;
        return pointKey(a.center) < pointKey(b.center);
    });

    std::vector<Body> out;
    for (std::size_t k = 0; k < pieces.size(); ++k) {
        Body b;
        b.id = k == 0 ? target.id : featureId + ".b" + std::to_string(k);
        b.name = k == 0 ? target.name : std::string();
        b.visible = target.visible;
        b.shape = pieces[k].solid;
        b.faceNames = subNames(b.shape, result, names);
        out.push_back(std::move(b));
    }
    return out;
}

}  // namespace

std::vector<Body> splitByPlane(const Body& target, const Vec3& origin, const Vec3& normal,
                               const std::string& featureId) {
    return guarded("Split body", [&] {
        const gp_Dir n = toDir(normal);
        const gp_Pnt o = toPnt(origin);
        Bnd_Box box;
        BRepBndLib::Add(target.shape, box);
        const double size = box.CornerMin().Distance(box.CornerMax()) + box.CornerMin().Distance(o) + 1.0;
        TopoDS_Face plane = BRepBuilderAPI_MakeFace(gp_Pln(o, n), -2 * size, 2 * size, -2 * size, 2 * size).Face();
        std::vector<std::string> planeNames{featureId + ":cut"};
        return splitWith(target, plane, planeNames, featureId,
                         [&](const gp_Pnt& c) { return gp_Vec(o, c).Dot(gp_Vec(n)); });
    });
}

std::vector<Body> splitByBody(const Body& target, const Body& tool, const std::string& featureId) {
    return guarded("Split body", [&] {
        std::vector<std::string> toolNames;
        for (const auto& n : tool.faceNames) toolNames.push_back(featureId + ":cut[" + baseName(n) + "]");
        return splitWith(target, tool.shape, toolNames, featureId, [](const gp_Pnt&) { return 0.0; });
    });
}

// ----- Edge treatments -----

namespace {

// One attempt with OCCT's fillet or chamfer; nothing when it fails or gives a
// broken solid (it can, when the rounding runs into a hole).
template <class Maker>
std::optional<Body> treatEdgesOnce(const Body& body, const std::vector<std::string>& edges, double value,
                                   const std::string& featureId, const std::string& role) {
    std::vector<NamedEdge> sel = resolveEdges(body, edges);
    Maker mk(body.shape);
    std::vector<std::pair<TopoDS_Shape, std::string>> generators;
    for (const auto& e : sel) {
        mk.Add(value, e.edge);
        generators.emplace_back(e.edge, featureId + ":" + role + "[" + e.name + "]");
    }
    try {
        mk.Build();
        if (!mk.IsDone()) return std::nullopt;
        TopoDS_Shape result = mk.Shape();
        if (result.IsNull() || solidCount(result) == 0 || !BRepCheck_Analyzer(result).IsValid()) return std::nullopt;
        GProp_GProps g;
        BRepGProp::VolumeProperties(result, g);
        if (g.Mass() <= kEps) return std::nullopt;
        std::vector<NamedInput> inputs{{&body.shape, &body.faceNames}};
        Body b = body;
        b.faceNames = transferNames(mk, result, inputs, generators, featureId + ":" + role);
        b.shape = result;
        return b;
    } catch (const Standard_Failure&) {
        return std::nullopt;
    }
}

// The rounding ran into a hole or a pocket next to the edges: fill those in,
// round the plain body, then take the filled material away again. The result
// is the same as rounding first and drilling afterwards.
template <class Maker>
std::optional<Body> treatEdgesAroundFeatures(const Body& body, const std::vector<std::string>& edges, double value,
                                             const std::string& featureId, const std::string& role) {
    try {
        std::vector<NamedEdge> sel = resolveEdges(body, edges);
        ShapeMap touching;  // vertices of the edges: faces through them are part of the corner
        for (const auto& e : sel)
            for (TopExp_Explorer v(e.edge, TopAbs_VERTEX); v.More(); v.Next()) touching.Add(v.Current());
        const double reach = 3.0 * value + 1e-3;
        std::vector<TopoDS_Shape> candidates;
        for (TopExp_Explorer f(body.shape, TopAbs_FACE); f.More(); f.Next()) {
            bool atCorner = false;
            for (TopExp_Explorer v(f.Current(), TopAbs_VERTEX); v.More() && !atCorner; v.Next())
                atCorner = touching.Contains(v.Current());
            if (atCorner) continue;
            for (const auto& e : sel) {
                BRepExtrema_DistShapeShape d(f.Current(), e.edge);
                if (d.IsDone() && d.Value() < reach) {
                    candidates.push_back(f.Current());
                    break;
                }
            }
        }
        if (candidates.empty()) return std::nullopt;
        auto defeature = [&](const std::vector<TopoDS_Shape>& faces) -> std::unique_ptr<BRepAlgoAPI_Defeaturing> {
            auto df = std::make_unique<BRepAlgoAPI_Defeaturing>();
            df->SetShape(body.shape);
            ShapeList list;
            for (const auto& f : faces) list.Append(f);
            df->AddFacesToRemove(list);
            df->SetToFillHistory(true);
            df->Build();
            if (!df->IsDone() || df->HasErrors() || df->Shape().IsNull()) return nullptr;
            return df;
        };
        // All at once; otherwise only the faces that can be filled in one by one.
        std::unique_ptr<BRepAlgoAPI_Defeaturing> df = defeature(candidates);
        if (!df) {
            std::vector<TopoDS_Shape> removable;
            for (const auto& f : candidates)
                if (defeature({f})) removable.push_back(f);
            if (removable.empty()) return std::nullopt;
            df = defeature(removable);
            if (!df) return std::nullopt;
        }
        Body plain = body;
        plain.shape = df->Shape();
        plain.faceNames = transferNames(*df, plain.shape, {{&body.shape, &body.faceNames}}, {}, featureId + ":filled");
        std::optional<Body> treated = treatEdgesOnce<Maker>(plain, edges, value, featureId, role);
        if (!treated) return std::nullopt;
        // The filled-in material, with the names of the original hole walls.
        BRepAlgoAPI_Cut filled(plain.shape, body.shape);
        if (!filled.IsDone() || filled.HasErrors() || solidCount(filled.Shape()) == 0) return std::nullopt;
        Body tool;
        tool.id = body.id + ".filled";
        tool.shape = filled.Shape();
        tool.faceNames = transferNames(filled, tool.shape, {{&plain.shape, &plain.faceNames}, {&body.shape, &body.faceNames}},
                                       {}, featureId + ":face");
        Body out = boolean(BooleanOp::Cut, *treated, {tool}, featureId);
        if (!BRepCheck_Analyzer(out.shape).IsValid()) return std::nullopt;
        return out;
    } catch (const Standard_Failure&) {
        return std::nullopt;
    } catch (const KernelError&) {
        return std::nullopt;
    }
}

template <class Maker>
Body treatEdges(const Body& body, const std::vector<std::string>& edges, double value, const std::string& featureId,
                const std::string& role, const char* failure) {
    if (auto b = treatEdgesOnce<Maker>(body, edges, value, featureId, role)) return *b;
    if (auto b = treatEdgesAroundFeatures<Maker>(body, edges, value, featureId, role)) return *b;
    throw KernelError(failure);
}

}  // namespace

Body fillet(const Body& body, const std::vector<std::string>& edges, double radius, const std::string& featureId) {
    if (radius <= kEps) throw KernelError("Fillet radius must be positive");
    return guarded("Fillet", [&] {
        return treatEdges<BRepFilletAPI_MakeFillet>(body, edges, radius, featureId, "fillet",
                                                    "Fillet could not be built (radius too large?)");
    });
}

std::optional<EdgeRoom> roomAroundEdges(const Body& body, const std::vector<std::string>& edges) {
    return guarded("Fillet", [&]() -> std::optional<EdgeRoom> {
        // For each face beside a picked edge: how far across it reaches, from
        // the edge to the nearest edge of its outline that does not touch it
        // (the opposite side). A rounding or bevel cannot be wider than that.
        std::vector<NamedEdge> sel = resolveEdges(body, edges);
        TopTools_IndexedDataMapOfShapeListOfShape faceOf;
        TopExp::MapShapesAndAncestors(body.shape, TopAbs_EDGE, TopAbs_FACE, faceOf);
        std::optional<EdgeRoom> best;
        for (const auto& e : sel) {
            ShapeMap ends;
            for (TopExp_Explorer v(e.edge, TopAbs_VERTEX); v.More(); v.Next()) ends.Add(v.Current());
            const int k = faceOf.FindIndex(e.edge);
            if (k == 0) continue;
            for (const TopoDS_Shape& f : faceOf.FindFromIndex(k)) {
                const TopoDS_Wire outer = BRepTools::OuterWire(TopoDS::Face(f));
                if (outer.IsNull()) continue;
                for (TopExp_Explorer o(outer, TopAbs_EDGE); o.More(); o.Next()) {
                    if (o.Current().IsSame(e.edge)) continue;
                    bool touches = false;
                    for (TopExp_Explorer v(o.Current(), TopAbs_VERTEX); v.More() && !touches; v.Next())
                        touches = ends.Contains(v.Current());
                    if (touches) continue;
                    BRepExtrema_DistShapeShape d(e.edge, o.Current());
                    if (!d.IsDone()) continue;
                    if (!best || d.Value() < best->width) best = EdgeRoom{d.Value(), e.name};
                }
            }
        }
        return best;
    });
}

std::vector<std::string> tangentChain(const Body& body, const std::vector<std::string>& edges) {
    return guarded("Fillet", [&] {
        // A rounding cannot stop where an edge runs on smoothly into the next
        // one: it follows the whole chain of such edges. Ask the fillet maker
        // which chain each picked edge belongs to.
        std::vector<NamedEdge> sel = resolveEdges(body, edges);
        BRepFilletAPI_MakeFillet mk(body.shape);
        for (const auto& e : sel) mk.Add(1.0, e.edge);
        std::vector<std::string> out;
        const std::vector<NamedEdge> all = namedEdges(body);
        for (int c = 1; c <= mk.NbContours(); ++c)
            for (int j = 1; j <= mk.NbEdges(c); ++j) {
                const TopoDS_Edge& e = mk.Edge(c, j);
                for (const auto& n : all)
                    if (n.edge.IsSame(e)) {
                        if (std::find(out.begin(), out.end(), n.name) == out.end()) out.push_back(n.name);
                        break;
                    }
            }
        return out;
    });
}

Body chamfer(const Body& body, const std::vector<std::string>& edges, double distance, const std::string& featureId) {
    if (distance <= kEps) throw KernelError("Chamfer distance must be positive");
    return guarded("Chamfer", [&] {
        return treatEdges<BRepFilletAPI_MakeChamfer>(body, edges, distance, featureId, "chamfer",
                                                     "Chamfer could not be built (distance too large?)");
    });
}

// ----- Queries -----

std::vector<std::string> edgeNames(const Body& body) {
    return guarded("Edge naming", [&] {
        std::vector<std::string> out;
        for (auto& e : namedEdges(body)) out.push_back(std::move(e.name));
        return out;
    });
}

std::vector<std::pair<TopoDS_Shape, std::string>> namedEdgeList(const Body& body) {
    return guarded("Edge naming", [&] {
        std::vector<std::pair<TopoDS_Shape, std::string>> out;
        for (auto& e : namedEdges(body)) out.emplace_back(e.edge, std::move(e.name));
        return out;
    });
}

const std::vector<std::string>& faceNames(const Body& body) { return body.faceNames; }

std::string nameOf(const Body& body, const TopoDS_Shape& s) {
    if (s.IsNull()) return {};
    if (s.ShapeType() == TopAbs_FACE) {
        ShapeMap faces = mapOf(body.shape, TopAbs_FACE);
        int idx = faces.FindIndex(s);
        return idx > 0 ? body.faceNames[static_cast<std::size_t>(idx - 1)] : std::string();
    }
    if (s.ShapeType() == TopAbs_EDGE) {
        for (const auto& e : namedEdges(body))
            if (e.edge.IsSame(s)) return e.name;
    }
    return {};
}

TopoDS_Shape findByName(const Body& body, const std::string& name) {
    if (name.empty() || body.shape.IsNull()) return {};
    ShapeMap faces = mapOf(body.shape, TopAbs_FACE);
    for (int i = 1; i <= faces.Extent() && i <= static_cast<int>(body.faceNames.size()); ++i)
        if (body.faceNames[static_cast<std::size_t>(i - 1)] == name) return faces(i);
    const auto edges = namedEdges(body);
    for (const auto& e : edges)
        if (e.name == name) return e.edge;
    // Not found as is: a face or an edge whose name differs only in "#k".
    if (name.find('|') == std::string::npos) {
        if (faces.Extent() == static_cast<int>(body.faceNames.size()))
            if (const int idx = matchName(body.faceNames, name); idx >= 0) return faces(idx + 1);
    } else {
        std::vector<std::string> names;
        for (const auto& e : edges) names.push_back(e.name);
        if (const int idx = matchName(names, name); idx >= 0) return edges[static_cast<std::size_t>(idx)].edge;
    }
    return {};
}

std::vector<std::pair<std::string, std::string>> takeNameRepairs() {
    std::vector<std::pair<std::string, std::string>> out;
    out.swap(g_repairs);
    return out;
}

ShapeMeasure measure(const TopoDS_Shape& s) {
    ShapeMeasure m;
    if (s.IsNull()) return m;
    try {
        using K = ShapeMeasure::Kind;
        if (s.ShapeType() == TopAbs_EDGE) {
            GProp_GProps g;
            BRepGProp::LinearProperties(s, g);
            m.length = g.Mass();
            BRepAdaptor_Curve c(TopoDS::Edge(s));
            switch (c.GetType()) {
                case GeomAbs_Line: m.kind = K::Line; break;
                case GeomAbs_Circle: m.kind = K::Circle; m.radius = c.Circle().Radius(); break;
                case GeomAbs_Ellipse: m.kind = K::Ellipse; break;
                default: m.kind = K::Curve; break;
            }
        } else if (s.ShapeType() == TopAbs_FACE) {
            GProp_GProps g;
            BRepGProp::SurfaceProperties(s, g);
            m.area = g.Mass();
            BRepAdaptor_Surface f(TopoDS::Face(s));
            switch (f.GetType()) {
                case GeomAbs_Plane: m.kind = K::Plane; break;
                case GeomAbs_Cylinder: m.kind = K::Cylinder; m.radius = f.Cylinder().Radius(); break;
                case GeomAbs_Cone: m.kind = K::Cone; break;
                case GeomAbs_Sphere: m.kind = K::Sphere; m.radius = f.Sphere().Radius(); break;
                case GeomAbs_Torus: m.kind = K::Torus; m.radius = f.Torus().MajorRadius(); break;
                default: m.kind = K::Surface; break;
            }
        }
    } catch (const Standard_Failure&) {
        // Leave the measure empty: this is display-only information.
    }
    return m;
}

MassProperties massProperties(const Body& body) {
    return guarded("Mass properties", [&] {
        MassProperties m;
        GProp_GProps v;
        BRepGProp::VolumeProperties(body.shape, v);
        m.volume = v.Mass();
        gp_Pnt c = v.CentreOfMass();
        m.centroid = {c.X(), c.Y(), c.Z()};
        GProp_GProps s;
        BRepGProp::SurfaceProperties(body.shape, s);
        m.area = s.Mass();
        if (mapOf(body.shape, TopAbs_SOLID).Extent() == 0) {
            // A sheet: no volume; the centre is that of its area.
            m.volume = 0;
            const gp_Pnt sc = s.CentreOfMass();
            m.centroid = {sc.X(), sc.Y(), sc.Z()};
        }
        return m;
    });
}

TopologyCounts topology(const Body& body) {
    TopologyCounts t;
    t.solids = mapOf(body.shape, TopAbs_SOLID).Extent();
    t.shells = mapOf(body.shape, TopAbs_SHELL).Extent();
    t.faces = mapOf(body.shape, TopAbs_FACE).Extent();
    t.edges = mapOf(body.shape, TopAbs_EDGE).Extent();
    t.vertices = mapOf(body.shape, TopAbs_VERTEX).Extent();
    return t;
}

bool isValid(const Body& body) {
    if (body.shape.IsNull()) return false;
    BRepCheck_Analyzer a(body.shape);
    return a.IsValid();
}

std::pair<Vec3, Vec3> boundingBox(const Body& body) {
    Bnd_Box box;
    BRepBndLib::Add(body.shape, box);
    if (box.IsVoid()) return {};
    gp_Pnt a = box.CornerMin(), b = box.CornerMax();
    return {{a.X(), a.Y(), a.Z()}, {b.X(), b.Y(), b.Z()}};
}

// ----- Tessellation -----

namespace {

// Merges vertices closer than `tol` using a hash grid.
class VertexWelder {
public:
    explicit VertexWelder(double tol) : tol_(tol), cell_(2 * tol) {}

    std::uint32_t add(const gp_Pnt& p, Mesh& mesh) {
        const auto c = cellOf(p);
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    auto it = grid_.find(Key{c[0] + dx, c[1] + dy, c[2] + dz});
                    if (it == grid_.end()) continue;
                    for (std::uint32_t idx : it->second) {
                        const float* q = &mesh.positions[idx * 3];
                        if (std::abs(q[0] - p.X()) <= tol_ && std::abs(q[1] - p.Y()) <= tol_ &&
                            std::abs(q[2] - p.Z()) <= tol_)
                            return idx;
                    }
                }
        const auto idx = static_cast<std::uint32_t>(mesh.positions.size() / 3);
        mesh.positions.insert(mesh.positions.end(),
                              {static_cast<float>(p.X()), static_cast<float>(p.Y()), static_cast<float>(p.Z())});
        grid_[Key{c[0], c[1], c[2]}].push_back(idx);
        return idx;
    }

private:
    struct Key {
        long long x, y, z;
        bool operator==(const Key&) const = default;
    };
    struct KeyHash {
        std::size_t operator()(const Key& k) const {
            return std::hash<long long>()(k.x * 73856093LL ^ k.y * 19349663LL ^ k.z * 83492791LL);
        }
    };
    std::array<long long, 3> cellOf(const gp_Pnt& p) const {
        return {static_cast<long long>(std::floor(p.X() / cell_)), static_cast<long long>(std::floor(p.Y() / cell_)),
                static_cast<long long>(std::floor(p.Z() / cell_))};
    }

    double tol_, cell_;
    std::unordered_map<Key, std::vector<std::uint32_t>, KeyHash> grid_;
};

}  // namespace

Mesh tessellate(const Body& body, const TessellationOptions& options) {
    return guarded("Tessellation", [&] {
        BRepMesh_IncrementalMesh mesher(body.shape, options.linearDeflection, options.relative,
                                        options.angularDeflection, /*parallel=*/true);
        if (!mesher.IsDone()) throw KernelError("Meshing failed");

        Mesh mesh;
        VertexWelder welder(1e-5);
        std::vector<std::uint32_t> local;
        for (TopExp_Explorer ex(body.shape, TopAbs_FACE); ex.More(); ex.Next()) {
            const TopoDS_Face& face = TopoDS::Face(ex.Current());
            TopLoc_Location loc;
            const auto& tri = BRep_Tool::Triangulation(face, loc);
            if (tri.IsNull()) throw KernelError("A face could not be meshed");
            const gp_Trsf trsf = loc.Transformation();
            local.assign(static_cast<std::size_t>(tri->NbNodes()) + 1, 0);
            for (int i = 1; i <= tri->NbNodes(); ++i)
                local[static_cast<std::size_t>(i)] = welder.add(tri->Node(i).Transformed(trsf), mesh);
            const bool reversed = face.Orientation() == TopAbs_REVERSED;
            for (int i = 1; i <= tri->NbTriangles(); ++i) {
                int n1, n2, n3;
                tri->Triangle(i).Get(n1, n2, n3);
                if (reversed) std::swap(n2, n3);
                std::uint32_t a = local[static_cast<std::size_t>(n1)], b = local[static_cast<std::size_t>(n2)],
                              c = local[static_cast<std::size_t>(n3)];
                if (a == b || b == c || a == c) continue;  // collapsed by welding
                mesh.indices.insert(mesh.indices.end(), {a, b, c});
            }
        }

        // Area-weighted vertex normals.
        mesh.normals.assign(mesh.positions.size(), 0.0f);
        for (std::size_t t = 0; t < mesh.indices.size(); t += 3) {
            const float* p[3];
            for (int k = 0; k < 3; ++k) p[k] = &mesh.positions[mesh.indices[t + static_cast<std::size_t>(k)] * 3];
            float u[3] = {p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]};
            float v[3] = {p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2]};
            float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
            for (int k = 0; k < 3; ++k)
                for (int j = 0; j < 3; ++j) mesh.normals[mesh.indices[t + static_cast<std::size_t>(k)] * 3 + static_cast<std::size_t>(j)] += n[j];
        }
        for (std::size_t i = 0; i < mesh.normals.size(); i += 3) {
            float* n = &mesh.normals[i];
            float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (l > 0) {
                n[0] /= l; n[1] /= l; n[2] /= l;
            }
        }
        return mesh;
    });
}

Mesh tessellateFaces(const Body& body, const TessellationOptions& options) {
    return guarded("Tessellation", [&] {
        BRepMesh_IncrementalMesh mesher(body.shape, options.linearDeflection, options.relative,
                                        options.angularDeflection, /*parallel=*/true);
        if (!mesher.IsDone()) throw KernelError("Meshing failed");
        Mesh mesh;
        for (TopExp_Explorer ex(body.shape, TopAbs_FACE); ex.More(); ex.Next()) {
            const TopoDS_Face& face = TopoDS::Face(ex.Current());
            TopLoc_Location loc;
            const auto& tri = BRep_Tool::Triangulation(face, loc);
            if (tri.IsNull()) throw KernelError("A face could not be meshed");
            if (!tri->HasNormals()) BRepLib_ToolTriangulatedShape::ComputeNormals(face, tri);
            const gp_Trsf trsf = loc.Transformation();
            const bool reversed = face.Orientation() == TopAbs_REVERSED;
            const auto base = static_cast<std::uint32_t>(mesh.positions.size() / 3);
            for (int i = 1; i <= tri->NbNodes(); ++i) {
                const gp_Pnt p = tri->Node(i).Transformed(trsf);
                gp_Dir n = tri->HasNormals() ? gp_Dir(tri->Normal(i)) : gp_Dir(0, 0, 1);
                n.Transform(trsf);
                if (reversed) n.Reverse();
                mesh.positions.insert(mesh.positions.end(), {float(p.X()), float(p.Y()), float(p.Z())});
                mesh.normals.insert(mesh.normals.end(), {float(n.X()), float(n.Y()), float(n.Z())});
            }
            for (int i = 1; i <= tri->NbTriangles(); ++i) {
                int n1, n2, n3;
                tri->Triangle(i).Get(n1, n2, n3);
                if (reversed) std::swap(n2, n3);
                mesh.indices.insert(mesh.indices.end(), {base + std::uint32_t(n1 - 1), base + std::uint32_t(n2 - 1),
                                                         base + std::uint32_t(n3 - 1)});
            }
        }
        return mesh;
    });
}

Body detachedCopy(const Body& body) {
    return guarded("Copy", [&] {
        Body b = body;
        if (!body.shape.IsNull()) b.shape = BRepBuilderAPI_Copy(body.shape, /*copyGeom=*/true, /*copyMesh=*/false).Shape();
        return b;
    });
}

// ----- Serialization -----

std::string toBrep(const TopoDS_Shape& shape) {
    return guarded("BREP write", [&] {
        std::ostringstream os;
        BRepTools::Write(shape, os);
        return os.str();
    });
}

TopoDS_Shape fromBrep(const std::string& data) {
    return guarded("BREP read", [&] {
        std::istringstream is(data);
        TopoDS_Shape s;
        BRep_Builder builder;
        BRepTools::Read(s, is, builder);
        if (s.IsNull()) throw KernelError("Empty or invalid BREP data");
        return s;
    });
}

}  // namespace modeler::kernel
