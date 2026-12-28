// SPDX-License-Identifier: MIT
#include "render_scenes.h"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeTorus.hxx>
#include <BRep_Builder.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Circ.hxx>

#include <QCoreApplication>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace modeler::app::scenes {

namespace {

constexpr double kPi = std::numbers::pi;

float toLinear(double c) { return float(c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4)); }

Viewport::SurfaceLook look(const char* hex, float roughness, float metallic = 0, float clearcoat = 0) {
    const QColor c(hex);
    Viewport::SurfaceLook s;
    s.color[0] = toLinear(c.redF());
    s.color[1] = toLinear(c.greenF());
    s.color[2] = toLinear(c.blueF());
    s.roughness = roughness;
    s.metallic = metallic;
    s.clearcoat = clearcoat;
    return s;
}

// A slightly lighter or darker copy (wood strips, plywood sheets): -1 .. 1.
Viewport::SurfaceLook shade(Viewport::SurfaceLook s, double k) {
    for (float& c : s.color) c = float(std::clamp(c * (1.0 + 0.22 * k), 0.0, 1.0));
    return s;
}

// Deterministic "random" in -1..1, so the same scene always looks the same.
double wobble(int i) {
    const double v = std::sin(i * 12.9898 + 78.233) * 43758.5453;
    return (v - std::floor(v)) * 2 - 1;
}

TopoDS_Shape box(double x0, double y0, double z0, double x1, double y1, double z1) {
    return BRepPrimAPI_MakeBox(gp_Pnt(std::min(x0, x1), std::min(y0, y1), std::min(z0, z1)),
                               gp_Pnt(std::max(x0, x1), std::max(y0, y1), std::max(z0, z1)))
        .Shape();
}

// A box with every edge rounded by r (table tops, switch plates).
TopoDS_Shape roundedBox(double x0, double y0, double z0, double x1, double y1, double z1, double r) {
    const TopoDS_Shape b = box(x0, y0, z0, x1, y1, z1);
    try {
        BRepFilletAPI_MakeFillet f(b);
        for (TopExp_Explorer e(b, TopAbs_EDGE); e.More(); e.Next()) f.Add(r, TopoDS::Edge(e.Current()));
        f.Build();
        if (f.IsDone()) return f.Shape();
    } catch (const Standard_Failure&) {
    }
    return b;
}

TopoDS_Shape cylinder(const gp_Pnt& base, const gp_Dir& axis, double r, double h) {
    return BRepPrimAPI_MakeCylinder(gp_Ax2(base, axis), r, h).Shape();
}

TopoDS_Shape cone(const gp_Pnt& base, const gp_Dir& axis, double r1, double r2, double h) {
    return BRepPrimAPI_MakeCone(gp_Ax2(base, axis), r1, r2, h).Shape();
}

TopoDS_Shape cut(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    BRepAlgoAPI_Cut c(a, b);
    return c.IsDone() ? c.Shape() : a;
}

TopoDS_Compound compound(const std::vector<TopoDS_Shape>& shapes) {
    TopoDS_Compound c;
    BRep_Builder b;
    b.MakeCompound(c);
    for (const auto& s : shapes)
        if (!s.IsNull()) b.Add(c, s);
    return c;
}

TopoDS_Shape rotatedZ(const TopoDS_Shape& s, const gp_Pnt& about, double degrees) {
    gp_Trsf t;
    t.SetRotation(gp_Ax1(about, gp::DZ()), degrees * kPi / 180);
    return BRepBuilderAPI_Transform(s, t, true).Shape();
}

// ----- Size references at their true size -----

// A hexagonal pencil lying along +x from `start`, resting on the plane z = top.
void pencil(std::vector<Part>& out, const gp_Pnt& start, double top, double turn = 0) {
    const double flats = 7.0, R = flats / std::sqrt(3.0), len = 150, axisZ = top + 3.7;
    BRepBuilderAPI_MakePolygon hex;
    for (int i = 0; i < 6; ++i) {
        const double a = i * kPi / 3;
        hex.Add(gp_Pnt(start.X(), start.Y() + R * std::cos(a), axisZ + R * std::sin(a)));
    }
    hex.Close();
    const TopoDS_Face face = BRepBuilderAPI_MakeFace(hex.Wire(), true).Face();
    const TopoDS_Shape body = BRepPrimAPI_MakePrism(face, gp_Vec(len, 0, 0)).Shape();
    const gp_Pnt axis0(start.X(), start.Y(), axisZ);
    const TopoDS_Shape wood = cone(axis0.Translated(gp_Vec(len, 0, 0)), gp::DX(), R * 0.98, 1.0, 17);
    const TopoDS_Shape lead = cone(axis0.Translated(gp_Vec(len + 17, 0, 0)), gp::DX(), 1.0, 0.25, 3);
    const TopoDS_Shape ferrule = cylinder(axis0.Translated(gp_Vec(-9, 0, 0)), gp::DX(), 3.7, 9);
    const TopoDS_Shape eraser = cylinder(axis0.Translated(gp_Vec(-15, 0, 0)), gp::DX(), 3.5, 6);
    auto add = [&](const TopoDS_Shape& s, const Viewport::SurfaceLook& l) {
        out.push_back({turn != 0 ? rotatedZ(s, start, turn) : s, l, true});
    };
    add(body, look("#f2b705", 0.35f, 0, 1));
    add(wood, look("#e3c08f", 0.8f));
    add(lead, look("#2b2b2b", 0.5f));
    add(ferrule, look("#cdb77e", 0.3f, 1));
    add(eraser, look("#e48c8c", 0.85f));
}

// A glazed mug standing on z = top with its centre at (x, y); the handle points to +x.
void mug(std::vector<Part>& out, double x, double y, double top) {
    const double r = 41, h = 95, wall = 3.5;
    const gp_Pnt base(x, y, top);
    const TopoDS_Shape outer = cylinder(base, gp::DZ(), r, h);
    const TopoDS_Shape cup = cut(outer, cylinder(base.Translated(gp_Vec(0, 0, 7)), gp::DZ(), r - wall, h));
    const TopoDS_Shape ring =
        BRepPrimAPI_MakeTorus(gp_Ax2(gp_Pnt(x + r + 4, y, top + h * 0.52), gp::DY()), 26, 5.5).Shape();
    const TopoDS_Shape handle = cut(ring, outer);
    const Viewport::SurfaceLook glaze = look("#2f5d8a", 0.25f, 0, 1);
    out.push_back({cup, glaze, true});
    out.push_back({handle, glaze, true});
}

// A 300 mm steel rule with millimetre ticks, lying along +x from `start` on z = top.
void ruler(std::vector<Part>& out, const gp_Pnt& start, double top) {
    const double len = 320, w = 30, t = 1.0;
    out.push_back({box(start.X() - 10, start.Y(), top, start.X() + len - 10, start.Y() + w, top + t),
                   look("#c9cbcd", 0.32f, 1), true});
    std::vector<TopoDS_Shape> ticks;
    for (int mm = 0; mm <= 300; ++mm) {
        const double l = mm % 10 == 0 ? 9 : (mm % 5 == 0 ? 6.5 : 4);
        const double x = start.X() + mm;
        ticks.push_back(box(x - 0.15, start.Y() + w - l, top + t, x + 0.15, start.Y() + w, top + t + 0.06));
    }
    out.push_back({compound(ticks), look("#1e1e1e", 0.6f), true});
}

// A screwdriver lying with its handle at `start`, the shaft along +y.
void screwdriver(std::vector<Part>& out, const gp_Pnt& start, double top) {
    const double hr = 14, axisZ = top + hr;
    const gp_Pnt a(start.X(), start.Y(), axisZ);
    out.push_back({cylinder(a, gp::DY(), hr, 85), look("#c4161c", 0.3f, 0, 1), true});
    out.push_back({cone(a.Translated(gp_Vec(0, 85, 0)), gp::DY(), hr, 7, 18), look("#c4161c", 0.3f, 0, 1), true});
    out.push_back({cylinder(a.Translated(gp_Vec(0, -6, 0)), gp::DY(), hr * 0.92, 6), look("#1d1d1d", 0.8f), true});
    out.push_back({cylinder(a.Translated(gp_Vec(0, 100, 0)), gp::DY(), 3, 120), look("#cfd1d3", 0.25f, 1), true});
    out.push_back({box(a.X() - 3, a.Y() + 220, a.Z() - 0.6, a.X() + 3, a.Y() + 228, a.Z() + 0.6), look("#3a3a3c", 0.4f, 1),
                   true});
}

// A light switch plate on the wall (front towards -y), centred at (x, z).
void wallSwitch(std::vector<Part>& out, double x, double wallY, double z) {
    out.push_back({roundedBox(x - 43, wallY - 9, z - 43, x + 43, wallY, z + 43, 2.5), look("#f3f3f1", 0.35f, 0, 1), true});
    out.push_back({roundedBox(x - 26, wallY - 12, z - 26, x + 26, wallY - 8, z + 26, 1.2), look("#ececea", 0.3f, 0, 1),
                   true});
}

// A wall socket plate with a round recess and two pin holes, centred at (x, z).
void wallSocket(std::vector<Part>& out, double x, double wallY, double z) {
    TopoDS_Shape plate = roundedBox(x - 43, wallY - 10, z - 43, x + 43, wallY, z + 43, 2.5);
    plate = cut(plate, cylinder(gp_Pnt(x, wallY - 11, z), gp::DY(), 21, 6));
    for (double dx : {-9.5, 9.5}) plate = cut(plate, cylinder(gp_Pnt(x + dx, wallY - 6, z), gp::DY(), 2.4, 5.5));
    out.push_back({plate, look("#f3f3f1", 0.35f, 0, 1), true});
}

// ----- Furniture -----

// Strips of wood along x across the depth of a table top (butcher block, planks).
void woodTop(std::vector<Part>& out, double x0, double y0, double x1, double y1, double zTop, double thick, double strip,
             double gap, const Viewport::SurfaceLook& wood, int seed) {
    const int n = std::max(1, int(std::lround((y1 - y0) / strip)));
    const double w = (y1 - y0) / n;
    for (int i = 0; i < n; ++i) {
        const double a = y0 + i * w + (i > 0 ? gap / 2 : 0), b = y0 + (i + 1) * w - (i + 1 < n ? gap / 2 : 0);
        out.push_back({box(x0, a, zTop - thick, x1, b, zTop), shade(wood, wobble(seed + i)), false});
    }
}

void legs(std::vector<Part>& out, double x0, double y0, double x1, double y1, double zTop, double size,
          const Viewport::SurfaceLook& l) {
    for (double x : {x0, x1 - size})
        for (double y : {y0, y1 - size}) out.push_back({box(x, y, 0, x + size, y + size, zTop), l, false});
}

// Floor planks along x, from the camera side up to the wall.
void plankFloor(std::vector<Part>& out, double yFront, double yBack, const Viewport::SurfaceLook& wood) {
    const double w = 180, x0 = -2600, x1 = 2600;
    int i = 0;
    for (double y = yFront; y < yBack - 1; y += w, ++i)
        out.push_back({box(x0, y + 1, -20, x1, std::min(y + w, yBack) - 1, 0), shade(wood, wobble(100 + i)), false});
    out.push_back({box(x0, yFront, -22, x1, yBack, -19), look("#2a2420", 0.9f), false});  // the dark seams
}

void flatFloor(std::vector<Part>& out, double yFront, double yBack, const Viewport::SurfaceLook& l) {
    out.push_back({box(-2600, yFront, -20, 2600, yBack, 0), l, false});
}

void wall(std::vector<Part>& out, double y, const Viewport::SurfaceLook& l, double height = 2700) {
    out.push_back({box(-2600, y, 0, 2600, y + 100, height), l, false});
}

const Info kScenes[] = {
    {"desk", QT_TRANSLATE_NOOP("RenderScenes", "Office desk"), false, 740, 0, -680, 680, -330, 330, "studio", 0.0, 22},
    {"workbench", QT_TRANSLATE_NOOP("RenderScenes", "Garage workbench"), false, 900, 0, -730, 730, -330, 330, "studio", 0.0, 22},
    {"kitchen", QT_TRANSLATE_NOOP("RenderScenes", "Kitchen table"), false, 760, 0, -580, 580, -380, 380, "soft", 0.0, 18},
    {"living-wall", QT_TRANSLATE_NOOP("RenderScenes", "Living-room wall"), true, 0, 1450, -2400, 2400, 300, 2500, "studio", 0.0, 24},
    {"garage-wall", QT_TRANSLATE_NOOP("RenderScenes", "Garage wall"), true, 0, 1300, -2400, 2400, 300, 2300, "studio", 0.0, 20},
};

}  // namespace

const std::vector<Info>& all() {
    static const std::vector<Info> v(std::begin(kScenes), std::end(kScenes));
    return v;
}

const Info* find(const QString& id) {
    for (const auto& s : all())
        if (s.id == id) return &s;
    return nullptr;
}

QString label(const Info& info) { return QCoreApplication::translate("RenderScenes", info.label); }

std::vector<Part> build(const Info& info, const Bnd_Box& model, bool references, float partLuminance) {
    const bool lightPart = partLuminance > 0.35f;
    std::vector<Part> out;
    double mx0 = 0, my0 = 0, mz0 = 0, mx1 = 0, my1 = 0, mz1 = 0;
    if (!model.IsVoid()) model.Get(mx0, my0, mz0, mx1, my1, mz1);
    const double size = std::max({mx1 - mx0, my1 - my0, mz1 - mz0, 1.0});
    const double gap = 12 + 0.15 * std::min(size, 300.0);
    const double cx = (mx0 + mx1) / 2, cy = (my0 + my1) / 2, cz = (mz0 + mz1) / 2;
    // A reference stays on the table even when the model stands near its edge.
    auto onTable = [&](double v, double lo, double hi, double half) {
        return std::clamp(v, lo + half, std::max(lo + half, hi - half));
    };

    if (info.id == "desk") {
        const double z = info.surfaceZ;
        out.push_back({roundedBox(-700, -350, z - 25, 700, 350, z, 3), look("#c79d6d", 0.6f), false});
        // A black steel frame: two side frames and a cross rail at the back.
        const auto steel = look("#26272a", 0.45f);
        for (double x : {-650.0, 590.0}) {
            out.push_back({box(x, -320, 0, x + 60, -290, z - 25), steel, false});
            out.push_back({box(x, 290, 0, x + 60, 320, z - 25), steel, false});
            out.push_back({box(x, -320, z - 70, x + 60, 320, z - 25), steel, false});
            out.push_back({box(x - 10, -340, 0, x + 70, 340, 18), steel, false});
        }
        out.push_back({box(-590, 270, z - 110, 590, 300, z - 40), steel, false});
        wall(out, 370, look(lightPart ? "#8d9aa3" : "#d5d9dc", 0.9f));
        out.push_back({box(-2600, 355, 0, 2600, 370, 80), look("#f2f2f0", 0.5f), false});  // skirting
        flatFloor(out, -2600, 370, look("#6c6d70", 0.95f));
        if (references) {
            pencil(out, gp_Pnt(onTable(cx - 70, -700, 700, 100), onTable(my0 - gap - 4, -350, 350, 6), 0), z, -8);
            mug(out, onTable(mx1 + gap + 70, -700, 700, 50), onTable(my1 + gap + 60, -350, 350, 45), z);
        }
    } else if (info.id == "workbench") {
        const double z = info.surfaceZ;
        woodTop(out, -750, -350, 750, 350, z, 40, 45, 0.6, look("#c39a68", 0.55f), 1);
        const auto frame = look("#8d6a45", 0.7f);
        legs(out, -720, -320, 720, 320, z - 40, 70, frame);
        out.push_back({box(-720, -320, 180, 720, 320, 205), shade(frame, 0.2), false});  // lower shelf
        out.push_back({box(-720, -320, z - 140, 720, -300, z - 40), frame, false});      // apron
        wall(out, 385, look("#b7b3ab", 0.9f));
        // Pegboard on battens: brown hardboard with a hole every inch.
        const double px0 = -660, px1 = 660, pz0 = z + 60, pz1 = z + 720, py = 360;
        out.push_back({box(px0, py, pz0, px1, py + 5, pz1), look("#8b6a47", 0.8f), false});
        out.push_back({box(px0 + 20, py + 5, pz0 + 20, px1 - 20, 385, pz0 + 60), look("#6f5638", 0.8f), false});
        std::vector<TopoDS_Shape> holes;
        const double pitch = 25.4;
        for (double x = px0 + pitch / 2; x < px1 - 5; x += pitch)
            for (double hz = pz0 + pitch / 2; hz < pz1 - 5; hz += pitch) {
                const gp_Circ c(gp_Ax2(gp_Pnt(x, py - 0.4, hz), gp::DY()), 3.2);
                const TopoDS_Wire ring = BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(c).Edge()).Wire();
                holes.push_back(BRepBuilderAPI_MakeFace(ring, true).Face());
            }
        out.push_back({compound(holes), look("#2a2016", 0.9f), false});
        flatFloor(out, -2600, 385, look("#8e8c87", 0.9f));
        if (references) {
            ruler(out, gp_Pnt(onTable(cx - 150, -750, 750, 160), onTable(my0 - gap - 30, -350, 350, 0), 0), z);
            screwdriver(out, gp_Pnt(onTable(mx1 + gap + 16, -750, 750, 20), onTable(my0 - 10, -350, 350 - 230, 0), 0), z);
        }
    } else if (info.id == "kitchen") {
        const double z = info.surfaceZ;
        woodTop(out, -600, -400, 600, 400, z, 30, 200, 2.0, look("#d3ae7f", 0.55f), 7);
        out.push_back({box(-560, -360, z - 110, 560, 360, z - 30), look("#a47f57", 0.6f), false});  // apron
        legs(out, -560, -360, 560, 360, z - 30, 70, look("#a47f57", 0.6f));
        wall(out, 1100, look("#efe2cc", 0.9f));
        out.push_back({box(-2600, 1085, 0, 2600, 1100, 90), look("#f4f3ef", 0.5f), false});
        plankFloor(out, -2600, 1100, look("#9a7552", 0.6f));
        if (references) {
            mug(out, onTable(mx1 + gap + 70, -600, 600, 50), onTable(my1 + gap + 60, -400, 400, 45), z);
            pencil(out, gp_Pnt(onTable(cx - 90, -600, 600, 100), onTable(my0 - gap - 4, -400, 400, 6), 0), z, 6);
        }
    } else if (info.id == "living-wall") {
        // A light part on a light wall would vanish: then the wall is painted a dusty blue.
        out.push_back({box(-2600, 0, 0, 2600, 100, 2700), look(lightPart ? "#7d8f9e" : "#e7e0d5", 0.9f), false});
        out.push_back({box(-2600, -15, 0, 2600, 0, 90), look("#f6f6f4", 0.4f, 0, 1), false});  // skirting
        plankFloor(out, -2600, 0, look("#a07a52", 0.6f));
        if (references) wallSwitch(out, std::min(mx1 + gap + 63, info.x1), 0, cz);
    } else if (info.id == "garage-wall") {
        // Plywood sheets (1220 × 2440) on studs; the seams show the dark gap.
        out.push_back({box(-2600, 12, 0, 2600, 110, 2700), look("#3a332c", 0.9f), false});
        const auto ply = look("#c9a77a", 0.75f);
        int i = 0;
        for (double x = -2840; x < 2600; x += 1220, ++i)  // seams at -400 and 820: none behind the middle
            for (double z = 0; z < 2700; z += 2440, ++i)
                out.push_back({box(std::max(x, -2600.0) + 1.5, 0, z + 1.5, std::min(x + 1220, 2600.0) - 1.5, 12, std::min(z + 2440, 2700.0) - 1.5),
                               shade(ply, 0.6 * wobble(40 + i)), false});
        flatFloor(out, -2600, 0, look("#8e8c87", 0.9f));
        if (references) wallSocket(out, std::min(mx1 + gap + 63, info.x1), 0, cz);
    }
    return out;
}

QPixmap thumbnail(const QString& id, const QSize& size) {
    QPixmap pm(size);
    pm.fill(Qt::transparent);
    QPainter g(&pm);
    g.setRenderHint(QPainter::Antialiasing);
    const QRectF r(0.5, 0.5, size.width() - 1, size.height() - 1);
    QPainterPath clip;
    clip.addRoundedRect(r, 4, 4);
    g.setClipPath(clip);
    const double w = r.width(), h = r.height();
    const Info* info = find(id);
    if (!info) {  // the plain studio: a grey sweep with a soft floor
        QLinearGradient bg(0, 0, 0, h);
        bg.setColorAt(0, QColor("#f2f2f3"));
        bg.setColorAt(1, QColor("#b9b9bb"));
        g.fillRect(r, bg);
        g.setPen(Qt::NoPen);
        g.setBrush(QColor(0, 0, 0, 40));
        g.drawEllipse(QPointF(w / 2, h * 0.78), w * 0.22, h * 0.07);
        g.setBrush(QColor("#d0d0d2"));
        g.drawRoundedRect(QRectF(w * 0.38, h * 0.42, w * 0.24, h * 0.34), 2, 2);
    } else if (!info->wall) {
        const QColor wallC = id == "workbench" ? QColor("#b7b3ab") : id == "kitchen" ? QColor("#efe2cc") : QColor("#d5d9dc");
        const QColor top = id == "workbench" ? QColor("#c39a68") : id == "kitchen" ? QColor("#d3ae7f") : QColor("#c79d6d");
        g.fillRect(r, wallC);
        if (id == "workbench") {  // pegboard
            g.fillRect(QRectF(w * 0.12, h * 0.1, w * 0.76, h * 0.36), QColor("#8b6a47"));
            g.setPen(Qt::NoPen);
            g.setBrush(QColor("#3a2c1e"));
            for (double x = w * 0.16; x < w * 0.86; x += 4)
                for (double y = h * 0.14; y < h * 0.44; y += 4) g.drawEllipse(QPointF(x, y), 0.7, 0.7);
        }
        // The table top in perspective, with its front edge.
        QPainterPath slab;
        slab.moveTo(w * 0.12, h * 0.55);
        slab.lineTo(w * 0.88, h * 0.55);
        slab.lineTo(w * 1.02, h * 0.82);
        slab.lineTo(w * -0.02, h * 0.82);
        slab.closeSubpath();
        g.fillPath(slab, top);
        g.fillRect(QRectF(w * -0.02, h * 0.82, w * 1.04, h * 0.07), top.darker(135));
        g.fillRect(QRectF(0, h * 0.89, w, h * 0.11), QColor(id == "workbench" ? "#8e8c87" : "#6c6d70").darker(110));
        // The part and a reference beside it.
        g.setPen(Qt::NoPen);
        g.setBrush(QColor(0, 0, 0, 50));
        g.drawEllipse(QPointF(w * 0.46, h * 0.73), w * 0.12, h * 0.04);
        g.setBrush(QColor("#e0e0e2"));
        g.drawRoundedRect(QRectF(w * 0.36, h * 0.5, w * 0.2, h * 0.22), 1.5, 1.5);
        if (id == "workbench") {
            g.setBrush(QColor("#c4161c"));
            g.drawRoundedRect(QRectF(w * 0.66, h * 0.64, w * 0.2, h * 0.07), 2, 2);
        } else {
            g.setBrush(QColor("#2f5d8a"));
            g.drawRoundedRect(QRectF(w * 0.66, h * 0.44, w * 0.13, h * 0.24), 1.5, 1.5);
            g.setBrush(QColor("#f2b705"));
            g.drawRect(QRectF(w * 0.2, h * 0.76, w * 0.36, h * 0.025));
        }
    } else {
        const bool garage = id == "garage-wall";
        g.fillRect(r, garage ? QColor("#c9a77a") : QColor("#e7e0d5"));
        if (garage) {
            g.setPen(QPen(QColor("#3a332c"), 1));
            g.drawLine(QPointF(w * 0.3, 0), QPointF(w * 0.3, h));
            g.drawLine(QPointF(w * 0.8, 0), QPointF(w * 0.8, h));
        } else {
            g.fillRect(QRectF(0, h * 0.84, w, h * 0.16), QColor("#a07a52"));
            g.fillRect(QRectF(0, h * 0.8, w, h * 0.05), QColor("#f6f6f4"));
        }
        g.setPen(Qt::NoPen);
        g.setBrush(QColor(0, 0, 0, 45));
        g.drawRoundedRect(QRectF(w * 0.34, h * 0.26, w * 0.24, h * 0.36), 2, 2);
        g.setBrush(QColor("#e0e0e2"));
        g.drawRoundedRect(QRectF(w * 0.32, h * 0.22, w * 0.24, h * 0.36), 2, 2);
        g.setBrush(QColor("#f6f6f4"));
        g.setPen(QPen(QColor(0, 0, 0, 60), 0.8));
        g.drawRoundedRect(QRectF(w * 0.68, h * 0.3, w * 0.14, h * 0.2), 1.5, 1.5);
    }
    g.setClipping(false);
    g.setPen(QPen(QColor(0, 0, 0, 60), 1));
    g.setBrush(Qt::NoBrush);
    g.drawPath(clip);
    return pm;
}

}  // namespace modeler::app::scenes
