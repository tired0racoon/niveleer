// Sketch editing: trim, extend, offset and projection of 3D edges.
// SPDX-License-Identifier: MIT
#include "modeler/sketch/sketch.h"

#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <TopExp_Explorer.hxx>
#include <BRep_Tool.hxx>
#include <TopoDS.hxx>
#include <set>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace modeler;
using Catch::Approx;

namespace {

double lineLength(const sketch::Sketch& s, const std::string& id) {
    const auto* c = s.curve(id);
    const auto* a = s.point(c->a);
    const auto* b = s.point(c->b);
    return std::hypot(b->x - a->x, b->y - a->y);
}

}  // namespace

TEST_CASE("Trim and extend lines, circles and arcs", "[sketch][edit]") {
    sketch::Sketch s;
    // A cross: horizontal line through a vertical one.
    const auto h = s.addLine(s.addPoint(-10, 0), s.addPoint(10, 0));
    const auto v = s.addLine(s.addPoint(0, -10), s.addPoint(0, 10));

    // Clicking the right half of h removes it up to the crossing.
    REQUIRE(sketch::trimCurve(s, h, 6, 0));
    CHECK(lineLength(s, h) == Approx(10));
    CHECK(s.point(s.curve(h)->b)->x == Approx(0).margin(1e-9));

    // A line with nothing crossing it goes entirely.
    const auto lone = s.addLine(s.addPoint(20, 20), s.addPoint(30, 20));
    REQUIRE(sketch::trimCurve(s, lone, 25, 20));
    CHECK(s.curve(lone) == nullptr);

    // Middle piece: a line crossed twice is split in two.
    const auto v2 = s.addLine(s.addPoint(-5, -10), s.addPoint(-5, 10));
    (void)v2;
    const auto h2 = s.addLine(s.addPoint(-20, 5), s.addPoint(10, 5));
    const size_t before = s.curves.size();
    REQUIRE(sketch::trimCurve(s, h2, -2, 5));
    CHECK(s.curves.size() == before + 1);
    CHECK(lineLength(s, h2) == Approx(15));

    // Circle cut by the vertical line x = 0 becomes an arc on the far side.
    const auto c = s.addCircle(s.addPoint(0, -30), 5);
    const auto cut = s.addLine(s.addPoint(0, -40), s.addPoint(0, -20));
    (void)cut;
    REQUIRE(sketch::trimCurve(s, c, 4, -30));  // remove the right half
    REQUIRE(s.curve(c)->type == sketch::CurveType::Arc);
    CHECK(s.radiusOf(*s.curve(c)) == Approx(5));
    // The remaining arc runs CCW from the top to the bottom through x < 0.
    CHECK(s.point(s.curve(c)->a)->y == Approx(-25));
    CHECK(s.point(s.curve(c)->b)->y == Approx(-35));

    // Extend: a short line reaches the vertical line v.
    const auto e = s.addLine(s.addPoint(-50, -3), s.addPoint(-20, -3));
    REQUIRE(sketch::extendCurve(s, e, -21, -3));
    CHECK(s.point(s.curve(e)->b)->x == Approx(-5));  // v2 at x = -5
    // Nothing beyond the left end.
    CHECK_FALSE(sketch::extendCurve(s, e, -49, -3));
}

TEST_CASE("Extend an arc and offset a closed chain", "[sketch][edit]") {
    sketch::Sketch s;
    // Quarter arc of radius 10 (from +x to +y) extends to the line y = -2... no:
    // to the vertical line x = -6 going CCW.
    const auto o = s.addPoint(0, 0);
    const auto arc = s.addArc(o, s.addPoint(10, 0), s.addPoint(0, 10));
    s.addLine(s.addPoint(-6, -20), s.addPoint(-6, 20));
    REQUIRE(sketch::extendCurve(s, arc, 1, 10));
    const auto* end = s.point(s.curve(arc)->b);
    CHECK(end->x == Approx(-6));
    CHECK(end->y == Approx(8));

    // Offset a 20x10 rectangle outwards by 2: a 24x14 rectangle, closed.
    sketch::Sketch r;
    const auto p1 = r.addPoint(0, 0), p2 = r.addPoint(20, 0), p3 = r.addPoint(20, 10), p4 = r.addPoint(0, 10);
    std::vector<std::string> ids = {r.addLine(p1, p2), r.addLine(p2, p3), r.addLine(p3, p4), r.addLine(p4, p1)};
    const auto out = sketch::offsetCurves(r, ids, 2);
    REQUIRE(out.size() == 4);
    double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;
    std::set<std::string> ends;
    for (const auto& id : out) {
        for (const auto& pid : {r.curve(id)->a, r.curve(id)->b}) {
            const auto* p = r.point(pid);
            minX = std::min(minX, p->x); maxX = std::max(maxX, p->x);
            minY = std::min(minY, p->y); maxY = std::max(maxY, p->y);
            ends.insert(pid);
        }
    }
    CHECK(ends.size() == 4);  // corners are shared
    CHECK(minX == Approx(-2));
    CHECK(maxX == Approx(22));
    CHECK(minY == Approx(-2));
    CHECK(maxY == Approx(12));
    const auto sh = sketch::buildShapes(r, kernel::Frame{});
    CHECK(sh.profiles.size() == 2);  // ring between the rectangles + inner one

    // Circles offset outwards grow.
    sketch::Sketch cs;
    const auto circ = cs.addCircle(cs.addPoint(0, 0), 5);
    const auto co = sketch::offsetCurves(cs, {circ}, 1.5);
    REQUIRE(co.size() == 1);
    CHECK(cs.curve(co[0])->r == Approx(6.5));
}

TEST_CASE("Project body edges into a sketch", "[sketch][edit]") {
    // Box 10x20x5 and a cylinder r=3 standing on it.
    const TopoDS_Shape box = BRepPrimAPI_MakeBox(10, 20, 5).Shape();
    kernel::Frame top;
    top.origin = {0, 0, 5};
    sketch::Sketch s;
    // The top face: 4 lines, joined at the corners.
    TopoDS_Shape topFace;
    for (TopExp_Explorer ex(box, TopAbs_FACE); ex.More(); ex.Next()) {
        // the face at z = 5 has all vertices at z = 5
        bool allTop = true;
        for (TopExp_Explorer vx(ex.Current(), TopAbs_VERTEX); vx.More(); vx.Next())
            allTop = allTop && std::abs(BRep_Tool::Pnt(TopoDS::Vertex(vx.Current())).Z() - 5) < 1e-9;
        if (allTop) topFace = ex.Current();
    }
    REQUIRE_FALSE(topFace.IsNull());
    const auto ids = sketch::projectShape(s, top, topFace, false);
    CHECK(ids.size() == 4);
    CHECK(s.points.size() == 4);
    CHECK(sketch::buildShapes(s, top).profiles.size() == 1);

    // The whole box seen from the top: vertical edges vanish (points), the
    // bottom edges coincide with the top ones (still separate curves).
    sketch::Sketch s2;
    const auto all = sketch::projectShape(s2, top, box, true);
    CHECK(all.size() == 8);
    CHECK(s2.curve(all[0])->construction);

    // A cylinder's circular edges become circles.
    const TopoDS_Shape cyl = BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(5, 5, 0), gp_Dir(0, 0, 1)), 3, 4).Shape();
    sketch::Sketch s3;
    const auto cids = sketch::projectShape(s3, top, cyl, false);
    int circles = 0;
    for (const auto& id : cids)
        if (s3.curve(id)->type == sketch::CurveType::Circle) {
            ++circles;
            CHECK(s3.curve(id)->r == Approx(3));
        }
    CHECK(circles == 2);
}

TEST_CASE("Trim splines at the curves crossing them", "[sketch][edit]") {
    sketch::Sketch s;
    std::vector<std::string> pts;
    for (auto [x, y] : std::vector<std::pair<double, double>>{{-10, 0}, {-5, 5}, {0, 0}, {5, -5}, {10, 0}})
        pts.push_back(s.addPoint(x, y));
    const auto sp = s.addSpline(pts);
    s.addLine(s.addPoint(-2, -10), s.addPoint(-2, 10));
    s.addLine(s.addPoint(3, -10), s.addPoint(3, 10));

    // Click between the two lines: the middle goes, two splines stay.
    REQUIRE(sketch::trimCurve(s, sp, 0, 0));
    CHECK(s.curve(sp) == nullptr);
    std::vector<const sketch::Curve*> splines;
    for (const auto& c : s.curves)
        if (c.type == sketch::CurveType::Spline) splines.push_back(&c);
    REQUIRE(splines.size() == 2);
    // One keeps the original start, the other the original end; the cut ends
    // sit on the lines.
    const sketch::Curve* left = s.point(splines[0]->pts.front())->x < -9 ? splines[0] : splines[1];
    const sketch::Curve* right = left == splines[0] ? splines[1] : splines[0];
    CHECK(left->pts.front() == pts.front());
    CHECK(s.point(left->pts.back())->x == Approx(-2).margin(1e-6));
    CHECK(right->pts.back() == pts.back());
    CHECK(s.point(right->pts.front())->x == Approx(3).margin(1e-6));
    // The pieces still form shapes (no degenerate curves).
    const auto sh = sketch::buildShapes(s, kernel::Frame{});
    CHECK(sh.edges.size() == s.curves.size());

    // Clicking the end piece of the right spline shortens it to the line.
    const std::string rid = right->id;
    sketch::Sketch s2 = s;
    REQUIRE(sketch::trimCurve(s2, rid, 9, 0));
    // Nothing crosses it beyond x = 3 except its own start: it goes entirely.
    CHECK(s2.curve(rid) == nullptr);
}
