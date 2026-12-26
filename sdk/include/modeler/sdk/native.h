// Niveleer plugin SDK 4: the native C++ path for history features.
//
// A history feature is computed every time the design recomputes, inside the
// host's model, on the host's geometry objects. It is therefore written against
// the C++ feature API (modeler/features/model.h) instead of the plain C
// interfaces of plugin.h, and the plugin links the `modeler_features` library.
//
// Requirements:
//  - the plugin is built with the same toolchain as the host: the same compiler
//    and major version, standard library and debug/release runtime, and the same
//    native API version. Put MODELER_SDK_TOOLCHAIN in PluginInfo::toolchain; the
//    host compares it with its own tag and refuses the plugin's features on a
//    mismatch (its exporters, mesh processors, checks and other plain C parts
//    still load). Build plugins with the SDK of the Niveleer release they target;
//  - the plugin builds with the same OpenCascade version as the host and uses the
//    host's OpenCascade libraries (it does not ship its own copy);
//  - FeatureType::type() is a stable, plugin-unique key such as
//    "com.example.gear": it is stored in every design that uses the feature;
//  - FeatureType objects are owned by the plugin and stay alive until shutdown().
//    The host removes them from its registry before it calls shutdown().
//
// A design that uses a feature whose plugin is missing still opens: the host
// saves the feature's resulting bodies in the .mdl file and uses them, marking
// the feature "Needs plugin '<id>'". See docs/plugin-sdk.md.
//
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/sdk/plugin.h"

#include "modeler/features/command_descriptor.h"
#include "modeler/features/model.h"

#include <string>

namespace modeler::sdk {

// Registers a feature type and, optionally, the command that creates it. Returns
// false when the host refused the feature (wrong toolchain, taken key) or runs an
// SDK older than 4.
inline bool registerNativeFeature(IPluginHost* host, features::FeatureType* type,
                                  const features::CommandDescriptor* command = nullptr) {
    if (!host || !type || host->sdkVersion() < 4) return false;
    if (!host->registerFeature(type)) return false;
    if (command) {
        const std::string json = features::toJson(*command).dump();
        host->registerCommand(json.c_str());  // a refused command leaves the feature usable
    }
    return true;
}

// True when this module was built with the host's toolchain.
inline bool sameToolchainAsHost(const IPluginHost* host) {
    if (!host || host->sdkVersion() < 4) return false;
    const char* tag = host->hostToolchain();
    return tag && std::string(tag) == MODELER_SDK_TOOLCHAIN;
}

}  // namespace modeler::sdk
