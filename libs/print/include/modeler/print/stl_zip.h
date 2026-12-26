// A ZIP archive of binary STL files, one per part, each already lying on the
// bed in its print orientation, for slicers that read one part per file.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/print/geometry.h"

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace modeler::print {

struct StlZipEntry {
    std::string name;  // part name; the file name is made from it
    Mesh mesh;         // in its print orientation (it is moved so z min = 0)
    int plate = 0;
};

struct StlZipOptions {
    std::string title;          // shown in README.txt
    std::string printerName;    // shown in README.txt
    std::string materialName;   // shown in README.txt
};

// Binary STL of one mesh.
std::string binaryStl(const Mesh& mesh, const std::string& header = "Niveleer");
// Reads a binary STL into an unwelded mesh (three vertices per triangle).
Mesh readBinaryStl(const std::string& data);

// File names used in the archive: sanitised, unique (case-insensitive), with
// a "plateN-" prefix when there is more than one plate.
std::vector<std::string> stlFileNames(const std::vector<StlZipEntry>& entries);

// Writes the archive with the STL files and a README.txt that lists the plates.
// Returns an error text, empty on success.
std::string writeStlZip(const std::filesystem::path& path, const std::vector<StlZipEntry>& entries,
                        const StlZipOptions& options = {});

// Every entry of a ZIP archive (name, content), in archive order. Throws
// std::runtime_error when the file is not a readable archive.
std::vector<std::pair<std::string, std::string>> readZipEntries(const std::filesystem::path& path);

}  // namespace modeler::print
