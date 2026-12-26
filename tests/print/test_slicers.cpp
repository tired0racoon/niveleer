// SPDX-License-Identifier: MIT
#include "modeler/print/slicers.h"
#include "test_util.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace modeler::print;

namespace {

const SlicerInfo* find(const std::vector<SlicerInfo>& list, const std::string& id) {
    for (const auto& s : list)
        if (s.id == id) return &s;
    return nullptr;
}

}  // namespace

TEST_CASE("Known slicers", "[print][slicers]") {
    const auto& known = knownSlicers();
    CHECK(known.size() == 6);
    for (const char* id : {"cura", "prusaslicer", "orcaslicer", "bambustudio", "crealityprint", "superslicer"})
        CHECK(std::any_of(known.begin(), known.end(), [&](const KnownSlicer& k) { return k.id == id; }));
}

TEST_CASE("Slicers are found in Windows install folders", "[print][slicers]") {
    print_test::TempDir t("slicers-win");
    const auto pf = t / "Program Files", local = t / "Local";
    print_test::touch(pf / "UltiMaker Cura 5.7.2" / "UltiMaker-Cura.exe");
    print_test::touch(pf / "UltiMaker Cura 5.10.0" / "UltiMaker-Cura.exe");
    print_test::touch(pf / "UltiMaker Cura 5.8.1" / "UltiMaker-Cura.exe");
    print_test::touch(pf / "Prusa3D" / "PrusaSlicer" / "prusa-slicer.exe");
    print_test::touch(pf / "Creality" / "Creality Print 6.0" / "CrealityPrint.exe");
    print_test::touch(pf / "Bambu Studio" / "readme.txt");  // no program: not found
    print_test::touch(local / "Programs" / "OrcaSlicer" / "orca-slicer.exe");

    SlicerSearchRoots roots;
    roots.platform = SlicerPlatform::Windows;
    roots.programDirs = {pf, local / "Programs", local};
    const auto found = detectSlicers(roots);
    CHECK(found.size() == 4);
    const auto* cura = find(found, "cura");
    REQUIRE(cura);
    CHECK(cura->version == "5.10.0");  // the newest
    CHECK(cura->executable == pf / "UltiMaker Cura 5.10.0" / "UltiMaker-Cura.exe");
    CHECK(cura->name == "UltiMaker Cura");
    const auto* prusa = find(found, "prusaslicer");
    REQUIRE(prusa);
    CHECK(prusa->executable.filename() == "prusa-slicer.exe");
    const auto cmd = prusa->openCommand(t / "plate 1.3mf");
    REQUIRE(cmd.size() == 2);
    CHECK(cmd[1].find("plate 1.3mf") != std::string::npos);
    REQUIRE(find(found, "orcaslicer"));
    CHECK(find(found, "orcaslicer")->kind == SlicerInstallKind::Executable);
    REQUIRE(find(found, "crealityprint"));
    CHECK(find(found, "crealityprint")->version == "6.0");
    CHECK_FALSE(find(found, "bambustudio"));
    // The order follows knownSlicers().
    CHECK(found.front().id == "cura");
}

TEST_CASE("Slicers are found on Linux: PATH, Flatpak and AppImages", "[print][slicers]") {
    print_test::TempDir t("slicers-linux");
    print_test::touch(t / "bin" / "prusa-slicer");
    print_test::touch(t / "flatpak" / "com.bambulab.BambuStudio");
    print_test::touch(t / "Applications" / "OrcaSlicer_Linux_V2.1.1.AppImage");
    print_test::touch(t / "Applications" / "OrcaSlicer_Linux_V2.2.0.AppImage");
    print_test::touch(t / "Applications" / "UltiMaker-Cura-5.8.1-linux-X64.AppImage");
    print_test::touch(t / "Applications" / "SuperSlicer-notes.txt");

    SlicerSearchRoots roots;
    roots.platform = SlicerPlatform::Linux;
    roots.pathDirs = {t / "missing", t / "bin"};
    roots.flatpakDirs = {t / "flatpak"};
    roots.appImageDirs = {t / "Applications"};
    const auto found = detectSlicers(roots);
    CHECK(found.size() == 4);
    REQUIRE(find(found, "prusaslicer"));
    CHECK(find(found, "prusaslicer")->kind == SlicerInstallKind::Executable);
    REQUIRE(find(found, "bambustudio"));
    CHECK(find(found, "bambustudio")->kind == SlicerInstallKind::Flatpak);
    const auto* orca = find(found, "orcaslicer");
    REQUIRE(orca);
    CHECK(orca->kind == SlicerInstallKind::AppImage);
    CHECK(orca->version == "2.2.0");
    REQUIRE(find(found, "cura"));
    CHECK(find(found, "cura")->version == "5.8.1");
    CHECK_FALSE(find(found, "superslicer"));
    const auto cmd = orca->openCommand("/tmp/x.3mf");
    REQUIRE(cmd.size() == 2);
    CHECK(cmd[1] == "/tmp/x.3mf");
}

TEST_CASE("Slicers are found as macOS bundles and opened with open -a", "[print][slicers]") {
    print_test::TempDir t("slicers-mac");
    std::filesystem::create_directories(t / "Applications" / "PrusaSlicer.app" / "Contents");
    std::filesystem::create_directories(t / "Applications" / "Bambu Studio.app");
    std::filesystem::create_directories(t / "home" / "Applications" / "OrcaSlicer.app");
    print_test::touch(t / "Applications" / "SuperSlicer.app");  // a file, not a bundle

    SlicerSearchRoots roots;
    roots.platform = SlicerPlatform::MacOS;
    roots.macAppDirs = {t / "Applications", t / "home" / "Applications"};
    const auto found = detectSlicers(roots);
    CHECK(found.size() == 3);
    const auto* prusa = find(found, "prusaslicer");
    REQUIRE(prusa);
    CHECK(prusa->kind == SlicerInstallKind::MacBundle);
    const auto cmd = prusa->openCommand("/Users/me/plate.3mf");
    REQUIRE(cmd.size() == 4);
    CHECK(cmd[0] == "open");
    CHECK(cmd[1] == "-a");
    CHECK(cmd[2].find("PrusaSlicer.app") != std::string::npos);
    CHECK(cmd[3] == "/Users/me/plate.3mf");
    CHECK(find(found, "bambustudio"));
    CHECK(find(found, "orcaslicer"));
    CHECK_FALSE(find(found, "superslicer"));
}

TEST_CASE("The system search roots are filled for this platform", "[print][slicers]") {
    const auto roots = SlicerSearchRoots::system();
#if defined(_WIN32)
    CHECK(roots.platform == SlicerPlatform::Windows);
    CHECK_FALSE(roots.programDirs.empty());
#elif defined(__APPLE__)
    CHECK(roots.platform == SlicerPlatform::MacOS);
#else
    CHECK(roots.platform == SlicerPlatform::Linux);
    CHECK_FALSE(roots.flatpakDirs.empty());
#endif
}
