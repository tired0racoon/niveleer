// Surface features: sheets swept from curves, patch, stitch, thicken, offset,
// extend and trim of sheets, and mesh to B-rep.
//
//   surface_extrude: curves [refs], distance, direction [x,y,z] (optional;
//                    default: the normal of the first curve's sketch)
//   surface_revolve: curves, axis, angle
//   surface_loft:    sections [refs] (consecutive refs of one sketch or body
//                    form one section, in order)
//   patch:           boundary [refs]
//   stitch:          bodies, tolerance
//   thicken:         body, thickness, both (bool)
//   offset_surface:  bodies, distance
//   extend_surface:  body, distance
//   trim_surface:    body, tool (solid body id, optional), keep ("inside" /
//                    "outside", with a tool), plane (ref, without a tool), flip
//   mesh_to_brep:    bodies
//
// Curve refs: "<sketch>|<curve>" or "<body>|<edge name>".
// SPDX-License-Identifier: MIT
#include "modeler/features/model.h"

#include <TopExp_Explorer.hxx>

namespace modeler::features {

namespace {

std::pair<std::string, std::string> split(const std::string& ref) {
    const auto bar = ref.find('|');
    if (bar == std::string::npos) return {ref, {}};
    return {ref.substr(0, bar), ref.substr(bar + 1)};
}

// Curves of a list input with the names their faces are called after.
std::vector<std::pair<TopoDS_Shape, std::string>> curvesOf(FeatureContext& ctx, const std::string& key) {
    std::vector<std::pair<TopoDS_Shape, std::string>> out;
    for (const auto& ref : ctx.strings(key)) {
        const TopoDS_Shape s = resolveSubShape(ref, ctx.state());
        if (s.IsNull()) throw FeatureError("Curve '" + ref + "' not found");
        out.emplace_back(s, split(ref).second);
    }
    if (out.empty()) throw FeatureError("Select curves");
    return out;
}

std::string newBodyId(FeatureContext& ctx, std::size_t index) {
    return index == 0 ? ctx.featureId() : ctx.featureId() + ".b" + std::to_string(index);
}

class SurfaceExtrudeFeature final : public FeatureType {
public:
    std::string type() const override { return "surface_extrude"; }
    std::string displayName() const override { return "Surface Extrude"; }
    void execute(FeatureContext& ctx) const override {
        const auto curves = curvesOf(ctx, "curves");
        kernel::Vec3 dir{0, 0, 1};
        const auto refs = ctx.strings("curves");
        if (const SketchObject* s = ctx.state().sketch(split(refs.front()).first)) dir = s->frame.normal;
        if (ctx.has("direction")) dir = ctx.direction("direction", dir);
        const double len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
        if (len < 1e-12) throw FeatureError("Direction has zero length");
        const double d = ctx.length("distance");
        const kernel::Vec3 v{dir.x / len * d, dir.y / len * d, dir.z / len * d};
        ctx.state().add(kernel::extrudeSurface(curves, v, ctx.featureId()));
    }
};

class SurfaceRevolveFeature final : public FeatureType {
public:
    std::string type() const override { return "surface_revolve"; }
    std::string displayName() const override { return "Surface Revolve"; }
    void execute(FeatureContext& ctx) const override {
        const auto curves = curvesOf(ctx, "curves");
        const auto [o, d] = resolveAxis(ctx.string("axis", "Z"), ctx.state());
        const double a = ctx.has("angle") ? ctx.angle("angle") : 2 * M_PI;
        ctx.state().add(kernel::revolveSurface(curves, o, d, a, ctx.featureId()));
    }
};

class SurfaceLoftFeature final : public FeatureType {
public:
    std::string type() const override { return "surface_loft"; }
    std::string displayName() const override { return "Surface Loft"; }
    void execute(FeatureContext& ctx) const override {
        std::vector<std::vector<TopoDS_Shape>> sections;
        std::string owner;
        for (const auto& ref : ctx.strings("sections")) {
            const TopoDS_Shape s = resolveSubShape(ref, ctx.state());
            if (s.IsNull()) throw FeatureError("Curve '" + ref + "' not found");
            const std::string o = split(ref).first;
            if (sections.empty() || o != owner) sections.emplace_back();
            owner = o;
            sections.back().push_back(s);
        }
        ctx.state().add(kernel::loftSurface(sections, ctx.featureId()));
    }
};

class PatchFeature final : public FeatureType {
public:
    std::string type() const override { return "patch"; }
    std::string displayName() const override { return "Patch"; }
    void execute(FeatureContext& ctx) const override {
        std::vector<TopoDS_Shape> edges;
        for (const auto& [s, name] : curvesOf(ctx, "boundary")) edges.push_back(s);
        ctx.state().add(kernel::patch(edges, ctx.featureId()));
    }
};

class StitchFeature final : public FeatureType {
public:
    std::string type() const override { return "stitch"; }
    std::string displayName() const override { return "Stitch"; }
    void execute(FeatureContext& ctx) const override {
        std::vector<kernel::Body> bodies;
        const auto ids = ctx.bodyIds("bodies");
        for (const auto& id : ids) {
            const kernel::Body* b = ctx.state().find(id);
            if (!b) throw FeatureError("Body '" + id + "' no longer exists");
            bodies.push_back(*b);
        }
        if (bodies.size() < 2) throw FeatureError("Select at least two surfaces");
        kernel::Body out = kernel::stitch(bodies, ctx.length("tolerance", 0.01), ids.front());
        out.name = bodies.front().name;
        for (std::size_t i = 1; i < ids.size(); ++i) ctx.state().remove(ids[i]);
        ctx.state().replace(out);
    }
};

class ThickenFeature final : public FeatureType {
public:
    std::string type() const override { return "thicken"; }
    std::string displayName() const override { return "Thicken"; }
    void execute(FeatureContext& ctx) const override {
        const kernel::Body& b = ctx.body("body");
        if (!kernel::isSurface(b)) throw FeatureError("Thicken works on surfaces (bodies without volume)");
        ctx.state().replace(kernel::thicken(b, ctx.length("thickness"), ctx.flag("both"), ctx.featureId()));
    }
};

class OffsetSurfaceFeature final : public FeatureType {
public:
    std::string type() const override { return "offset_surface"; }
    std::string displayName() const override { return "Offset Surface"; }
    void execute(FeatureContext& ctx) const override {
        const double d = ctx.length("distance");
        std::size_t n = 0;
        for (const auto& id : ctx.bodyIds("bodies")) {
            const kernel::Body* b = ctx.state().find(id);
            if (!b) throw FeatureError("Body '" + id + "' no longer exists");
            ctx.state().add(kernel::offsetSurface(*b, d, newBodyId(ctx, n++)));
        }
        if (n == 0) throw FeatureError("Select the surfaces");
    }
};

class ExtendSurfaceFeature final : public FeatureType {
public:
    std::string type() const override { return "extend_surface"; }
    std::string displayName() const override { return "Extend Surface"; }
    void execute(FeatureContext& ctx) const override {
        const kernel::Body& b = ctx.body("body");
        if (!kernel::isSurface(b)) throw FeatureError("Extend works on surfaces (bodies without volume)");
        ctx.state().replace(kernel::extendSurface(b, ctx.length("distance"), ctx.featureId()));
    }
};

class TrimSurfaceFeature final : public FeatureType {
public:
    std::string type() const override { return "trim_surface"; }
    std::string displayName() const override { return "Trim Surface"; }
    void execute(FeatureContext& ctx) const override {
        const kernel::Body& b = ctx.body("body");
        if (!kernel::isSurface(b)) throw FeatureError("Trim works on surfaces (bodies without volume)");
        const std::string tool = ctx.string("tool");
        if (!tool.empty()) {
            const kernel::Body* t = ctx.state().find(tool);
            if (!t) throw FeatureError("Body '" + tool + "' no longer exists");
            const bool inside = ctx.string("keep", "outside") == "inside";
            ctx.state().replace(kernel::trimByBody(b, *t, inside != ctx.flag("flip"), ctx.featureId()));
            return;
        }
        kernel::Frame f = resolvePlane(ctx.string("plane", "XY"), ctx.state());
        if (ctx.flag("flip")) f.normal = {-f.normal.x, -f.normal.y, -f.normal.z};
        ctx.state().replace(kernel::trimByPlane(b, f.origin, f.normal, ctx.featureId()));
    }
};

class MeshToBrepFeature final : public FeatureType {
public:
    std::string type() const override { return "mesh_to_brep"; }
    std::string displayName() const override { return "Mesh to B-rep"; }
    void execute(FeatureContext& ctx) const override {
        std::size_t n = 0;
        for (const auto& id : ctx.bodyIds("bodies")) {
            const kernel::Body* b = ctx.state().find(id);
            if (!b) throw FeatureError("Body '" + id + "' no longer exists");
            ctx.state().replace(kernel::meshToBrep(*b, ctx.featureId()));
            ++n;
        }
        if (n == 0) throw FeatureError("Select the mesh bodies");
    }
};

}  // namespace

void registerSurfaceFeatures(FeatureRegistry& r) {
    r.add(std::make_unique<SurfaceExtrudeFeature>());
    r.add(std::make_unique<SurfaceRevolveFeature>());
    r.add(std::make_unique<SurfaceLoftFeature>());
    r.add(std::make_unique<PatchFeature>());
    r.add(std::make_unique<StitchFeature>());
    r.add(std::make_unique<ThickenFeature>());
    r.add(std::make_unique<OffsetSurfaceFeature>());
    r.add(std::make_unique<ExtendSurfaceFeature>());
    r.add(std::make_unique<TrimSurfaceFeature>());
    r.add(std::make_unique<MeshToBrepFeature>());
}

}  // namespace modeler::features
