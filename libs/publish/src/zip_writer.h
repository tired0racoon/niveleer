// ZIP archive of files on disk (libzip).
// SPDX-License-Identifier: MIT
#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace modeler::publish::detail {

// entries: (name in the archive, file on disk). Returns an error text, empty on success.
std::string writeZip(const std::filesystem::path& path,
                     const std::vector<std::pair<std::string, std::filesystem::path>>& entries);

}  // namespace modeler::publish::detail
