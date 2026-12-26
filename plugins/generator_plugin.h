// Shared body of the built-in generator plugins: registers the history
// features of a package (owned by the plugin, in its own registry) and the
// commands that create them (SDK v4 native path, see docs/plugin-sdk.md).
// SPDX-License-Identifier: MIT
#pragma once

#include <modeler/sdk/native.h>

#include <set>
#include <string>
#include <vector>

namespace modeler::plugins {

// Registers every type of `types` and the commands. A command whose feature
// type the host refused (another toolchain) is left out: it would only make
// features nobody can compute. Commands without a feature type (actions the
// application runs itself) are always registered.
inline bool registerPackage(sdk::IPluginHost* host, features::FeatureRegistry& types,
                            const std::vector<features::CommandDescriptor>& commands) {
    if (!host || host->sdkVersion() < 4) return false;
    std::set<std::string> accepted;
    for (const std::string& t : types.types())
        if (const features::FeatureType* ft = types.find(t))
            if (host->registerFeature(const_cast<features::FeatureType*>(ft))) accepted.insert(t);
    for (const auto& c : commands) {
        if (!c.featureType.empty() && !accepted.count(c.featureType)) continue;
        const std::string json = features::toJson(c).dump();
        host->registerCommand(json.c_str());
    }
    return true;
}

}  // namespace modeler::plugins
