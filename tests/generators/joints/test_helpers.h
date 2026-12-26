// Small helpers for the generator tests.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/model.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

namespace gentest {

using modeler::core::Json;

inline Json boxParams(double x, double y, double z, double w, double d, double h) {
    return {{"width", w}, {"depth", d}, {"height", h}, {"corner", Json::array({x, y, z})}};
}

// Recomputes and requires the feature to have computed (warnings allowed).
inline void requireOk(modeler::features::Model& m, const std::string& featureId) {
    m.recompute();
    const auto st = m.status(featureId);
    INFO("feature " << featureId << ": " << st.message);
    REQUIRE((st.health == modeler::features::FeatureHealth::Ok ||
             st.health == modeler::features::FeatureHealth::Warning));
}

inline void requireError(modeler::features::Model& m, const std::string& featureId) {
    m.recompute();
    REQUIRE(m.status(featureId).health == modeler::features::FeatureHealth::Error);
}

// The id is taken by value (string_view) so GCC does not flag the result as
// a reference into a temporary id string.
inline const modeler::kernel::Body& body(const modeler::features::Model& m, std::string_view id) {
    const modeler::kernel::Body* b = m.body(std::string(id));
    INFO("body " << id);
    REQUIRE(b);
    return *b;
}

inline double volume(const modeler::features::Model& m, const std::string& id) {
    return modeler::kernel::massProperties(body(m, id)).volume;
}

inline void setClearance(modeler::core::Document& doc, double mm) {
    doc.setParameter({"fit_clearance", std::to_string(mm) + " mm", modeler::core::ValueKind::Length, ""});
}

}  // namespace gentest
