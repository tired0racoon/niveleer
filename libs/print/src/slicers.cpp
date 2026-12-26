// SPDX-License-Identifier: MIT
#include "modeler/print/slicers.h"

#include "util.h"

#include <algorithm>
#include <cstdlib>
#include <optional>

#if defined(_WIN32)
#  include <windows.h>
#endif

namespace modeler::print {

namespace fs = std::filesystem;

namespace {

// Install locations of each slicer. Folder and file patterns use '*' and '?'
// and match without regard to case; '/' separates folder levels.
struct Spec {
    const char* id;
    const char* name;
    std::vector<std::string> winFolders;
    std::vector<std::string> winExes;
    std::vector<std::string> linuxBins;
    std::vector<std::string> flatpakIds;
    std::vector<std::string> appImages;
    std::vector<std::string> macBundles;
};

const std::vector<Spec>& specs() {
    static const std::vector<Spec> s = {
        {"cura", "UltiMaker Cura",
         {"UltiMaker Cura*", "Ultimaker Cura*"},
         {"UltiMaker-Cura.exe", "Ultimaker-Cura.exe", "Cura.exe"},
         {"cura", "ultimaker-cura"},
         {"com.ultimaker.cura"},
         {"UltiMaker-Cura*.AppImage", "Ultimaker_Cura*.AppImage", "Ultimaker-Cura*.AppImage", "Cura*.AppImage"},
         {"UltiMaker Cura.app", "Ultimaker Cura.app", "Ultimaker-Cura.app"}},
        {"prusaslicer", "PrusaSlicer",
         {"Prusa3D/PrusaSlicer*", "PrusaSlicer*"},
         {"prusa-slicer.exe", "PrusaSlicer.exe"},
         {"prusa-slicer", "PrusaSlicer"},
         {"com.prusa3d.PrusaSlicer"},
         {"PrusaSlicer*.AppImage"},
         {"PrusaSlicer.app", "Original Prusa Drivers/PrusaSlicer.app"}},
        {"orcaslicer", "OrcaSlicer",
         {"OrcaSlicer*"},
         {"orca-slicer.exe", "OrcaSlicer.exe"},
         {"orca-slicer", "orcaslicer"},
         {"io.github.softfever.OrcaSlicer", "com.orcaslicer.OrcaSlicer"},
         {"OrcaSlicer*.AppImage", "Orca_Slicer*.AppImage", "Orca-Slicer*.AppImage"},
         {"OrcaSlicer.app"}},
        {"bambustudio", "Bambu Studio",
         {"Bambu Studio*", "BambuStudio*"},
         {"bambu-studio.exe", "BambuStudio.exe"},
         {"bambu-studio"},
         {"com.bambulab.BambuStudio"},
         {"Bambu_Studio*.AppImage", "BambuStudio*.AppImage", "Bambu-Studio*.AppImage"},
         {"BambuStudio.app", "Bambu Studio.app"}},
        {"crealityprint", "Creality Print",
         {"Creality/Creality Print*", "Creality Print*", "CrealityPrint*"},
         {"CrealityPrint.exe", "Creality Print.exe"},
         {"crealityprint", "creality-print"},
         {"io.github.crealityofficial.CrealityPrint"},
         {"Creality_Print*.AppImage", "CrealityPrint*.AppImage", "Creality-Print*.AppImage"},
         {"CrealityPrint.app", "Creality Print.app"}},
        {"superslicer", "SuperSlicer",
         {"SuperSlicer*"},
         {"superslicer.exe", "SuperSlicer.exe"},
         {"superslicer", "SuperSlicer"},
         {"com.superslicer.SuperSlicer"},
         {"SuperSlicer*.AppImage"},
         {"SuperSlicer.app"}},
    };
    return s;
}

bool wildcard(const std::string& pattern, const std::string& text) {
    // Iterative glob match with backtracking on the last '*'.
    std::size_t p = 0, t = 0, star = std::string::npos, mark = 0;
    while (t < text.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
            ++p;
            ++t;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            mark = t;
        } else if (star != std::string::npos) {
            p = star + 1;
            t = ++mark;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == sep) {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

// Children of `dir` whose names match `pattern`, sorted by name.
std::vector<fs::path> children(const fs::path& dir, const std::string& pattern, bool wantDir) {
    std::vector<fs::path> out;
    std::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec)) return out;
    const std::string pat = util::lowerAscii(pattern);
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
         it.increment(ec)) {
        std::error_code e2;
        const bool isDir = it->is_directory(e2);
        if (isDir != wantDir) continue;
        if (!wantDir && !it->is_regular_file(e2)) continue;
        if (wildcard(pat, util::lowerAscii(util::pathString(it->path().filename())))) out.push_back(it->path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

// Folders matching a multi-level pattern below `root`.
std::vector<fs::path> expand(const fs::path& root, const std::string& pattern, bool lastIsDir = true) {
    std::vector<fs::path> level{root};
    const auto parts = split(pattern, '/');
    for (std::size_t i = 0; i < parts.size(); ++i) {
        std::vector<fs::path> next;
        const bool dir = i + 1 < parts.size() || lastIsDir;
        for (const auto& d : level)
            for (auto& c : children(d, parts[i], dir)) next.push_back(std::move(c));
        level = std::move(next);
    }
    return level;
}

// The first run of digits and dots in a name ("UltiMaker Cura 5.8.1" -> "5.8.1").
std::string versionIn(const std::string& s) {
    std::size_t i = 0;
    while (i < s.size() && !(s[i] >= '0' && s[i] <= '9')) ++i;
    std::size_t j = i;
    while (j < s.size() && ((s[j] >= '0' && s[j] <= '9') || s[j] == '.')) ++j;
    std::string v = s.substr(i, j - i);
    while (!v.empty() && v.back() == '.') v.pop_back();
    return v;
}

struct Found {
    fs::path path;
    std::string version;
};

// The newest of several finds (by version, then by path), or the first.
std::optional<Found> newest(const std::vector<Found>& finds) {
    if (finds.empty()) return std::nullopt;
    Found best = finds.front();
    for (const auto& f : finds)
        if (util::naturalLess(best.version, f.version)) best = f;
    return best;
}

std::optional<SlicerInfo> findOne(const Spec& s, const SlicerSearchRoots& roots) {
    SlicerInfo info;
    info.id = s.id;
    info.name = s.name;
    info.platform = roots.platform;
    switch (roots.platform) {
        case SlicerPlatform::Windows: {
            for (const auto& root : roots.programDirs) {
                std::vector<Found> finds;
                for (const auto& folderPattern : s.winFolders)
                    for (const auto& folder : expand(root, folderPattern))
                        for (const auto& exe : s.winExes) {
                            const auto files = children(folder, exe, false);
                            if (files.empty()) continue;
                            finds.push_back({files.front(), versionIn(util::pathString(folder.filename()))});
                            break;
                        }
                if (auto f = newest(finds)) {
                    info.executable = f->path;
                    info.version = f->version;
                    info.kind = SlicerInstallKind::Executable;
                    return info;
                }
            }
            return std::nullopt;
        }
        case SlicerPlatform::Linux: {
            for (const auto& dir : roots.pathDirs)
                for (const auto& bin : s.linuxBins) {
                    std::error_code ec;
                    const fs::path p = dir / bin;
                    if (fs::is_regular_file(p, ec)) {
                        info.executable = p;
                        info.kind = SlicerInstallKind::Executable;
                        return info;
                    }
                }
            for (const auto& dir : roots.flatpakDirs)
                for (const auto& id : s.flatpakIds) {
                    std::error_code ec;
                    const fs::path p = dir / id;
                    if (fs::exists(p, ec) && !fs::is_directory(p, ec)) {
                        info.executable = p;
                        info.kind = SlicerInstallKind::Flatpak;
                        return info;
                    }
                }
            for (const auto& dir : roots.appImageDirs) {
                std::vector<Found> finds;
                for (const auto& pattern : s.appImages)
                    for (const auto& f : children(dir, pattern, false))
                        finds.push_back({f, versionIn(util::pathString(f.filename()))});
                if (auto f = newest(finds)) {
                    info.executable = f->path;
                    info.version = f->version;
                    info.kind = SlicerInstallKind::AppImage;
                    return info;
                }
            }
            return std::nullopt;
        }
        case SlicerPlatform::MacOS: {
            for (const auto& dir : roots.macAppDirs)
                for (const auto& pattern : s.macBundles) {
                    const auto found = expand(dir, pattern, true);
                    if (found.empty()) continue;
                    info.executable = found.front();
                    info.kind = SlicerInstallKind::MacBundle;
                    return info;
                }
            return std::nullopt;
        }
    }
    return std::nullopt;
}

fs::path envPath(const char* name) {
#if defined(_WIN32)
    const std::wstring wname(name, name + std::char_traits<char>::length(name));
    const DWORD n = GetEnvironmentVariableW(wname.c_str(), nullptr, 0);
    if (n == 0) return {};
    std::wstring value(n, L'\0');
    const DWORD got = GetEnvironmentVariableW(wname.c_str(), value.data(), n);
    value.resize(got);
    return fs::path(value);
#else
    const char* v = std::getenv(name);
    return v ? fs::path(v) : fs::path();
#endif
}

}  // namespace

std::vector<std::string> SlicerInfo::openCommand(const fs::path& file) const {
    const std::string f = util::pathString(file);
    if (kind == SlicerInstallKind::MacBundle) return {"open", "-a", util::pathString(executable), f};
    return {util::pathString(executable), f};
}

SlicerSearchRoots SlicerSearchRoots::system() {
    SlicerSearchRoots r;
#if defined(_WIN32)
    r.platform = SlicerPlatform::Windows;
    for (const char* var : {"ProgramW6432", "ProgramFiles", "ProgramFiles(x86)"}) {
        const fs::path p = envPath(var);
        if (!p.empty() && std::find(r.programDirs.begin(), r.programDirs.end(), p) == r.programDirs.end())
            r.programDirs.push_back(p);
    }
    const fs::path local = envPath("LOCALAPPDATA");
    if (!local.empty()) {
        r.programDirs.push_back(local / "Programs");
        r.programDirs.push_back(local);
    }
#elif defined(__APPLE__)
    r.platform = SlicerPlatform::MacOS;
    r.macAppDirs.push_back("/Applications");
    const fs::path home = envPath("HOME");
    if (!home.empty()) r.macAppDirs.push_back(home / "Applications");
#else
    r.platform = SlicerPlatform::Linux;
    for (const auto& d : split(util::pathString(envPath("PATH")), ':')) r.pathDirs.push_back(d);
    r.flatpakDirs.push_back("/var/lib/flatpak/exports/bin");
    const fs::path home = envPath("HOME");
    if (!home.empty()) {
        r.flatpakDirs.push_back(home / ".local/share/flatpak/exports/bin");
        r.appImageDirs.push_back(home / "Applications");
        r.appImageDirs.push_back(home / ".local/bin");
        r.appImageDirs.push_back(home / "Downloads");
    }
    r.appImageDirs.push_back("/opt");
#endif
    return r;
}

const std::vector<KnownSlicer>& knownSlicers() {
    static const std::vector<KnownSlicer> list = [] {
        std::vector<KnownSlicer> l;
        for (const auto& s : specs()) l.push_back({s.id, s.name});
        return l;
    }();
    return list;
}

std::vector<SlicerInfo> detectSlicers(const SlicerSearchRoots& roots) {
    std::vector<SlicerInfo> out;
    for (const auto& s : specs())
        if (auto info = findOne(s, roots)) out.push_back(std::move(*info));
    return out;
}

std::vector<SlicerInfo> detectSlicers() { return detectSlicers(SlicerSearchRoots::system()); }

}  // namespace modeler::print
