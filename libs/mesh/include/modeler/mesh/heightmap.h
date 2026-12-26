// Grey images used as height maps (texture images, lithophanes, reliefs).
// No image library is linked: the application decodes images itself (Qt) and
// hands over grey values; here are small readers for PGM and BMP files so the
// headless tools work too.
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace modeler::mesh {

// Row-major grey values 0..1 (0 = black, 1 = white); row 0 is the top row.
struct HeightMap {
    int width = 0, height = 0;
    std::vector<float> values;

    bool empty() const { return width <= 0 || height <= 0 || values.size() != static_cast<std::size_t>(width) * height; }
    float at(int x, int y) const { return values[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)]; }
    // Bilinear sample at (u, v) in 0..1 (u to the right, v down), clamped at the borders.
    double sample(double u, double v) const;
    // The same, repeating the image in both directions.
    double sampleWrapped(double u, double v) const;
};

// From 8-bit grey pixels (width * height bytes, row 0 at the top).
HeightMap heightMapFromGray8(int width, int height, const std::vector<std::uint8_t>& pixels);
// Back to 8-bit grey pixels.
std::vector<std::uint8_t> toGray8(const HeightMap& map);

// Binary (P5) or ASCII (P2) PGM, 8 or 16 bit. Throws MeshError.
HeightMap readPgm(const std::vector<std::uint8_t>& bytes);
// Uncompressed Windows BMP, 8-bit (palette), 24-bit or 32-bit; converted to
// grey by luminance. Throws MeshError.
HeightMap readBmp(const std::vector<std::uint8_t>& bytes);
// Picks the reader by the file contents. Throws MeshError.
HeightMap readHeightMap(const std::vector<std::uint8_t>& bytes);
HeightMap readHeightMapFile(const std::string& path);

// Base64 (RFC 4648, with padding), used to embed images in documents.
std::string encodeBase64(const std::vector<std::uint8_t>& data);
std::vector<std::uint8_t> decodeBase64(const std::string& text);  // throws MeshError on bad input

}  // namespace modeler::mesh
