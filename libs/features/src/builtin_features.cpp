// Built-in features. They use the same FeatureType interface that plugin
// features will use, so nothing here is privileged.
//
// Parameter conventions: lengths/angles are expressions or numbers (mm / deg);
// bodies are referenced by id; edges by their stable names.
// SPDX-License-Identifier: MIT
#include "modeler/features/model.h"

namespace modeler::features {

namespace {

using kernel::Vec3;

class BoxFeature final : public FeatureType {
public:
    std::string type() const override { return "box"; }
    std::string displayName() const override { return "Box"; }
    void execute(FeatureContext& ctx) const override {
        ctx.state().add(kernel::makeBox(ctx.featureId(), ctx.point("corner"), ctx.length("width"),
                                        ctx.length("depth"), ctx.length("height")));
    }
};

class CylinderFeature final : public FeatureType {
public:
    std::string type() const override { return "cylinder"; }
    std::string displayName() const override { return "Cylinder"; }
    void execute(FeatureContext& ctx) const override {
        ctx.state().add(kernel::makeCylinder(ctx.featureId(), ctx.point("center"), ctx.direction("axis", {0, 0, 1}),
                                             ctx.length("radius"), ctx.length("height")));
    }
};

class SphereFeature final : public FeatureType {
public:
    std::string type() const override { return "sphere"; }
    std::string displayName() const override { return "Sphere"; }
    void execute(FeatureContext& ctx) const override {
        ctx.state().add(kernel::makeSphere(ctx.featureId(), ctx.point("center"), ctx.length("radius")));
    }
};

// params: target, tools[], operation = join|cut|intersect, keepTools = false
class CombineFeature final : public FeatureType {
public:
    std::string type() const override { return "combine"; }
    std::string displayName() const override { return "Combine"; }
    void execute(FeatureContext& ctx) const override {
        const std::string opName = ctx.string("operation", "join");
        kernel::BooleanOp op;
        if (opName == "join") op = kernel::BooleanOp::Join;
        else if (opName == "cut") op = kernel::BooleanOp::Cut;
        else if (opName == "intersect") op = kernel::BooleanOp::Intersect;
        else throw FeatureError("Unknown operation '" + opName + "'");

        kernel::Body target = ctx.body("target");
        std::vector<kernel::Body> tools;
        for (const auto& id : ctx.bodyIds("tools")) {
            if (id == target.id) throw FeatureError("A body cannot be combined with itself");
            const kernel::Body* t = ctx.state().find(id);
            if (!t) throw FeatureError("Tool body '" + id + "' no longer exists");
            tools.push_back(*t);
        }
        if (tools.empty()) throw FeatureError("Select at least one tool body");

        ctx.state().replace(kernel::boolean(op, target, tools, ctx.featureId()));
        const bool keep = ctx.has("keepTools") && ctx.record().params["keepTools"].get<bool>();
        if (!keep)
            for (const auto& t : tools) ctx.state().remove(t.id);
    }
};

// params: target, and either { origin, normal } (a plane) or tool (a body id)
class SplitBodyFeature final : public FeatureType {
public:
    std::string type() const override { return "split_body"; }
    std::string displayName() const override { return "Split Body"; }
    void execute(FeatureContext& ctx) const override {
        kernel::Body target = ctx.body("target");
        std::vector<kernel::Body> pieces;
        if (ctx.has("tool")) {
            kernel::Body tool = ctx.body("tool");
            if (tool.id == target.id) throw FeatureError("A body cannot split itself");
            pieces = kernel::splitByBody(target, tool, ctx.featureId());
        } else {
            pieces = kernel::splitByPlane(target, ctx.point("origin"), ctx.direction("normal", {0, 0, 1}),
                                          ctx.featureId());
        }
        ctx.state().replace(pieces.front());
        for (std::size_t i = 1; i < pieces.size(); ++i) ctx.state().add(pieces[i]);
    }
};

// params: edges[] ("body|edge" refs; bare names use params.body), radius
class FilletFeature final : public FeatureType {
public:
    std::string type() const override { return "fillet"; }
    std::string displayName() const override { return "Fillet"; }
    void execute(FeatureContext& ctx) const override {
        const double r = ctx.length("radius");
        for (const auto& [id, names] : ctx.refsByBody("edges")) {
            if (names.empty()) throw FeatureError("Select the edges to round");
            ctx.state().replace(kernel::fillet(*ctx.state().find(id), names, r, ctx.featureId()));
        }
    }
};

// params: edges[] ("body|edge" refs; bare names use params.body), distance
class ChamferFeature final : public FeatureType {
public:
    std::string type() const override { return "chamfer"; }
    std::string displayName() const override { return "Chamfer"; }
    void execute(FeatureContext& ctx) const override {
        const double d = ctx.length("distance");
        for (const auto& [id, names] : ctx.refsByBody("edges")) {
            if (names.empty()) throw FeatureError("Select the edges to bevel");
            ctx.state().replace(kernel::chamfer(*ctx.state().find(id), names, d, ctx.featureId()));
        }
    }
};

}  // namespace

void registerSolidFeatures(FeatureRegistry& r);  // solid_features.cpp
void registerSurfaceFeatures(FeatureRegistry& r);  // surface_features.cpp

void registerBuiltinFeatures(FeatureRegistry& r) {
    registerSolidFeatures(r);
    registerSurfaceFeatures(r);
    r.add(std::make_unique<BoxFeature>());
    r.add(std::make_unique<CylinderFeature>());
    r.add(std::make_unique<SphereFeature>());
    r.add(std::make_unique<CombineFeature>());
    r.add(std::make_unique<SplitBodyFeature>());
    r.add(std::make_unique<FilletFeature>());
    r.add(std::make_unique<ChamferFeature>());
}

}  // namespace modeler::features
