// Fit clearance shared by every printing generator (holes, threads, snap fits,
// pins, hinges). The order is: the feature's own "clearance" param, then the
// document parameter "fit_clearance" (set by tolerance calibration or the
// material profile), then 0.2 mm.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/model.h"

namespace modeler::features {

inline constexpr const char* kFitClearanceParameter = "fit_clearance";
inline constexpr double kDefaultFitClearance = 0.2;  // mm

inline double fitClearance(const FeatureContext& ctx) {
    if (ctx.has("clearance")) return ctx.length("clearance");
    std::string error;
    if (auto v = ctx.evaluate(kFitClearanceParameter, core::ValueKind::Length, error)) return *v;
    return kDefaultFitClearance;
}

}  // namespace modeler::features
