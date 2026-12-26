// Sketch editing operations: trim, extend, offset and projection of 3D edges.
// SPDX-License-Identifier: MIT
#include "modeler/sketch/sketch.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <Geom2dAPI_InterCurveCurve.hxx>
#include <Geom2dAPI_Interpolate.hxx>
#include <Geom2dAPI_ProjectPointOnCurve.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom2d_Circle.hxx>
#include <Geom2d_Line.hxx>
#include <Geom2d_TrimmedCurve.hxx>
#include <TColgp_HArray1OfPnt2d.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Circ.hxx>
#include <gp_Circ2d.hxx>
#include <gp_Lin2d.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <tuple>

namespace modeler::sketch {

namespace {

constexpr double kTwoPi = 2 * std::numbers::pi;
constexpr double kEps = 1e-7;

struct P2 {
    double x = 0, y = 0;
};

P2 at(const Sketch& s, const std::string& id) {
    const Point* p = s.point(id);
    return p ? P2{p->x, p->y} : P2{};
}

double norm0(double a) {  // angle into [0, 2pi)
    a = std::fmod(a, kTwoPi);
    return a < 0 ? a + kTwoPi : a;
}

double angleOf(P2 c, P2 p) { return std::atan2(p.y - c.y, p.x - c.x); }

// 2D OCCT curve of a sketch curve; `infinite` gives the full line or circle.
Handle(Geom2d_Curve) curve2d(const Sketch& s, const Curve& c, bool infinite = false) {
    try {
        switch (c.type) {
            case CurveType::Line: {
                const P2 a = at(s, c.a), b = at(s, c.b);
                const double len = std::hypot(b.x - a.x, b.y - a.y);
                if (len < kEps) return {};
                Handle(Geom2d_Line) l = new Geom2d_Line(gp_Pnt2d(a.x, a.y), gp_Dir2d(b.x - a.x, b.y - a.y));
                if (infinite) return l;
                return new Geom2d_TrimmedCurve(l, 0, len);
            }
            case CurveType::Circle: {
                const P2 o = at(s, c.c);
                if (c.r < kEps) return {};
                return new Geom2d_Circle(gp_Circ2d(gp_Ax2d(gp_Pnt2d(o.x, o.y), gp_Dir2d(1, 0)), c.r));
            }
            case CurveType::Arc: {
                const P2 o = at(s, c.c), a = at(s, c.a), b = at(s, c.b);
                const double r = std::hypot(a.x - o.x, a.y - o.y);
                if (r < kEps) return {};
                Handle(Geom2d_Circle) circ =
                    new Geom2d_Circle(gp_Circ2d(gp_Ax2d(gp_Pnt2d(o.x, o.y), gp_Dir2d(1, 0)), r));
                if (infinite) return circ;
                double t0 = norm0(angleOf(o, a)), t1 = norm0(angleOf(o, b));
                if (t1 <= t0 + kEps) t1 += kTwoPi;
                return new Geom2d_TrimmedCurve(circ, t0, t1);
            }
            case CurveType::Spline: {
                if (c.pts.size() < 2) return {};
                const bool periodic = c.closed && c.pts.size() > 2;
                Handle(TColgp_HArray1OfPnt2d) arr = new TColgp_HArray1OfPnt2d(1, static_cast<int>(c.pts.size()));
                for (size_t i = 0; i < c.pts.size(); ++i) {
                    const P2 p = at(s, c.pts[i]);
                    arr->SetValue(static_cast<int>(i) + 1, gp_Pnt2d(p.x, p.y));
                }
                Geom2dAPI_Interpolate interp(arr, periodic, 1e-7);
                interp.Perform();
                if (!interp.IsDone()) return {};
                return Handle(Geom2d_Curve)(interp.Curve());
            }
        }
    } catch (const Standard_Failure&) {
    }
    return {};
}

// Intersection points of `target` (possibly infinite) with every other curve.
std::vector<P2> intersections(const Sketch& s, const Curve& target, const Handle(Geom2d_Curve)& tc) {
    std::vector<P2> out;
    if (tc.IsNull()) return out;
    for (const Curve& o : s.curves) {
        if (o.id == target.id) continue;
        Handle(Geom2d_Curve) oc = curve2d(s, o);
        if (oc.IsNull()) continue;
        try {
            Geom2dAPI_InterCurveCurve inter(tc, oc, 1e-7);
            for (int i = 1; i <= inter.NbPoints(); ++i) {
                const gp_Pnt2d p = inter.Point(i);
                out.push_back({p.X(), p.Y()});
            }
            // Overlapping pieces count by their ends.
            for (int i = 1; i <= inter.NbSegments(); ++i) {
                Handle(Geom2d_Curve) c1, c2;
                inter.Segment(i, c1, c2);
                if (c1.IsNull()) continue;
                const gp_Pnt2d p0 = c1->Value(c1->FirstParameter()), p1 = c1->Value(c1->LastParameter());
                out.push_back({p0.X(), p0.Y()});
                out.push_back({p1.X(), p1.Y()});
            }
        } catch (const Standard_Failure&) {
        }
    }
    return out;
}

bool usedElsewhere(const Sketch& s, const std::string& point, const std::string& curveId) {
    for (const Curve& c : s.curves) {
        if (c.id == curveId) continue;
        if (c.a == point || c.b == point || c.c == point ||
            std::find(c.pts.begin(), c.pts.end(), point) != c.pts.end())
            return true;
    }
    return false;
}

// Constraints that depend on the exact extent of a curve no longer hold once
// it is cut or lengthened; keep only those about its direction or circle.
void dropExtentConstraints(Sketch& s, const std::string& curveId) {
    static const std::set<std::string> keep = {"horizontal", "vertical",    "parallel", "perpendicular",
                                               "radius",     "diameter",    "concentric", "tangent",
                                               "angle",      "pointOnCurve", "fix"};
    std::erase_if(s.constraints, [&](const Constraint& k) {
        if (std::find(k.refs.begin(), k.refs.end(), curveId) == k.refs.end()) return false;
        return keep.count(k.type) == 0;
    });
}

// Removes the given points if no curve uses them any more, with their
// constraints, and constraints on curves that are gone.
void cleanup(Sketch& s, const std::set<std::string>& detached) {
    std::set<std::string> used, curveIds;
    for (const Curve& c : s.curves) {
        curveIds.insert(c.id);
        for (const auto* id : {&c.a, &c.b, &c.c})
            if (!id->empty()) used.insert(*id);
        used.insert(c.pts.begin(), c.pts.end());
    }
    std::set<std::string> gone;
    for (const auto& id : detached)
        if (!used.count(id)) gone.insert(id);
    std::erase_if(s.points, [&](const Point& p) { return gone.count(p.id) != 0; });
    std::erase_if(s.constraints, [&](const Constraint& k) {
        for (const auto& r : k.refs)
            if (gone.count(r) || (!s.point(r) && !curveIds.count(r))) return true;
        return false;
    });
}

std::set<std::string> endsOf(const Curve& c) { return {c.a, c.b}; }

// Parameter of p along a line a->b (0 at a, 1 at b).
double lineParam(P2 a, P2 b, P2 p) {
    const double dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
    return l2 < 1e-18 ? 0 : ((p.x - a.x) * dx + (p.y - a.y) * dy) / l2;
}

void sortUnique(std::vector<double>& v, double tol) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end(), [&](double x, double y) { return std::abs(x - y) < tol; }), v.end());
}

std::string newPoint(Sketch& s, P2 p) { return s.addPoint(p.x, p.y); }

}  // namespace

bool trimCurve(Sketch& s, const std::string& curveId, double x, double y) {
    Curve* cp = s.curve(curveId);
    if (!cp) return false;
    const Curve c = *cp;
    const P2 click{x, y};
    Handle(Geom2d_Curve) tc = curve2d(s, c);
    const auto hits = intersections(s, c, tc);

    if (c.type == CurveType::Line) {
        const P2 a = at(s, c.a), b = at(s, c.b);
        const double len = std::hypot(b.x - a.x, b.y - a.y);
        const double tol = len > 0 ? 1e-6 / len + 1e-9 : 1e-9;
        std::vector<double> ts;
        for (const P2& h : hits) {
            const double t = lineParam(a, b, h);
            if (t > tol && t < 1 - tol) ts.push_back(t);
        }
        sortUnique(ts, tol);
        if (ts.empty()) {
            s.remove(curveId);
            return true;
        }
        const double t0 = std::clamp(lineParam(a, b, click), 0.0, 1.0);
        double lo = 0, hi = 1;
        for (double t : ts) {
            if (t < t0) lo = t;
            else if (t > t0) { hi = t; break; }
        }
        auto pt = [&](double t) { return P2{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; };
        dropExtentConstraints(s, curveId);
        if (lo == 0 && hi == 1) {
            s.remove(curveId);
        } else if (lo == 0) {
            s.curve(curveId)->a = newPoint(s, pt(hi));
        } else if (hi == 1) {
            s.curve(curveId)->b = newPoint(s, pt(lo));
        } else {
            const std::string m1 = newPoint(s, pt(lo)), m2 = newPoint(s, pt(hi));
            s.curve(curveId)->b = m1;
            const std::string second = s.addLine(m2, c.b);
            s.curve(second)->construction = c.construction;
            // The new piece keeps the direction constraints of the original.
            std::vector<Constraint> copies;
            for (const Constraint& k : s.constraints)
                if ((k.type == "horizontal" || k.type == "vertical") && k.refs.size() == 1 && k.refs[0] == curveId) {
                    Constraint n = k;
                    n.refs = {second};
                    copies.push_back(n);
                }
            for (auto& n : copies) s.addConstraint(n);
        }
        cleanup(s, endsOf(c));
        return true;
    }

    if (c.type == CurveType::Circle || c.type == CurveType::Arc) {
        const P2 o = at(s, c.c);
        const double r = c.type == CurveType::Circle ? c.r : std::hypot(at(s, c.a).x - o.x, at(s, c.a).y - o.y);
        // Angles measured from the start of the curve (arc start, or 0).
        const double base = c.type == CurveType::Arc ? norm0(angleOf(o, at(s, c.a))) : 0.0;
        double span = kTwoPi;
        if (c.type == CurveType::Arc) {
            span = norm0(angleOf(o, at(s, c.b)) - base);
            if (span < kEps) span = kTwoPi;
        }
        const double tol = 1e-6 / std::max(r, 1e-6) + 1e-9;
        std::vector<double> us;
        for (const P2& h : hits) {
            const double u = norm0(angleOf(o, h) - base);
            if (c.type == CurveType::Arc) {
                if (u > tol && u < span - tol) us.push_back(u);
            } else {
                us.push_back(u);
            }
        }
        sortUnique(us, tol);
        if (c.type == CurveType::Circle && us.size() > 1 && us.back() - us.front() > kTwoPi - tol) us.pop_back();
        const double uc = norm0(angleOf(o, click) - base);
        auto pt = [&](double u) { return P2{o.x + r * std::cos(base + u), o.y + r * std::sin(base + u)}; };
        dropExtentConstraints(s, curveId);

        if (c.type == CurveType::Circle) {
            if (us.size() < 2) {
                s.remove(curveId);
                cleanup(s, endsOf(c));
                return true;
            }
            // Removed piece: from the last cut before the click to the first after it.
            double lo = us.back() - kTwoPi, hi = us.front();
            for (size_t i = 0; i + 1 < us.size(); ++i)
                if (uc >= us[i] && uc < us[i + 1]) { lo = us[i]; hi = us[i + 1]; }
            if (uc >= us.back()) { lo = us.back(); hi = us.front() + kTwoPi; }
            Curve* cc = s.curve(curveId);
            cc->type = CurveType::Arc;
            cc->a = newPoint(s, pt(hi));
            cc->b = newPoint(s, pt(lo));
            cc->r = 0;
            cleanup(s, endsOf(c));
            return true;
        }

        // Arc
        if (us.empty()) {
            s.remove(curveId);
            cleanup(s, endsOf(c));
            return true;
        }
        const double ucl = std::min(uc, span);  // clicks beyond the arc count as its end
        double lo = 0, hi = span;
        for (double u : us) {
            if (u < ucl) lo = u;
            else if (u > ucl) { hi = u; break; }
        }
        if (lo == 0 && hi == span) {
            s.remove(curveId);
        } else if (lo == 0) {
            s.curve(curveId)->a = newPoint(s, pt(hi));
        } else if (hi == span) {
            s.curve(curveId)->b = newPoint(s, pt(lo));
        } else {
            const std::string m1 = newPoint(s, pt(lo)), m2 = newPoint(s, pt(hi));
            s.curve(curveId)->b = m1;
            const std::string second = s.addArc(c.c, m2, c.b);
            s.curve(second)->construction = c.construction;
        }
        cleanup(s, endsOf(c));
        return true;
    }

    // Splines: cut at the crossings; the kept pieces become splines through
    // the cut points and the original points between them.
    if (hits.empty()) {
        s.remove(curveId);
        cleanup(s, endsOf(c));
        return true;
    }
    if (tc.IsNull()) return false;
    const double f = tc->FirstParameter(), l = tc->LastParameter(), period = l - f;
    const bool periodic = c.closed && c.pts.size() > 2;
    auto paramOf = [&](P2 p) {
        Geom2dAPI_ProjectPointOnCurve pr(gp_Pnt2d(p.x, p.y), tc);
        return pr.NbPoints() > 0 ? pr.LowerDistanceParameter() : f;
    };
    const double ptol = 1e-7 * std::max(period, 1.0);
    std::vector<double> ts;
    for (const P2& h : hits) {
        const double t = paramOf(h);
        if (periodic || (t > f + ptol && t < l - ptol)) ts.push_back(t);
    }
    sortUnique(ts, ptol);
    if (periodic && ts.size() > 1 && ts.back() - ts.front() > period - ptol) ts.pop_back();
    if (ts.empty() || (periodic && ts.size() < 2)) {
        if (!periodic) {
            s.remove(curveId);
            cleanup(s, endsOf(c));
            return true;
        }
        return false;
    }
    std::vector<double> ptParams;
    for (const auto& id : c.pts) ptParams.push_back(paramOf(at(s, id)));
    const double tc0 = paramOf(click);
    // A kept piece from t0 to t1 (t1 > t0; may run past the end of a closed spline).
    auto keepPiece = [&](double t0, double t1) {
        if (t1 - t0 < ptol) return;
        auto wrap = [&](double t) { return periodic ? f + std::fmod(t - f + 4 * period, period) : t; };
        auto point = [&](double t) {
            const gp_Pnt2d p = tc->Value(wrap(t));
            return P2{p.X(), p.Y()};
        };
        std::vector<std::pair<double, std::string>> inner;  // original points inside, by parameter
        for (std::size_t i = 0; i < c.pts.size(); ++i) {
            double t = ptParams[i];
            if (periodic && t < t0) t += period;
            if (t > t0 + ptol && t < t1 - ptol) inner.emplace_back(t, c.pts[i]);
        }
        std::sort(inner.begin(), inner.end());
        // Few original points left: add samples so the piece keeps its shape.
        std::vector<std::pair<double, std::string>> samples;
        if (inner.size() < 3)
            for (int k = 1; k <= 3; ++k) samples.emplace_back(t0 + (t1 - t0) * k / 4, std::string());
        std::vector<std::pair<double, std::string>> all = inner;
        for (const auto& sm : samples) {
            bool near = false;
            for (const auto& in : inner) near = near || std::abs(in.first - sm.first) < (t1 - t0) / 8;
            if (!near) all.push_back(sm);
        }
        std::sort(all.begin(), all.end());
        std::vector<std::string> ids;
        const bool startIsEnd = !periodic && t0 <= f + ptol;
        const bool endIsEnd = !periodic && t1 >= l - ptol;
        ids.push_back(startIsEnd ? c.pts.front() : newPoint(s, point(t0)));
        for (const auto& [t, id] : all) ids.push_back(id.empty() ? newPoint(s, point(t)) : id);
        ids.push_back(endIsEnd ? c.pts.back() : newPoint(s, point(t1)));
        const std::string nid = s.addSpline(ids, false);
        s.curve(nid)->construction = c.construction;
    };
    if (periodic) {
        // Removed: between the crossings around the click; kept: the rest.
        double t = tc0;
        if (t < ts.front()) t += period;
        double lo = ts.back(), hi = ts.front() + period;
        for (std::size_t i = 0; i + 1 < ts.size(); ++i)
            if (t >= ts[i] && t < ts[i + 1]) lo = ts[i], hi = ts[i + 1];
        keepPiece(hi, lo + period);
    } else {
        double lo = f, hi = l;
        for (double t : ts) {
            if (t < tc0) lo = t;
            else if (t > tc0) { hi = t; break; }
        }
        keepPiece(f, lo);
        keepPiece(hi, l);
    }
    // The original spline goes; points it alone used go with it.
    std::set<std::string> oldPts(c.pts.begin(), c.pts.end());
    std::erase_if(s.curves, [&](const Curve& x) { return x.id == curveId; });
    cleanup(s, oldPts);
    return true;
}

bool extendCurve(Sketch& s, const std::string& curveId, double x, double y) {
    Curve* cp = s.curve(curveId);
    if (!cp) return false;
    const Curve c = *cp;
    const P2 click{x, y};

    if (c.type == CurveType::Line) {
        const P2 a = at(s, c.a), b = at(s, c.b);
        const bool atEnd = std::hypot(click.x - b.x, click.y - b.y) <= std::hypot(click.x - a.x, click.y - a.y);
        const auto hits = intersections(s, c, curve2d(s, c, true));
        const double len = std::hypot(b.x - a.x, b.y - a.y);
        const double tol = len > 0 ? 1e-6 / len : 1e-9;
        double best = atEnd ? 1e300 : -1e300;
        for (const P2& h : hits) {
            const double t = lineParam(a, b, h);
            if (atEnd && t > 1 + tol) best = std::min(best, t);
            if (!atEnd && t < -tol) best = std::max(best, t);
        }
        if (std::abs(best) > 1e299) return false;
        const P2 np{a.x + (b.x - a.x) * best, a.y + (b.y - a.y) * best};
        const std::string& endId = atEnd ? c.b : c.a;
        dropExtentConstraints(s, curveId);
        if (usedElsewhere(s, endId, curveId)) {
            const std::string id = newPoint(s, np);
            (atEnd ? s.curve(curveId)->b : s.curve(curveId)->a) = id;
        } else {
            Point* p = s.point(endId);
            p->x = np.x;
            p->y = np.y;
            std::erase_if(s.constraints, [&](const Constraint& k) {
                return std::find(k.refs.begin(), k.refs.end(), endId) != k.refs.end();
            });
        }
        cleanup(s, endsOf(c));
        return true;
    }

    if (c.type == CurveType::Arc) {
        const P2 o = at(s, c.c), a = at(s, c.a), b = at(s, c.b);
        const double r = std::hypot(a.x - o.x, a.y - o.y);
        const bool atEnd = std::hypot(click.x - b.x, click.y - b.y) <= std::hypot(click.x - a.x, click.y - a.y);
        const auto hits = intersections(s, c, curve2d(s, c, true));
        const double ta = angleOf(o, a), tb = angleOf(o, b);
        const double gap = norm0(ta - tb);  // free angle between end and start
        const double tol = 1e-6 / std::max(r, 1e-6) + 1e-9;
        double best = 1e300;
        for (const P2& h : hits) {
            // Angle travelled beyond the end (CCW) or before the start (CW).
            const double d = atEnd ? norm0(angleOf(o, h) - tb) : norm0(ta - angleOf(o, h));
            if (d > tol && d < gap - tol) best = std::min(best, d);
        }
        if (best > 1e299) return false;
        const double na = atEnd ? tb + best : ta - best;
        const P2 np{o.x + r * std::cos(na), o.y + r * std::sin(na)};
        const std::string& endId = atEnd ? c.b : c.a;
        dropExtentConstraints(s, curveId);
        if (usedElsewhere(s, endId, curveId)) {
            const std::string id = newPoint(s, np);
            (atEnd ? s.curve(curveId)->b : s.curve(curveId)->a) = id;
        } else {
            Point* p = s.point(endId);
            p->x = np.x;
            p->y = np.y;
            std::erase_if(s.constraints, [&](const Constraint& k) {
                return std::find(k.refs.begin(), k.refs.end(), endId) != k.refs.end();
            });
        }
        cleanup(s, endsOf(c));
        return true;
    }
    return false;
}

std::vector<std::string> offsetCurves(Sketch& s, const std::vector<std::string>& ids, double d) {
    std::vector<std::string> out;
    if (std::abs(d) < kEps) return out;
    // Middle of the selection: offsets go away from it for positive distances.
    P2 mid{0, 0};
    int n = 0;
    for (const auto& id : ids) {
        const Curve* c = s.curve(id);
        if (!c) continue;
        for (const auto* pid : {&c->a, &c->b, &c->c})
            if (!pid->empty()) { const P2 p = at(s, *pid); mid.x += p.x; mid.y += p.y; ++n; }
    }
    if (n == 0) return out;
    mid.x /= n;
    mid.y /= n;

    struct OffLine {
        std::string origA, origB;  // original end point ids
        P2 a, b;                   // offset ends
        std::string id;
    };
    std::vector<OffLine> lines;
    for (const auto& id : ids) {
        const Curve* cp = s.curve(id);
        if (!cp) continue;
        const Curve c = *cp;
        if (c.type == CurveType::Line) {
            const P2 a = at(s, c.a), b = at(s, c.b);
            const double len = std::hypot(b.x - a.x, b.y - a.y);
            if (len < kEps) continue;
            P2 nrm{-(b.y - a.y) / len, (b.x - a.x) / len};
            const P2 m{(a.x + b.x) / 2, (a.y + b.y) / 2};
            if ((m.x - mid.x) * nrm.x + (m.y - mid.y) * nrm.y < 0) nrm = {-nrm.x, -nrm.y};
            lines.push_back({c.a, c.b, {a.x + nrm.x * d, a.y + nrm.y * d}, {b.x + nrm.x * d, b.y + nrm.y * d}, {}});
        } else if (c.type == CurveType::Circle || c.type == CurveType::Arc) {
            const P2 o = at(s, c.c);
            const double r = c.type == CurveType::Circle ? c.r : std::hypot(at(s, c.a).x - o.x, at(s, c.a).y - o.y);
            // A circle around the middle grows; one beside it grows too (its
            // own middle is its centre), so the sign means "outwards".
            const double nr = r + d;
            if (nr < kEps) continue;
            std::string nid;
            if (c.type == CurveType::Circle) {
                nid = s.addCircle(c.c, nr);
            } else {
                const double ta = angleOf(o, at(s, c.a)), tb = angleOf(o, at(s, c.b));
                const std::string pa = s.addPoint(o.x + nr * std::cos(ta), o.y + nr * std::sin(ta));
                const std::string pb = s.addPoint(o.x + nr * std::cos(tb), o.y + nr * std::sin(tb));
                nid = s.addArc(c.c, pa, pb);
            }
            s.curve(nid)->construction = c.construction;
            out.push_back(nid);
        }
    }
    // Join offset lines at shared corners: both ends move to the intersection
    // of the two offset lines and share one point.
    std::map<std::string, std::vector<std::pair<size_t, bool>>> byCorner;  // orig point -> (line, isB)
    for (size_t i = 0; i < lines.size(); ++i) {
        byCorner[lines[i].origA].push_back({i, false});
        byCorner[lines[i].origB].push_back({i, true});
    }
    std::vector<std::string> endA(lines.size()), endB(lines.size());
    for (auto& [corner, uses] : byCorner) {
        if (uses.size() != 2) continue;
        auto& l1 = lines[uses[0].first];
        auto& l2 = lines[uses[1].first];
        const double d1x = l1.b.x - l1.a.x, d1y = l1.b.y - l1.a.y;
        const double d2x = l2.b.x - l2.a.x, d2y = l2.b.y - l2.a.y;
        const double den = d1x * d2y - d1y * d2x;
        P2 p = uses[0].second ? l1.b : l1.a;
        if (std::abs(den) > 1e-12) {
            const double t = ((l2.a.x - l1.a.x) * d2y - (l2.a.y - l1.a.y) * d2x) / den;
            p = {l1.a.x + d1x * t, l1.a.y + d1y * t};
        }
        const std::string pid = newPoint(s, p);
        (uses[0].second ? endB : endA)[uses[0].first] = pid;
        (uses[1].second ? endB : endA)[uses[1].first] = pid;
    }
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string a = endA[i].empty() ? newPoint(s, lines[i].a) : endA[i];
        const std::string b = endB[i].empty() ? newPoint(s, lines[i].b) : endB[i];
        const std::string nid = s.addLine(a, b);
        const Curve* orig = nullptr;
        for (const auto& id : ids)
            if (const Curve* c = s.curve(id); c && c->type == CurveType::Line && c->a == lines[i].origA &&
                                              c->b == lines[i].origB)
                orig = c;
        if (orig) s.curve(nid)->construction = orig->construction;
        out.push_back(nid);
    }
    return out;
}

std::vector<std::string> projectShape(Sketch& s, const kernel::Frame& frame, const TopoDS_Shape& shape,
                                      bool construction) {
    std::vector<std::string> out;
    if (shape.IsNull()) return out;
    const gp_Dir nrm(frame.normal.x, frame.normal.y, frame.normal.z);
    auto proj = [&](const gp_Pnt& p) {
        const auto [x, y] = toSketch(frame, kernel::Vec3{p.X(), p.Y(), p.Z()});
        return P2{x, y};
    };
    // Reuses an existing point at the same place so projected edges stay joined.
    auto pointAt = [&](P2 p) {
        for (const Point& q : s.points)
            if (std::hypot(q.x - p.x, q.y - p.y) < 1e-6) return q.id;
        return s.addPoint(p.x, p.y);
    };
    TopTools_IndexedMapOfShape edges;
    TopExp::MapShapes(shape, TopAbs_EDGE, edges);
    for (int i = 1; i <= edges.Extent(); ++i) {
        const TopoDS_Edge& e = TopoDS::Edge(edges(i));
        try {
            BRepAdaptor_Curve ac(e);
            const double f = ac.FirstParameter(), l = ac.LastParameter();
            std::string id;
            if (ac.GetType() == GeomAbs_Line) {
                const P2 a = proj(ac.Value(f)), b = proj(ac.Value(l));
                if (std::hypot(b.x - a.x, b.y - a.y) < 1e-6) continue;  // edge along the normal
                id = s.addLine(pointAt(a), pointAt(b));
            } else if (ac.GetType() == GeomAbs_Circle && ac.Circle().Axis().Direction().IsParallel(nrm, 1e-6)) {
                const gp_Circ circ = ac.Circle();
                const P2 o = proj(circ.Location());
                const std::string centre = pointAt(o);
                if (ac.IsClosed() || l - f > kTwoPi - 1e-6) {
                    id = s.addCircle(centre, circ.Radius());
                } else {
                    const P2 a = proj(ac.Value(f)), m = proj(ac.Value((f + l) / 2)), b = proj(ac.Value(l));
                    // Counter-clockwise from a through m to b in sketch coordinates?
                    const double turn = norm0(angleOf(o, m) - angleOf(o, a));
                    const double total = norm0(angleOf(o, b) - angleOf(o, a));
                    if (turn < total) id = s.addArc(centre, pointAt(a), pointAt(b));
                    else id = s.addArc(centre, pointAt(b), pointAt(a));
                }
            } else {
                const bool closed = BRep_Tool::IsClosed(e) || ac.Value(f).Distance(ac.Value(l)) < 1e-6;
                const int count = 16;
                std::vector<std::string> pts;
                for (int k = 0; k <= count; ++k) {
                    if (closed && k == count) break;
                    pts.push_back(pointAt(proj(ac.Value(f + (l - f) * k / count))));
                }
                pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
                if (pts.size() < 2) continue;
                id = s.addSpline(pts, closed && pts.size() > 2);
            }
            s.curve(id)->construction = construction;
            out.push_back(id);
        } catch (const Standard_Failure&) {
        }
    }
    return out;
}

std::optional<FilletGeometry> filletGeometry(const Sketch& s, const std::string& corner, double radius,
                                             std::string* error) {
    auto fail = [&](const char* why) -> std::optional<FilletGeometry> {
        if (error) *error = why;
        return std::nullopt;
    };
    const Point* p = s.point(corner);
    if (!p) return fail("No such point");
    std::vector<const Curve*> lines;
    for (const Curve& c : s.curves) {
        const bool uses = c.a == corner || c.b == corner || c.c == corner ||
                          std::find(c.pts.begin(), c.pts.end(), corner) != c.pts.end();
        if (!uses) continue;
        if (c.type != CurveType::Line) return fail("Only a corner between two lines can be rounded");
        lines.push_back(&c);
    }
    if (lines.size() != 2) return fail("Only a corner where exactly two lines meet can be rounded");
    if (!(radius > 0)) return fail("The radius must be positive");
    FilletGeometry g;
    g.line1 = lines[0]->id;
    g.line2 = lines[1]->id;
    const Point* far1 = s.point(lines[0]->a == corner ? lines[0]->b : lines[0]->a);
    const Point* far2 = s.point(lines[1]->a == corner ? lines[1]->b : lines[1]->a);
    if (!far1 || !far2) return fail("Broken line");
    const double l1 = std::hypot(far1->x - p->x, far1->y - p->y), l2 = std::hypot(far2->x - p->x, far2->y - p->y);
    if (l1 < 1e-9 || l2 < 1e-9) return fail("A line at the corner has no length");
    const double u1x = (far1->x - p->x) / l1, u1y = (far1->y - p->y) / l1;
    const double u2x = (far2->x - p->x) / l2, u2y = (far2->y - p->y) / l2;
    const double angle = std::acos(std::clamp(u1x * u2x + u1y * u2y, -1.0, 1.0));
    if (angle < 1e-6 || angle > std::numbers::pi - 1e-6) return fail("The lines at the corner are in line, so there is no corner to round");
    double bx = u1x + u2x, by = u1y + u2y;
    const double bl = std::hypot(bx, by);
    bx /= bl, by /= bl;
    g.bx = bx, g.by = by;
    g.sinHalf = std::sin(angle / 2);
    // Tangent points slightly inside the lines, so no line is left with no length.
    g.maxRadius = std::min(l1, l2) * std::tan(angle / 2) * (1 - 1e-6);
    const double t = radius / std::tan(angle / 2);
    if (t >= l1 - 1e-9 || t >= l2 - 1e-9) return fail("The radius is too large for these lines");
    g.t1x = p->x + u1x * t, g.t1y = p->y + u1y * t;
    g.t2x = p->x + u2x * t, g.t2y = p->y + u2y * t;
    const double h = radius / g.sinHalf;
    g.cx = p->x + bx * h, g.cy = p->y + by * h;
    return g;
}

std::string cornerOfLines(Sketch& s, const std::string& line1, const std::string& line2, double k1x, double k1y,
                          double k2x, double k2y, std::string* error) {
    auto fail = [&](const char* why) -> std::string {
        if (error) *error = why;
        return {};
    };
    const Curve* c1 = s.curve(line1);
    const Curve* c2 = s.curve(line2);
    if (!c1 || !c2 || line1 == line2 || c1->type != CurveType::Line || c2->type != CurveType::Line)
        return fail("Select two lines");
    for (const std::string* e1 : {&c1->a, &c1->b})
        for (const std::string* e2 : {&c2->a, &c2->b})
            if (*e1 == *e2) return *e1;  // already joined
    const Point *a1 = s.point(c1->a), *b1 = s.point(c1->b), *a2 = s.point(c2->a), *b2 = s.point(c2->b);
    if (!a1 || !b1 || !a2 || !b2) return fail("Broken line");
    const P2 A1{a1->x, a1->y}, B1{b1->x, b1->y}, A2{a2->x, a2->y}, B2{b2->x, b2->y};
    const double d1x = B1.x - A1.x, d1y = B1.y - A1.y, d2x = B2.x - A2.x, d2y = B2.y - A2.y;
    const double den = d1x * d2y - d1y * d2x;
    if (std::abs(den) < 1e-9 * std::hypot(d1x, d1y) * std::hypot(d2x, d2y))
        return fail("The lines are parallel, so they have no corner");
    const double t1 = ((A2.x - A1.x) * d2y - (A2.y - A1.y) * d2x) / den;
    const P2 I{A1.x + t1 * d1x, A1.y + t1 * d1y};
    const double t2 = lineParam(A2, B2, I);
    // Which end of each line goes to the corner: the one away from the kept side.
    struct Cut {
        std::string line;
        bool replaceA;
    };
    std::vector<Cut> cuts;
    for (const auto& [id, A, B, t, kx, ky] : {std::tuple{line1, A1, B1, t1, k1x, k1y}, std::tuple{line2, A2, B2, t2, k2x, k2y}}) {
        const bool replaceA = lineParam(A, B, P2{kx, ky}) > t;
        const double keptT = replaceA ? 1.0 : 0.0;
        if (std::abs(keptT - t) * std::hypot(B.x - A.x, B.y - A.y) < 1e-9)
            return fail("The lines meet at the end that would be kept, so there is no corner to round");
        cuts.push_back({id, replaceA});
    }
    const std::string corner = s.addPoint(I.x, I.y);
    std::set<std::string> detached;
    for (const Cut& c : cuts) {
        Curve* l = s.curve(c.line);
        std::string& end = c.replaceA ? l->a : l->b;
        detached.insert(end);
        end = corner;
        dropExtentConstraints(s, c.line);
    }
    cleanup(s, detached);
    return corner;
}

std::string filletCorner(Sketch& s, const std::string& corner, double radius, const std::string& radiusText,
                         std::string* error) {
    const auto g = filletGeometry(s, corner, radius, error);
    if (!g) return {};
    const std::string t1 = s.addPoint(g->t1x, g->t1y), t2 = s.addPoint(g->t2x, g->t2y);
    const std::string c = s.addPoint(g->cx, g->cy);
    // Counter-clockwise from start to end along the short way round.
    const double cross = (g->t1x - g->cx) * (g->t2y - g->cy) - (g->t1y - g->cy) * (g->t2x - g->cx);
    const std::string arc = cross > 0 ? s.addArc(c, t1, t2) : s.addArc(c, t2, t1);
    bool construction = false;
    for (const auto& [lineId, t] : {std::pair{g->line1, t1}, std::pair{g->line2, t2}}) {
        Curve* l = s.curve(lineId);
        construction = construction || l->construction;
        const std::string far = l->a == corner ? l->b : l->a;
        (l->a == corner ? l->a : l->b) = t;
        // The length of the side now ends at the old corner, which stays on
        // the line as a reference: the outline keeps its size.
        for (Constraint& k : s.constraints) {
            if (k.type == "length" && k.refs.size() == 1 && k.refs[0] == lineId) {
                k.type = "distance";
                k.refs = {corner, far};
            }
        }
        // Equal lengths and middles no longer mean what they did.
        std::erase_if(s.constraints, [&](const Constraint& k) {
            return (k.type == "equal" || k.type == "midpoint") &&
                   std::find(k.refs.begin(), k.refs.end(), lineId) != k.refs.end();
        });
        Constraint on;
        on.type = "pointOnCurve";
        on.refs = {corner, lineId};
        s.addConstraint(on);
        Constraint tan;
        tan.type = "tangent";
        tan.refs = {lineId, arc};
        s.addConstraint(tan);
    }
    s.curve(arc)->construction = construction;
    if (!radiusText.empty()) {
        Constraint r;
        r.type = "radius";
        r.refs = {arc};
        r.value = radiusText;
        s.addConstraint(r);
    }
    return arc;
}

}  // namespace modeler::sketch
