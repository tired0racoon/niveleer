// Round holes as part seats. The hole is the chain of coaxial round walls
// (cylinders and cones) that touch the picked wall, with the flat faces across
// the axis at its steps. The entry side is found from, in order: a blind
// bottom or an inner step (their normals point to the entry), an end recessed
// below the surrounding material (a nut trap), a cone (countersink or
// chamfer), the picked edge or the position, and finally the upper end.
// SPDX-License-Identifier: MIT
#include "hole_seat.h"

#include "modeler/generators/fasteners.h"
#include "modeler/generators/parts.h"
#include "modeler/generators/shapes.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRep_Tool.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Cone.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <limits>

namespace modeler::generators::parts {

using features::FeatureError;

namespace {

constexpr double kTol = 1e-4;

std::pair<std::string, std::string> split(const std::string& ref) {
    const auto bar = ref.find('|');
    if (bar == std::string::npos) return {"", ref};
    return {ref.substr(0, bar), ref.substr(bar + 1)};
}

std::string refIn(const nlohmann::json& params, const char* key) {
    auto it = params.find(key);
    if (it == params.end()) return {};
    if (it->is_string()) return it->get<std::string>();
    if (it->is_array() && !it->empty() && (*it)[0].is_string()) return (*it)[0].get<std::string>();
    return {};
}

bool coaxial(const gp_Ax1& a, const gp_Ax1& b) {
    if (!a.Direction().IsParallel(b.Direction(), 1e-6)) return false;
    return gp_Lin(a).Distance(b.Location()) < kTol;
}

struct Wall {
    TopoDS_Face face;
    double t0 = 0, t1 = 0;  // range along the axis
    double radius = 0;      // cylinders; cones: the larger end
    bool cone = false;
    double coneWideT = 0;   // cones: where the wide end is
};

struct Across {
    TopoDS_Face face;
    double t = 0;
    double sign = 0;        // outward normal along +axis (1) or -axis (-1)
    int wires = 0;
    std::vector<double> circleRadii;  // coaxial circle edges
};

class Axis {
public:
    explicit Axis(const gp_Ax1& a) : o_(a.Location()), d_(a.Direction()) {}
    double t(const gp_Pnt& p) const { return gp_Vec(o_, p).Dot(gp_Vec(d_)); }
    double r(const gp_Pnt& p) const { return gp_Lin(o_, d_).Distance(p); }
    gp_Pnt at(double t) const { return o_.Translated(gp_Vec(d_) * t); }
    const gp_Dir& dir() const { return d_; }

private:
    gp_Pnt o_;
    gp_Dir d_;
};

void rangeOf(const TopoDS_Shape& s, const Axis& ax, double& t0, double& t1) {
    t0 = std::numeric_limits<double>::max(), t1 = -t0;
    for (TopExp_Explorer e(s, TopAbs_VERTEX); e.More(); e.Next()) {
        const double t = ax.t(BRep_Tool::Pnt(TopoDS::Vertex(e.Current())));
        t0 = std::min(t0, t), t1 = std::max(t1, t);
    }
}

// A concave cylinder (the material is outside it): a hole wall.
bool isHoleWall(const TopoDS_Face& f) {
    BRepAdaptor_Surface s(f);
    if (s.GetType() != GeomAbs_Cylinder) return false;
    const bool direct = s.Cylinder().Position().Direct();
    // The natural normal of a direct cylinder points away from the axis.
    return (f.Orientation() == TopAbs_REVERSED) == direct;
}

std::optional<gp_Ax1> wallAxis(const TopoDS_Face& f) {
    BRepAdaptor_Surface s(f);
    if (s.GetType() == GeomAbs_Cylinder) return s.Cylinder().Axis();
    if (s.GetType() == GeomAbs_Cone) return s.Cone().Axis();
    return std::nullopt;
}

gp_Dir outwardNormal(const TopoDS_Face& f) {
    BRepAdaptor_Surface s(f);
    gp_Dir n = s.Plane().Axis().Direction();
    if (f.Orientation() == TopAbs_REVERSED) n.Reverse();
    return n;
}

}  // namespace

std::optional<HoleSeat> findHole(const features::ModelState& state, const nlohmann::json& params) {
    // The picked wall (face) or edge.
    std::string bodyId;
    TopoDS_Face picked;
    std::optional<gp_Ax1> axis;
    std::optional<double> edgeT;
    gp_Pnt edgeCentre;
    const std::string faceRef = refIn(params, "face"), edgeRef = refIn(params, "hole");
    if (!faceRef.empty()) {
        auto [id, name] = split(faceRef);
        const kernel::Body* b = state.find(id);
        if (!b) return std::nullopt;
        const TopoDS_Shape s = kernel::findByName(*b, name);
        if (s.IsNull() || s.ShapeType() != TopAbs_FACE) return std::nullopt;
        BRepAdaptor_Surface surf(TopoDS::Face(s));
        if (surf.GetType() == GeomAbs_Plane) return std::nullopt;  // ordinary placement
        if (surf.GetType() != GeomAbs_Cylinder)
            throw FeatureError("Pick a flat face, or the round wall of a hole, to place the part");
        if (!isHoleWall(TopoDS::Face(s)))
            throw FeatureError("The round face is the outside of a peg, not a hole: pick the wall of a hole");
        bodyId = id;
        picked = TopoDS::Face(s);
        axis = surf.Cylinder().Axis();
    } else if (!edgeRef.empty()) {
        auto [id, name] = split(edgeRef);
        const kernel::Body* b = state.find(id);
        if (!b) return std::nullopt;
        const TopoDS_Shape s = kernel::findByName(*b, name);
        if (s.IsNull() || s.ShapeType() != TopAbs_EDGE) return std::nullopt;
        BRepAdaptor_Curve c(TopoDS::Edge(s));
        if (c.GetType() != GeomAbs_Circle) throw FeatureError("Pick a round edge of a hole");
        bodyId = id;
        axis = c.Circle().Axis();
        edgeCentre = c.Circle().Location();
    } else {
        return std::nullopt;
    }
    const kernel::Body& body = *state.find(bodyId);
    const Axis ax(*axis);
    if (!edgeRef.empty() && faceRef.empty()) edgeT = ax.t(edgeCentre);

    // Coaxial round walls and flat faces across the axis.
    std::vector<Wall> walls;
    std::vector<Across> across;
    for (TopExp_Explorer e(body.shape, TopAbs_FACE); e.More(); e.Next()) {
        const TopoDS_Face f = TopoDS::Face(e.Current());
        BRepAdaptor_Surface s(f);
        if (s.GetType() == GeomAbs_Cylinder || s.GetType() == GeomAbs_Cone) {
            const auto a = wallAxis(f);
            if (!a || !coaxial(*a, *axis)) continue;
            if (s.GetType() == GeomAbs_Cylinder && !isHoleWall(f)) continue;
            Wall w;
            w.face = f;
            rangeOf(f, ax, w.t0, w.t1);
            w.cone = s.GetType() == GeomAbs_Cone;
            if (w.cone) {
                double r0 = 0, r1 = 0;
                for (TopExp_Explorer v(f, TopAbs_VERTEX); v.More(); v.Next()) {
                    const gp_Pnt p = BRep_Tool::Pnt(TopoDS::Vertex(v.Current()));
                    const double t = ax.t(p);
                    if (std::abs(t - w.t0) < kTol) r0 = std::max(r0, ax.r(p));
                    if (std::abs(t - w.t1) < kTol) r1 = std::max(r1, ax.r(p));
                }
                w.radius = std::max(r0, r1);
                w.coneWideT = r1 >= r0 ? w.t1 : w.t0;
            } else {
                w.radius = s.Cylinder().Radius();
            }
            walls.push_back(w);
        } else if (s.GetType() == GeomAbs_Plane) {
            const gp_Dir n = outwardNormal(f);
            if (!n.IsParallel(ax.dir(), 1e-6)) continue;
            Across a;
            a.face = f;
            a.sign = n.Dot(ax.dir()) > 0 ? 1 : -1;
            a.t = ax.t(BRepAdaptor_Surface(f).Plane().Location());
            for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next()) ++a.wires;
            for (TopExp_Explorer ed(f, TopAbs_EDGE); ed.More(); ed.Next()) {
                BRepAdaptor_Curve c(TopoDS::Edge(ed.Current()));
                if (c.GetType() == GeomAbs_Circle && coaxial(c.Circle().Axis(), *axis))
                    a.circleRadii.push_back(c.Circle().Radius());
            }
            if (!a.circleRadii.empty()) across.push_back(a);
        }
    }

    // The chain of walls touching the picked one (or the edge).
    double lo = 0, hi = 0;
    bool seeded = false;
    if (!picked.IsNull()) {
        rangeOf(picked, ax, lo, hi);
        seeded = true;
    } else {
        for (const auto& w : walls)
            if (*edgeT >= w.t0 - kTol && *edgeT <= w.t1 + kTol) {
                lo = seeded ? std::min(lo, w.t0) : w.t0, hi = seeded ? std::max(hi, w.t1) : w.t1;
                seeded = true;
            }
    }
    if (!seeded) throw FeatureError("The round edge is not the edge of a hole");
    std::vector<const Wall*> chain;
    for (bool grew = true; grew;) {
        grew = false;
        for (const auto& w : walls) {
            if (std::find(chain.begin(), chain.end(), &w) != chain.end()) continue;
            if (w.t1 >= lo - kTol && w.t0 <= hi + kTol) {
                chain.push_back(&w);
                if (w.t0 < lo || w.t1 > hi) grew = true;
                lo = std::min(lo, w.t0), hi = std::max(hi, w.t1);
            }
        }
    }
    double minR = std::numeric_limits<double>::max(), maxR = 0;
    for (const Wall* w : chain)
        if (!w->cone) minR = std::min(minR, w->radius), maxR = std::max(maxR, w->radius);
    if (maxR <= 0) throw FeatureError("The hole has no round wall");
    auto hasRadius = [](const Across& a, double r) {
        return std::any_of(a.circleRadii.begin(), a.circleRadii.end(), [&](double x) { return std::abs(x - r) < 1e-3; });
    };
    std::vector<const Across*> steps;
    for (const auto& a : across) {
        if (a.t < lo - kTol || a.t > hi + kTol) continue;
        bool touches = false;
        for (const Wall* w : chain)
            if (!w->cone && hasRadius(a, w->radius)) touches = true;
        if (touches) steps.push_back(&a);
    }

    // Which way is out of the material.
    double sign = 0;
    for (const Across* a : steps)  // a blind bottom
        if (a->wires == 1) sign = a->sign;
    if (sign == 0)
        for (const Across* a : steps)  // an inner step (counterbore floor)
            if (a->t > lo + kTol && a->t < hi - kTol) sign = a->sign;
    if (sign == 0) {
        // An end recessed below the material around it (a nut trap).
        BRepClass3d_SolidClassifier cls(body.shape);
        const double rp = std::max(2.2 * maxR, maxR + 2);
        gp_Dir u = std::abs(ax.dir().Z()) < 0.9 ? gp_Dir(ax.dir().Crossed(gp::DZ())) : gp_Dir(ax.dir().Crossed(gp::DX()));
        const gp_Dir v = ax.dir().Crossed(u);
        auto recessed = [&](double t, double outward) {
            const gp_Pnt c = ax.at(t + outward * 0.3);
            for (int k = 0; k < 4; ++k) {
                const double a = k * M_PI / 2;
                const gp_Pnt p = c.Translated(gp_Vec(u) * (rp * std::cos(a)) + gp_Vec(v) * (rp * std::sin(a)));
                cls.Perform(p, 1e-6);
                if (cls.State() != TopAbs_IN) return false;
            }
            return true;
        };
        const bool atHi = recessed(hi, 1), atLo = recessed(lo, -1);
        if (atHi != atLo) sign = atHi ? 1 : -1;
    }
    if (sign == 0)
        for (const Wall* w : chain)  // a cone opens towards the entry
            if (w->cone) sign = std::abs(w->coneWideT - hi) < std::abs(w->coneWideT - lo) ? 1 : -1;
    if (sign == 0 && edgeT) sign = std::abs(*edgeT - hi) <= std::abs(*edgeT - lo) ? 1 : -1;
    if (sign == 0) {
        if (auto it = params.find("position"); it != params.end() && it->is_array() && it->size() == 3 &&
                                               (*it)[0].is_number() && (*it)[1].is_number() && (*it)[2].is_number()) {
            const double t = ax.t(gp_Pnt((*it)[0].get<double>(), (*it)[1].get<double>(), (*it)[2].get<double>()));
            sign = std::abs(t - hi) <= std::abs(t - lo) ? 1 : -1;
        }
    }
    if (sign == 0) sign = ax.dir().Z() >= -1e-9 ? 1 : -1;

    // In entry coordinates s = sign * t: the entry is the largest s.
    const double sTop = sign > 0 ? hi : -lo;
    auto sOf = [&](double t) { return sign * t; };
    HoleSeat seat;
    gp_Dir n = ax.dir();
    if (sign < 0) n.Reverse();
    const gp_Pnt o = ax.at(sign > 0 ? hi : lo);
    seat.top.origin = {o.X(), o.Y(), o.Z()};
    seat.top.normal = {n.X(), n.Y(), n.Z()};
    const gp_Dir x = std::abs(n.Z()) < 0.9 ? gp_Dir(gp::DZ().Crossed(n)) : gp_Dir(n.Crossed(gp::DY()).Reversed());
    const gp_Dir y = n.Crossed(x);
    seat.top.xDir = {x.X(), x.Y(), x.Z()};
    seat.top.yDir = {y.X(), y.Y(), y.Z()};
    seat.minDiameter = 2 * minR;
    seat.maxDiameter = 2 * maxR;
    seat.depth = sTop - std::min(sOf(lo), sOf(hi));
    for (const Wall* w : chain) {
        if (w->cone && std::abs(sOf(w->coneWideT) - sTop) < kTol) seat.countersink = true;
        if (!w->cone && std::abs(w->radius - maxR) < 1e-6)
            seat.maxDepth = std::max(seat.maxDepth, sTop - std::min(sOf(w->t0), sOf(w->t1)));
    }
    // The floor a head or nut rests on: the deepest-from-the-axis step around the
    // narrowest wall, below the entry.
    double best = -std::numeric_limits<double>::max();
    for (const Across* a : steps)
        if (a->wires > 1 && a->sign == sign && hasRadius(*a, minR) && sOf(a->t) < sTop - kTol) best = std::max(best, sOf(a->t));
    if (best > -std::numeric_limits<double>::max()) seat.stepDepth = sTop - best;
    return seat;
}

std::string sizeForHole(const std::string& type, const HoleSeat& h) {
    if (type == "part_screw" || type == "part_nut" || type == "part_washer") {
        // The largest screw that passes the narrowest wall.
        std::string best = screwTable().front().name;
        for (const auto& s : screwTable())
            if (s.d <= h.minDiameter + 0.05) best = s.name;
        return best;
    }
    if (type == "part_insert") {
        std::string best;
        double err = 1e9;
        for (const auto& s : insertSizes())
            if (std::abs(s.holeDiameter - h.minDiameter) < err) err = std::abs(s.holeDiameter - h.minDiameter), best = s.name;
        return best;
    }
    if (type == "part_bearing") {
        std::string best;
        double err = 1e9;
        for (const auto& b : bearingTable()) {
            if (b.name.rfind("LM", 0) == 0) continue;
            const double e = std::abs((b.flangeDiameter > 0 ? b.outer : b.outer) - h.maxDiameter) +
                             0.3 * std::abs(b.width - h.maxDepth);
            const double ef = b.flangeDiameter > 0 ? std::abs(b.flangeDiameter - h.maxDiameter) + 0.3 * std::abs(b.flangeWidth - h.maxDepth) +
                                                         std::abs(b.outer - h.minDiameter)
                                                   : 1e9;
            if (std::min(e, ef) < err - 1e-9) err = std::min(e, ef), best = b.name;
        }
        return best;
    }
    if (type == "part_linear_bearing") {
        std::string best;
        double err = 1e9;
        for (const auto& s : linearBearingTable())
            if (std::abs(s.outer - h.maxDiameter) < err) err = std::abs(s.outer - h.maxDiameter), best = s.name;
        return best;
    }
    return {};
}

}  // namespace modeler::generators::parts
