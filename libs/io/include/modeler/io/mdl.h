// Native document format (.mdl): a ZIP archive containing
//   document.json   parameters and feature timeline (core::Document::toJson)
//   manifest.json   application name/version that wrote the file
//   cache/<feature-id>.json      the saved result of a plugin feature (see
//   cache/<feature-id>.<n>.brep  core::FeatureGeometry): bodies as BRep text, so
//                                the design opens without the plugin
// A plain .json file with the same content as document.json is also accepted.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/document.h"

#include <filesystem>
#include <stdexcept>

namespace modeler::io {

class IoError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

void saveDocument(const core::Document& doc, const std::filesystem::path& path);
core::Document loadDocument(const std::filesystem::path& path);

}  // namespace modeler::io
