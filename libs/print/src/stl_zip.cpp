// SPDX-License-Identifier: MIT
#include "modeler/print/stl_zip.h"

#include "util.h"

#include <algorithm>
#include <cstring>
#include <set>
#include <stdexcept>

namespace modeler::print {

namespace {

// STL is little-endian, like every platform Niveleer runs on.
void putU32(std::string& b, std::uint32_t v) { b.append(reinterpret_cast<const char*>(&v), 4); }
void putF32(std::string& b, float v) { b.append(reinterpret_cast<const char*>(&v), 4); }

}  // namespace

std::string binaryStl(const Mesh& mesh, const std::string& header) {
    std::string buf;
    buf.reserve(84 + mesh.triangleCount() * 50);
    char head[80] = {};
    std::memcpy(head, header.data(), std::min<std::size_t>(header.size(), 80));
    buf.append(head, 80);
    std::size_t count = 0;
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3)
        if (mesh.indices[t] != mesh.indices[t + 1] && mesh.indices[t + 1] != mesh.indices[t + 2] &&
            mesh.indices[t] != mesh.indices[t + 2])
            ++count;
    putU32(buf, static_cast<std::uint32_t>(count));
    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const std::uint32_t ia = mesh.indices[t], ib = mesh.indices[t + 1], ic = mesh.indices[t + 2];
        if (ia == ib || ib == ic || ia == ic) continue;
        const float* a = &mesh.positions[ia * 3];
        const float* b = &mesh.positions[ib * 3];
        const float* c = &mesh.positions[ic * 3];
        const Vec3 n = normalized(cross({b[0] - a[0], b[1] - a[1], b[2] - a[2]}, {c[0] - a[0], c[1] - a[1], c[2] - a[2]}));
        putF32(buf, static_cast<float>(n.x));
        putF32(buf, static_cast<float>(n.y));
        putF32(buf, static_cast<float>(n.z));
        for (const float* p : {a, b, c})
            for (int k = 0; k < 3; ++k) putF32(buf, p[k]);
        buf.append(2, '\0');
    }
    return buf;
}

Mesh readBinaryStl(const std::string& data) {
    if (data.size() < 84) throw std::runtime_error("STL: file too short");
    std::uint32_t count = 0;
    std::memcpy(&count, data.data() + 80, 4);
    if (data.size() < 84 + static_cast<std::size_t>(count) * 50) throw std::runtime_error("STL: truncated file");
    Mesh m;
    m.positions.reserve(static_cast<std::size_t>(count) * 9);
    for (std::uint32_t t = 0; t < count; ++t) {
        const char* p = data.data() + 84 + static_cast<std::size_t>(t) * 50 + 12;
        for (int k = 0; k < 9; ++k) {
            float v;
            std::memcpy(&v, p + k * 4, 4);
            m.positions.push_back(v);
        }
        for (std::uint32_t k = 0; k < 3; ++k) m.indices.push_back(t * 3 + k);
    }
    return m;
}

std::vector<std::string> stlFileNames(const std::vector<StlZipEntry>& entries) {
    int plates = 1;
    for (const auto& e : entries) plates = std::max(plates, e.plate + 1);
    std::set<std::string> used;
    std::vector<std::string> names;
    for (const auto& e : entries) {
        std::string base = util::sanitizeFileName(e.name);
        if (plates > 1) base = "plate" + std::to_string(e.plate + 1) + "-" + base;
        std::string name = base + ".stl";
        for (int k = 2; used.count(util::lowerAscii(name)); ++k) name = base + " (" + std::to_string(k) + ").stl";
        used.insert(util::lowerAscii(name));
        names.push_back(name);
    }
    return names;
}

std::string writeStlZip(const std::filesystem::path& path, const std::vector<StlZipEntry>& entries,
                        const StlZipOptions& options) {
    if (entries.empty()) return "Nothing to export";
    const auto names = stlFileNames(entries);
    std::vector<std::pair<std::string, std::string>> files;
    int plates = 1;
    for (const auto& e : entries) plates = std::max(plates, e.plate + 1);

    std::string readme = (options.title.empty() ? std::string("Print parts") : options.title) + "\r\n\r\n";
    readme += "Exported by Niveleer. Every STL file is in millimetres and already lies on the bed\r\n"
              "in its print orientation (lowest point at Z = 0). Open the files of one plate together.\r\n";
    if (!options.printerName.empty()) readme += "Printer: " + options.printerName + "\r\n";
    if (!options.materialName.empty()) readme += "Material: " + options.materialName + "\r\n";
    for (int p = 0; p < plates; ++p) {
        readme += "\r\nPlate " + std::to_string(p + 1) + ":\r\n";
        for (std::size_t i = 0; i < entries.size(); ++i)
            if (entries[i].plate == p) readme += "  " + names[i] + "  (" + entries[i].name + ")\r\n";
    }

    for (std::size_t i = 0; i < entries.size(); ++i) {
        Mesh m = entries[i].mesh;
        const Box3 b = meshBounds(m);
        if (!b.empty && b.min.z != 0) m = transformedMesh(m, translationMatrix(0, 0, -b.min.z));
        files.emplace_back(names[i], binaryStl(m, "Niveleer: " + entries[i].name));
    }
    files.emplace_back("README.txt", readme);
    return util::writeZip(path, files);
}

}  // namespace modeler::print

namespace modeler::print {

std::vector<std::pair<std::string, std::string>> readZipEntries(const std::filesystem::path& path) {
    return util::readZip(path);
}

}  // namespace modeler::print
