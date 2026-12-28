// The parts of the design settings extension (not installed).
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/assist/design_settings.h"

#include <cmath>
#include <stdexcept>

namespace modeler::assist::settings {

inline double round2(double v) {
    const double r = std::round(v * 100.0) / 100.0;
    return r == 0 ? 0 : r;
}
inline Json objectExtra(const core::Document& doc, const char* key) {
    Json j = doc.extra(key);
    return j.is_object() ? j : Json::object();
}
inline void storeExtra(core::Document& doc, const char* key, const Json& j) { doc.setExtra(key, j.empty() ? Json() : j); }
// "#rrggbb"; throws when the text is no colour.
std::string colorText(const Json& value);
// The entry of `known` equal to `given` without regard to case; throws a
// message listing them.
std::string oneOf(const std::string& what, const std::string& given, const std::vector<std::string>& known);

// looks.cpp
std::string bodyLook(const std::string& key, const Json& op, const std::vector<std::string>& bodies, OpContext& ctx);
std::string runFace(const Json& op, OpContext& ctx);
void describeLook(const core::Document& doc, const std::string& bodyId, Json& out);

// print_ops.cpp
std::string runPrint(const Json& op, OpContext& ctx, const print::ProfileLibrary& lib);
std::string runPlace(const Json& op, OpContext& ctx, const print::ProfileLibrary& lib);
std::string runArrange(const Json& op, OpContext& ctx, const print::ProfileLibrary& lib);
std::string runCheckSettings(const Json& op, OpContext& ctx);
void describePrintBody(const core::Document& doc, const std::string& bodyId, Json& out);
void describePrint(const core::Document& doc, Json& out);
Json printReport(const Json& args, const features::Model& model, const print::ProfileLibrary& lib);
Json checkReport(const Json& args, const features::Model& model, const std::set<std::string>& hidden,
                 const print::ProfileLibrary& lib);

// render_ops.cpp
std::string runRender(const Json& op, OpContext& ctx);
void describeRender(const core::Document& doc, Json& out);
Json renderReport(const features::Model& model);

// publish_ops.cpp
std::string runPublish(const Json& op, OpContext& ctx, const std::filesystem::path& documentPath);
void describePublish(const core::Document& doc, Json& out);
Json publishReport(const Json& args, const features::Model& model, const std::filesystem::path& documentPath);

}  // namespace modeler::assist::settings
