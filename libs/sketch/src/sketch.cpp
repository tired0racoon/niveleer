// SPDX-License-Identifier: MIT
#include "modeler/sketch/sketch.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace modeler::sketch {

namespace {

const char* typeName(CurveType t) {
    switch (t) {
        case CurveType::Line: return "line";
        case CurveType::Circle: return "circle";
        case CurveType::Arc: return "arc";
        case CurveType::Spline: return "spline";
    }
    return "line";
}

CurveType typeFromName(const std::string& s) {
    if (s == "line") return CurveType::Line;
    if (s == "circle") return CurveType::Circle;
    if (s == "arc") return CurveType::Arc;
    if (s == "spline") return CurveType::Spline;
    throw std::runtime_error("Unknown sketch curve type '" + s + "'");
}

const char* prefixOf(CurveType t) {
    switch (t) {
        case CurveType::Line: return "l";
        case CurveType::Circle: return "c";
        case CurveType::Arc: return "a";
        case CurveType::Spline: return "s";
    }
    return "l";
}

// "l12" -> ("l", 12)
std::pair<std::string, int> splitId(const std::string& id) {
    std::size_t i = id.size();
    while (i > 0 && std::isdigit(static_cast<unsigned char>(id[i - 1]))) --i;
    if (i == id.size() || i == 0) return {id, 0};
    return {id.substr(0, i), std::stoi(id.substr(i))};
}

bool referencesAny(const Constraint& k, const std::set<std::string>& ids) {
    return std::any_of(k.refs.begin(), k.refs.end(), [&](const std::string& r) { return ids.count(r) != 0; });
}

}  // namespace

bool Constraint::isDimension() const {
    return type == "distance" || type == "hdistance" || type == "vdistance" || type == "length" ||
           type == "radius" || type == "diameter" || type == "angle";
}

Point* Sketch::point(const std::string& id) {
    auto it = std::find_if(points.begin(), points.end(), [&](const Point& p) { return p.id == id; });
    return it == points.end() ? nullptr : &*it;
}
const Point* Sketch::point(const std::string& id) const { return const_cast<Sketch*>(this)->point(id); }

Curve* Sketch::curve(const std::string& id) {
    auto it = std::find_if(curves.begin(), curves.end(), [&](const Curve& c) { return c.id == id; });
    return it == curves.end() ? nullptr : &*it;
}
const Curve* Sketch::curve(const std::string& id) const { return const_cast<Sketch*>(this)->curve(id); }

std::string Sketch::nextId(const char* prefix) {
    int& n = counters_[prefix];
    // Never reuse an id still present (e.g. after loading).
    auto used = [&](const std::string& id) {
        if (point(id) || curve(id)) return true;
        return std::any_of(constraints.begin(), constraints.end(), [&](const Constraint& k) { return k.id == id; });
    };
    std::string id;
    do id = prefix + std::to_string(++n);
    while (used(id));
    return id;
}

std::string Sketch::addPoint(double x, double y) {
    Point p{nextId("p"), x, y};
    points.push_back(p);
    return p.id;
}

std::string Sketch::addLine(const std::string& a, const std::string& b) {
    Curve c;
    c.id = nextId("l");
    c.type = CurveType::Line;
    c.a = a;
    c.b = b;
    curves.push_back(c);
    return c.id;
}

std::string Sketch::addCircle(const std::string& centre, double r) {
    Curve c;
    c.id = nextId("c");
    c.type = CurveType::Circle;
    c.c = centre;
    c.r = r;
    curves.push_back(c);
    return c.id;
}

std::string Sketch::addArc(const std::string& centre, const std::string& start, const std::string& end) {
    Curve c;
    c.id = nextId("a");
    c.type = CurveType::Arc;
    c.c = centre;
    c.a = start;
    c.b = end;
    curves.push_back(c);
    return c.id;
}

std::string Sketch::addSpline(const std::vector<std::string>& pts, bool closed) {
    Curve c;
    c.id = nextId("s");
    c.type = CurveType::Spline;
    c.pts = pts;
    c.closed = closed;
    curves.push_back(c);
    return c.id;
}

std::string Sketch::addConstraint(Constraint c) {
    c.id = nextId("k");
    constraints.push_back(c);
    return c.id;
}

void Sketch::remove(const std::string& id) {
    std::set<std::string> gone{id};
    if (const Curve* c = curve(id)) {
        (void)c;
        std::erase_if(curves, [&](const Curve& x) { return x.id == id; });
    } else if (point(id)) {
        // Curves built on the point go too.
        for (const auto& c : curves) {
            const bool uses = c.a == id || c.b == id || c.c == id ||
                              std::find(c.pts.begin(), c.pts.end(), id) != c.pts.end();
            if (uses) gone.insert(c.id);
        }
        std::erase_if(curves, [&](const Curve& x) { return gone.count(x.id) != 0; });
        std::erase_if(points, [&](const Point& p) { return p.id == id; });
    }
    std::erase_if(constraints, [&](const Constraint& k) { return referencesAny(k, gone); });
    removeOrphanPoints();
}

void Sketch::removeConstraint(const std::string& id) {
    std::erase_if(constraints, [&](const Constraint& k) { return k.id == id; });
}

void Sketch::removeOrphanPoints() {
    std::set<std::string> used;
    for (const auto& c : curves) {
        for (const auto* s : {&c.a, &c.b, &c.c})
            if (!s->empty()) used.insert(*s);
        used.insert(c.pts.begin(), c.pts.end());
    }
    std::set<std::string> orphans;
    for (const auto& p : points)
        if (!used.count(p.id)) orphans.insert(p.id);
    // A lone point the user placed (it has constraints) stays; points that only
    // belonged to deleted curves go with their constraints.
    for (const auto& k : constraints)
        for (const auto& r : k.refs)
            if (orphans.count(r) && k.type != "coincident") orphans.erase(r);
    std::erase_if(points, [&](const Point& p) { return orphans.count(p.id) != 0; });
    std::erase_if(constraints, [&](const Constraint& k) { return referencesAny(k, orphans); });
}

double Sketch::radiusOf(const Curve& c) const {
    if (c.type == CurveType::Circle) return c.r;
    if (c.type == CurveType::Arc) {
        const Point* o = point(c.c);
        const Point* a = point(c.a);
        if (o && a) return std::hypot(a->x - o->x, a->y - o->y);
    }
    return 0;
}

std::pair<double, double> Sketch::bounds() const {
    double x = 0, y = 0;
    for (const auto& p : points) {
        x = std::max(x, std::abs(p.x));
        y = std::max(y, std::abs(p.y));
    }
    for (const auto& c : curves)
        if (c.type == CurveType::Circle)
            if (const Point* o = point(c.c)) {
                x = std::max(x, std::abs(o->x) + c.r);
                y = std::max(y, std::abs(o->y) + c.r);
            }
    return {x, y};
}

Json Sketch::toJson() const {
    Json jp = Json::array(), jc = Json::array(), jk = Json::array();
    for (const auto& p : points) jp.push_back({{"id", p.id}, {"x", p.x}, {"y", p.y}});
    for (const auto& c : curves) {
        Json j = {{"id", c.id}, {"type", typeName(c.type)}};
        switch (c.type) {
            case CurveType::Line: j["a"] = c.a, j["b"] = c.b; break;
            case CurveType::Circle: j["c"] = c.c, j["r"] = c.r; break;
            case CurveType::Arc: j["c"] = c.c, j["a"] = c.a, j["b"] = c.b; break;
            case CurveType::Spline:
                j["pts"] = c.pts;
                if (c.closed) j["closed"] = true;
                break;
        }
        if (c.construction) j["construction"] = true;
        jc.push_back(std::move(j));
    }
    for (const auto& k : constraints) {
        Json j = {{"id", k.id}, {"type", k.type}, {"refs", k.refs}};
        if (k.isDimension()) j["value"] = k.value;
        if (k.type == "fix") j["x"] = k.x, j["y"] = k.y;
        jk.push_back(std::move(j));
    }
    return {{"points", jp}, {"curves", jc}, {"constraints", jk}};
}

Sketch Sketch::fromJson(const Json& j) {
    Sketch s;
    try {
        for (const auto& p : j.value("points", Json::array()))
            s.points.push_back({p.at("id").get<std::string>(), p.at("x").get<double>(), p.at("y").get<double>()});
        for (const auto& jc : j.value("curves", Json::array())) {
            Curve c;
            c.id = jc.at("id").get<std::string>();
            c.type = typeFromName(jc.at("type").get<std::string>());
            c.a = jc.value("a", std::string());
            c.b = jc.value("b", std::string());
            c.c = jc.value("c", std::string());
            c.r = jc.value("r", 0.0);
            if (jc.contains("pts")) c.pts = jc["pts"].get<std::vector<std::string>>();
            c.closed = jc.value("closed", false);
            c.construction = jc.value("construction", false);
            s.curves.push_back(std::move(c));
        }
        for (const auto& jk : j.value("constraints", Json::array())) {
            Constraint k;
            k.id = jk.at("id").get<std::string>();
            k.type = jk.at("type").get<std::string>();
            k.refs = jk.value("refs", std::vector<std::string>{});
            if (jk.contains("value")) {
                const Json& v = jk["value"];
                k.value = v.is_string() ? v.get<std::string>() : v.dump();
            }
            k.x = jk.value("x", 0.0);
            k.y = jk.value("y", 0.0);
            s.constraints.push_back(std::move(k));
        }
    } catch (const Json::exception& e) {
        throw std::runtime_error(std::string("Malformed sketch: ") + e.what());
    }
    // Validate references.
    auto needPoint = [&](const std::string& id, const std::string& owner) {
        if (!s.point(id)) throw std::runtime_error("Sketch curve " + owner + " uses a missing point '" + id + "'");
    };
    for (const auto& c : s.curves) {
        switch (c.type) {
            case CurveType::Line: needPoint(c.a, c.id), needPoint(c.b, c.id); break;
            case CurveType::Circle: needPoint(c.c, c.id); break;
            case CurveType::Arc: needPoint(c.c, c.id), needPoint(c.a, c.id), needPoint(c.b, c.id); break;
            case CurveType::Spline:
                if (c.pts.size() < 2) throw std::runtime_error("Spline " + c.id + " needs at least two points");
                for (const auto& p : c.pts) needPoint(p, c.id);
                break;
        }
    }
    for (const auto& k : s.constraints)
        for (const auto& r : k.refs)
            if (!s.point(r) && !s.curve(r))
                throw std::runtime_error("Constraint " + k.id + " references a missing item '" + r + "'");
    // Continue numbering after the highest ids.
    auto bump = [&](const std::string& id) {
        auto [prefix, n] = splitId(id);
        int& c = s.counters_[prefix];
        c = std::max(c, n);
    };
    for (const auto& p : s.points) bump(p.id);
    for (const auto& c : s.curves) bump(c.id);
    for (const auto& k : s.constraints) bump(k.id);
    (void)prefixOf;
    return s;
}

}  // namespace modeler::sketch
