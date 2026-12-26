// Exchange formats plugin: entry point. Registers the importers and exporters
// of cad.cpp (STEP, IGES, BREP), mesh_export.cpp (STL, OBJ, PLY, glTF, 3MF)
// and mesh_import.cpp (STL, OBJ).
// SPDX-License-Identifier: MIT
#include "common.h"

#include <Message.hxx>
#include <Message_Messenger.hxx>
#include <Message_PrinterOStream.hxx>

namespace formats {

std::vector<BodyMesh> collectMeshes(IExportContext& ctx, const char* optionsJson, IReporter& rep) {
    std::string_view opts = optionsJson ? optionsJson : "{}";
    TessellationOptions tess;
    tess.linearDeflection = jsonNumber(opts, "deflection", 0.01);
    tess.angularDeflection = jsonNumber(opts, "angle", 0.5);
    const bool visibleOnly = jsonBool(opts, "visibleOnly", true);
    std::vector<BodyMesh> out;
    for (std::size_t i = 0; i < ctx.bodyCount(); ++i) {
        if (visibleOnly && !ctx.bodyVisible(i)) continue;
        MeshView v;
        if (!ctx.tessellate(i, tess, &v) || v.triangleCount == 0) {
            report(rep, LogLevel::Warning, std::string("Could not tessellate body '") + ctx.bodyName(i) + "'");
            continue;
        }
        BodyMesh m;
        m.name = ctx.bodyName(i);
        m.positions.assign(v.positions, v.positions + v.vertexCount * 3);
        if (v.normals) m.normals.assign(v.normals, v.normals + v.vertexCount * 3);
        m.indices.reserve(v.triangleCount * 3);
        for (std::size_t k = 0; k < v.triangleCount * 3; ++k)
            if (v.indices[k] < v.vertexCount) m.indices.push_back(v.indices[k]);
        m.indices.resize(m.indices.size() / 3 * 3);
        out.push_back(std::move(m));
    }
    if (out.empty()) report(rep, LogLevel::Error, "Nothing to export: no visible solid bodies");
    return out;
}

}  // namespace formats

namespace {

using namespace modeler::sdk;

bool initialize(IPluginHost* host) {
    // The OCCT translators print progress to stdout; the host has its own log.
    Message::DefaultMessenger()->RemovePrinters(STANDARD_TYPE(Message_PrinterOStream));
    for (IExporter* e : formats::cadExporters())
        if (!host->registerExporter(e)) return false;
    for (IExporter* e : formats::meshExporters())
        if (!host->registerExporter(e)) return false;
    if (host->sdkVersion() >= 2) {
        for (IImporter* i : formats::cadImporters())
            if (!host->registerImporter(i)) return false;
        for (IImporter* i : formats::meshImporters())
            if (!host->registerImporter(i)) return false;
    }
    return true;
}

void shutdown() {}

const PluginInfo g_info{
    kSdkVersion, "org.modeler.formats", "Exchange formats", "1.0.0", "MIT", &initialize, &shutdown,
    "Import and export: STEP, IGES and BREP keep exact geometry for other CAD systems; STL, 3MF, OBJ, PLY "
    "and glTF carry meshes for 3D printing, games and the web.",
};

}  // namespace

MODELER_PLUGIN_EXPORT const PluginInfo* modeler_plugin_entry(std::uint32_t hostSdkVersion) {
    return hostSdkVersion >= 2 ? &g_info : nullptr;
}
