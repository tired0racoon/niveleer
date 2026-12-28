// Ops and reports for the settings kept with a design besides its timeline:
//
//   body {color, material, look}   looks of bodies   (extras "colors", "render", "textures")
//   face {color, texture}          looks of faces
//   print, place, arrange          the print layout  (extra "print")
//   check_settings                 the print check   (extra "analysis")
//   render                         scene and light   (extra "render")
//   publish                        the listing       (extras "publish", "provenance")
//
// and the reports print, check, render and publish. The window and
// niveleer-cli give the same object to the assistant tools (Workspace::extensions).
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/assist/extension.h"
#include "modeler/print/profiles.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace modeler::assist {

struct DesignSettingsHost {
    // Built-in and the user's print profiles; empty: the built-in ones.
    std::function<print::ProfileLibrary()> profiles;
    // The design file (title default, relative picture paths); may be empty.
    std::function<std::filesystem::path()> documentPath;
};
std::unique_ptr<Extension> makeDesignSettings(DesignSettingsHost host);

// The names the render settings use. The window draws them (render_panel.cpp,
// render_scenes.cpp); its self test checks that both lists agree.
struct SceneName {
    std::string id;
    std::string light;  // the light that suits it
};
const std::vector<std::string>& renderMaterials();
const std::vector<std::string>& renderLights();
const std::vector<SceneName>& renderSceneNames();

}  // namespace modeler::assist
