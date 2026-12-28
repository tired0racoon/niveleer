// Shared code of the parts package: parameter readers, placement of finished
// part bodies, registration and the bill-of-materials description.
// SPDX-License-Identifier: MIT
#include "parts_internal.h"

#include "modeler/core/expression.h"
#include "support.h"

#include <gp_Ax1.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace modeler::generators::parts {

using namespace support;
using features::FeatureError;

std::string num(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", std::round(v * 1000.0) / 1000.0);
    return buf;
}

ParamReader readerOf(features::FeatureContext& ctx) {
    ParamReader r;
    r.text = [&ctx](const std::string& k, const std::string& f) { return ctx.string(k, f); };
    r.length = [&ctx](const std::string& k, double f, double lo, double hi, const std::string& label) {
        return lengthIn(ctx, k, f, lo, hi, label);
    };
    r.flag = [&ctx](const std::string& k, bool f) { return ctx.flag(k, f); };
    r.choice = [&ctx](const std::string& k, const std::string& f, const std::vector<std::string>& allowed,
                      const std::string& label) { return choiceIn(ctx, k, f, allowed, label); };
    r.hole = findHole(ctx.state(), ctx.record().params);
    return r;
}

ParamReader readerOf(const nlohmann::json& params, const features::ModelState& state) {
    ParamReader r = readerOf(params);
    try {
        r.hole = findHole(state, params);
    } catch (...) {
    }
    return r;
}

std::string ParamReader::size(const std::string& key, const std::string& fallback, const std::string& type) const {
    const std::string v = text(key, "auto");
    if (v != "auto" && !v.empty()) return v;
    if (hole) {
        const std::string s = sizeForHole(type, *hole);
        if (!s.empty()) return s;
    }
    return fallback;
}

void requireFlatPlacement(const ParamReader& p) {
    if (p.hole) throw FeatureError("This part does not go into a hole: pick a flat face to place it on");
}

ParamReader readerOf(const nlohmann::json& params) {
    // Copies the params: the reader may outlive the caller's temporary.
    auto p = std::make_shared<nlohmann::json>(params.is_object() ? params : nlohmann::json::object());
    ParamReader r;
    r.text = [p](const std::string& k, const std::string& f) {
        auto it = p->find(k);
        return it != p->end() && it->is_string() ? it->get<std::string>() : f;
    };
    r.length = [p](const std::string& k, double f, double lo, double hi, const std::string&) {
        auto it = p->find(k);
        if (it == p->end() || it->is_null()) return f;
        double v = f;
        try {
            if (it->is_number()) v = it->get<double>();
            else if (it->is_string())
                v = core::evaluateExpression(it->get<std::string>(), core::ValueKind::Length,
                                             [](const std::string&) { return std::optional<core::Quantity>(); });
        } catch (...) {
            return f;
        }
        return std::isfinite(v) && v >= lo - 1e-9 && v <= hi + 1e-9 ? v : f;
    };
    r.flag = [p](const std::string& k, bool f) {
        auto it = p->find(k);
        if (it == p->end()) return f;
        if (it->is_boolean()) return it->get<bool>();
        if (it->is_string()) return it->get<std::string>() == "true";
        return f;
    };
    r.choice = [p](const std::string& k, const std::string& f, const std::vector<std::string>& allowed,
                   const std::string&) {
        auto it = p->find(k);
        if (it == p->end() || !it->is_string()) return f;
        const std::string v = it->get<std::string>();
        return std::find(allowed.begin(), allowed.end(), v) != allowed.end() ? v : f;
    };
    return r;
}

int copiesOf(const nlohmann::json& params) {
    if (!params.is_object()) return 1;
    auto it = params.find("points");
    if (it == params.end() || !it->is_array() || it->empty()) return 1;
    if ((*it)[0].is_array()) return 1 + static_cast<int>(it->size());
    return 2;  // a single [x, y, z] point
}

void placeParts(features::FeatureContext& ctx, const std::vector<PartBody>& bodies, bool flipStandalone,
                const std::string& rolePrefix, const HoleSeat* hole, double seatDepth) {
    if (hole) {
        Frame f = hole->top;
        f.origin = {f.origin.x - f.normal.x * seatDepth, f.origin.y - f.normal.y * seatDepth, f.origin.z - f.normal.z * seatDepth};
        if (ctx.has("rotation")) f = rotatedAboutNormal(f, ctx.angle("rotation"));
        gp_Trsf turn;
        if (ctx.flag("flip", false)) turn.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)), kPi);
        const std::string fid = ctx.featureId();
        for (const auto& b : bodies)
            addNew(ctx, placedBody(fid + b.suffix, b.name, moved(b.shape, turn), toWorld(f), fid, rolesInFrame(Frame{}, rolePrefix)));
        return;
    }
    const Placement place = placeOnFace(ctx, false);
    const bool standalone = place.bodyId.empty();
    bool flip = ctx.flag("flip", false);
    if (standalone) flip = flip != flipStandalone;

    gp_Trsf turn;
    if (flip) turn.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)), kPi);
    double lift = 0;
    if (standalone) {
        double zmin = 1e300;
        for (const auto& b : bodies) zmin = std::min(zmin, localBounds(moved(b.shape, turn), Frame{}).first.Z());
        if (zmin < 1e299) lift = -zmin;
    }

    std::vector<Vec3> at{{0, 0, 0}};
    for (const Vec3& p : pointsIn(ctx, "points")) {
        Vec3 q = toLocal(place.frame, p);
        q.z = 0;
        at.push_back(q);
    }
    const gp_Trsf world = toWorld(place.frame);
    const std::string fid = ctx.featureId();
    for (std::size_t k = 0; k < at.size(); ++k) {
        gp_Trsf shift;
        shift.SetTranslation(gp_Vec(at[k].x, at[k].y, lift));
        const gp_Trsf t = shift * turn;
        for (const auto& b : bodies) {
            const std::string id = fid + b.suffix + (k ? "." + std::to_string(k + 1) : std::string());
            addNew(ctx, placedBody(id, b.name, moved(b.shape, t), world, fid, rolesInFrame(Frame{}, rolePrefix)));
        }
    }
}

namespace {

using Describer = PartInfo (*)(const ParamReader&);

struct TypeEntry {
    const char* type;
    Describer describe;
};

const TypeEntry kTypes[] = {
    {"part_screw", &describeScrew},       {"part_nut", &describeNut},
    {"part_washer", &describeWasher},     {"part_insert", &describeInsert},
    {"part_bearing", &describeBearing},   {"part_linear_bearing", &describeLinearBearing},
    {"part_profile", &describeProfile},   {"part_stepper", &describeStepper},
    {"part_rail", &describeRail},         {"part_pulley", &describePulley},
    {"part_corner_bracket", &describeCornerBracket},
};

}  // namespace

bool isPartType(const std::string& type) {
    for (const auto& e : kTypes)
        if (type == e.type) return true;
    return false;
}

namespace {

std::optional<PartInfo> describeWith(const std::string& type, const nlohmann::json& params,
                                     const features::ModelState* state) {
    for (const auto& e : kTypes) {
        if (type != e.type) continue;
        try {
            PartInfo info = e.describe(state ? readerOf(params, *state) : readerOf(params));
            info.quantity = copiesOf(params);
            return info;
        } catch (...) {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

const char* sizeKey(const std::string& type) {
    if (type == "part_bearing") return "bearing";
    if (type == "part_screw" || type == "part_nut" || type == "part_washer" || type == "part_insert" ||
        type == "part_linear_bearing")
        return "size";
    return nullptr;
}

}  // namespace

std::optional<PartInfo> describe(const std::string& type, const nlohmann::json& params) {
    return describeWith(type, params, nullptr);
}

std::optional<PartInfo> describe(const std::string& type, const nlohmann::json& params,
                                 const features::ModelState& state) {
    return describeWith(type, params, &state);
}

nlohmann::json prefill(const std::string& type, nlohmann::json params, const features::ModelState& state) {
    if (!isPartType(type) || !params.is_object()) return params;
    std::optional<HoleSeat> hole;
    try {
        hole = findHole(state, params);
    } catch (...) {
        return params;
    }
    if (!hole) return params;
    if (const char* key = sizeKey(type)) {
        auto it = params.find(key);
        if (it == params.end() || !it->is_string() || it->get<std::string>() == "auto") {
            const std::string s = sizeForHole(type, *hole);
            if (!s.empty()) params[key] = s;
        }
    }
    params["position"] = nlohmann::json::array({hole->top.origin.x, hole->top.origin.y, hole->top.origin.z});
    return params;
}

void registerPartFeatures(features::FeatureRegistry& registry) {
    registry.add(makeScrewFeature());
    registry.add(makeNutFeature());
    registry.add(makeWasherFeature());
    registry.add(makeInsertFeature());
    registry.add(makeBearingFeature());
    registry.add(makeLinearBearingFeature());
    registry.add(makeProfileFeature());
    registry.add(makeStepperFeature());
    registry.add(makeRailFeature());
    registry.add(makePulleyFeature());
    registry.add(makeCornerBracketFeature());
}

std::vector<features::CommandDescriptor> partCommands() {
    return {screwCommand(),   nutCommand(),           washerCommand(),  insertCommand(), bearingCommand(),
            linearBearingCommand(), profileCommand(), stepperCommand(), railCommand(),
            pulleyCommand(),  cornerBracketCommand()};
}

}  // namespace modeler::generators::parts
