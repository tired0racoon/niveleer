// Arrangement by no-fit polygons.
//
// Every footprint is described by its support values in K fixed directions
// (the distance of its farthest point along each direction). With those, the
// region where one part's centre may not go because of another part (their
// no-fit polygon, grown by the spacing) is again K half-planes, the region
// where a part's centre keeps it on the bed (its inner-fit polygon) is a few
// half-planes, and a quarter turn is a shift of the support values by K/4.
// Using K directions encloses each footprint in a K-gon, so the result is
// slightly conservative (by at most 1 - cos(pi/K) = 0.5 % of a part's size).
//
// Candidate positions are the corners of these polygons and the crossings of
// their edges; the best free candidate wins: the lowest top edge, then the
// lowest right edge on a rectangular bed (bottom-left fill), the closest to the
// centre on a round one.
// SPDX-License-Identifier: MIT
#include "modeler/print/arrange.h"

#include "util.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>

namespace modeler::print {

namespace {

constexpr int K = 32;  // a multiple of 4, so quarter turns are index shifts
constexpr double kEps = 1e-7;
using Support = std::array<double, K>;

const std::array<Vec2, K>& directions() {
    static const std::array<Vec2, K> dirs = [] {
        std::array<Vec2, K> d{};
        for (int k = 0; k < K; ++k) {
            // Exact axes, so rectangular beds and boxes are represented exactly.
            if (k % (K / 4) == 0) {
                constexpr Vec2 axes[4] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
                d[static_cast<std::size_t>(k)] = axes[k / (K / 4)];
                continue;
            }
            const double a = 2 * std::numbers::pi * k / K;
            d[static_cast<std::size_t>(k)] = {std::cos(a), std::sin(a)};
        }
        return d;
    }();
    return dirs;
}

double dotv(const Vec2& a, const Vec2& b) { return a.x * b.x + a.y * b.y; }

Support supportOf(const std::vector<Vec2>& pts) {
    Support h;
    const auto& dirs = directions();
    for (int k = 0; k < K; ++k) {
        double m = -std::numeric_limits<double>::max();
        for (const auto& p : pts) m = std::max(m, dotv(p, dirs[static_cast<std::size_t>(k)]));
        h[static_cast<std::size_t>(k)] = pts.empty() ? 0 : m;
    }
    return h;
}

// Support of the footprint turned by q quarter turns counter-clockwise.
Support turned(const Support& h, int q) {
    Support r;
    const int shift = (q % 4) * (K / 4);
    for (int k = 0; k < K; ++k) r[static_cast<std::size_t>(k)] = h[static_cast<std::size_t>((k - shift + K) % K)];
    return r;
}

struct HalfPlane {
    Vec2 n;    // unit normal
    double b;  // n . p <= b
};

// Convex polygon {p : n_i . p <= b_i}, clipped from a large square.
std::vector<Vec2> polygonOf(const std::vector<HalfPlane>& planes, double extent) {
    std::vector<Vec2> poly{{-extent, -extent}, {extent, -extent}, {extent, extent}, {-extent, extent}};
    for (const auto& h : planes) {
        std::vector<Vec2> out;
        const std::size_t n = poly.size();
        for (std::size_t i = 0; i < n; ++i) {
            const Vec2& a = poly[i];
            const Vec2& b = poly[(i + 1) % n];
            const double da = dotv(h.n, a) - h.b, db = dotv(h.n, b) - h.b;
            if (da <= 0) out.push_back(a);
            if ((da < 0 && db > 0) || (da > 0 && db < 0)) {
                const double t = da / (da - db);
                out.push_back({a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)});
            }
        }
        poly = std::move(out);
        if (poly.empty()) break;
    }
    return poly;
}

struct Region {
    std::vector<HalfPlane> planes;
    std::vector<Vec2> polygon;
    double minX = 0, minY = 0, maxX = 0, maxY = 0;
    void finish(double extent) {
        polygon = polygonOf(planes, extent);
        minX = minY = std::numeric_limits<double>::max();
        maxX = maxY = -minX;
        for (const auto& p : polygon) {
            minX = std::min(minX, p.x);
            maxX = std::max(maxX, p.x);
            minY = std::min(minY, p.y);
            maxY = std::max(maxY, p.y);
        }
    }
    bool strictlyInside(const Vec2& p) const {
        if (p.x <= minX + kEps || p.x >= maxX - kEps || p.y <= minY + kEps || p.y >= maxY - kEps) return false;
        for (const auto& h : planes)
            if (dotv(h.n, p) >= h.b - kEps) return false;
        return true;
    }
    bool contains(const Vec2& p) const {
        for (const auto& h : planes)
            if (dotv(h.n, p) > h.b + kEps) return false;
        return true;
    }
};

struct Placed {
    Support h;  // already turned
    Vec2 position;
    std::vector<Vec2> hull;  // exact, placed
};

struct Bed {
    PrinterProfile printer;
    double margin = 0;
    double extent = 1;
    bool round() const { return printer.bedShape == BedShape::Circular; }
    Vec2 centre() const { return {printer.bedX / 2, printer.bedY / 2}; }
};

// Where the centre of a part with support h may go to stay on the bed.
Region innerFit(const Bed& bed, const Support& h) {
    Region r;
    const auto& dirs = directions();
    if (bed.round()) {
        const double radius = bed.printer.bedX / 2 - bed.margin;
        const double apothem = radius * std::cos(std::numbers::pi / K);
        const Vec2 c = bed.centre();
        for (int k = 0; k < K; ++k) {
            const Vec2 n = dirs[static_cast<std::size_t>(k)];
            r.planes.push_back({n, apothem - h[static_cast<std::size_t>(k)] + dotv(n, c)});
        }
    } else {
        const double W = bed.printer.bedX, D = bed.printer.bedY, m = bed.margin;
        r.planes.push_back({{1, 0}, W - m - h[0]});
        r.planes.push_back({{0, 1}, D - m - h[K / 4]});
        r.planes.push_back({{-1, 0}, -(m + h[K / 2])});
        r.planes.push_back({{0, -1}, -(m + h[3 * K / 4])});
    }
    r.finish(bed.extent);
    return r;
}

// Where the centre of a part with support hq may not go because of `other`.
Region noFit(const Placed& other, const Support& hq, double spacing, double extent) {
    Region r;
    const auto& dirs = directions();
    for (int k = 0; k < K; ++k) {
        const Vec2 n = dirs[static_cast<std::size_t>(k)];
        const double b = other.h[static_cast<std::size_t>(k)] + hq[static_cast<std::size_t>((k + K / 2) % K)] + spacing +
                         dotv(n, other.position);
        r.planes.push_back({n, b});
    }
    r.finish(extent);
    return r;
}

bool segmentsCross(const Vec2& a, const Vec2& b, const Vec2& c, const Vec2& d, Vec2& out) {
    const double rx = b.x - a.x, ry = b.y - a.y, sx = d.x - c.x, sy = d.y - c.y;
    const double den = rx * sy - ry * sx;
    if (std::abs(den) < 1e-14) return false;
    const double t = ((c.x - a.x) * sy - (c.y - a.y) * sx) / den;
    const double u = ((c.x - a.x) * ry - (c.y - a.y) * rx) / den;
    if (t < -1e-9 || t > 1 + 1e-9 || u < -1e-9 || u > 1 + 1e-9) return false;
    out = {a.x + t * rx, a.y + t * ry};
    return true;
}

struct Choice {
    Vec2 position;
    int turns = 0;
    double key1 = 0, key2 = 0;
};

bool better(const Choice& a, const Choice& b) {
    if (a.key1 < b.key1 - 1e-6) return true;
    if (a.key1 > b.key1 + 1e-6) return false;
    if (a.key2 < b.key2 - 1e-6) return true;
    if (a.key2 > b.key2 + 1e-6) return false;
    return a.turns < b.turns;
}

// The best free position for a part with support h on a plate.
std::optional<Choice> bestPosition(const Bed& bed, const std::vector<Placed>& plate, const Support& h, int turns,
                                   double spacing) {
    const Region fit = innerFit(bed, h);
    if (fit.polygon.empty()) return std::nullopt;
    std::vector<Region> blocked;
    blocked.reserve(plate.size());
    for (const auto& p : plate) {
        Region r = noFit(p, h, spacing, bed.extent);
        // Only no-fit polygons that reach the inner-fit region matter.
        if (r.maxX < fit.minX - kEps || r.minX > fit.maxX + kEps || r.maxY < fit.minY - kEps || r.minY > fit.maxY + kEps)
            continue;
        blocked.push_back(std::move(r));
    }

    std::vector<Vec2> cands = fit.polygon;
    if (bed.round()) cands.push_back(bed.centre());
    auto edgesOf = [](const std::vector<Vec2>& poly, auto&& fn) {
        for (std::size_t i = 0, n = poly.size(); i < n; ++i) fn(poly[i], poly[(i + 1) % n]);
    };
    for (std::size_t i = 0; i < blocked.size(); ++i) {
        const Region& a = blocked[i];
        for (const auto& v : a.polygon) cands.push_back(v);
        Vec2 x;
        edgesOf(a.polygon, [&](const Vec2& p, const Vec2& q) {
            edgesOf(fit.polygon, [&](const Vec2& r, const Vec2& s) {
                if (segmentsCross(p, q, r, s, x)) cands.push_back(x);
            });
        });
        for (std::size_t j = i + 1; j < blocked.size(); ++j) {
            const Region& b = blocked[j];
            if (a.maxX < b.minX || b.maxX < a.minX || a.maxY < b.minY || b.maxY < a.minY) continue;
            edgesOf(a.polygon, [&](const Vec2& p, const Vec2& q) {
                edgesOf(b.polygon, [&](const Vec2& r, const Vec2& s) {
                    if (segmentsCross(p, q, r, s, x)) cands.push_back(x);
                });
            });
        }
    }

    std::vector<Choice> choices;
    choices.reserve(cands.size());
    const Vec2 c = bed.centre();
    for (const auto& p : cands) {
        Choice ch{p, turns, 0, 0};
        if (bed.round()) {
            ch.key1 = std::hypot(p.x - c.x, p.y - c.y);
            ch.key2 = p.y;
        } else {
            ch.key1 = p.y + h[K / 4];  // top edge
            ch.key2 = p.x + h[0];      // right edge
        }
        choices.push_back(ch);
    }
    std::stable_sort(choices.begin(), choices.end(), better);
    for (const auto& ch : choices) {
        if (!fit.contains(ch.position)) continue;
        bool free = true;
        for (const auto& b : blocked)
            if (b.strictlyInside(ch.position)) {
                free = false;
                break;
            }
        if (free) return ch;
    }
    return std::nullopt;
}

}  // namespace

std::vector<Vec2> rotateFootprint(const std::vector<Vec2>& footprint, double degrees) {
    const Matrix4 r = rotationZMatrix(degrees);
    std::vector<Vec2> out;
    out.reserve(footprint.size());
    for (const auto& p : footprint) {
        const Vec3 q = transformPoint(r, {p.x, p.y, 0});
        out.push_back({q.x, q.y});
    }
    const double q = degrees / 90.0;
    if (std::abs(q - std::round(q)) < 1e-12) return out;  // still a CCW hull
    return convexHull(std::move(out));
}

std::vector<Vec2> placeFootprint(const std::vector<Vec2>& footprint, const Vec2& position) {
    std::vector<Vec2> out;
    out.reserve(footprint.size());
    for (const auto& p : footprint) out.push_back({p.x + position.x, p.y + position.y});
    return out;
}

std::vector<Vec2> centredFootprint(const Mesh& mesh, Vec2* centre) {
    std::vector<Vec2> hull = meshFootprint(mesh);
    Vec2 c{0, 0};
    if (!hull.empty()) {
        double x0 = hull[0].x, x1 = x0, y0 = hull[0].y, y1 = y0;
        for (const auto& p : hull) {
            x0 = std::min(x0, p.x);
            x1 = std::max(x1, p.x);
            y0 = std::min(y0, p.y);
            y1 = std::max(y1, p.y);
        }
        c = {(x0 + x1) / 2, (y0 + y1) / 2};
        for (auto& p : hull) p = {p.x - c.x, p.y - c.y};
    }
    if (centre) *centre = c;
    return hull;
}

bool insideBed(const std::vector<Vec2>& placed, const PrinterProfile& printer, double margin) {
    constexpr double tol = 1e-6;
    for (const auto& p : placed) {
        if (printer.bedShape == BedShape::Circular) {
            const double r = printer.bedX / 2;
            if (std::hypot(p.x - r, p.y - r) > r - margin + tol) return false;
        } else if (p.x < margin - tol || p.y < margin - tol || p.x > printer.bedX - margin + tol ||
                   p.y > printer.bedY - margin + tol) {
            return false;
        }
    }
    return true;
}

bool largerThanBed(const std::vector<Vec2>& footprint, const PrinterProfile& printer, double margin) {
    Bed bed{printer, margin, 10 * std::max({printer.bedX, printer.bedY, 1.0})};
    const Support h = supportOf(footprint);
    for (int q = 0; q < 4; ++q)
        if (!innerFit(bed, turned(h, q)).polygon.empty()) return false;
    return true;
}

ArrangeResult arrange(const std::vector<ArrangeItem>& items, const PrinterProfile& printer, const ArrangeOptions& options) {
    ArrangeResult result;
    result.items.resize(items.size());
    Bed bed{printer, std::max(0.0, options.margin), 0};
    bed.extent = 10 * std::max({printer.bedX, printer.bedY, 1.0});
    const double spacing = std::max(0.0, options.spacing);
    const int maxPlates = std::max(1, printer.maxPlates);

    std::vector<std::vector<Placed>> plates;
    std::vector<bool> plateHasFixed;
    auto ensurePlate = [&](int index) {
        while (static_cast<int>(plates.size()) <= index) {
            plates.emplace_back();
            plateHasFixed.push_back(false);
        }
    };
    for (int i = 0; i < std::max(0, options.firstPlate); ++i) ensurePlate(i);

    // Fixed items first: they are obstacles.
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& it = items[i];
        auto& out = result.items[i];
        out.id = it.id;
        if (!it.fixed) continue;
        const int plate = std::max(0, it.plate);
        ensurePlate(plate);
        plates[static_cast<std::size_t>(plate)].push_back(
            {supportOf(it.footprint), it.position, placeFootprint(it.footprint, it.position)});
        plateHasFixed[static_cast<std::size_t>(plate)] = true;
        out.placed = true;
        out.plate = plate;
        out.position = it.position;
    }

    // Then the others, largest first; ties by id so the result is stable.
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < items.size(); ++i)
        if (!items[i].fixed) order.push_back(i);
    std::vector<double> area(items.size(), 0);
    for (std::size_t i : order) area[i] = std::abs(polygonArea(items[i].footprint));
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        if (std::abs(area[a] - area[b]) > 1e-9 * std::max(1.0, area[a])) return area[a] > area[b];
        return util::naturalLess(items[a].id, items[b].id);
    });

    const int firstPlate = std::max(0, options.firstPlate);
    for (std::size_t idx : order) {
        const auto& it = items[idx];
        auto& out = result.items[idx];
        const Support h0 = supportOf(it.footprint);
        const int turnsAllowed = options.allowRotation && it.allowRotation ? 4 : 1;

        auto tryPlate = [&](const std::vector<Placed>& plate) {
            std::optional<Choice> best;
            for (int q = 0; q < turnsAllowed; ++q) {
                auto c = bestPosition(bed, plate, turned(h0, q), q, spacing);
                if (c && (!best || better(*c, *best))) best = c;
            }
            return best;
        };

        // Too large for an empty plate in every turn?
        bool fitsEmpty = false;
        for (int q = 0; q < turnsAllowed && !fitsEmpty; ++q) fitsEmpty = !innerFit(bed, turned(h0, q)).polygon.empty();
        if (!fitsEmpty) {
            out.reason = "larger than the bed";
            result.notPlaced.push_back(it.id);
            continue;
        }

        bool done = false;
        for (int p = firstPlate; !done; ++p) {
            if (p >= static_cast<int>(plates.size())) {
                if (p >= maxPlates) break;
                ensurePlate(p);
            }
            if (auto c = tryPlate(plates[static_cast<std::size_t>(p)])) {
                const Support h = turned(h0, c->turns);
                const auto hull = rotateFootprint(it.footprint, 90.0 * c->turns);
                plates[static_cast<std::size_t>(p)].push_back({h, c->position, placeFootprint(hull, c->position)});
                out.placed = true;
                out.plate = p;
                out.position = c->position;
                out.rotation = 90.0 * c->turns;
                done = true;
            }
        }
        if (!done) {
            out.reason = "no room on " + std::to_string(maxPlates) + (maxPlates == 1 ? " plate" : " plates");
            result.notPlaced.push_back(it.id);
        }
    }

    // Centre the parts on each rectangular plate that has no fixed parts.
    if (options.centerOnPlate && !bed.round())
        for (std::size_t p = 0; p < plates.size(); ++p) {
            if (plateHasFixed[p] || plates[p].empty()) continue;
            double x0 = std::numeric_limits<double>::max(), y0 = x0, x1 = -x0, y1 = -x0;
            for (const auto& pl : plates[p])
                for (const auto& v : pl.hull) {
                    x0 = std::min(x0, v.x);
                    x1 = std::max(x1, v.x);
                    y0 = std::min(y0, v.y);
                    y1 = std::max(y1, v.y);
                }
            const double dx = printer.bedX / 2 - (x0 + x1) / 2, dy = printer.bedY / 2 - (y0 + y1) / 2;
            for (auto& item : result.items)
                if (item.placed && item.plate == static_cast<int>(p)) {
                    const auto src = std::find_if(items.begin(), items.end(), [&](const ArrangeItem& a) { return a.id == item.id; });
                    if (src != items.end() && src->fixed) continue;
                    item.position = {item.position.x + dx, item.position.y + dy};
                }
        }

    for (const auto& item : result.items)
        if (item.placed) result.plateCount = std::max(result.plateCount, item.plate + 1);
    return result;
}

}  // namespace modeler::print
