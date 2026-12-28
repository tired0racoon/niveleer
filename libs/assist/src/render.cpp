// Pictures of a model drawn in software, so an assistant can look at what it
// built without a GPU or a window: shaded faces, edges, sketch curves, body
// labels and an axis triad, from a standard view or four at once.
// SPDX-License-Identifier: MIT
#include "detail.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepLib_ToolTriangulatedShape.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_TangentialDeflection.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>
#include <stdexcept>

namespace modeler::assist {

namespace {

struct V3 {
    double x = 0, y = 0, z = 0;
};
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 norm(V3 a) {
    const double l = std::sqrt(dot(a, a));
    return l > 1e-15 ? a * (1.0 / l) : V3{0, 0, 1};
}

using RGB = std::array<double, 3>;  // 0..255

// ----- What gets drawn, in world space -----

struct Tri {
    V3 p[3], n[3];
    int body = 0;
    bool hot = false, painted = false;
    RGB paint{};
};
struct Polyline {
    std::vector<V3> pts;
    RGB color;
    double width = 1;  // final pixels
    bool hot = false;
};
struct Label {
    V3 at;
    std::string text;
};
struct Scene {
    std::vector<Tri> tris;
    std::vector<Polyline> lines;
    std::vector<Label> labels;
    V3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
    void grow(V3 p) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    bool empty() const { return lo.x > hi.x; }
};

const RGB kEdge{38, 46, 58}, kHot{255, 128, 24}, kSketch{40, 110, 220}, kConstruction{120, 150, 200};
const RGB kPalette[] = {{150, 172, 198}, {205, 180, 140}, {150, 190, 160}, {200, 160, 170},
                        {170, 160, 205}, {140, 190, 200}, {210, 200, 140}, {180, 180, 180}};

// A colour the user gave ("#rrggbb", extra "colors"), a little softened so the shading still shows.
bool paintOf(const Json& colors, const std::string& key, RGB& out) {
    if (!colors.is_object()) return false;
    const auto it = colors.find(key);
    if (it == colors.end() || !it->is_string()) return false;
    const std::string s = it->get<std::string>();
    if (s.size() < 7 || s[0] != '#' || s.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos) return false;
    for (int i = 0; i < 3; ++i) out[static_cast<std::size_t>(i)] = 20 + 0.9 * std::stoi(s.substr(static_cast<std::size_t>(1 + 2 * i), 2), nullptr, 16);
    return true;
}

std::vector<V3> discretize(const TopoDS_Edge& e, double deflection) {
    std::vector<V3> pts;
    try {
        BRepAdaptor_Curve c(e);
        GCPnts_TangentialDeflection d(c, 0.2, deflection, 2);
        for (int i = 1; i <= d.NbPoints(); ++i) {
            const gp_Pnt p = d.Value(i);
            pts.push_back({p.X(), p.Y(), p.Z()});
        }
    } catch (const Standard_Failure&) {
        pts.clear();
    }
    return pts;
}

Scene buildScene(const features::Model& model, const RenderOptions& o) {
    Scene sc;
    std::set<std::string> hotBodies, hotRefs;
    for (const auto& h : o.highlight) (h.find('|') == std::string::npos ? hotBodies : hotRefs).insert(h);

    // Size of the scene first, for the mesh fineness.
    std::vector<const kernel::Body*> bodies;
    for (const auto& b : model.bodies())
        if (b.visible && !o.hidden.count(b.id) && !b.shape.IsNull()) {
            bodies.push_back(&b);
            try {
                const auto [lo, hi] = kernel::boundingBox(b);
                sc.grow({lo.x, lo.y, lo.z});
                sc.grow({hi.x, hi.y, hi.z});
            } catch (const std::exception&) {
            }
        }
    const double diag = sc.empty() ? 100.0 : std::max(1e-3, std::sqrt(dot(sc.hi - sc.lo, sc.hi - sc.lo)));
    const double deflection = diag * 0.0015;

    const Json colors = model.document().extra("colors");
    int index = 0;
    for (const kernel::Body* orig : bodies) {
        const int bodyIndex = index++;
        kernel::Body b = kernel::detachedCopy(*orig);  // meshing writes into the shape
        try {
            BRepMesh_IncrementalMesh mesher(b.shape, deflection, false, 0.35, false);
        } catch (const Standard_Failure&) {
            continue;
        }
        TopTools_IndexedMapOfShape faces;
        TopExp::MapShapes(b.shape, TopAbs_FACE, faces);
        const bool wholeHot = hotBodies.count(orig->id) > 0;
        for (int i = 1; i <= faces.Extent(); ++i) {
            const TopoDS_Face& f = TopoDS::Face(faces(i));
            TopLoc_Location loc;
            Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(f, loc);
            if (tri.IsNull()) continue;
            if (!tri->HasNormals()) BRepLib_ToolTriangulatedShape::ComputeNormals(f, tri);
            const gp_Trsf t = loc.Transformation();
            const bool reversed = f.Orientation() == TopAbs_REVERSED;
            const std::string name = i <= static_cast<int>(orig->faceNames.size()) ? orig->faceNames[static_cast<std::size_t>(i - 1)] : "";
            const bool hot = wholeHot || hotRefs.count(orig->id + "|" + name) > 0;
            RGB paint{};
            const bool painted = paintOf(colors, orig->id + "|" + name, paint) || paintOf(colors, orig->id, paint);
            for (int k = 1; k <= tri->NbTriangles(); ++k) {
                int n1, n2, n3;
                tri->Triangle(k).Get(n1, n2, n3);
                if (reversed) std::swap(n2, n3);
                Tri out;
                const int ids[3] = {n1, n2, n3};
                for (int v = 0; v < 3; ++v) {
                    const gp_Pnt p = tri->Node(ids[v]).Transformed(t);
                    out.p[v] = {p.X(), p.Y(), p.Z()};
                    gp_Dir n = tri->HasNormals() ? gp_Dir(tri->Normal(ids[v])) : gp_Dir(0, 0, 1);
                    n.Transform(t);
                    out.n[v] = {n.X(), n.Y(), n.Z()};
                }
                out.body = bodyIndex;
                out.hot = hot;
                out.painted = painted;
                out.paint = paint;
                sc.tris.push_back(out);
            }
        }
        // Edges (not seams), named for highlights.
        TopTools_IndexedMapOfShape seams;
        for (TopExp_Explorer fx(b.shape, TopAbs_FACE); fx.More(); fx.Next())
            for (TopExp_Explorer ex(fx.Current(), TopAbs_EDGE); ex.More(); ex.Next())
                if (BRep_Tool::IsClosed(TopoDS::Edge(ex.Current()), TopoDS::Face(fx.Current()))) seams.Add(ex.Current());
        std::set<std::string> hotEdges;
        for (const auto& r : hotRefs)
            if (r.rfind(orig->id + "|", 0) == 0) hotEdges.insert(r.substr(orig->id.size() + 1));
        std::vector<std::pair<TopoDS_Shape, std::string>> named;
        if (!hotEdges.empty()) named = kernel::namedEdgeList(*orig);  // names come from the original
        TopTools_IndexedMapOfShape edgesOrig, edgesCopy;
        TopExp::MapShapes(orig->shape, TopAbs_EDGE, edgesOrig);
        TopExp::MapShapes(b.shape, TopAbs_EDGE, edgesCopy);
        for (int i = 1; i <= edgesCopy.Extent(); ++i) {
            const TopoDS_Edge& e = TopoDS::Edge(edgesCopy(i));
            if (BRep_Tool::Degenerated(e) || seams.Contains(e)) continue;
            bool hot = false;
            if (!hotEdges.empty() && i <= edgesOrig.Extent())
                for (const auto& [shape, name] : named)
                    if (hotEdges.count(name) && shape.IsSame(edgesOrig(i))) hot = true;
            Polyline pl{discretize(e, deflection), hot ? kHot : kEdge, hot ? 3.0 : 1.1, hot};
            if (pl.pts.size() >= 2) sc.lines.push_back(std::move(pl));
        }
        if (o.labels) {
            try {
                const auto [lo, hi] = kernel::boundingBox(*orig);
                sc.labels.push_back({{(lo.x + hi.x) / 2, (lo.y + hi.y) / 2, (lo.z + hi.z) / 2}, orig->id});
            } catch (const std::exception&) {
            }
        }
    }

    // Sketches a later feature uses (an extrusion, a revolve) are hidden, as in the window.
    std::set<std::string> used;
    for (const auto& r : model.document().features()) {
        const std::string text = r.params.dump();
        for (const auto& s : model.sketches())
            if (s.id != r.id && text.find("\"" + s.id + "|") != std::string::npos) used.insert(s.id);
    }
    if (o.sketches)
        for (const auto& s : model.sketches()) {
            if (used.count(s.id) || o.hidden.count(s.id)) continue;
            for (const auto& [id, edge] : s.shapes.edges) {
                if (edge.IsNull() || edge.ShapeType() != TopAbs_EDGE) continue;
                const sketch::Curve* c = s.sketch.curve(id);
                const bool construction = c && c->construction;
                const bool hot = hotRefs.count(s.id + "|" + id) > 0;
                Polyline pl{discretize(TopoDS::Edge(edge), deflection), hot ? kHot : (construction ? kConstruction : kSketch),
                            hot ? 3.0 : 1.6, hot};
                for (const auto& p : pl.pts) sc.grow(p);
                if (pl.pts.size() >= 2) sc.lines.push_back(std::move(pl));
            }
        }
    return sc;
}

// ----- Raster -----

struct Canvas {
    int w, h;
    std::vector<float> r, g, b, z;
    Canvas(int w_, int h_) : w(w_), h(h_), r(w_ * h_), g(w_ * h_), b(w_ * h_), z(w_ * h_, -std::numeric_limits<float>::infinity()) {}
    void put(int x, int y, const RGB& c, double a = 1.0) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        const int i = y * w + x;
        r[i] = static_cast<float>(r[i] + (c[0] - r[i]) * a);
        g[i] = static_cast<float>(g[i] + (c[1] - g[i]) * a);
        b[i] = static_cast<float>(b[i] + (c[2] - b[i]) * a);
    }
    void rect(int x0, int y0, int x1, int y1, const RGB& c, double a = 1.0) {
        for (int y = std::max(0, y0); y < std::min(h, y1); ++y)
            for (int x = std::max(0, x0); x < std::min(w, x1); ++x) put(x, y, c, a);
    }
};

// 5x7 glyphs, rows top to bottom, bit 4 = left column.
const std::uint8_t* glyph(char ch) {
    static const std::uint8_t digits[10][7] = {
        {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
        {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}, {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},
        {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
        {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
        {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}};
    static const std::uint8_t letters[26][7] = {
        {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E},
        {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}, {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C},
        {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},
        {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}, {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
        {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C},
        {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F},
        {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11},
        {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10},
        {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}, {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},
        {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},
        {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04},
        {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}, {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11},
        {0x11, 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04}, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}};
    static const struct {
        char c;
        std::uint8_t rows[7];
    } other[] = {{'.', {0, 0, 0, 0, 0, 0x0C, 0x0C}},          {'-', {0, 0, 0, 0x1F, 0, 0, 0}},
                 {':', {0, 0x0C, 0x0C, 0, 0x0C, 0x0C, 0}},     {'|', {4, 4, 4, 4, 4, 4, 4}},
                 {'#', {0x0A, 0x0A, 0x1F, 0x0A, 0x1F, 0x0A, 0x0A}}, {'*', {0, 0x04, 0x15, 0x0E, 0x15, 0x04, 0}},
                 {'_', {0, 0, 0, 0, 0, 0, 0x1F}},              {'+', {0, 0x04, 0x04, 0x1F, 0x04, 0x04, 0}},
                 {'(', {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02}}, {')', {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08}},
                 {',', {0, 0, 0, 0, 0x0C, 0x04, 0x08}},        {'/', {0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10}},
                 {' ', {0, 0, 0, 0, 0, 0, 0}}};
    if (ch >= '0' && ch <= '9') return digits[ch - '0'];
    if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    if (ch >= 'A' && ch <= 'Z') return letters[ch - 'A'];
    for (const auto& o : other)
        if (o.c == ch) return o.rows;
    return other[sizeof(other) / sizeof(other[0]) - 1].rows;  // space
}

int textWidth(const std::string& s, int scale) { return static_cast<int>(s.size()) * 6 * scale - scale; }

void drawText(Canvas& c, int x, int y, const std::string& s, int scale, const RGB& color) {
    for (char ch : s) {
        const std::uint8_t* rows = glyph(ch);
        for (int ry = 0; ry < 7; ++ry)
            for (int rx = 0; rx < 5; ++rx)
                if (rows[ry] & (0x10 >> rx)) c.rect(x + rx * scale, y + ry * scale, x + (rx + 1) * scale, y + (ry + 1) * scale, color);
        x += 6 * scale;
    }
}

struct Camera {
    V3 eye, right, up;  // eye: unit vector from the target towards the viewer
    double scale = 1, cx = 0, cy = 0;  // world -> pixels
    int ox = 0, oy = 0;                // tile origin
    double sx(V3 p) const { return ox + cx + dot(p, right) * scale; }
    double sy(V3 p) const { return oy + cy - dot(p, up) * scale; }
    double depth(V3 p) const { return dot(p, eye); }
};

Camera cameraFor(const std::string& view) {
    V3 eye, up{0, 0, 1};
    if (view == "iso") eye = {1, -1.2, 0.9};
    else if (view == "front") eye = {0, -1, 0};
    else if (view == "back") eye = {0, 1, 0};
    else if (view == "right") eye = {1, 0, 0};
    else if (view == "left") eye = {-1, 0, 0};
    else if (view == "top") eye = {0, 0, 1}, up = {0, 1, 0};
    else if (view == "bottom") eye = {0, 0, -1}, up = {0, 1, 0};
    else throw std::runtime_error("Unknown view '" + view + "' (iso, front, back, left, right, top, bottom, sheet)");
    Camera c;
    c.eye = norm(eye);
    c.right = norm(cross(up, c.eye));
    c.up = cross(c.eye, c.right);
    return c;
}

void fit(Camera& cam, const Scene& sc, int x, int y, int w, int h) {
    cam.ox = x;
    cam.oy = y;
    double minX = 1e300, maxX = -1e300, minY = 1e300, maxY = -1e300;
    auto add = [&](V3 p) {
        minX = std::min(minX, dot(p, cam.right)), maxX = std::max(maxX, dot(p, cam.right));
        minY = std::min(minY, dot(p, cam.up)), maxY = std::max(maxY, dot(p, cam.up));
    };
    for (int i = 0; i < 8; ++i)
        add({(i & 1) ? sc.hi.x : sc.lo.x, (i & 2) ? sc.hi.y : sc.lo.y, (i & 4) ? sc.hi.z : sc.lo.z});
    const double spanX = std::max(maxX - minX, 1e-6), spanY = std::max(maxY - minY, 1e-6);
    cam.scale = std::min(w * 0.84 / spanX, h * 0.78 / spanY);
    cam.cx = w / 2.0 - (minX + maxX) / 2 * cam.scale;
    cam.cy = h / 2.0 + (minY + maxY) / 2 * cam.scale;
}

void drawTriangles(Canvas& c, const Scene& sc, const Camera& cam, int x0, int y0, int x1, int y1) {
    const V3 light = norm(cam.eye * 0.8 + cam.up * 0.5 - cam.right * 0.35);
    for (const Tri& t : sc.tris) {
        double px[3], py[3], pz[3], shade[3];
        for (int v = 0; v < 3; ++v) {
            px[v] = cam.sx(t.p[v]);
            py[v] = cam.sy(t.p[v]);
            pz[v] = cam.depth(t.p[v]);
            V3 n = norm(t.n[v]);
            if (dot(n, cam.eye) < 0) n = n * -1.0;  // two-sided
            shade[v] = 0.42 + 0.5 * std::max(0.0, dot(n, light)) + 0.18 * std::max(0.0, dot(n, cam.eye));
        }
        const double area = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
        if (std::abs(area) < 1e-12) continue;
        const int bx0 = std::max(x0, static_cast<int>(std::floor(std::min({px[0], px[1], px[2]}))));
        const int bx1 = std::min(x1 - 1, static_cast<int>(std::ceil(std::max({px[0], px[1], px[2]}))));
        const int by0 = std::max(y0, static_cast<int>(std::floor(std::min({py[0], py[1], py[2]}))));
        const int by1 = std::min(y1 - 1, static_cast<int>(std::ceil(std::max({py[0], py[1], py[2]}))));
        const RGB base = t.hot ? RGB{255, 150, 60} : t.painted ? t.paint : kPalette[t.body % 8];
        for (int y = by0; y <= by1; ++y)
            for (int x = bx0; x <= bx1; ++x) {
                const double qx = x + 0.5, qy = y + 0.5;
                const double w0 = ((px[1] - qx) * (py[2] - qy) - (px[2] - qx) * (py[1] - qy)) / area;
                const double w1 = ((px[2] - qx) * (py[0] - qy) - (px[0] - qx) * (py[2] - qy)) / area;
                const double w2 = 1 - w0 - w1;
                if (w0 < -1e-9 || w1 < -1e-9 || w2 < -1e-9) continue;
                const float z = static_cast<float>(w0 * pz[0] + w1 * pz[1] + w2 * pz[2]);
                const int i = y * c.w + x;
                if (z <= c.z[i]) continue;
                c.z[i] = z;
                const double s = std::min(1.25, w0 * shade[0] + w1 * shade[1] + w2 * shade[2]);
                c.r[i] = static_cast<float>(std::min(255.0, base[0] * s));
                c.g[i] = static_cast<float>(std::min(255.0, base[1] * s));
                c.b[i] = static_cast<float>(std::min(255.0, base[2] * s));
            }
    }
}

void drawLine(Canvas& c, const Camera& cam, V3 a, V3 b, const RGB& color, double width, double bias, bool depthTest,
              int x0, int y0, int x1, int y1) {
    const double ax = cam.sx(a), ay = cam.sy(a), bx = cam.sx(b), by = cam.sy(b);
    const double az = cam.depth(a), bz = cam.depth(b);
    const double len = std::hypot(bx - ax, by - ay);
    const int steps = std::max(1, static_cast<int>(std::ceil(len * 2)));
    const int rad = std::max(0, static_cast<int>(std::floor(width / 2)));
    for (int s = 0; s <= steps; ++s) {
        const double t = static_cast<double>(s) / steps;
        const double x = ax + (bx - ax) * t, y = ay + (by - ay) * t, z = az + (bz - az) * t;
        for (int dy = -rad; dy <= rad; ++dy)
            for (int dx = -rad; dx <= rad; ++dx) {
                const int px = static_cast<int>(std::floor(x)) + dx, py = static_cast<int>(std::floor(y)) + dy;
                if (px < x0 || py < y0 || px >= x1 || py >= y1) continue;
                if (depthTest && z + bias < c.z[py * c.w + px]) continue;
                c.put(px, py, color);
            }
    }
}

void drawView(Canvas& c, const Scene& sc, const std::string& view, int x, int y, int w, int h, int ss, bool labels) {
    // Background: a soft vertical gradient.
    for (int yy = y; yy < y + h; ++yy) {
        const double t = static_cast<double>(yy - y) / std::max(1, h - 1);
        c.rect(x, yy, x + w, yy + 1, {246 - 18 * t, 248 - 16 * t, 251 - 12 * t});
    }
    Camera cam = cameraFor(view);
    if (!sc.empty()) {
        fit(cam, sc, x, y, w, h);
        drawTriangles(c, sc, cam, x, y, x + w, y + h);
        const double diag = std::sqrt(dot(sc.hi - sc.lo, sc.hi - sc.lo));
        const double bias = diag * 0.004;
        for (const auto& pl : sc.lines)
            for (std::size_t i = 1; i < pl.pts.size(); ++i)
                drawLine(c, cam, pl.pts[i - 1], pl.pts[i], pl.color, pl.width * ss, bias, !pl.hot, x, y, x + w, y + h);
        if (labels)
            for (const auto& l : sc.labels) {
                const int s = ss * 2;
                const int tw = textWidth(l.text, s), th = 7 * s;
                const int lx = static_cast<int>(cam.sx(l.at)) - tw / 2, ly = static_cast<int>(cam.sy(l.at)) - th / 2;
                c.rect(lx - 3 * ss, ly - 3 * ss, lx + tw + 3 * ss, ly + th + 3 * ss, {255, 255, 255}, 0.82);
                drawText(c, lx, ly, l.text, s, {30, 40, 55});
            }
    }
    if (!labels) return;
    // View name and an axis triad.
    drawText(c, x + 8 * ss, y + 8 * ss, view, ss * 2, {90, 100, 115});
    const int ax = x + 34 * ss, ay = y + h - 34 * ss, len = 22 * ss;
    const struct {
        V3 d;
        RGB col;
        const char* label;
    } axes[] = {{{1, 0, 0}, {215, 60, 60}, "X"}, {{0, 1, 0}, {60, 160, 70}, "Y"}, {{0, 0, 1}, {60, 100, 220}, "Z"}};
    for (const auto& a : axes) {
        const double dx = dot(a.d, cam.right), dy = -dot(a.d, cam.up);
        if (std::hypot(dx, dy) < 0.15) {  // pointing at the viewer
            c.rect(ax - 2 * ss, ay - 2 * ss, ax + 2 * ss, ay + 2 * ss, a.col);
            drawText(c, ax + 4 * ss, ay + 4 * ss, a.label, ss * 2, a.col);
            continue;
        }
        const int ex = ax + static_cast<int>(dx * len), ey = ay + static_cast<int>(dy * len);
        for (int s = 0; s <= len * 2; ++s) {
            const double t = s / (len * 2.0);
            const int px = ax + static_cast<int>((ex - ax) * t), py = ay + static_cast<int>((ey - ay) * t);
            c.rect(px - ss, py - ss, px + ss, py + ss, a.col);
        }
        drawText(c, ex + static_cast<int>(dx * 6 * ss) - 5 * ss, ey + static_cast<int>(dy * 6 * ss) - 7 * ss, a.label, ss * 2, a.col);
    }
}

std::string sizeText(const Scene& sc) {
    if (sc.empty()) return "EMPTY";
    auto f = [](double v) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%.4g", v);
        return std::string(buf);
    };
    return "SIZE " + f(sc.hi.x - sc.lo.x) + " X " + f(sc.hi.y - sc.lo.y) + " X " + f(sc.hi.z - sc.lo.z) + " MM";
}

}  // namespace

Image render(const features::Model& model, const RenderOptions& o) {
    if (o.width < 64 || o.height < 64 || o.width > 4096 || o.height > 4096)
        throw std::runtime_error("Picture size must be between 64 and 4096 pixels");
    const Scene sc = buildScene(model, o);
    const int ss = 2;  // supersampling
    Canvas c(o.width * ss, o.height * ss);
    if (o.view == "sheet") {
        const int hw = c.w / 2, hh = c.h / 2;
        drawView(c, sc, "iso", 0, 0, hw, hh, ss, o.labels);
        drawView(c, sc, "front", hw, 0, c.w - hw, hh, ss, o.labels);
        drawView(c, sc, "top", 0, hh, hw, c.h - hh, ss, o.labels);
        drawView(c, sc, "right", hw, hh, c.w - hw, c.h - hh, ss, o.labels);
        c.rect(hw - ss, 0, hw + ss, c.h, {200, 205, 212});
        c.rect(0, hh - ss, c.w, hh + ss, {200, 205, 212});
    } else {
        drawView(c, sc, o.view, 0, 0, c.w, c.h, ss, o.labels);
    }
    if (o.labels) {
        const std::string s = sizeText(sc);
        drawText(c, c.w - textWidth(s, ss * 2) - 10 * ss, c.h - 16 * ss, s, ss * 2, {90, 100, 115});
    }
    Image img;
    img.width = o.width;
    img.height = o.height;
    img.rgb.resize(static_cast<std::size_t>(o.width) * o.height * 3);
    for (int y = 0; y < o.height; ++y)
        for (int x = 0; x < o.width; ++x) {
            double r = 0, g = 0, b = 0;
            for (int dy = 0; dy < ss; ++dy)
                for (int dx = 0; dx < ss; ++dx) {
                    const int i = (y * ss + dy) * c.w + x * ss + dx;
                    r += c.r[i], g += c.g[i], b += c.b[i];
                }
            const double n = ss * ss;
            const std::size_t o3 = (static_cast<std::size_t>(y) * o.width + x) * 3;
            img.rgb[o3] = static_cast<std::uint8_t>(std::clamp(r / n, 0.0, 255.0));
            img.rgb[o3 + 1] = static_cast<std::uint8_t>(std::clamp(g / n, 0.0, 255.0));
            img.rgb[o3 + 2] = static_cast<std::uint8_t>(std::clamp(b / n, 0.0, 255.0));
        }
    return img;
}

}  // namespace modeler::assist
