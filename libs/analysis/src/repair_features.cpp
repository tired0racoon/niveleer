// Repair features: teardrop hole, thicken faces, bed chamfer.
// SPDX-License-Identifier: MIT
#include "modeler/analysis/repair.h"

#include "checks.h"
#include "geometry.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepTools.hxx>
#include <GProp_GProps.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <map>

namespace modeler::analysis {

using namespace detail;
using features::FeatureError;
using nlohmann::json;

namespace {

int solidCount(const TopoDS_Shape& s) {
    ShapeMap m;
    TopExp::MapShapes(s, TopAbs_SOLID, m);
    return m.Extent();
}

double faceArea(const TopoDS_Shape& f) {
    GProp_GProps g;
    BRepGProp::SurfaceProperties(f, g);
    return g.Mass();
}

TopoDS_Face faceByName(const kernel::Body& body, const std::string& name) {
    TopoDS_Shape s = kernel::findByName(body, name);
    if (s.IsNull() || s.ShapeType() != TopAbs_FACE)
        throw FeatureError("Face '" + name + "' no longer exists on " + (body.name.empty() ? body.id : body.name));
    return TopoDS::Face(s);
}

// Outward normal of a planar face.
Vec3 planeNormal(const TopoDS_Face& f) {
    BRepAdaptor_Surface s(f, false);
    Vec3 n = toVec(s.Plane().Axis().Direction());
    return f.Orientation() == TopAbs_REVERSED ? -n : n;
}

// After a boolean, faces that carry a placeholder name get the name they
// stand for; repeats get "#2", "#3".
void renamePlaceholders(kernel::Body& b, const std::map<std::string, std::string>& placeholders) {
    std::map<std::string, int> uses;  // name -> faces already called so
    for (const auto& n : b.faceNames)
        if (!placeholders.count(n)) ++uses[n];
    for (auto& n : b.faceNames) {
        auto it = placeholders.find(n);
        if (it == placeholders.end()) continue;
        const int k = ++uses[it->second];
        n = k == 1 ? it->second : it->second + "#" + std::to_string(k);
    }
}

void requireValid(const kernel::Body& before, const kernel::Body& after, const char* what) {
    if (!kernel::isValid(after)) throw FeatureError(std::string(what) + " produced invalid geometry");
    if (solidCount(after.shape) != solidCount(before.shape))
        throw FeatureError(std::string(what) + " would split or merge the body");
}

}  // namespace

// ----- Teardrop hole -----

kernel::Body teardropHole(const kernel::Body& body, const std::string& faceName, const Vec3& upIn, double angle,
                          bool flatTop, const std::string& featureId) {
    if (angle < radians(10) || angle > radians(80))
        throw FeatureError("The teardrop angle must be between 10 and 80 degrees");
    const TopoDS_Face face = faceByName(body, faceName);
    try {
        BRepAdaptor_Surface s(face, true);
        if (s.GetType() != GeomAbs_Cylinder) throw FeatureError("Face '" + faceName + "' is not a round hole");
        const gp_Cylinder cyl = s.Cylinder();
        const double r = cyl.Radius();
        const Vec3 axis = toVec(cyl.Axis().Direction());
        const Vec3 origin = toVec(cyl.Location());
        const Vec3 up = normalized(upIn);
        if (length(up) < 0.5) throw FeatureError("The up direction must not be zero");
        const double tilt = degrees(std::asin(std::min(1.0, std::abs(dot(up, axis)))));
        if (tilt > 30)
            throw FeatureError("The hole is not horizontal: its axis is " + fmt(tilt, 0) + "° from the bed");
        double u0, u1, v0, v1;
        BRepTools::UVBounds(face, u0, u1, v0, v1);
        {
            gp_Pnt p;
            gp_Vec du, dv;
            s.D1(0.5 * (u0 + u1), 0.5 * (v0 + v1), p, du, dv);
            gp_Vec n = du.Crossed(dv);
            if (face.Orientation() == TopAbs_REVERSED) n.Reverse();
            const Vec3 radial = (toVec(p) - origin) - axis * dot(toVec(p) - origin, axis);
            if (dot(toVec(n), radial) >= 0)
                throw FeatureError("Face '" + faceName + "' is the outside of a cylinder, not a hole");
        }
        if (v1 - v0 < 1e-6) throw FeatureError("The hole has no length");

        // Profile in the plane across the axis: y up, x sideways. The roof
        // lines touch a circle a hair smaller than the hole, so they cross the
        // hole wall instead of grazing it (a tangent contact is fragile).
        const Vec3 Y = normalized(up - axis * dot(up, axis));
        const Vec3 X = normalized(cross(Y, axis));
        const double rs = r * (1 - 1e-3);
        const double sa = std::sin(angle), ca = std::cos(angle);
        std::vector<std::pair<double, double>> poly{{0, 0}, {rs * ca, rs * sa}};
        if (flatTop) {
            const double yTop = r * (1 + 1e-3);
            // Along the roof line from the tangent point upwards.
            const double xTop = rs * ca - (yTop - rs * sa) * sa / ca;
            if (xTop <= 1e-6) {
                poly.push_back({0, rs / sa});
            } else {
                poly.push_back({xTop, yTop});
                poly.push_back({-xTop, yTop});
            }
        } else {
            poly.push_back({0, rs / sa});
        }
        poly.push_back({-rs * ca, rs * sa});

        // Extend past an open end so the cut does not leave a skin there.
        BRepClass3d_SolidClassifier cls(body.shape);
        auto openAt = [&](double v, double outward) {
            const double eps = std::max(1e-3, 1e-3 * r);
            for (const auto& [x, y] : {std::pair{0.0, 0.9 * r}, std::pair{0.0, 0.99 * rs / sa}}) {
                const Vec3 p = origin + axis * (v + outward * eps) + X * x + Y * y;
                cls.Perform(toPnt(p), 1e-7);
                if (cls.State() != TopAbs_OUT) return false;
            }
            return true;
        };
        const double ext = std::max(0.5, 0.5 * r);
        const double start = v0 - (openAt(v0, -1) ? ext : 0.0);
        const double end = v1 + (openAt(v1, 1) ? ext : 0.0);

        BRepBuilderAPI_MakePolygon mp;
        for (const auto& [x, y] : poly) mp.Add(toPnt(origin + axis * start + X * x + Y * y));
        mp.Close();
        if (!mp.IsDone()) throw FeatureError("Could not build the teardrop profile");
        BRepBuilderAPI_MakeFace mf(mp.Wire(), true);
        if (!mf.IsDone()) throw FeatureError("Could not build the teardrop profile");
        BRepPrimAPI_MakePrism prism(mf.Face(), toGpVec(axis * (end - start)));
        prism.Build();
        if (!prism.IsDone()) throw FeatureError("Could not build the teardrop shape");

        kernel::Body tool = kernel::adoptShape(featureId, prism.Shape());
        // Readable names for the faces the cut leaves behind.
        ShapeMap tf;
        TopExp::MapShapes(tool.shape, TopAbs_FACE, tf);
        int inner = 0;
        for (int i = 1; i <= tf.Extent(); ++i) {
            const Vec3 n = planeNormal(TopoDS::Face(tf(i)));
            std::string& name = tool.faceNames[std::size_t(i - 1)];
            if (std::abs(dot(n, axis)) > 0.99) name = featureId + (dot(n, axis) > 0 ? ":teardrop_end" : ":teardrop_start");
            else if (dot(n, Y) > 0.999) name = featureId + ":teardrop_flat";
            else if (dot(n, Y) > 0) name = featureId + (dot(n, X) > 0 ? ":teardrop_right" : ":teardrop_left");
            else name = featureId + ":teardrop_inner" + std::to_string(++inner);
        }
        kernel::Body out = kernel::boolean(kernel::BooleanOp::Cut, body, {tool}, featureId);
        requireValid(body, out, "The teardrop");
        return out;
    } catch (const FeatureError&) {
        throw;
    } catch (const kernel::KernelError& e) {
        throw FeatureError(std::string("Teardrop hole failed: ") + e.what());
    } catch (const Standard_Failure& e) {
        throw FeatureError(std::string("Teardrop hole failed: ") + e.what());
    }
}

// ----- Thicken faces -----

kernel::Body thickenFaces(const kernel::Body& body, const std::vector<std::string>& faceNames, double distance,
                          const std::string& featureId) {
    if (faceNames.empty()) throw FeatureError("Select the faces to move");
    if (std::abs(distance) < 1e-6) throw FeatureError("The distance must not be zero");
    try {
        std::vector<kernel::Body> tools;
        std::map<std::string, std::string> placeholders;
        int k = 0;
        for (const auto& name : faceNames) {
            const TopoDS_Face face = faceByName(body, name);
            ++k;
            const std::string moved = featureId + ":moved" + std::to_string(k);
            TopoDS_Shape toolShape;
            std::vector<TopoDS_Shape> farFaces;
            BRepAdaptor_Surface s(face, false);
            if (s.GetType() == GeomAbs_Plane) {
                // A slab on the face, along its outward normal (inwards when thinning).
                BRepPrimAPI_MakePrism prism(face, toGpVec(planeNormal(face) * distance));
                prism.Build();
                if (!prism.IsDone()) throw FeatureError("Could not extend face '" + name + "'");
                toolShape = prism.Shape();
                farFaces.push_back(prism.LastShape());
            } else {
                // A shell of the face's own shape: an offset of the face, closed at the sides.
                kernel::Body sheet;
                sheet.id = featureId;
                sheet.shape = face;
                sheet.faceNames = {name};
                kernel::Body thick = kernel::thicken(sheet, distance, false, featureId);
                toolShape = thick.shape;
                // The two largest faces are the face and its offset; the face
                // itself vanishes in the boolean, the offset stays.
                ShapeMap tf;
                TopExp::MapShapes(toolShape, TopAbs_FACE, tf);
                std::vector<std::pair<double, int>> areas;
                for (int i = 1; i <= tf.Extent(); ++i) areas.push_back({faceArea(tf(i)), i});
                std::sort(areas.rbegin(), areas.rend());
                for (std::size_t i = 0; i < areas.size() && i < 2; ++i) farFaces.push_back(tf(areas[i].second));
            }
            // The tool shares the picked face with the body; a boolean between
            // shapes that share faces is unreliable, so work on a copy.
            BRepBuilderAPI_Copy copy(toolShape, true, false);
            for (auto& f : farFaces) f = copy.ModifiedShape(f);
            kernel::Body tool = kernel::adoptShape(featureId, copy.Shape());
            ShapeMap tf;
            TopExp::MapShapes(tool.shape, TopAbs_FACE, tf);
            int side = 0;
            for (int i = 1; i <= tf.Extent(); ++i) {
                bool isFar = false;
                for (const auto& f : farFaces) isFar = isFar || f.IsSame(tf(i));
                tool.faceNames[std::size_t(i - 1)] =
                    isFar ? moved : featureId + ":side" + std::to_string(k) + "_" + std::to_string(++side);
            }
            placeholders[moved] = name;
            tools.push_back(std::move(tool));
        }
        kernel::Body out = kernel::boolean(distance > 0 ? kernel::BooleanOp::Join : kernel::BooleanOp::Cut, body, tools,
                                           featureId);
        renamePlaceholders(out, placeholders);
        requireValid(body, out, distance > 0 ? "Thickening" : "Thinning");
        const double before = kernel::massProperties(body).volume, after = kernel::massProperties(out).volume;
        if (distance > 0 ? after < before - 1e-9 : after > before + 1e-9)
            throw FeatureError("Moving the faces changed the volume the wrong way; check the face directions");
        return out;
    } catch (const FeatureError&) {
        throw;
    } catch (const kernel::KernelError& e) {
        throw FeatureError(std::string("Thicken faces failed: ") + e.what());
    } catch (const Standard_Failure& e) {
        throw FeatureError(std::string("Thicken faces failed: ") + e.what());
    }
}

// ----- Bed chamfer -----

std::vector<std::string> bedFaces(const kernel::Body& body, const Vec3& up, double tolerance) {
    std::vector<std::string> out;
    for (int f : findBedContour(body, up, tolerance).bedFaces) out.push_back(body.faceNames[std::size_t(f)]);
    return out;
}

std::vector<std::string> bedContourEdges(const kernel::Body& body, const Vec3& up, double tolerance) {
    std::vector<std::string> out;
    for (const auto& e : findBedContour(body, up, tolerance).edges) out.push_back(e.name);
    return out;
}

kernel::Body bedChamfer(const kernel::Body& body, const Vec3& up, double size, double tolerance,
                        const std::string& featureId, std::vector<std::string>* skippedEdges) {
    if (size <= 0) throw FeatureError("The chamfer size must be positive");
    if (tolerance < 0) throw FeatureError("The bed tolerance must not be negative");
    try {
        const BedContour bc = findBedContour(body, up, tolerance);
        if (bc.bedFaces.empty())
            throw FeatureError("The body has no flat face resting on the bed in this orientation");
        std::vector<std::string> edges;
        for (const auto& e : bc.edges) edges.push_back(e.name);
        if (edges.empty()) return body;  // already chamfered or rounded
        try {
            kernel::Body out = kernel::chamfer(body, edges, size, featureId);
            requireValid(body, out, "The bed chamfer");
            return out;
        } catch (const kernel::KernelError&) {
        } catch (const FeatureError&) {
        }
        // All at once failed (a corner the chamfers cannot meet at): bevel the
        // edges one by one and skip those that do not fit.
        kernel::Body cur = body;
        std::size_t done = 0;
        for (const auto& e : edges) {
            try {
                kernel::Body next = kernel::chamfer(cur, {e}, size, featureId);
                if (!kernel::isValid(next)) throw kernel::KernelError("invalid");
                cur = std::move(next);
                ++done;
            } catch (const std::exception&) {
                if (skippedEdges) skippedEdges->push_back(e);
            }
        }
        if (done == 0)
            throw FeatureError("The bed contour could not be chamfered by " + mm(size) + " (is the size too large?)");
        requireValid(body, cur, "The bed chamfer");
        return cur;
    } catch (const FeatureError&) {
        throw;
    } catch (const kernel::KernelError& e) {
        throw FeatureError(std::string("Bed chamfer failed: ") + e.what());
    } catch (const Standard_Failure& e) {
        throw FeatureError(std::string("Bed chamfer failed: ") + e.what());
    }
}

// ----- Feature types -----

namespace {

class TeardropHoleFeature final : public features::FeatureType {
public:
    std::string type() const override { return "teardrop_hole"; }
    std::string displayName() const override { return "Teardrop Hole"; }
    void execute(features::FeatureContext& ctx) const override {
        const auto groups = ctx.refsByBody("face", "body");
        if (groups.empty() || groups.front().second.empty()) throw FeatureError("Select the round hole to reshape");
        if (groups.size() > 1 || groups.front().second.size() > 1) throw FeatureError("Select one hole at a time");
        const kernel::Body* body = ctx.state().find(groups.front().first);
        if (!body) throw FeatureError("Body '" + groups.front().first + "' no longer exists");
        const double angle = ctx.has("angle") ? ctx.angle("angle") : radians(45);
        const Vec3 up = ctx.direction("up", {0, 0, 1});
        const double before = kernel::massProperties(*body).volume;
        kernel::Body out = teardropHole(*body, groups.front().second.front(), up, angle, ctx.flag("flatTop", false),
                                        ctx.featureId());
        if (std::abs(kernel::massProperties(out).volume - before) < 1e-9)
            ctx.warn("The hole already had a top that prints without support");
        ctx.state().replace(out);
    }
};

class ThickenFacesFeature final : public features::FeatureType {
public:
    std::string type() const override { return "thicken_faces"; }
    std::string displayName() const override { return "Thicken Faces"; }
    void execute(features::FeatureContext& ctx) const override {
        const double d = ctx.length("distance");
        const auto groups = ctx.refsByBody("faces", "body");
        if (groups.empty()) throw FeatureError("Select the faces to move");
        for (const auto& [id, names] : groups) {
            if (names.empty()) throw FeatureError("Select the faces to move");
            const kernel::Body* b = ctx.state().find(id);
            if (!b) throw FeatureError("Body '" + id + "' no longer exists");
            ctx.state().replace(thickenFaces(*b, names, d, ctx.featureId()));
        }
    }
};

class BedChamferFeature final : public features::FeatureType {
public:
    std::string type() const override { return "bed_chamfer"; }
    std::string displayName() const override { return "Bed Chamfer"; }
    void execute(features::FeatureContext& ctx) const override {
        kernel::Body& body = ctx.body("body");
        const double size = ctx.length("size", 0.5);
        const double tol = ctx.length("tolerance", 0.05);
        Vec3 up{0, 0, 1};
        if (ctx.has("placement")) {
            const json& p = ctx.record().params["placement"];
            if (!p.is_array() || p.size() != 16) throw FeatureError("'placement' must be 16 numbers");
            Matrix4 m{};
            for (std::size_t i = 0; i < 16; ++i) {
                if (!p[i].is_number()) throw FeatureError("'placement' must be 16 numbers");
                m[i] = p[i].get<double>();
            }
            gp_Trsf t;
            try {
                t = toTrsf(m);
            } catch (const std::invalid_argument& e) {
                throw FeatureError(e.what());
            }
            // The model direction the placement turns to +Z.
            gp_Vec z(0, 0, 1);
            z.Transform(t.Inverted());
            up = toVec(z);
        } else {
            up = ctx.direction("up", {0, 0, 1});
        }
        std::vector<std::string> skipped;
        kernel::Body out = bedChamfer(body, up, size, tol, ctx.featureId(), &skipped);
        if (out.shape.IsSame(body.shape)) ctx.warn("The bed contour has no sharp edges left to chamfer");
        if (!skipped.empty())
            ctx.warn(std::to_string(skipped.size()) + " edge(s) of the bed contour could not be chamfered by " + mm(size));
        ctx.state().replace(out);
    }
};

// Solid icons on a 64x64 grid (docs/plugin-sdk.md, "Icons").
constexpr const char* kTeardropIcon =
    R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64" fill="none" stroke="currentColor" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round">)"
    R"(<path class="top" d="M5 16L15 6L59 6L49 16Z"/>)"
    R"(<path class="right" d="M49 16L59 6L59 49L49 59Z"/>)"
    R"(<rect class="left" x="5" y="16" width="44" height="43"/>)"
    R"(<path class="accent-line" d="M27 22L37.5 33.5A14 14 0 1 1 16.5 33.5Z" stroke-width="7"/>)"
    R"(<path class="hole" d="M27 22L37.5 33.5A14 14 0 1 1 16.5 33.5Z" stroke-width="0.1"/>)"
    R"(</svg>)";
constexpr const char* kThickenIcon =
    R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64" fill="none" stroke="currentColor" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round">)"
    R"(<path class="top" d="M8 15L16 6L26 6L18 15Z"/>)"
    R"(<rect class="left" x="8" y="15" width="10" height="44"/>)"
    R"(<path class="accent-top" d="M18 15L26 6L41 6L33 15Z"/>)"
    R"(<rect class="accent-left" x="18" y="15" width="15" height="44"/>)"
    R"(<path class="accent-right" d="M33 15L41 6L41 50L33 59Z"/>)"
    R"(<path class="accent-line" d="M44 33H52" stroke-width="6"/>)"
    R"(<path class="accent-left" d="M51 24L62 33L51 42Z"/>)"
    R"(</svg>)";
constexpr const char* kBedChamferIcon =
    R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64" fill="none" stroke="currentColor" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round">)"
    R"(<rect class="right" x="3" y="52" width="58" height="8" rx="2"/>)"
    R"(<path class="left" d="M11 8H53V42L43 52H21L11 42Z"/>)"
    R"(<path class="accent-line" d="M11 41L22 52M53 41L42 52" stroke-width="7"/>)"
    R"(</svg>)";

}  // namespace

void registerAnalysisFeatures(features::FeatureRegistry& registry) {
    registry.add(std::make_unique<TeardropHoleFeature>());
    registry.add(std::make_unique<ThickenFacesFeature>());
    registry.add(std::make_unique<BedChamferFeature>());
}

std::vector<features::CommandDescriptor> analysisCommands() {
    using features::CommandArrow;
    using features::CommandDescriptor;
    using features::CommandInput;
    using features::InputKind;
    std::vector<CommandDescriptor> out;
    {
        CommandDescriptor d;
        d.id = "analysis.teardrop_hole";
        d.name = "Teardrop Hole";
        d.description = "Gives a horizontal round hole a pointed top so it prints without support.";
        d.group = "Repair";
        d.tab = "Print";
        d.icon = kTeardropIcon;
        d.featureType = "teardrop_hole";
        CommandInput face{"face", "Hole", InputKind::Face, nullptr, std::nullopt, std::nullopt, {}, false, false, "", "",
                          "The inside face of a round hole lying on its side."};
        CommandInput angle{"angle", "Angle", InputKind::Angle, "45 deg", 10.0, 80.0, {}, false, false, "", "",
                           "Slope of the top from the vertical; the printer's overhang limit."};
        CommandInput flat{"flatTop", "Flat top", InputKind::Flag, false, std::nullopt, std::nullopt, {}, false, false, "", "",
                          "Cut the point off and leave a short flat bridge."};
        d.inputs = {face, angle, flat};
        out.push_back(std::move(d));
    }
    {
        CommandDescriptor d;
        d.id = "analysis.thicken_faces";
        d.name = "Thicken Faces";
        d.description = "Moves faces outwards to make a wall thicker, or inwards with a negative distance.";
        d.group = "Repair";
        d.tab = "Print";
        d.icon = kThickenIcon;
        d.featureType = "thicken_faces";
        CommandInput faces{"faces", "Faces", InputKind::Face, nullptr, std::nullopt, std::nullopt, {}, true, false, "", "",
                           "The faces to move along their normals."};
        CommandInput dist{"distance", "Distance", InputKind::Length, "0.5 mm", -20.0, 20.0, {}, false, false, "", "",
                          "How far each face moves; negative moves it inwards."};
        d.inputs = {faces, dist};
        d.arrows = {CommandArrow{"distance", "face-center:faces", "normal"}};
        out.push_back(std::move(d));
    }
    {
        CommandDescriptor d;
        d.id = "analysis.bed_chamfer";
        d.name = "Bed Chamfer";
        d.description = "Chamfers the edges where the part meets the bed, which hides the bulge of the first layers.";
        d.group = "Repair";
        d.tab = "Print";
        d.icon = kBedChamferIcon;
        d.featureType = "bed_chamfer";
        CommandInput body{"body", "Body", InputKind::Body, nullptr, std::nullopt, std::nullopt, {}, false, false, "", "",
                          "The part to chamfer along its bed contour."};
        CommandInput size{"size", "Size", InputKind::Length, "0.5 mm", 0.1, 3.0, {}, false, false, "", "",
                          "Chamfer size; 0.4 to 0.6 mm suits most printers."};
        CommandInput tol{"tolerance", "Bed tolerance", InputKind::Length, "0.05 mm", 0.0, 1.0, {}, false, true, "", "",
                         "How far above the lowest point a face still counts as lying on the bed."};
        d.inputs = {body, size, tol};
        out.push_back(std::move(d));
    }
    return out;
}

}  // namespace modeler::analysis
