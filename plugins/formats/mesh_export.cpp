// Mesh exports: STL (3D printing), 3MF (3D printing, with units), OBJ and PLY
// (general mesh tools) and glTF 2.0 (web and real-time viewers).
// SPDX-License-Identifier: MIT
#include "common.h"

#include <zip.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <tuple>

namespace formats {

void weld(BodyMesh& m) {
    std::map<std::tuple<float, float, float>, std::uint32_t> ids;
    std::vector<float> pos;
    std::vector<std::uint32_t> remap(m.positions.size() / 3);
    for (std::size_t v = 0; v < remap.size(); ++v) {
        const auto key = std::make_tuple(m.positions[v * 3], m.positions[v * 3 + 1], m.positions[v * 3 + 2]);
        auto [it, inserted] = ids.emplace(key, static_cast<std::uint32_t>(pos.size() / 3));
        if (inserted) pos.insert(pos.end(), m.positions.begin() + v * 3, m.positions.begin() + v * 3 + 3);
        remap[v] = it->second;
    }
    std::vector<std::uint32_t> idx;
    idx.reserve(m.indices.size());
    for (std::size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        const std::uint32_t a = remap[m.indices[t]], b = remap[m.indices[t + 1]], c = remap[m.indices[t + 2]];
        if (a == b || b == c || a == c) continue;  // collapsed by welding
        idx.insert(idx.end(), {a, b, c});
    }
    m.positions = std::move(pos);
    m.indices = std::move(idx);
    m.normals.clear();
}

namespace {

std::ofstream openOut(const char* path, IReporter& rep) {
    std::ofstream f(pathOf(path), std::ios::binary | std::ios::trunc);
    if (!f) report(rep, LogLevel::Error, "Cannot open output file for writing");
    return f;
}

void faceNormal(const float* a, const float* b, const float* c, float out[3]) {
    const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const float w[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    out[0] = u[1] * w[2] - u[2] * w[1];
    out[1] = u[2] * w[0] - u[0] * w[2];
    out[2] = u[0] * w[1] - u[1] * w[0];
    const float len = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
    if (len > 0) out[0] /= len, out[1] /= len, out[2] /= len;
}

void put(std::string& buf, const void* data, std::size_t n) { buf.append(static_cast<const char*>(data), n); }
// The formats below are little-endian; so are all the platforms Niveleer runs on.
void putU32(std::string& buf, std::uint32_t v) { put(buf, &v, 4); }
void putF32(std::string& buf, float v) { put(buf, &v, 4); }

std::string xmlEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c;
        }
    }
    return out;
}

// ----- STL -----

class StlExporter final : public IExporter {
public:
    const char* id() const override { return "org.modeler.stl"; }
    const char* displayName() const override { return "STL (3D printing)"; }
    const char* fileExtensions() const override { return "stl"; }

    bool exportFile(const char* path, IExportContext& ctx, const char* options, IReporter& rep) override {
        const auto meshes = collectMeshes(ctx, options, rep);
        if (meshes.empty()) return false;
        const bool ascii = jsonBool(options ? options : "{}", "ascii", false);
        std::size_t count = 0;
        for (const auto& m : meshes) count += m.indices.size() / 3;
        std::string buf;
        const std::string name = ctx.documentName();
        if (ascii) {
            std::string solid = name.empty() ? "model" : name;
            for (char& c : solid)
                if (c == ' ' || c == '\n') c = '_';
            buf += "solid " + solid + "\n";
            char line[256];
            for (const auto& m : meshes)
                for (std::size_t t = 0; t < m.indices.size(); t += 3) {
                    const float* v[3] = {&m.positions[m.indices[t] * 3], &m.positions[m.indices[t + 1] * 3],
                                         &m.positions[m.indices[t + 2] * 3]};
                    float n[3];
                    faceNormal(v[0], v[1], v[2], n);
                    std::snprintf(line, sizeof line, "  facet normal %e %e %e\n    outer loop\n", n[0], n[1], n[2]);
                    buf += line;
                    for (const float* p : v) {
                        std::snprintf(line, sizeof line, "      vertex %e %e %e\n", p[0], p[1], p[2]);
                        buf += line;
                    }
                    buf += "    endloop\n  endfacet\n";
                }
            buf += "endsolid " + solid + "\n";
        } else {
            char header[80] = {};
            const std::string h = "Niveleer STL export: " + name;
            std::memcpy(header, h.data(), std::min<std::size_t>(h.size(), 80));
            put(buf, header, 80);
            putU32(buf, static_cast<std::uint32_t>(count));
            for (const auto& m : meshes)
                for (std::size_t t = 0; t < m.indices.size(); t += 3) {
                    const float* v[3] = {&m.positions[m.indices[t] * 3], &m.positions[m.indices[t + 1] * 3],
                                         &m.positions[m.indices[t + 2] * 3]};
                    float n[3];
                    faceNormal(v[0], v[1], v[2], n);
                    for (float c : n) putF32(buf, c);
                    for (const float* p : v)
                        for (int k = 0; k < 3; ++k) putF32(buf, p[k]);
                    buf.append(2, '\0');
                }
        }
        auto f = openOut(path, rep);
        if (!f) return false;
        f.write(buf.data(), static_cast<std::streamsize>(buf.size()));
        if (!f) report(rep, LogLevel::Error, "Write error while saving STL");
        return static_cast<bool>(f);
    }
};

// ----- OBJ -----

class ObjExporter final : public IExporter {
public:
    const char* id() const override { return "org.modeler.obj"; }
    const char* displayName() const override { return "Wavefront OBJ"; }
    const char* fileExtensions() const override { return "obj"; }

    bool exportFile(const char* path, IExportContext& ctx, const char* options, IReporter& rep) override {
        const auto meshes = collectMeshes(ctx, options, rep);
        if (meshes.empty()) return false;
        auto f = openOut(path, rep);
        if (!f) return false;
        f << "# Niveleer OBJ export, millimetres\n";
        std::size_t base = 1;
        char line[160];
        for (const auto& m : meshes) {
            std::string obj = m.name.empty() ? "body" : m.name;
            for (char& c : obj)
                if (c == ' ') c = '_';
            f << "o " << obj << "\n";
            const std::size_t n = m.positions.size() / 3;
            for (std::size_t v = 0; v < n; ++v) {
                std::snprintf(line, sizeof line, "v %.6g %.6g %.6g\n", m.positions[v * 3], m.positions[v * 3 + 1],
                              m.positions[v * 3 + 2]);
                f << line;
            }
            const bool normals = m.normals.size() == m.positions.size();
            if (normals)
                for (std::size_t v = 0; v < n; ++v) {
                    std::snprintf(line, sizeof line, "vn %.5f %.5f %.5f\n", m.normals[v * 3], m.normals[v * 3 + 1],
                                  m.normals[v * 3 + 2]);
                    f << line;
                }
            for (std::size_t t = 0; t < m.indices.size(); t += 3) {
                const std::size_t a = base + m.indices[t], b = base + m.indices[t + 1], c = base + m.indices[t + 2];
                if (normals) f << "f " << a << "//" << a << ' ' << b << "//" << b << ' ' << c << "//" << c << "\n";
                else f << "f " << a << ' ' << b << ' ' << c << "\n";
            }
            base += n;
        }
        return static_cast<bool>(f);
    }
};

// ----- PLY -----

class PlyExporter final : public IExporter {
public:
    const char* id() const override { return "org.modeler.ply"; }
    const char* displayName() const override { return "PLY (Stanford polygon)"; }
    const char* fileExtensions() const override { return "ply"; }

    bool exportFile(const char* path, IExportContext& ctx, const char* options, IReporter& rep) override {
        auto meshes = collectMeshes(ctx, options, rep);
        if (meshes.empty()) return false;
        std::size_t vertices = 0, faces = 0;
        for (auto& m : meshes) {
            weld(m);
            vertices += m.positions.size() / 3;
            faces += m.indices.size() / 3;
        }
        std::string buf = "ply\nformat binary_little_endian 1.0\ncomment Niveleer export, millimetres\nelement vertex " +
                          std::to_string(vertices) + "\nproperty float x\nproperty float y\nproperty float z\nelement face " +
                          std::to_string(faces) + "\nproperty list uchar uint vertex_indices\nend_header\n";
        for (const auto& m : meshes)
            for (float c : m.positions) putF32(buf, c);
        std::uint32_t base = 0;
        for (const auto& m : meshes) {
            for (std::size_t t = 0; t < m.indices.size(); t += 3) {
                buf.push_back(3);
                for (int k = 0; k < 3; ++k) putU32(buf, base + m.indices[t + k]);
            }
            base += static_cast<std::uint32_t>(m.positions.size() / 3);
        }
        auto f = openOut(path, rep);
        if (!f) return false;
        f.write(buf.data(), static_cast<std::streamsize>(buf.size()));
        return static_cast<bool>(f);
    }
};

// ----- glTF 2.0 -----

std::string base64(const std::string& in) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((in.size() + 2) / 3 * 4);
    std::size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        const std::uint32_t v = (std::uint8_t(in[i]) << 16) | (std::uint8_t(in[i + 1]) << 8) | std::uint8_t(in[i + 2]);
        out += {t[v >> 18], t[(v >> 12) & 63], t[(v >> 6) & 63], t[v & 63]};
    }
    if (i + 1 == in.size()) {
        const std::uint32_t v = std::uint8_t(in[i]) << 16;
        out += {t[v >> 18], t[(v >> 12) & 63], '=', '='};
    } else if (i + 2 == in.size()) {
        const std::uint32_t v = (std::uint8_t(in[i]) << 16) | (std::uint8_t(in[i + 1]) << 8);
        out += {t[v >> 18], t[(v >> 12) & 63], t[(v >> 6) & 63], '='};
    }
    return out;
}

std::string jsonString(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') out += '\\', out += c;
        else if (static_cast<unsigned char>(c) < 0x20) out += ' ';
        else out += c;
    }
    return out + "\"";
}

std::string num(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.7g", v);
    return b;
}

class GltfExporter final : public IExporter {
public:
    const char* id() const override { return "org.modeler.gltf"; }
    const char* displayName() const override { return "glTF 2.0 (web and viewers)"; }
    const char* fileExtensions() const override { return "glb;gltf"; }

    bool exportFile(const char* path, IExportContext& ctx, const char* options, IReporter& rep) override {
        const auto meshes = collectMeshes(ctx, options, rep);
        if (meshes.empty()) return false;
        const bool binary = lowerExtension(path) != ".gltf";
        // glTF is in metres with +Y up: x stays, y = z, z = -y.
        std::string bin, nodes, meshesJson, accessors, views;
        int accessor = 0, view = 0;
        auto addView = [&](std::size_t offset, std::size_t length, int target) {
            if (!views.empty()) views += ",";
            views += "{\"buffer\":0,\"byteOffset\":" + std::to_string(offset) + ",\"byteLength\":" + std::to_string(length) +
                     ",\"target\":" + std::to_string(target) + "}";
            return view++;
        };
        for (std::size_t i = 0; i < meshes.size(); ++i) {
            const auto& m = meshes[i];
            const std::size_t n = m.positions.size() / 3;
            float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
            const std::size_t posOffset = bin.size();
            for (std::size_t v = 0; v < n; ++v) {
                const float p[3] = {m.positions[v * 3] * 0.001f, m.positions[v * 3 + 2] * 0.001f, -m.positions[v * 3 + 1] * 0.001f};
                for (int k = 0; k < 3; ++k) {
                    putF32(bin, p[k]);
                    lo[k] = std::min(lo[k], p[k]);
                    hi[k] = std::max(hi[k], p[k]);
                }
            }
            const int posView = addView(posOffset, bin.size() - posOffset, 34962);
            int nrmView = -1;
            if (m.normals.size() == m.positions.size()) {
                const std::size_t off = bin.size();
                for (std::size_t v = 0; v < n; ++v) {
                    putF32(bin, m.normals[v * 3]);
                    putF32(bin, m.normals[v * 3 + 2]);
                    putF32(bin, -m.normals[v * 3 + 1]);
                }
                nrmView = addView(off, bin.size() - off, 34962);
            }
            const std::size_t idxOffset = bin.size();
            for (std::uint32_t k : m.indices) putU32(bin, k);
            const int idxView = addView(idxOffset, bin.size() - idxOffset, 34963);

            auto addAccessor = [&](const std::string& body) {
                if (!accessors.empty()) accessors += ",";
                accessors += body;
                return accessor++;
            };
            const int pos = addAccessor("{\"bufferView\":" + std::to_string(posView) +
                                        ",\"componentType\":5126,\"count\":" + std::to_string(n) + ",\"type\":\"VEC3\",\"min\":[" +
                                        num(lo[0]) + "," + num(lo[1]) + "," + num(lo[2]) + "],\"max\":[" + num(hi[0]) + "," +
                                        num(hi[1]) + "," + num(hi[2]) + "]}");
            const int nrm = nrmView < 0 ? -1
                                        : addAccessor("{\"bufferView\":" + std::to_string(nrmView) +
                                                      ",\"componentType\":5126,\"count\":" + std::to_string(n) +
                                                      ",\"type\":\"VEC3\"}");
            const int idx = addAccessor("{\"bufferView\":" + std::to_string(idxView) +
                                        ",\"componentType\":5125,\"count\":" + std::to_string(m.indices.size()) +
                                        ",\"type\":\"SCALAR\"}");
            if (!meshesJson.empty()) meshesJson += ",", nodes += ",";
            meshesJson += "{\"name\":" + jsonString(m.name) + ",\"primitives\":[{\"attributes\":{\"POSITION\":" +
                          std::to_string(pos) + (nrm >= 0 ? ",\"NORMAL\":" + std::to_string(nrm) : std::string()) +
                          "},\"indices\":" + std::to_string(idx) + ",\"material\":0}]}";
            nodes += "{\"name\":" + jsonString(m.name) + ",\"mesh\":" + std::to_string(i) + "}";
        }
        std::string sceneNodes;
        for (std::size_t i = 0; i < meshes.size(); ++i) sceneNodes += (i ? "," : "") + std::to_string(i);
        const std::string buffer = binary ? "{\"byteLength\":" + std::to_string(bin.size()) + "}"
                                          : "{\"byteLength\":" + std::to_string(bin.size()) +
                                                ",\"uri\":\"data:application/octet-stream;base64," + base64(bin) + "\"}";
        std::string json = "{\"asset\":{\"version\":\"2.0\",\"generator\":\"Niveleer\"},\"scene\":0,\"scenes\":[{\"nodes\":[" +
                           sceneNodes + "]}],\"nodes\":[" + nodes + "],\"meshes\":[" + meshesJson +
                           "],\"materials\":[{\"name\":\"Default\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.8,0.8,0.8,1],"
                           "\"metallicFactor\":0,\"roughnessFactor\":0.5}}],\"accessors\":[" +
                           accessors + "],\"bufferViews\":[" + views + "],\"buffers\":[" + buffer + "]}";
        auto f = openOut(path, rep);
        if (!f) return false;
        if (!binary) {
            f << json;
            return static_cast<bool>(f);
        }
        while (json.size() % 4) json += ' ';
        while (bin.size() % 4) bin += '\0';
        std::string out;
        putU32(out, 0x46546C67);  // "glTF"
        putU32(out, 2);
        putU32(out, static_cast<std::uint32_t>(12 + 8 + json.size() + 8 + bin.size()));
        putU32(out, static_cast<std::uint32_t>(json.size()));
        putU32(out, 0x4E4F534A);  // "JSON"
        out += json;
        putU32(out, static_cast<std::uint32_t>(bin.size()));
        putU32(out, 0x004E4942);  // "BIN\0"
        out += bin;
        f.write(out.data(), static_cast<std::streamsize>(out.size()));
        return static_cast<bool>(f);
    }
};

// ----- 3MF -----

class ThreeMfExporter final : public IExporter {
public:
    const char* id() const override { return "org.modeler.3mf"; }
    const char* displayName() const override { return "3MF (3D printing)"; }
    const char* fileExtensions() const override { return "3mf"; }

    bool exportFile(const char* path, IExportContext& ctx, const char* options, IReporter& rep) override {
        auto meshes = collectMeshes(ctx, options, rep);
        if (meshes.empty()) return false;
        std::string model =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<model unit=\"millimeter\" xml:lang=\"en-US\" "
            "xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\">\n <resources>\n";
        std::string build = " <build>\n";
        char line[160];
        for (std::size_t i = 0; i < meshes.size(); ++i) {
            auto& m = meshes[i];
            weld(m);  // 3MF wants closed meshes with shared vertices
            const std::string id = std::to_string(i + 1);
            model += "  <object id=\"" + id + "\" type=\"model\" name=\"" + xmlEscape(m.name) + "\">\n   <mesh>\n    <vertices>\n";
            for (std::size_t v = 0; v < m.positions.size(); v += 3) {
                std::snprintf(line, sizeof line, "     <vertex x=\"%.6g\" y=\"%.6g\" z=\"%.6g\"/>\n", m.positions[v],
                              m.positions[v + 1], m.positions[v + 2]);
                model += line;
            }
            model += "    </vertices>\n    <triangles>\n";
            for (std::size_t t = 0; t < m.indices.size(); t += 3) {
                std::snprintf(line, sizeof line, "     <triangle v1=\"%u\" v2=\"%u\" v3=\"%u\"/>\n", m.indices[t],
                              m.indices[t + 1], m.indices[t + 2]);
                model += line;
            }
            model += "    </triangles>\n   </mesh>\n  </object>\n";
            build += "  <item objectid=\"" + id + "\"/>\n";
        }
        model += " </resources>\n" + build + " </build>\n</model>\n";
        const std::string types =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Types "
            "xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\"><Default Extension=\"rels\" "
            "ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"model\" "
            "ContentType=\"application/vnd.ms-package.3dmanufacturing-3dmodel+xml\"/></Types>\n";
        const std::string rels =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Relationships "
            "xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Target=\"/3D/3dmodel.model\" "
            "Id=\"rel0\" Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\"/></Relationships>\n";

        // libzip opens narrow paths as UTF-8 on Windows.
        std::error_code ec;
        std::filesystem::remove(pathOf(path), ec);
        int err = 0;
        zip_t* za = zip_open(path, ZIP_CREATE | ZIP_TRUNCATE, &err);
        if (!za) {
            report(rep, LogLevel::Error, "Cannot open output file for writing");
            return false;
        }
        const std::pair<const char*, const std::string*> parts[] = {
            {"[Content_Types].xml", &types}, {"_rels/.rels", &rels}, {"3D/3dmodel.model", &model}};
        for (const auto& [name, text] : parts) {
            zip_source_t* src = zip_source_buffer(za, text->data(), text->size(), 0);
            if (!src || zip_file_add(za, name, src, ZIP_FL_OVERWRITE | ZIP_FL_ENC_UTF_8) < 0) {
                if (src) zip_source_free(src);
                zip_discard(za);
                report(rep, LogLevel::Error, "Could not write the 3MF package");
                return false;
            }
        }
        if (zip_close(za) != 0) {
            zip_discard(za);
            report(rep, LogLevel::Error, "Could not write the 3MF package");
            return false;
        }
        return true;
    }
};

StlExporter g_stl;
ThreeMfExporter g_3mf;
ObjExporter g_obj;
PlyExporter g_ply;
GltfExporter g_gltf;

}  // namespace

std::vector<IExporter*> meshExporters() { return {&g_stl, &g_3mf, &g_obj, &g_ply, &g_gltf}; }

}  // namespace formats
