// History features of the mesh library: mesh booleans, lithophanes,
// reliefs, and splitting with connectors; and the action commands that write
// textures and colours to the document.
// SPDX-License-Identifier: MIT
#include "modeler/mesh/features.h"

#include "modeler/features/fit.h"
#include "modeler/mesh/boolean.h"
#include "modeler/mesh/color.h"
#include "modeler/mesh/connectors.h"
#include "modeler/mesh/lithophane.h"
#include "modeler/mesh/texture.h"

#include <cmath>
#include <filesystem>
#include <mutex>
#include <numbers>

namespace modeler::mesh {

using features::FeatureContext;
using features::FeatureError;
using features::FeatureType;

// ----- Images -----

namespace {

std::mutex& dirMutex() {
    static std::mutex m;
    return m;
}
std::string& dirValue() {
    static std::string d;
    return d;
}

}  // namespace

void setImageDirectory(const std::string& dir) {
    std::lock_guard lock(dirMutex());
    dirValue() = dir;
}

std::string imageDirectory() {
    std::lock_guard lock(dirMutex());
    return dirValue();
}

HeightMap imageFromParams(const nlohmann::json& params) {
    if (params.contains("imageData") && params["imageData"].is_string() && !params["imageData"].get<std::string>().empty()) {
        const int w = params.value("imageWidth", 0), h = params.value("imageHeight", 0);
        return heightMapFromGray8(w, h, decodeBase64(params["imageData"].get<std::string>()));
    }
    const std::string path = params.value("image", std::string());
    if (path.empty()) throw MeshError("Choose an image");
    namespace fs = std::filesystem;
    const fs::path p(std::u8string(path.begin(), path.end()));
    std::vector<fs::path> tries;
    if (p.is_absolute()) {
        tries.push_back(p);
    } else {
        if (const std::string dir = imageDirectory(); !dir.empty()) tries.push_back(fs::path(std::u8string(dir.begin(), dir.end())) / p);
        tries.push_back(p);
    }
    for (const auto& t : tries) {
        std::error_code ec;
        if (fs::exists(t, ec)) {
            const std::u8string u = t.u8string();
            return readHeightMapFile(std::string(u.begin(), u.end()));
        }
    }
    throw MeshError("The image '" + path + "' was not found");
}

namespace {

// Moves a mesh by the feature's "origin".
void place(TriMesh& m, const kernel::Vec3& origin) {
    for (auto& p : m.positions) p = p + toVec3d(origin);
}

// Mesh errors become feature errors (the message is shown on the feature).
template <class F>
void guarded(F&& f) {
    try {
        f();
    } catch (const MeshError& e) {
        throw FeatureError(e.what());
    }
}

kernel::Body bodyFromHeightField(FeatureContext& ctx, HeightFieldResult r) {
    for (auto& f : r.mesh.faces) f.name = ctx.featureId() + ":" + f.name;
    place(r.mesh, ctx.point("origin", {0, 0, 0}));
    for (const auto& w : r.warnings) ctx.warn(w);
    MeshToBodyOptions opts;
    opts.featureId = ctx.featureId();
    return meshToBody(r.mesh, ctx.featureId(), opts);
}

class MeshBooleanFeature final : public FeatureType {
public:
    std::string type() const override { return "mesh_boolean"; }
    std::string displayName() const override { return "Mesh Combine"; }
    void execute(FeatureContext& ctx) const override {
        guarded([&] {
            const MeshBooleanOp op = meshBooleanOpFromString(ctx.string("operation", "join"));
            const kernel::Body target = ctx.body("target");
            std::vector<kernel::Body> tools;
            for (const auto& id : ctx.bodyIds("tools")) {
                if (id == target.id) throw FeatureError("A body cannot be combined with itself");
                const kernel::Body* t = ctx.state().find(id);
                if (!t) throw FeatureError("Tool body '" + id + "' no longer exists");
                tools.push_back(*t);
            }
            if (tools.empty()) throw FeatureError("Select at least one tool body");
            MeshBooleanOptions opts;
            opts.meshing.linearDeflection = ctx.length("deflection", 0.02);
            if (!(opts.meshing.linearDeflection > 0)) throw FeatureError("The deflection must be positive");
            opts.toBody.featureId = ctx.featureId();
            ctx.state().replace(booleanBodies(op, target, tools, opts));
            if (!ctx.flag("keepTools"))
                for (const auto& t : tools) ctx.state().remove(t.id);
        });
    }
};

class LithophaneFeature final : public FeatureType {
public:
    std::string type() const override { return "lithophane"; }
    std::string displayName() const override { return "Lithophane"; }
    void execute(FeatureContext& ctx) const override {
        guarded([&] {
            const HeightMap image = imageFromParams(ctx.record().params);
            LithophaneOptions o;
            o.width = ctx.length("width", o.width);
            o.minThickness = ctx.length("minThickness", o.minThickness);
            o.maxThickness = ctx.length("maxThickness", o.maxThickness);
            o.negative = ctx.flag("negative");
            o.border = ctx.length("border", o.border);
            o.resolution = ctx.length("resolution", 0.5);
            o.maxSamples = 40000;  // the body gets a face per triangle: keep it light
            const std::string shape = ctx.string("shape", "flat");
            if (shape != "flat" && shape != "curved") throw FeatureError("The shape must be flat or curved");
            o.curved = shape == "curved";
            if (ctx.has("arcAngle")) o.arcAngleDeg = ctx.angle("arcAngle") * 180.0 / std::numbers::pi;
            ctx.state().add(bodyFromHeightField(ctx, lithophaneMesh(image, o)));
        });
    }
};

class ReliefFeature final : public FeatureType {
public:
    std::string type() const override { return "relief"; }
    std::string displayName() const override { return "Relief"; }
    void execute(FeatureContext& ctx) const override {
        guarded([&] {
            const HeightMap image = imageFromParams(ctx.record().params);
            ReliefOptions o;
            o.width = ctx.length("width", o.width);
            o.baseThickness = ctx.length("baseThickness", o.baseThickness);
            o.height = ctx.length("height", o.height);
            o.invert = ctx.flag("invert");
            o.border = ctx.length("border", o.border);
            o.resolution = ctx.length("resolution", 0.5);
            o.maxSamples = 40000;
            ctx.state().add(bodyFromHeightField(ctx, reliefMesh(image, o)));
        });
    }
};

class SplitConnectorsFeature final : public FeatureType {
public:
    std::string type() const override { return "split_connectors"; }
    std::string displayName() const override { return "Split with Connectors"; }
    void execute(FeatureContext& ctx) const override {
        guarded([&] {
            const kernel::Body target = ctx.body("target");
            Vec3d origin, normal;
            if (ctx.has("plane")) {
                const kernel::Frame f = features::resolvePlane(ctx.string("plane"), ctx.state());
                origin = toVec3d(f.origin);
                normal = toVec3d(f.normal);
            } else {
                origin = toVec3d(ctx.point("origin", {0, 0, 0}));
                normal = toVec3d(ctx.direction("normal", {0, 0, 1}));
            }
            normal = normalized(normal);
            if (length(normal) < 0.5) throw FeatureError("The split plane needs a normal");
            origin = origin + normal * ctx.length("offset", 0.0);
            ConnectorOptions o;
            o.kind = connectorKindFromString(ctx.string("connector", "pins"));
            if (ctx.has("count")) o.count = static_cast<int>(std::lround(ctx.number("count")));
            o.pinDiameter = ctx.length("pinDiameter", o.pinDiameter);
            o.pinDepth = ctx.length("pinDepth", o.pinDepth);
            o.keyWidth = ctx.length("keyWidth", o.keyWidth);
            o.keyDepth = ctx.length("keyDepth", o.keyDepth);
            o.wall = ctx.length("wall", o.wall);
            o.clearance = features::fitClearance(ctx);
            if (!(o.pinDiameter > 0) || !(o.pinDepth > 0) || !(o.keyWidth > 0) || !(o.keyDepth > 0))
                throw FeatureError("Connector sizes must be positive");
            SplitResult r = splitWithConnectors(target, origin, normal, o, ctx.featureId());
            for (const auto& w : r.warnings) ctx.warn(w);
            ctx.state().replace(r.parts.front());
            for (std::size_t i = 1; i < r.parts.size(); ++i) ctx.state().add(r.parts[i]);
            for (auto& c : r.connectors) ctx.state().add(std::move(c));
        });
    }
};

// "<bodyId>|<faceName>" -> (bodyId, faceName).
std::pair<std::string, std::string> splitRef(const std::string& ref) {
    const auto bar = ref.find('|');
    if (bar == std::string::npos) throw MeshError("Face reference '" + ref + "' needs a body: \"<bodyId>|<face>\"");
    return {ref.substr(0, bar), ref.substr(bar + 1)};
}

std::vector<std::string> stringList(const nlohmann::json& params, const char* key) {
    std::vector<std::string> out;
    if (!params.contains(key)) return out;
    const auto& v = params[key];
    if (v.is_string()) out.push_back(v.get<std::string>());
    else if (v.is_array())
        for (const auto& e : v)
            if (e.is_string()) out.push_back(e.get<std::string>());
    return out;
}

double numberParam(const nlohmann::json& params, const char* key, double fallback) {
    if (!params.contains(key)) return fallback;
    const auto& v = params[key];
    if (v.is_number()) return v.get<double>();
    if (v.is_string()) {
        // "2 mm", "45 deg" or a plain number.
        try {
            return std::stod(v.get<std::string>());
        } catch (const std::exception&) {
            throw MeshError(std::string("Input '") + key + "' must be a number");
        }
    }
    return fallback;
}

}  // namespace

void registerMeshFeatures(features::FeatureRegistry& registry) {
    registry.add(std::make_unique<MeshBooleanFeature>());
    registry.add(std::make_unique<LithophaneFeature>());
    registry.add(std::make_unique<ReliefFeature>());
    registry.add(std::make_unique<SplitConnectorsFeature>());
}

bool applyMeshAction(core::Document& doc, const nlohmann::json& fixedParams, const nlohmann::json& params) {
    const std::string action = fixedParams.is_object() ? fixedParams.value("action", std::string()) : std::string();
    if (action == "texture") {
        TextureSpec spec;
        spec.pattern = patternFromString(params.value("pattern", std::string("knurl")));
        spec.scale = numberParam(params, "scale", spec.scale);
        spec.depth = numberParam(params, "depth", spec.depth);
        spec.rotation = numberParam(params, "rotation", spec.rotation);
        spec.seed = static_cast<std::uint32_t>(numberParam(params, "seed", spec.seed));
        spec.invert = params.value("invert", false);
        if (spec.pattern == Pattern::Image) {
            const bool embedded = params.contains("imageData") && params["imageData"].is_string();
            if (embedded || params.contains("image")) {
                // Embed the image, so the document carries it.
                spec.heightMap = std::make_shared<HeightMap>(imageFromParams(params));
            }
        }
        if (!(spec.scale > 0)) throw MeshError("The texture scale must be positive");
        const auto faces = stringList(params, "faces");
        if (faces.empty()) throw MeshError("Select the faces to texture");
        for (const auto& ref : faces) {
            const auto [body, face] = splitRef(ref);
            setFaceTexture(doc, body, face, spec);
        }
        return true;
    }
    if (action == "texture-clear") {
        for (const auto& ref : stringList(params, "faces")) {
            const auto [body, face] = splitRef(ref);
            setFaceTexture(doc, body, face, std::nullopt);
        }
        return true;
    }
    if (action == "color") {
        const std::string text = params.value("color", std::string());
        std::optional<Rgba> color;
        if (!text.empty()) {
            color = parseColor(text);
            if (!color) throw MeshError("'" + text + "' is not a colour (use #rrggbb)");
        }
        for (const auto& ref : stringList(params, "faces")) {
            const auto [body, face] = splitRef(ref);
            setFaceColor(doc, body, face, color);
        }
        for (const auto& body : stringList(params, "bodies")) setBodyColor(doc, body, color);
        return true;
    }
    return false;
}

}  // namespace modeler::mesh
