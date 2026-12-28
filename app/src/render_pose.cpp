// SPDX-License-Identifier: MIT
#include "render_pose.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Poly_Triangulation.hxx>
#include <Precision.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>
#include <utility>

namespace modeler::app::pose {

namespace {

// Points on the surface of the group: mesh nodes, points along the edges and
// the vertices. Mesh nodes are thinned out on very fine meshes.
std::vector<gp_Pnt> surfacePoints(const std::vector<TopoDS_Shape>& shapes) {
    std::vector<gp_Pnt> edgePts, meshPts;
    for (const auto& sh : shapes) {
        for (TopExp_Explorer e(sh, TopAbs_VERTEX); e.More(); e.Next()) edgePts.push_back(BRep_Tool::Pnt(TopoDS::Vertex(e.Current())));
        for (TopExp_Explorer e(sh, TopAbs_EDGE); e.More(); e.Next()) {
            const TopoDS_Edge edge = TopoDS::Edge(e.Current());
            if (BRep_Tool::Degenerated(edge)) continue;
            try {
                BRepAdaptor_Curve c(edge);
                const double a = c.FirstParameter(), b = c.LastParameter();
                if (Precision::IsInfinite(a) || Precision::IsInfinite(b)) continue;
                for (int i = 0; i <= 24; ++i) edgePts.push_back(c.Value(a + (b - a) * i / 24));
            } catch (...) {
            }
        }
        for (TopExp_Explorer e(sh, TopAbs_FACE); e.More(); e.Next()) {
            TopLoc_Location loc;
            const auto tri = BRep_Tool::Triangulation(TopoDS::Face(e.Current()), loc);
            if (tri.IsNull()) continue;
            const gp_Trsf t = loc.Transformation();
            for (int i = 1; i <= tri->NbNodes(); ++i) meshPts.push_back(tri->Node(i).Transformed(t));
        }
    }
    const std::size_t cap = 12000;
    if (meshPts.size() > cap) {
        const double step = double(meshPts.size()) / cap;
        std::vector<gp_Pnt> thin;
        thin.reserve(cap);
        for (double i = 0; i < meshPts.size(); i += step) thin.push_back(meshPts[std::size_t(i)]);
        meshPts.swap(thin);
    }
    edgePts.insert(edgePts.end(), meshPts.begin(), meshPts.end());
    return edgePts;
}

// The centre of mass of the group, by volume (by area for open shells).
gp_Pnt centreOfMass(const std::vector<TopoDS_Shape>& shapes, const std::vector<gp_Pnt>& points) {
    auto weighted = [&](bool volume) -> std::pair<double, gp_XYZ> {
        double m = 0;
        gp_XYZ c(0, 0, 0);
        for (const auto& sh : shapes) {
            GProp_GProps g;
            if (volume) BRepGProp::VolumeProperties(sh, g);
            else BRepGProp::SurfaceProperties(sh, g);
            const double w = std::abs(g.Mass());
            if (w <= 0) continue;
            m += w;
            c += g.CentreOfMass().XYZ() * w;
        }
        return {m, c};
    };
    try {
        auto [m, c] = weighted(true);
        if (m <= 1e-9) std::tie(m, c) = weighted(false);
        if (m > 1e-12) return gp_Pnt(c / m);
    } catch (...) {
    }
    gp_XYZ c(0, 0, 0);
    for (const auto& p : points) c += p.XYZ();
    return points.empty() ? gp_Pnt() : gp_Pnt(c / double(points.size()));
}

struct Face {
    int a, b, c;
    gp_XYZ n;
    double d;
    double area;
    bool alive;
};

// An incremental 3D convex hull; faces point outwards. Empty for flat or tiny input.
std::vector<Face> convexHull(const std::vector<gp_Pnt>& P, double eps) {
    const int N = int(P.size());
    if (N < 4) return {};
    int i0 = 0;
    for (int i = 1; i < N; ++i)
        if (P[i].X() < P[i0].X()) i0 = i;
    int i1 = i0;
    double best = 0;
    for (int i = 0; i < N; ++i)
        if (double d = P[i].SquareDistance(P[i0]); d > best) best = d, i1 = i;
    if (best < eps * eps) return {};
    const gp_XYZ dir = (P[i1].XYZ() - P[i0].XYZ()).Normalized();
    int i2 = i0;
    best = 0;
    for (int i = 0; i < N; ++i)
        if (double d = (P[i].XYZ() - P[i0].XYZ()).Crossed(dir).Modulus(); d > best) best = d, i2 = i;
    if (best < eps) return {};
    const gp_XYZ pn = (P[i1].XYZ() - P[i0].XYZ()).Crossed(P[i2].XYZ() - P[i0].XYZ()).Normalized();
    int i3 = i0;
    best = 0;
    for (int i = 0; i < N; ++i)
        if (double d = std::abs((P[i].XYZ() - P[i0].XYZ()).Dot(pn)); d > best) best = d, i3 = i;
    if (best < eps) return {};
    const gp_XYZ inner = (P[i0].XYZ() + P[i1].XYZ() + P[i2].XYZ() + P[i3].XYZ()) / 4;
    std::vector<Face> faces;
    auto add = [&](int a, int b, int c) {
        gp_XYZ n = (P[b].XYZ() - P[a].XYZ()).Crossed(P[c].XYZ() - P[a].XYZ());
        const double len = n.Modulus();
        if (len > 0) n /= len;
        double d = n.Dot(P[a].XYZ());
        if (n.Dot(inner) - d > 0) {
            std::swap(b, c);
            n.Reverse();
            d = -d;
        }
        faces.push_back({a, b, c, n, d, len / 2, true});
    };
    add(i0, i1, i2);
    add(i0, i1, i3);
    add(i0, i2, i3);
    add(i1, i2, i3);
    // A fixed shuffle: points along a surface in order would grow the hull slowly.
    std::vector<int> order;
    order.reserve(N);
    for (int i = 0; i < N; ++i)
        if (i != i0 && i != i1 && i != i2 && i != i3) order.push_back(i);
    unsigned s = 12345u;
    for (int i = int(order.size()) - 1; i > 0; --i) {
        s = s * 1664525u + 1013904223u;
        std::swap(order[i], order[s % unsigned(i + 1)]);
    }
    std::vector<int> visible;
    std::set<std::pair<int, int>> edges;
    std::size_t dead = 0;
    for (int p : order) {
        visible.clear();
        for (int f = 0; f < int(faces.size()); ++f)
            if (faces[f].alive && faces[f].n.Dot(P[p].XYZ()) - faces[f].d > eps) visible.push_back(f);
        if (visible.empty()) continue;
        edges.clear();
        for (int f : visible) {
            const Face& F = faces[f];
            edges.insert({F.a, F.b});
            edges.insert({F.b, F.c});
            edges.insert({F.c, F.a});
        }
        std::vector<std::pair<int, int>> horizon;
        for (const auto& [u, v] : edges)
            if (!edges.count({v, u})) horizon.emplace_back(u, v);
        for (int f : visible) faces[f].alive = false;
        dead += visible.size();
        for (const auto& [u, v] : horizon) add(u, v, p);
        if (dead > faces.size() / 2 && dead > 256) {
            std::erase_if(faces, [](const Face& f) { return !f.alive; });
            dead = 0;
        }
    }
    std::erase_if(faces, [](const Face& f) { return !f.alive; });
    return faces;
}

struct Support {
    double area = 0;    // of the support polygon
    double height = 0;  // of the centre of mass over the support plane
    bool stable = false;
};

double cross2(const std::pair<double, double>& o, const std::pair<double, double>& a, const std::pair<double, double>& b) {
    return (a.first - o.first) * (b.second - o.second) - (a.second - o.second) * (b.first - o.first);
}

// The group resting with the side `n` down: the support polygon is the hull of
// the points within `tol` of the lowest plane.
Support support(const std::vector<gp_Pnt>& P, const gp_Pnt& com, const gp_Dir& n, double tol, double size) {
    Support s;
    const gp_XYZ nz = n.XYZ();
    double top = -1e300;
    for (const auto& p : P) top = std::max(top, p.XYZ().Dot(nz));
    const gp_Dir u = std::abs(n.Z()) < 0.9 ? gp_Dir(gp_Vec(n).Crossed(gp::DZ())) : gp_Dir(gp_Vec(n).Crossed(gp::DX()));
    const gp_Dir v(gp_Vec(n).Crossed(gp_Vec(u)));
    std::vector<std::pair<double, double>> pts;
    for (const auto& p : P)
        if (p.XYZ().Dot(nz) >= top - tol) pts.emplace_back(p.XYZ().Dot(u.XYZ()), p.XYZ().Dot(v.XYZ()));
    s.height = top - com.XYZ().Dot(nz);
    const std::pair<double, double> c(com.XYZ().Dot(u.XYZ()), com.XYZ().Dot(v.XYZ()));
    // A round bottom touching at one point right under the centre of mass balances (a ball).
    bool balanced = !pts.empty();
    for (const auto& q : pts) balanced = balanced && std::hypot(q.first - c.first, q.second - c.second) < 0.01 * size;
    s.stable = balanced;
    if (pts.size() < 3) return s;
    std::sort(pts.begin(), pts.end());
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
    if (pts.size() < 3) return s;
    std::vector<std::pair<double, double>> h(2 * pts.size());
    std::size_t k = 0;
    for (std::size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && cross2(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
        h[k++] = pts[i];
    }
    for (std::size_t i = pts.size() - 1, t = k + 1; i > 0; --i) {
        while (k >= t && cross2(h[k - 2], h[k - 1], pts[i - 1]) <= 0) --k;
        h[k++] = pts[i - 1];
    }
    h.resize(k - 1);
    if (h.size() < 3) return s;
    for (std::size_t i = 0; i < h.size(); ++i) s.area += cross2({0, 0}, h[i], h[(i + 1) % h.size()]) / 2;
    double inside = 1e300;  // distance of the centre of mass from the nearest support edge
    for (std::size_t i = 0; i < h.size(); ++i) {
        const auto& a = h[i];
        const auto& b = h[(i + 1) % h.size()];
        const double len = std::hypot(b.first - a.first, b.second - a.second);
        if (len > 0) inside = std::min(inside, cross2(a, b, c) / len);
    }
    s.stable = balanced || inside > 0.002 * size;
    return s;
}

}  // namespace

Rest restingSide(const std::vector<TopoDS_Shape>& shapes, bool wall) {
    Rest rest{wall ? gp::DY() : -gp::DZ(), true, false};
    const std::vector<gp_Pnt> P = surfacePoints(shapes);
    if (P.size() < 3) return rest;
    Bnd_Box box;
    for (const auto& p : P) box.Add(p);
    const double size = std::sqrt(box.SquareExtent());
    if (size <= 0) return rest;
    const double tol = std::max(0.004 * size, 0.02);
    const gp_Pnt com = centreOfMass(shapes, P);

    if (!wall) {
        const Support s = support(P, com, -gp::DZ(), tol, size);
        if (s.stable) {
            rest.stable = true;
            return rest;  // standing as designed
        }
    } else {
        // Flat against the wall with the design's back or front.
        double x0, y0, z0, x1, y1, z1;
        box.Get(x0, y0, z0, x1, y1, z1);
        const double face = std::max((x1 - x0) * (z1 - z0), 1e-9);
        for (const gp_Dir& d : {gp::DY(), -gp::DY()}) {
            const Support s = support(P, com, d, tol, size);
            if (s.area >= 0.3 * face) {
                rest.side = d;
                rest.stable = true;
                return rest;
            }
        }
    }

    // Resting-pose analysis on the faces of the hull, coplanar triangles merged.
    struct Plane {
        gp_XYZ n;
        double d, area;
    };
    std::vector<Plane> planes;
    std::vector<Face> hull = convexHull(P, 1e-7 * size + 1e-9);
    std::sort(hull.begin(), hull.end(), [](const Face& a, const Face& b) { return a.area > b.area; });
    const double cosTol = std::cos(0.6 * std::numbers::pi / 180);
    for (const auto& f : hull) {
        if (f.area <= 0) continue;
        auto it = std::find_if(planes.begin(), planes.end(),
                               [&](const Plane& p) { return p.n.Dot(f.n) > cosTol && std::abs(p.d - f.d) < tol; });
        if (it == planes.end()) planes.push_back({f.n, f.d, f.area});
        else it->area += f.area;
    }
    if (planes.empty())  // a flat sheet: lie on one of its sides
        for (const gp_Dir& d : {-gp::DZ(), gp::DZ(), -gp::DY(), gp::DY(), -gp::DX(), gp::DX()}) planes.push_back({d.XYZ(), 0, 0});
    std::sort(planes.begin(), planes.end(), [](const Plane& a, const Plane& b) { return a.area > b.area; });
    if (planes.size() > 200) planes.resize(200);

    double bestScore = -1, bestArea = -1;
    gp_Dir bestStable = rest.side, largest = rest.side;
    for (const auto& pl : planes) {
        if (pl.n.Modulus() < 0.5) continue;
        const gp_Dir n(pl.n);
        const Support s = support(P, com, n, tol, size);
        if (s.area > bestArea) bestArea = s.area, largest = n;
        if (wall || !s.stable) continue;
        // Most support for the lowest centre of mass.
        const double score = s.area / std::max(s.height, 1e-3 * size);
        if (score > bestScore) bestScore = score, bestStable = n;
    }
    if (!wall && bestScore > 0) {
        rest.side = bestStable;
        rest.stable = true;
        rest.designPose = false;
        return rest;
    }
    // A wall takes a flat side only (a plaque modelled lying down hangs by its
    // back); a round thing like a teapot stays upright with its back to the wall.
    double x0, y0, z0, x1, y1, z1;
    box.Get(x0, y0, z0, x1, y1, z1);
    const double biggest = std::max({(x1 - x0) * (y1 - y0), (x1 - x0) * (z1 - z0), (y1 - y0) * (z1 - z0)});
    if (bestArea >= 0.3 * biggest || !wall) {
        rest.side = largest;
        rest.designPose = false;
    }
    return rest;
}

}  // namespace modeler::app::pose
