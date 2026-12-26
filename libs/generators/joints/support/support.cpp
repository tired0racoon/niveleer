// SPDX-License-Identifier: MIT
#include "support.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepBndLib.hxx>
#include <BRepGProp.hxx>
#include <Bnd_Box.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepLib.hxx>
#include <BRepOffsetAPI_MakePipeShell.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GProp_GProps.hxx>
#include <Geom2d_Line.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shell.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Circ.hxx>
#include <gp_Lin.hxx>
#include <gp_Lin2d.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <tuple>

namespace modeler::generators::support {

using features::FeatureError;

namespace {

template <class F>
auto guard(const char* what, F&& fn) -> decltype(fn()) {
    try {
        return fn();
    } catch (const FeatureError&) {
        throw;
    } catch (const kernel::KernelError& e) {
        throw FeatureError(std::string(what) + ": " + e.what());
    } catch (const Standard_Failure& e) {
        const char* msg = e.what();
        throw FeatureError(std::string(what) + " failed: " + (msg && *msg ? msg : "geometry kernel error"));
    }
}

gp_Pnt pnt(const Vec3& v) { return {v.x, v.y, v.z}; }
gp_Dir dir(const Vec3& v) {
    const double len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len < 1e-12) throw FeatureError("A direction has zero length");
    return {v.x / len, v.y / len, v.z / len};
}
Vec3 vec(const gp_XYZ& p) { return {p.X(), p.Y(), p.Z()}; }
double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 add(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 scale(const Vec3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }

}  // namespace

std::string mm(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.3g", v);
    return buf;
}

// ----- Parameters -----

double lengthIn(const features::FeatureContext& ctx, const std::string& key, double fallback, double min,
                double max, const std::string& label) {
    const double v = ctx.length(key, fallback);
    if (!std::isfinite(v) || v < min - 1e-9 || v > max + 1e-9)
        throw FeatureError(label + " must be between " + mm(min) + " and " + mm(max) + " mm (got " + mm(v) + ")");
    return v;
}

double angleIn(const features::FeatureContext& ctx, const std::string& key, double fallbackDeg, double minDeg,
               double maxDeg, const std::string& label) {
    const double v = ctx.has(key) ? ctx.angle(key) : fallbackDeg * kPi / 180.0;
    const double deg = v * 180.0 / kPi;
    if (!std::isfinite(v) || deg < minDeg - 1e-6 || deg > maxDeg + 1e-6)
        throw FeatureError(label + " must be between " + mm(minDeg) + " and " + mm(maxDeg) + " deg (got " + mm(deg) +
                           ")");
    return v;
}

int intIn(const features::FeatureContext& ctx, const std::string& key, int fallback, int min, int max,
          const std::string& label) {
    const double v = ctx.has(key) ? ctx.number(key) : fallback;
    const long long n = std::llround(v);
    if (!std::isfinite(v) || std::abs(v - static_cast<double>(n)) > 1e-6)
        throw FeatureError(label + " must be a whole number");
    if (n < min || n > max)
        throw FeatureError(label + " must be between " + std::to_string(min) + " and " + std::to_string(max));
    return static_cast<int>(n);
}

std::string choiceIn(const features::FeatureContext& ctx, const std::string& key, const std::string& fallback,
                     const std::vector<std::string>& allowed, const std::string& label) {
    const std::string v = ctx.string(key, fallback);
    if (std::find(allowed.begin(), allowed.end(), v) != allowed.end()) return v;
    std::string list;
    for (const auto& a : allowed) list += (list.empty() ? "" : ", ") + a;
    throw FeatureError(label + " '" + v + "' is unknown (use one of: " + list + ")");
}

std::vector<Vec3> pointsIn(const features::FeatureContext& ctx, const std::string& key) {
    if (!ctx.has(key)) return {};
    const auto& v = ctx.record().params[key];
    if (!v.is_array()) throw FeatureError("Input '" + key + "' must be a list of points");
    if (v.size() == 3 && !v[0].is_array()) return {ctx.point(key)};
    std::vector<Vec3> out;
    std::string error;
    for (const auto& p : v) {
        if (!p.is_array() || p.size() != 3) throw FeatureError("Input '" + key + "' must be a list of [x, y, z]");
        Vec3 q;
        double* c[3] = {&q.x, &q.y, &q.z};
        for (int i = 0; i < 3; ++i) {
            const auto& e = p[static_cast<std::size_t>(i)];
            if (e.is_number()) {
                *c[i] = e.get<double>();
            } else if (e.is_string()) {
                auto r = ctx.evaluate(e.get<std::string>(), core::ValueKind::Length, error);
                if (!r) throw FeatureError("Input '" + key + "': " + error);
                *c[i] = *r;
            } else {
                throw FeatureError("Input '" + key + "' must be a list of [x, y, z]");
            }
        }
        out.push_back(q);
    }
    return out;
}

std::pair<std::string, std::string> splitRef(const std::string& ref) {
    const auto bar = ref.find('|');
    if (bar == std::string::npos) return {{}, ref};
    return {ref.substr(0, bar), ref.substr(bar + 1)};
}

// ----- Placement -----

gp_Trsf toWorld(const Frame& f) {
    gp_Trsf t;
    const gp_Ax3 local(pnt(f.origin), dir(f.normal), dir(f.xDir));
    t.SetTransformation(local, gp_Ax3());  // maps the standard frame onto `local`
    return t;
}

gp_Trsf basis(const gp_Dir& x, const gp_Dir& y) {
    gp_Trsf t;
    t.SetTransformation(gp_Ax3(gp_Pnt(0, 0, 0), x.Crossed(y), x), gp_Ax3());
    return t;
}

std::pair<gp_Pnt, gp_Pnt> localBounds(const TopoDS_Shape& shape, const Frame& f) {
    Bnd_Box b;
    BRepBndLib::AddOptimal(shape.Moved(TopLoc_Location(toWorld(f).Inverted())), b, false, false);
    if (b.IsVoid()) return {gp_Pnt(0, 0, 0), gp_Pnt(0, 0, 0)};
    double x0, y0, z0, x1, y1, z1;
    b.Get(x0, y0, z0, x1, y1, z1);
    return {gp_Pnt(x0, y0, z0), gp_Pnt(x1, y1, z1)};
}

Frame rotatedAboutNormal(Frame f, double angle) {
    if (std::abs(angle) < 1e-12) return f;
    const double c = std::cos(angle), s = std::sin(angle);
    const Vec3 x = add(scale(f.xDir, c), scale(f.yDir, s));
    const Vec3 y = add(scale(f.xDir, -s), scale(f.yDir, c));
    f.xDir = x;
    f.yDir = y;
    return f;
}

Frame offsetFrame(Frame f, double dz) {
    f.origin = add(f.origin, scale(f.normal, dz));
    return f;
}

Vec3 toLocal(const Frame& f, const Vec3& world) {
    const Vec3 d = sub(world, f.origin);
    return {dot(d, f.xDir), dot(d, f.yDir), dot(d, f.normal)};
}

Vec3 fromLocal(const Frame& f, const Vec3& local) {
    return add(f.origin, add(scale(f.xDir, local.x), add(scale(f.yDir, local.y), scale(f.normal, local.z))));
}

Placement placeOnFace(features::FeatureContext& ctx, bool required, const std::string& faceKey,
                      const std::string& positionKey) {
    Placement p;
    std::string ref;
    if (ctx.has(faceKey)) {
        const auto refs = ctx.strings(faceKey);
        if (!refs.empty()) ref = refs.front();
    }
    if (ref.empty()) {
        if (required) throw FeatureError("Pick a flat face to place it on");
        p.frame = Frame{};
        if (ctx.has(positionKey)) p.frame.origin = ctx.point(positionKey);
    } else {
        auto [owner, name] = splitRef(ref);
        if (owner.empty()) owner = ctx.string("body", "");
        if (owner.empty()) throw FeatureError("Face reference '" + ref + "' names no body");
        const kernel::Body* b = ctx.state().find(owner);
        if (!b) throw FeatureError("Body '" + owner + "' no longer exists");
        auto fr = kernel::planeOfFace(*b, name);
        if (!fr) {
            if (kernel::findByName(*b, name).IsNull()) throw FeatureError("Face '" + name + "' no longer exists");
            throw FeatureError("Face '" + name + "' is not flat: pick a flat face");
        }
        p.bodyId = owner;
        p.faceName = name;
        p.frame = kernel::alignedFrame(*fr);
        if (ctx.has(positionKey)) {
            const Vec3 q = ctx.point(positionKey);
            const double h = dot(sub(q, p.frame.origin), p.frame.normal);
            p.frame.origin = sub(q, scale(p.frame.normal, h));
        }
    }
    if (ctx.has("rotation")) p.frame = rotatedAboutNormal(p.frame, ctx.angle("rotation"));
    return p;
}

TopoDS_Face placementFace(const features::FeatureContext& ctx, const Placement& p) {
    if (p.bodyId.empty()) return {};
    const kernel::Body* b = const_cast<features::FeatureContext&>(ctx).state().find(p.bodyId);
    if (!b) return {};
    TopoDS_Shape s = kernel::findByName(*b, p.faceName);
    if (s.IsNull() || s.ShapeType() != TopAbs_FACE) return {};
    return TopoDS::Face(s);
}

// ----- Naming -----

FaceInfo faceInfo(const TopoDS_Face& face) {
    FaceInfo info;
    GProp_GProps props;
    BRepGProp::SurfaceProperties(face, props);
    info.center = props.CentreOfMass();
    BRepAdaptor_Surface s(face);
    if (s.GetType() == GeomAbs_Plane) {
        info.planar = true;
        gp_Dir n = s.Plane().Axis().Direction();
        if (face.Orientation() == TopAbs_REVERSED) n.Reverse();
        info.normal = n;
    } else if (s.GetType() == GeomAbs_Cylinder) {
        info.cylindrical = true;
        info.radius = s.Cylinder().Radius();
    }
    return info;
}

std::string roleInFrame(const TopoDS_Face& face, const Frame& frame, const std::string& prefix) {
    const FaceInfo info = faceInfo(face);
    const std::string p = prefix.empty() ? "" : prefix + ".";
    if (info.planar) {
        const double nz = info.normal.X() * frame.normal.x + info.normal.Y() * frame.normal.y +
                          info.normal.Z() * frame.normal.z;
        if (nz > 1 - 1e-6) return p + "top";
        if (nz < -1 + 1e-6) return p + "bottom";
        return p + "side";
    }
    BRepAdaptor_Surface s(face);
    if (s.GetType() == GeomAbs_Cylinder || s.GetType() == GeomAbs_Cone) return p + "round";
    return p + "surface";
}

RoleFn rolesInFrame(const Frame& frame, const std::string& prefix) {
    return [frame, prefix](const TopoDS_Face& f) { return roleInFrame(f, frame, prefix); };
}

kernel::Body namedBody(const std::string& id, const std::string& name, const TopoDS_Shape& shape,
                       const std::string& featureId, const RoleFn& role) {
    kernel::Body b;
    b.id = id;
    b.name = name;
    b.shape = shape;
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
        auto q = [](double v) { return std::llround(v * 1e4); };
        keys.emplace_back(q(c.X()), q(c.Y()), q(c.Z()));
    }
    // "#k" for repeated names, ordered by position, so names do not depend on
    // the order OCCT lists the faces in.
    std::map<std::string, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < names.size(); ++i) groups[names[i]].push_back(i);
    for (auto& [n, idx] : groups) {
        if (idx.size() < 2) continue;
        std::stable_sort(idx.begin(), idx.end(), [&](std::size_t a, std::size_t c) { return keys[a] < keys[c]; });
        for (std::size_t k = 0; k < idx.size(); ++k) names[idx[k]] = n + "#" + std::to_string(k + 1);
    }
    b.faceNames = std::move(names);
    return b;
}

kernel::Body placedBody(const std::string& id, const std::string& name, const TopoDS_Shape& localShape,
                        const gp_Trsf& trsf, const std::string& featureId, const RoleFn& role) {
    kernel::Body b = namedBody(id, name, localShape, featureId, role);
    b.shape = localShape.Moved(TopLoc_Location(trsf));
    return b;
}

gp_Vec localNormal(const TopoDS_Face& face) {
    const FaceInfo info = faceInfo(face);
    if (!info.planar) return gp_Vec(0, 0, 0);
    return gp_Vec(info.normal);
}

// ----- Solids -----

TopoDS_Wire polygonWire(const std::vector<gp_Pnt2d>& points, double z) {
    return guard("Polygon", [&] {
        BRepBuilderAPI_MakePolygon poly;
        for (const auto& p : points) poly.Add(gp_Pnt(p.X(), p.Y(), z));
        poly.Close();
        if (!poly.IsDone()) throw FeatureError("Polygon failed: degenerate outline");
        return poly.Wire();
    });
}

TopoDS_Face polygonFace(const std::vector<gp_Pnt2d>& points, double z) { return faceOf(polygonWire(points, z)); }

TopoDS_Face faceOf(const TopoDS_Wire& outer) {
    return guard("Face", [&] {
        BRepBuilderAPI_MakeFace mk(outer, true);
        if (!mk.IsDone()) throw FeatureError("Face failed: the outline is not flat");
        return mk.Face();
    });
}

TopoDS_Wire roundedRectWire(double w, double h, double r, double z, double cx, double cy) {
    if (w <= kTol || h <= kTol) throw FeatureError("A rectangle has zero size");
    r = std::clamp(r, 0.0, 0.5 * std::min(w, h) - 1e-6);
    const double x0 = cx - w / 2, x1 = cx + w / 2, y0 = cy - h / 2, y1 = cy + h / 2;
    if (r < 1e-6) return polygonWire({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, z);
    return guard("Rounded rectangle", [&] {
        BRepBuilderAPI_MakeWire mk;
        auto P = [z](double x, double y) { return gp_Pnt(x, y, z); };
        auto line = [&](gp_Pnt a, gp_Pnt b) { mk.Add(BRepBuilderAPI_MakeEdge(a, b).Edge()); };
        auto arc = [&](double ccx, double ccy, double a0) {
            gp_Circ c(gp_Ax2(P(ccx, ccy), gp_Dir(0, 0, 1)), r);
            const double a1 = a0 + kPi / 2;
            mk.Add(BRepBuilderAPI_MakeEdge(c, a0, a1).Edge());
        };
        line(P(x0 + r, y0), P(x1 - r, y0));
        arc(x1 - r, y0 + r, -kPi / 2);
        line(P(x1, y0 + r), P(x1, y1 - r));
        arc(x1 - r, y1 - r, 0);
        line(P(x1 - r, y1), P(x0 + r, y1));
        arc(x0 + r, y1 - r, kPi / 2);
        line(P(x0, y1 - r), P(x0, y0 + r));
        arc(x0 + r, y0 + r, kPi);
        if (!mk.IsDone()) throw FeatureError("Rounded rectangle failed");
        return mk.Wire();
    });
}

TopoDS_Face circleFace(double cx, double cy, double r, double z) {
    return guard("Circle", [&] {
        gp_Circ c(gp_Ax2(gp_Pnt(cx, cy, z), gp_Dir(0, 0, 1)), r);
        TopoDS_Wire w = BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(c).Edge()).Wire();
        return faceOf(w);
    });
}

TopoDS_Shape prism(const TopoDS_Shape& face, const gp_Vec& v) {
    return guard("Extrusion", [&] {
        BRepPrimAPI_MakePrism mk(face, v);
        if (!mk.IsDone()) throw FeatureError("Extrusion failed");
        return mk.Shape();
    });
}

TopoDS_Shape prismZ(const TopoDS_Shape& face, double dz) { return prism(face, gp_Vec(0, 0, dz)); }

TopoDS_Shape box(double x0, double y0, double z0, double x1, double y1, double z1) {
    if (x1 - x0 <= kTol || y1 - y0 <= kTol || z1 - z0 <= kTol) throw FeatureError("A block has zero size");
    return guard("Block", [&] { return BRepPrimAPI_MakeBox(gp_Pnt(x0, y0, z0), gp_Pnt(x1, y1, z1)).Shape(); });
}

TopoDS_Shape cylinder(const gp_Pnt& base, const gp_Dir& axis, double r, double h) {
    if (r <= kTol || h <= kTol) throw FeatureError("A cylinder has zero size");
    return guard("Cylinder", [&] { return BRepPrimAPI_MakeCylinder(gp_Ax2(base, axis), r, h).Shape(); });
}

TopoDS_Shape revolveZ(const std::vector<gp_Pnt2d>& rz) {
    return guard("Revolve", [&] {
        std::vector<gp_Pnt2d> pts;
        for (const auto& p : rz) pts.emplace_back(p.X(), p.Y());
        // The (r, z) outline lies in the XZ plane.
        BRepBuilderAPI_MakePolygon poly;
        for (const auto& p : pts) poly.Add(gp_Pnt(p.X(), 0, p.Y()));
        poly.Close();
        TopoDS_Face f = BRepBuilderAPI_MakeFace(poly.Wire(), true).Face();
        BRepPrimAPI_MakeRevol rev(f, gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), 2 * kPi);
        if (!rev.IsDone()) throw FeatureError("Revolve failed");
        return rev.Shape();
    });
}

TopoDS_Shape polyhedron(const std::vector<gp_Pnt>& points, const std::vector<std::vector<int>>& faces) {
    return guard("Polyhedron", [&] {
        BRepBuilderAPI_Sewing sew(1e-6);
        for (const auto& f : faces) {
            BRepBuilderAPI_MakePolygon poly;
            for (int i : f) poly.Add(points.at(static_cast<std::size_t>(i)));
            poly.Close();
            BRepBuilderAPI_MakeFace mk(poly.Wire(), true);
            if (!mk.IsDone()) throw FeatureError("Polyhedron failed: a side is not flat");
            sew.Add(mk.Face());
        }
        sew.Perform();
        TopoDS_Shape sewn = sew.SewedShape();
        TopoDS_Shell shell;
        int shells = 0;
        for (TopExp_Explorer ex(sewn, TopAbs_SHELL); ex.More(); ex.Next(), ++shells) shell = TopoDS::Shell(ex.Current());
        if (shells != 1) throw FeatureError("Polyhedron failed: the sides do not close");
        BRepBuilderAPI_MakeSolid ms(shell);
        TopoDS_Solid solid = ms.Solid();
        BRepLib::OrientClosedSolid(solid);
        return TopoDS_Shape(solid);
    });
}

TopoDS_Shape loft(const std::vector<TopoDS_Wire>& sections, bool ruled) {
    return guard("Loft", [&] {
        BRepOffsetAPI_ThruSections mk(true, ruled, 1e-6);
        mk.CheckCompatibility(false);
        for (const auto& w : sections) mk.AddWire(w);
        mk.Build();
        if (!mk.IsDone()) throw FeatureError("Loft failed");
        return mk.Shape();
    });
}

TopoDS_Shape twistedPrism(const TopoDS_Wire& profile, double height, double twist) {
    if (std::abs(twist) < 1e-9) return prismZ(faceOf(profile), height);
    return guard("Twisted extrusion", [&] {
        // The profile moves up a straight spine while an auxiliary helix turns it.
        TopoDS_Wire spine =
            BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(gp_Pnt(0, 0, 0), gp_Pnt(0, 0, height)).Edge()).Wire();
        const double radius = 10.0;
        occ::handle<Geom_CylindricalSurface> cyl = new Geom_CylindricalSurface(gp_Ax3(gp::XOY()), radius);
        const gp_Dir2d d(twist, height);
        occ::handle<Geom2d_Line> line = new Geom2d_Line(gp_Pnt2d(0, 0), d);
        const double len = std::hypot(twist, height);
        TopoDS_Edge helixEdge = BRepBuilderAPI_MakeEdge(line, cyl, 0, len).Edge();
        BRepLib::BuildCurves3d(helixEdge);
        TopoDS_Wire helix = BRepBuilderAPI_MakeWire(helixEdge).Wire();
        try {
            BRepOffsetAPI_MakePipeShell pipe(spine);
            pipe.SetMode(helix, false, BRepFill_NoContact);
            pipe.Add(profile);
            pipe.Build();
            if (pipe.IsDone() && pipe.MakeSolid()) {
                TopoDS_Shape s = pipe.Shape();
                if (solidCount(s) == 1 && volumeOf(s) > 0) return s;
            }
        } catch (const Standard_Failure&) {
        }
        // Fallback: a smooth loft through turned copies of the profile.
        const int n = std::max(4, static_cast<int>(std::ceil(std::abs(twist) / (kPi / 18))));
        std::vector<TopoDS_Wire> sections;
        for (int i = 0; i <= n; ++i) {
            gp_Trsf r, t;
            r.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), twist * i / n);
            t.SetTranslation(gp_Vec(0, 0, height * i / n));
            sections.push_back(TopoDS::Wire(BRepBuilderAPI_Transform(profile, t * r, true).Shape()));
        }
        return loft(sections, false);
    });
}

TopoDS_Shape twistedPolyhedron(const std::vector<gp_Pnt2d>& polygon, double height, double twist, int segments) {
    const int m = static_cast<int>(polygon.size());
    if (m < 3 || segments < 1) throw FeatureError("Twisted extrusion needs a polygon");
    std::vector<gp_Pnt> v;
    v.reserve(static_cast<std::size_t>(m * (segments + 1)));
    for (int s = 0; s <= segments; ++s) {
        const double a = twist * s / segments, z = height * s / segments, c = std::cos(a), sn = std::sin(a);
        for (const auto& q : polygon) v.emplace_back(q.X() * c - q.Y() * sn, q.X() * sn + q.Y() * c, z);
    }
    std::vector<std::vector<int>> faces;
    std::vector<int> bottom, top;
    for (int i = 0; i < m; ++i) {
        bottom.push_back(i);
        top.push_back(segments * m + i);
    }
    faces.push_back(bottom);
    faces.push_back(top);
    for (int s = 0; s < segments; ++s)
        for (int i = 0; i < m; ++i) {
            const int a = s * m + i, b = s * m + (i + 1) % m, c = (s + 1) * m + (i + 1) % m, d = (s + 1) * m + i;
            faces.push_back({a, b, c});
            faces.push_back({a, c, d});
        }
    return polyhedron(v, faces);
}

// ----- Booleans -----

TopoDS_Shape fuse(const std::vector<TopoDS_Shape>& shapes, const char* what) {
    if (shapes.empty()) throw FeatureError(std::string(what) + ": nothing to combine");
    if (shapes.size() == 1) return shapes.front();
    return guard(what, [&] {
        BRepAlgoAPI_Fuse op;
        NCollection_List<TopoDS_Shape> args, tools;
        args.Append(shapes.front());
        for (std::size_t i = 1; i < shapes.size(); ++i) tools.Append(shapes[i]);
        op.SetArguments(args);
        op.SetTools(tools);
        op.SetRunParallel(true);
        op.Build();
        if (!op.IsDone() || op.HasErrors()) throw FeatureError(std::string(what) + " failed (fuse)");
        op.SimplifyResult();
        return op.Shape();
    });
}

TopoDS_Shape cut(const TopoDS_Shape& a, const std::vector<TopoDS_Shape>& toolsIn, const char* what) {
    if (toolsIn.empty()) return a;
    return guard(what, [&] {
        BRepAlgoAPI_Cut op;
        NCollection_List<TopoDS_Shape> args, tools;
        args.Append(a);
        for (const auto& t : toolsIn) tools.Append(t);
        op.SetArguments(args);
        op.SetTools(tools);
        op.SetRunParallel(true);
        op.Build();
        if (!op.IsDone() || op.HasErrors()) throw FeatureError(std::string(what) + " failed (cut)");
        return op.Shape();
    });
}

TopoDS_Shape common(const TopoDS_Shape& a, const TopoDS_Shape& b, const char* what) {
    return guard(what, [&] {
        BRepAlgoAPI_Common op(a, b);
        if (!op.IsDone() || op.HasErrors()) throw FeatureError(std::string(what) + " failed (common)");
        return op.Shape();
    });
}

TopoDS_Shape compound(const std::vector<TopoDS_Shape>& shapes) {
    BRep_Builder bb;
    TopoDS_Compound c;
    bb.MakeCompound(c);
    for (const auto& s : shapes)
        if (!s.IsNull()) bb.Add(c, s);
    return c;
}

TopoDS_Shape moved(const TopoDS_Shape& s, const gp_Trsf& t) {
    return guard("Move", [&] { return BRepBuilderAPI_Transform(s, t, true).Shape(); });
}

TopoDS_Shape unified(const TopoDS_Shape& s) {
    try {
        ShapeUpgrade_UnifySameDomain u(s, true, true, true);
        u.Build();
        return u.Shape();
    } catch (const Standard_Failure&) {
        return s;
    }
}

int solidCount(const TopoDS_Shape& s) {
    int n = 0;
    for (TopExp_Explorer ex(s, TopAbs_SOLID); ex.More(); ex.Next()) ++n;
    return n;
}

double volumeOf(const TopoDS_Shape& s) {
    GProp_GProps p;
    BRepGProp::VolumeProperties(s, p);
    return p.Mass();
}

double areaOf(const TopoDS_Shape& s) {
    GProp_GProps p;
    BRepGProp::SurfaceProperties(s, p);
    return p.Mass();
}

// ----- Model -----

namespace {

void storePieces(features::FeatureContext& ctx, const kernel::Body& result) {
    auto pieces = kernel::separateSolids(result, ctx.featureId());
    ctx.state().replace(pieces.front());
    for (std::size_t i = 1; i < pieces.size(); ++i) {
        if (ctx.state().find(pieces[i].id)) pieces[i].id += "x";
        ctx.state().add(pieces[i]);
    }
}

}  // namespace

void joinInto(features::FeatureContext& ctx, const std::string& bodyId, const kernel::Body& tool) {
    const kernel::Body* target = ctx.state().find(bodyId);
    if (!target) throw FeatureError("Body '" + bodyId + "' no longer exists");
    kernel::Body joined = guard("Join", [&] { return kernel::boolean(kernel::BooleanOp::Join, *target, {tool}, ctx.featureId()); });
    storePieces(ctx, joined);
}

void cutFrom(features::FeatureContext& ctx, const std::string& bodyId, const kernel::Body& tool) {
    const kernel::Body* target = ctx.state().find(bodyId);
    if (!target) throw FeatureError("Body '" + bodyId + "' no longer exists");
    if (!kernel::boxesOverlap(*target, tool) || !kernel::interferes(*target, tool))
        throw FeatureError("The cut does not reach body '" + target->name + "'");
    kernel::Body result = guard("Cut", [&] { return kernel::boolean(kernel::BooleanOp::Cut, *target, {tool}, ctx.featureId()); });
    storePieces(ctx, result);
}

void addNew(features::FeatureContext& ctx, const kernel::Body& body) {
    auto pieces = kernel::separateSolids(body, body.id);
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        kernel::Body b = pieces[i];
        if (b.name.empty() || i > 0) b.name = body.name.empty() ? std::string() : body.name + " " + std::to_string(i + 1);
        if (ctx.state().find(b.id)) throw FeatureError("Body id '" + b.id + "' already exists");
        ctx.state().add(b);
    }
}

double thicknessAlong(const TopoDS_Shape& shape, const Vec3& point, const Vec3& d) {
    try {
        IntCurvesFace_ShapeIntersector inter;
        inter.Load(shape, 1e-6);
        inter.Perform(gp_Lin(pnt(point), dir(d)), 1e-5, 1e9);
        if (!inter.IsDone()) return 0;
        double best = 0;
        for (int i = 1; i <= inter.NbPnt(); ++i) {
            const double w = inter.WParameter(i);
            if (w > 1e-5 && (best == 0 || w < best)) best = w;
        }
        return best;
    } catch (const Standard_Failure&) {
        return 0;
    }
}

}  // namespace modeler::generators::support
