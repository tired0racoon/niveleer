// Sketch constraint solver.
//
// Unknowns are point coordinates and circle radii. Each constraint adds one or
// two residual equations; the solver minimises the sum of squared residuals
// with Levenberg-Marquardt steps. The damped normal equations
// (J^T J + lambda I) dx = -J^T r give the smallest step that reduces the error,
// so geometry that the constraints leave free stays where it is.
// Degrees of freedom are counted from the rank of the Jacobian at the
// solution; its null space tells which items can still move.
// SPDX-License-Identifier: MIT
#include "modeler/sketch/sketch.h"

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace modeler::sketch {

namespace {

struct Equation {
    std::string constraint;  // id, or empty for built-in equations (arc radii)
    std::vector<int> vars;   // unknowns the residuals depend on
    int count = 1;           // residuals produced
    std::function<void(const Eigen::VectorXd& x, double* out)> f;
};

class System {
public:
    explicit System(Sketch& s) : sketch_(s) {
        for (auto& p : s.points) {
            pointVar_[p.id] = static_cast<int>(x0_.size());
            x0_.push_back(p.x);
            x0_.push_back(p.y);
            owner_.push_back(p.id);
            owner_.push_back(p.id);
        }
        for (auto& c : s.curves)
            if (c.type == CurveType::Circle) {
                radiusVar_[c.id] = static_cast<int>(x0_.size());
                x0_.push_back(c.r);
                owner_.push_back(c.id);
            }
    }

    Eigen::VectorXd initial() const { return Eigen::Map<const Eigen::VectorXd>(x0_.data(), static_cast<Eigen::Index>(x0_.size())); }
    int size() const { return static_cast<int>(x0_.size()); }
    const std::vector<std::string>& owners() const { return owner_; }

    void writeBack(const Eigen::VectorXd& x) {
        for (auto& p : sketch_.points) {
            const int i = pointVar_.at(p.id);
            p.x = x[i];
            p.y = x[i + 1];
        }
        for (auto& c : sketch_.curves)
            if (c.type == CurveType::Circle) c.r = x[radiusVar_.at(c.id)];
    }

    int pv(const std::string& id) const {
        auto it = pointVar_.find(id);
        if (it == pointVar_.end()) throw std::runtime_error("Unknown sketch point '" + id + "'");
        return it->second;
    }

    const Curve& curve(const std::string& id) const {
        const Curve* c = sketch_.curve(id);
        if (!c) throw std::runtime_error("Unknown sketch curve '" + id + "'");
        return *c;
    }

    // Radius of a circle or arc as a function of the unknowns, and its variables.
    struct RadiusRef {
        int rv = -1;              // circle: radius unknown
        int centre = -1, start = -1;  // arc: |start - centre|
        double operator()(const Eigen::VectorXd& x) const {
            if (rv >= 0) return x[rv];
            return std::hypot(x[start] - x[centre], x[start + 1] - x[centre + 1]);
        }
        std::vector<int> vars() const {
            if (rv >= 0) return {rv};
            return {centre, centre + 1, start, start + 1};
        }
    };
    RadiusRef radius(const Curve& c) const {
        RadiusRef r;
        if (c.type == CurveType::Circle) r.rv = radiusVar_.at(c.id);
        else if (c.type == CurveType::Arc) r.centre = pv(c.c), r.start = pv(c.a);
        else throw std::runtime_error("Curve " + c.id + " has no radius");
        return r;
    }

    Sketch& sketch_;
    std::vector<double> x0_;
    std::vector<std::string> owner_;  // item id that owns each unknown
    std::map<std::string, int> pointVar_;
    std::map<std::string, int> radiusVar_;
};

std::vector<int> concat(std::initializer_list<std::vector<int>> parts) {
    std::vector<int> out;
    for (const auto& p : parts) out.insert(out.end(), p.begin(), p.end());
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

struct LineVars {
    int a, b;
    std::vector<int> vars() const { return {a, a + 1, b, b + 1}; }
};

double cross(double ax, double ay, double bx, double by) { return ax * by - ay * bx; }

// Builds the residual equations of the sketch.
std::vector<Equation> buildEquations(System& sys, const Eigen::VectorXd& x0) {
    std::vector<Equation> eqs;
    const Sketch& s = sys.sketch_;

    auto lineOf = [&](const std::string& id) -> LineVars {
        const Curve& c = sys.curve(id);
        if (c.type != CurveType::Line) throw std::runtime_error("'" + id + "' is not a line");
        return {sys.pv(c.a), sys.pv(c.b)};
    };
    auto isLine = [&](const std::string& id) {
        const Curve* c = s.curve(id);
        return c && c->type == CurveType::Line;
    };
    auto isRound = [&](const std::string& id) {
        const Curve* c = s.curve(id);
        return c && (c->type == CurveType::Circle || c->type == CurveType::Arc);
    };
    auto centreOf = [&](const std::string& id) { return sys.pv(sys.curve(id).c); };
    // Characteristic length for scaling angle residuals.
    auto [bx, by] = s.bounds();
    const double scale = std::max(1.0, std::max(bx, by));

    // Arcs: start and end are at the same distance from the centre.
    for (const auto& c : s.curves) {
        if (c.type != CurveType::Arc) continue;
        const int o = sys.pv(c.c), a = sys.pv(c.a), b = sys.pv(c.b);
        eqs.push_back({"", {o, o + 1, a, a + 1, b, b + 1}, 1, [o, a, b](const Eigen::VectorXd& x, double* r) {
                           r[0] = std::hypot(x[a] - x[o], x[a + 1] - x[o + 1]) -
                                  std::hypot(x[b] - x[o], x[b + 1] - x[o + 1]);
                       }});
    }

    for (const auto& k : s.constraints) {
        const auto& R = k.refs;
        auto need = [&](std::size_t n) {
            if (R.size() != n)
                throw std::runtime_error("Constraint " + k.id + " (" + k.type + ") needs " + std::to_string(n) +
                                         " items");
        };
        const std::string& t = k.type;
        const double v = k.evaluated;

        if (t == "coincident" || t == "concentric") {
            need(2);
            const int p = t == "coincident" ? sys.pv(R[0]) : centreOf(R[0]);
            const int q = t == "coincident" ? sys.pv(R[1]) : centreOf(R[1]);
            eqs.push_back({k.id, {p, p + 1, q, q + 1}, 2, [p, q](const Eigen::VectorXd& x, double* r) {
                               r[0] = x[p] - x[q];
                               r[1] = x[p + 1] - x[q + 1];
                           }});
        } else if (t == "horizontal" || t == "vertical") {
            int p, q;
            if (R.size() == 1) {
                LineVars l = lineOf(R[0]);
                p = l.a, q = l.b;
            } else {
                need(2);
                p = sys.pv(R[0]), q = sys.pv(R[1]);
            }
            const int off = t == "horizontal" ? 1 : 0;
            eqs.push_back({k.id, {p + off, q + off}, 1,
                           [p, q, off](const Eigen::VectorXd& x, double* r) { r[0] = x[p + off] - x[q + off]; }});
        } else if (t == "parallel" || t == "perpendicular") {
            need(2);
            LineVars l1 = lineOf(R[0]), l2 = lineOf(R[1]);
            const bool par = t == "parallel";
            eqs.push_back({k.id, concat({l1.vars(), l2.vars()}), 1, [l1, l2, par](const Eigen::VectorXd& x, double* r) {
                               const double d1x = x[l1.b] - x[l1.a], d1y = x[l1.b + 1] - x[l1.a + 1];
                               const double d2x = x[l2.b] - x[l2.a], d2y = x[l2.b + 1] - x[l2.a + 1];
                               const double n2 = std::max(std::hypot(d2x, d2y), 1e-9);
                               r[0] = (par ? cross(d1x, d1y, d2x, d2y) : d1x * d2x + d1y * d2y) / n2;
                           }});
        } else if (t == "tangent") {
            need(2);
            if (isLine(R[0]) || isLine(R[1])) {
                const std::string& li = isLine(R[0]) ? R[0] : R[1];
                const std::string& ci = isLine(R[0]) ? R[1] : R[0];
                if (!isRound(ci)) throw std::runtime_error("Tangent needs a line and an arc or circle");
                LineVars l = lineOf(li);
                const int o = centreOf(ci);
                auto rad = sys.radius(sys.curve(ci));
                eqs.push_back({k.id, concat({l.vars(), {o, o + 1}, rad.vars()}), 1,
                               [l, o, rad](const Eigen::VectorXd& x, double* r) {
                                   const double dx = x[l.b] - x[l.a], dy = x[l.b + 1] - x[l.a + 1];
                                   const double n = std::max(std::hypot(dx, dy), 1e-9);
                                   const double dist = std::abs(cross(dx, dy, x[o] - x[l.a], x[o + 1] - x[l.a + 1])) / n;
                                   r[0] = dist - rad(x);
                               }});
            } else {
                if (!isRound(R[0]) || !isRound(R[1])) throw std::runtime_error("Tangent needs arcs or circles");
                const int o1 = centreOf(R[0]), o2 = centreOf(R[1]);
                auto r1 = sys.radius(sys.curve(R[0])), r2 = sys.radius(sys.curve(R[1]));
                // Inside or outside tangency, whichever is closer now.
                const double d0 = std::hypot(x0[o1] - x0[o2], x0[o1 + 1] - x0[o2 + 1]);
                const double a0 = r1(x0), b0 = r2(x0);
                const bool internal = std::abs(d0 - std::abs(a0 - b0)) < std::abs(d0 - (a0 + b0));
                const double sign = a0 >= b0 ? 1.0 : -1.0;
                eqs.push_back({k.id, concat({{o1, o1 + 1, o2, o2 + 1}, r1.vars(), r2.vars()}), 1,
                               [=](const Eigen::VectorXd& x, double* r) {
                                   const double d = std::hypot(x[o1] - x[o2], x[o1 + 1] - x[o2 + 1]);
                                   r[0] = internal ? d - sign * (r1(x) - r2(x)) : d - (r1(x) + r2(x));
                               }});
            }
        } else if (t == "equal") {
            need(2);
            if (isLine(R[0]) && isLine(R[1])) {
                LineVars l1 = lineOf(R[0]), l2 = lineOf(R[1]);
                eqs.push_back({k.id, concat({l1.vars(), l2.vars()}), 1, [l1, l2](const Eigen::VectorXd& x, double* r) {
                                   r[0] = std::hypot(x[l1.b] - x[l1.a], x[l1.b + 1] - x[l1.a + 1]) -
                                          std::hypot(x[l2.b] - x[l2.a], x[l2.b + 1] - x[l2.a + 1]);
                               }});
            } else if (isRound(R[0]) && isRound(R[1])) {
                auto r1 = sys.radius(sys.curve(R[0])), r2 = sys.radius(sys.curve(R[1]));
                eqs.push_back({k.id, concat({r1.vars(), r2.vars()}), 1,
                               [r1, r2](const Eigen::VectorXd& x, double* r) { r[0] = r1(x) - r2(x); }});
            } else {
                throw std::runtime_error("Equal needs two lines or two arcs/circles");
            }
        } else if (t == "fix") {
            need(1);
            const int p = sys.pv(R[0]);
            const double fx = k.x, fy = k.y;
            eqs.push_back({k.id, {p, p + 1}, 2, [p, fx, fy](const Eigen::VectorXd& x, double* r) {
                               r[0] = x[p] - fx;
                               r[1] = x[p + 1] - fy;
                           }});
        } else if (t == "midpoint") {
            need(2);
            const int p = sys.pv(R[0]);
            LineVars l = lineOf(R[1]);
            eqs.push_back({k.id, concat({{p, p + 1}, l.vars()}), 2, [p, l](const Eigen::VectorXd& x, double* r) {
                               r[0] = x[p] - 0.5 * (x[l.a] + x[l.b]);
                               r[1] = x[p + 1] - 0.5 * (x[l.a + 1] + x[l.b + 1]);
                           }});
        } else if (t == "pointOnCurve") {
            need(2);
            const int p = sys.pv(R[0]);
            if (isLine(R[1])) {
                LineVars l = lineOf(R[1]);
                eqs.push_back({k.id, concat({{p, p + 1}, l.vars()}), 1, [p, l](const Eigen::VectorXd& x, double* r) {
                                   const double dx = x[l.b] - x[l.a], dy = x[l.b + 1] - x[l.a + 1];
                                   r[0] = cross(dx, dy, x[p] - x[l.a], x[p + 1] - x[l.a + 1]) /
                                          std::max(std::hypot(dx, dy), 1e-9);
                               }});
            } else if (isRound(R[1])) {
                const int o = centreOf(R[1]);
                auto rad = sys.radius(sys.curve(R[1]));
                eqs.push_back({k.id, concat({{p, p + 1, o, o + 1}, rad.vars()}), 1,
                               [p, o, rad](const Eigen::VectorXd& x, double* r) {
                                   r[0] = std::hypot(x[p] - x[o], x[p + 1] - x[o + 1]) - rad(x);
                               }});
            } else {
                throw std::runtime_error("Point on curve works with lines, arcs and circles");
            }
        } else if (t == "symmetric") {
            need(3);
            const int p = sys.pv(R[0]), q = sys.pv(R[1]);
            LineVars l = lineOf(R[2]);
            eqs.push_back({k.id, concat({{p, p + 1, q, q + 1}, l.vars()}), 2, [p, q, l](const Eigen::VectorXd& x, double* r) {
                               const double dx = x[l.b] - x[l.a], dy = x[l.b + 1] - x[l.a + 1];
                               const double n = std::max(std::hypot(dx, dy), 1e-9);
                               const double mx = 0.5 * (x[p] + x[q]), my = 0.5 * (x[p + 1] + x[q + 1]);
                               r[0] = cross(dx, dy, mx - x[l.a], my - x[l.a + 1]) / n;
                               r[1] = ((x[q] - x[p]) * dx + (x[q + 1] - x[p + 1]) * dy) / n;
                           }});
        } else if (t == "distance") {
            need(2);
            if (s.point(R[0]) && s.point(R[1])) {
                const int p = sys.pv(R[0]), q = sys.pv(R[1]);
                eqs.push_back({k.id, {p, p + 1, q, q + 1}, 1, [p, q, v](const Eigen::VectorXd& x, double* r) {
                                   r[0] = std::hypot(x[p] - x[q], x[p + 1] - x[q + 1]) - v;
                               }});
            } else {
                const std::string& pi = s.point(R[0]) ? R[0] : R[1];
                const std::string& li = s.point(R[0]) ? R[1] : R[0];
                const int p = sys.pv(pi);
                LineVars l = lineOf(li);
                const double dx0 = x0[l.b] - x0[l.a], dy0 = x0[l.b + 1] - x0[l.a + 1];
                const double side = cross(dx0, dy0, x0[p] - x0[l.a], x0[p + 1] - x0[l.a + 1]) >= 0 ? 1.0 : -1.0;
                eqs.push_back({k.id, concat({{p, p + 1}, l.vars()}), 1, [p, l, v, side](const Eigen::VectorXd& x, double* r) {
                                   const double dx = x[l.b] - x[l.a], dy = x[l.b + 1] - x[l.a + 1];
                                   r[0] = side * cross(dx, dy, x[p] - x[l.a], x[p + 1] - x[l.a + 1]) /
                                              std::max(std::hypot(dx, dy), 1e-9) -
                                          v;
                               }});
            }
        } else if (t == "hdistance" || t == "vdistance") {
            need(2);
            const int off = t == "hdistance" ? 0 : 1;
            const int p = sys.pv(R[0]) + off, q = sys.pv(R[1]) + off;
            const double sign = x0[q] - x0[p] >= 0 ? 1.0 : -1.0;
            eqs.push_back({k.id, {p, q}, 1, [p, q, v, sign](const Eigen::VectorXd& x, double* r) {
                               r[0] = sign * (x[q] - x[p]) - v;
                           }});
        } else if (t == "length") {
            need(1);
            LineVars l = lineOf(R[0]);
            eqs.push_back({k.id, l.vars(), 1, [l, v](const Eigen::VectorXd& x, double* r) {
                               r[0] = std::hypot(x[l.b] - x[l.a], x[l.b + 1] - x[l.a + 1]) - v;
                           }});
        } else if (t == "radius" || t == "diameter") {
            need(1);
            if (!isRound(R[0])) throw std::runtime_error("Radius and diameter need an arc or a circle");
            auto rad = sys.radius(sys.curve(R[0]));
            const double f = t == "radius" ? 1.0 : 2.0;
            eqs.push_back({k.id, rad.vars(), 1, [rad, v, f](const Eigen::VectorXd& x, double* r) { r[0] = f * rad(x) - v; }});
        } else if (t == "angle") {
            need(2);
            LineVars l1 = lineOf(R[0]), l2 = lineOf(R[1]);
            eqs.push_back({k.id, concat({l1.vars(), l2.vars()}), 1, [l1, l2, v, scale](const Eigen::VectorXd& x, double* r) {
                               const double d1x = x[l1.b] - x[l1.a], d1y = x[l1.b + 1] - x[l1.a + 1];
                               const double d2x = x[l2.b] - x[l2.a], d2y = x[l2.b + 1] - x[l2.a + 1];
                               double a = std::atan2(cross(d1x, d1y, d2x, d2y), d1x * d2x + d1y * d2y);
                               // Unsigned angle between the lines' directions.
                               a = std::abs(a);
                               r[0] = (a - v) * scale * 0.1;
                           }});
        } else {
            throw std::runtime_error("Unknown constraint type '" + t + "'");
        }
    }
    return eqs;
}

int residualCount(const std::vector<Equation>& eqs) {
    int m = 0;
    for (const auto& e : eqs) m += e.count;
    return m;
}

Eigen::VectorXd residuals(const std::vector<Equation>& eqs, const Eigen::VectorXd& x, int m) {
    Eigen::VectorXd r(m);
    int row = 0;
    for (const auto& e : eqs) {
        e.f(x, r.data() + row);
        row += e.count;
    }
    return r;
}

Eigen::MatrixXd jacobian(const std::vector<Equation>& eqs, Eigen::VectorXd x, int m, int n) {
    Eigen::MatrixXd J = Eigen::MatrixXd::Zero(m, n);
    int row = 0;
    double plus[2], minus[2];
    for (const auto& e : eqs) {
        for (int v : e.vars) {
            const double old = x[v];
            const double h = 1e-7 * std::max(1.0, std::abs(old));
            x[v] = old + h;
            e.f(x, plus);
            x[v] = old - h;
            e.f(x, minus);
            x[v] = old;
            for (int k = 0; k < e.count; ++k) J(row + k, v) = (plus[k] - minus[k]) / (2 * h);
        }
        row += e.count;
    }
    return J;
}

// Levenberg-Marquardt. Returns the final residual norm.
double minimise(const std::vector<Equation>& eqs, Eigen::VectorXd& x, int maxIter, double tol, int& iterations) {
    const int n = static_cast<int>(x.size());
    const int m = residualCount(eqs);
    if (m == 0 || n == 0) return 0.0;
    Eigen::VectorXd r = residuals(eqs, x, m);
    double cost = r.squaredNorm();
    double lambda = 1e-3;
    for (iterations = 0; iterations < maxIter && std::sqrt(cost) > tol; ++iterations) {
        const Eigen::MatrixXd J = jacobian(eqs, x, m, n);
        const Eigen::MatrixXd JtJ = J.transpose() * J;
        const Eigen::VectorXd g = J.transpose() * r;
        bool improved = false;
        for (int tries = 0; tries < 12; ++tries) {
            Eigen::MatrixXd A = JtJ;
            A.diagonal().array() += lambda;
            const Eigen::VectorXd dx = A.ldlt().solve(-g);
            const Eigen::VectorXd xn = x + dx;
            const Eigen::VectorXd rn = residuals(eqs, xn, m);
            const double cn = rn.squaredNorm();
            if (std::isfinite(cn) && cn < cost) {
                x = xn;
                r = rn;
                cost = cn;
                lambda = std::max(lambda / 4, 1e-12);
                improved = true;
                break;
            }
            lambda *= 8;
        }
        if (!improved) break;
    }
    return std::sqrt(cost);
}

}  // namespace

void evaluateDimensions(Sketch& sketch, const ValueEvaluator& eval) {
    for (auto& k : sketch.constraints) {
        if (!k.isDimension()) continue;
        std::string error;
        auto v = eval(k, error);
        if (!v) throw std::runtime_error("Dimension " + k.id + " (" + k.value + "): " + error);
        if (k.type != "angle" && *v <= 0 && k.type != "hdistance" && k.type != "vdistance" && k.type != "distance")
            throw std::runtime_error("Dimension " + k.id + " must be positive");
        k.evaluated = *v;
    }
}

SolveResult solve(Sketch& sketch, const SolveOptions& options) {
    SolveResult res;
    System sys(sketch);
    Eigen::VectorXd x = sys.initial();
    const int n = sys.size();

    if (options.dragPoint) {
        // Pass 1: pull the dragged point towards the mouse, softly.
        std::vector<Equation> eqs = buildEquations(sys, x);
        const int p = sys.pv(*options.dragPoint);
        const double tx = options.dragX, ty = options.dragY;
        eqs.push_back({"", {p, p + 1}, 2, [p, tx, ty](const Eigen::VectorXd& v, double* r) {
                           r[0] = 0.05 * (v[p] - tx);
                           r[1] = 0.05 * (v[p + 1] - ty);
                       }});
        int it = 0;
        minimise(eqs, x, options.maxIterations, 0.0, it);
    }

    // Pass 2: satisfy the constraints exactly, moving as little as possible.
    std::vector<Equation> eqs = buildEquations(sys, x);
    res.residual = minimise(eqs, x, options.maxIterations, options.tolerance, res.iterations);
    res.converged = res.residual <= std::max(options.tolerance, 1e-7);
    const int m = residualCount(eqs);

    if (!res.converged) {
        const Eigen::VectorXd r = residuals(eqs, x, m);
        int row = 0;
        for (const auto& e : eqs) {
            double worst = 0;
            for (int k = 0; k < e.count; ++k) worst = std::max(worst, std::abs(r[row + k]));
            if (worst > 1e-6 && !e.constraint.empty()) res.failing.push_back(e.constraint);
            row += e.count;
        }
    }
    sys.writeBack(x);

    // Degrees of freedom from the null space of the Jacobian.
    if (n > 0) {
        Eigen::MatrixXd J = m > 0 ? jacobian(eqs, x, m, n) : Eigen::MatrixXd::Zero(1, n);
        Eigen::JacobiSVD<Eigen::MatrixXd> svd(J, Eigen::ComputeFullV);
        const auto& sv = svd.singularValues();
        const double maxSv = sv.size() ? sv[0] : 0.0;
        const double thresh = std::max(1e-9, 1e-8 * maxSv);
        int rank = 0;
        for (Eigen::Index i = 0; i < sv.size(); ++i)
            if (sv[i] > thresh) ++rank;
        res.degreesOfFreedom = n - rank;
        const Eigen::MatrixXd& V = svd.matrixV();
        for (int i = 0; i < n; ++i) {
            double w = 0;
            for (int k = rank; k < n; ++k) w += V(i, k) * V(i, k);
            if (w > 1e-8) res.freeItems.insert(sys.owners()[static_cast<std::size_t>(i)]);
        }
        // A curve is free when any of its points (or its radius) is.
        for (const auto& c : sketch.curves) {
            bool free = res.freeItems.count(c.id) != 0;
            for (const auto* id : {&c.a, &c.b, &c.c})
                if (!id->empty() && res.freeItems.count(*id)) free = true;
            for (const auto& p : c.pts)
                if (res.freeItems.count(p)) free = true;
            if (free) res.freeItems.insert(c.id);
        }
    }
    return res;
}

}  // namespace modeler::sketch
