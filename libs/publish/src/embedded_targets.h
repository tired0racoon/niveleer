// The target files of resources/publish/targets, compiled in (see CMakeLists.txt).
// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>

namespace modeler::publish::detail {

struct EmbeddedTarget {
    const char* name;  // file name
    const char* json;
};
extern const EmbeddedTarget kEmbeddedTargets[];
extern const std::size_t kEmbeddedTargetCount;

}  // namespace modeler::publish::detail
