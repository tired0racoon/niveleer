// Extension points of niveleer-cli. A package adds its own source file to this
// folder (it is picked up by the CMake glob) and registers commands and
// feature types with a static CliRegistrar, so packages never edit main.cpp.
//
//   static modeler::cli::CliRegistrar reg{{"analyze", "analyze <document> [--options <json>]", &runAnalyze}};
//   static modeler::cli::FeatureRegistrar feats{&modeler::generators::registerFastenerFeatures};
//
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/command_descriptor.h"
#include "modeler/features/model.h"
#include "modeler/pluginhost/plugin_manager.h"

#include <string>
#include <vector>

namespace modeler::cli {

struct CliContext {
    std::vector<std::string> args;  // args[0] = command, args[1] = document path, then the rest
    features::Model& model;         // recomputed document
    pluginhost::PluginManager& plugins;
    std::string options;            // --options value, "{}" by default
    std::string format;             // --format value, may be empty
};

// A command with needsDocument = false runs before any document is loaded;
// ctx.model is then an empty model and args[1..] are its own arguments.

struct CliCommand {
    const char* name;
    const char* usage;  // one line without the program name
    int (*run)(CliContext& ctx);  // exit code: 0 ok, 1 usage, 2 document errors, 3 output failure
    bool needsDocument = true;
};

// Full path of the running niveleer-cli (set by main).
inline std::string& programPath() {
    static std::string path;
    return path;
}

inline std::vector<CliCommand>& cliCommands() {
    static std::vector<CliCommand> commands;
    return commands;
}

using FeatureRegisterFn = void (*)(features::FeatureRegistry&);
inline std::vector<FeatureRegisterFn>& featureRegistrars() {
    static std::vector<FeatureRegisterFn> fns;
    return fns;
}

struct CliRegistrar {
    explicit CliRegistrar(CliCommand c) { cliCommands().push_back(c); }
};
struct FeatureRegistrar {
    explicit FeatureRegistrar(FeatureRegisterFn fn) { featureRegistrars().push_back(fn); }
};

// Command descriptors of a package: the AI tools (types, apply) learn its
// feature parameters from them.
using DescriptorSourceFn = std::vector<features::CommandDescriptor> (*)();
inline std::vector<DescriptorSourceFn>& descriptorSources() {
    static std::vector<DescriptorSourceFn> fns;
    return fns;
}
struct DescriptorRegistrar {
    explicit DescriptorRegistrar(DescriptorSourceFn fn) { descriptorSources().push_back(fn); }
};

}  // namespace modeler::cli
