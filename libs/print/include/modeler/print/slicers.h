// Detection of installed slicers, so a plate can be opened in one of them.
// Slicer names are used only to identify compatible programs. Nothing here
// starts a program: openCommand() returns the command line for the caller
// (the application starts it detached).
// SPDX-License-Identifier: MIT
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace modeler::print {

enum class SlicerPlatform { Windows, Linux, MacOS };

enum class SlicerInstallKind {
    Executable,  // a program file (Windows .exe, a binary on the Linux PATH)
    AppImage,    // a Linux AppImage
    Flatpak,     // a Linux Flatpak export (a launcher script named after the app id)
    MacBundle,   // a macOS .app bundle
};

struct SlicerInfo {
    std::string id;           // "cura", "prusaslicer", "orcaslicer", "bambustudio", "crealityprint", "superslicer"
    std::string name;         // display name, e.g. "PrusaSlicer"
    std::filesystem::path executable;  // program, AppImage, Flatpak launcher or .app bundle
    SlicerInstallKind kind = SlicerInstallKind::Executable;
    SlicerPlatform platform = SlicerPlatform::Windows;
    std::string version;      // from the folder or file name when it has one, else empty

    // The command line that opens `file` in this slicer: argv[0] is the
    // program. On macOS: open -a <bundle> <file>.
    std::vector<std::string> openCommand(const std::filesystem::path& file) const;
};

// Where to look. system() fills it for the running platform; tests fill it
// with folders of their own.
struct SlicerSearchRoots {
    SlicerPlatform platform = SlicerPlatform::Windows;
    // Windows: Program Files, Program Files (x86), %LOCALAPPDATA%\Programs, %LOCALAPPDATA%.
    std::vector<std::filesystem::path> programDirs;
    // Linux: the PATH folders.
    std::vector<std::filesystem::path> pathDirs;
    // Linux: Flatpak export folders (…/flatpak/exports/bin).
    std::vector<std::filesystem::path> flatpakDirs;
    // Linux: folders with AppImages (~/Applications, ~/Downloads, ~/.local/bin, /opt).
    std::vector<std::filesystem::path> appImageDirs;
    // macOS: /Applications and ~/Applications.
    std::vector<std::filesystem::path> macAppDirs;

    static SlicerSearchRoots system();
};

struct KnownSlicer {
    std::string id, name;
};
// The slicers this module knows, in the order they are listed.
const std::vector<KnownSlicer>& knownSlicers();

// Installed slicers, one entry per slicer (the newest version found first in
// the search order wins), in the order of knownSlicers().
std::vector<SlicerInfo> detectSlicers(const SlicerSearchRoots& roots);
std::vector<SlicerInfo> detectSlicers();

}  // namespace modeler::print
