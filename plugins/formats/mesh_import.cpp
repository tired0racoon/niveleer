// Mesh imports: STL (text and binary), OBJ and PLY. Each triangle becomes a flat
// face; the body is a sheet until "Mesh to B-rep" sews it into a solid.
// SPDX-License-Identifier: MIT
#include "common.h"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <Standard_Failure.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Pnt.hxx>

#include <array>
#include <cstring>

namespace formats {
namespace {

using Triangle = std::array<gp_Pnt, 3>;
// Binary STL: 80-byte header, count, 50 bytes per triangle. A file is taken
// as binary when its size matches the count (text files can start "solid").
bool parseBinaryStl(const std::string& data, std::vector<Triangle>& tris) {
    if (data.size() < 84) return false;
    std::uint32_t n = 0;
    std::memcpy(&n, data.data() + 80, 4);
    if (data.size() != 84 + static_cast<std::size_t>(n) * 50) return false;
    tris.reserve(n);
    for (std::uint32_t i = 0; i < n; ++i) {
        const char* p = data.data() + 84 + static_cast<std::size_t>(i) * 50 + 12;  // skip the normal
        Triangle t;
        for (int k = 0; k < 3; ++k) {
            float v[3];
            std::memcpy(v, p + k * 12, 12);
            t[static_cast<std::size_t>(k)] = gp_Pnt(v[0], v[1], v[2]);
        }
        tris.push_back(t);
    }
    return true;
}

bool parseTextStl(const std::string& data, std::vector<Triangle>& tris) {
    std::istringstream in(data);
    std::string word;
    std::vector<gp_Pnt> pts;
    while (in >> word) {
        if (word == "vertex") {
            double x, y, z;
            if (!(in >> x >> y >> z)) return false;
            pts.emplace_back(x, y, z);
            if (pts.size() == 3) {
                tris.push_back({pts[0], pts[1], pts[2]});
                pts.clear();
            }
        }
    }
    return !tris.empty();
}

// OBJ: "v x y z" and "f a b c ..." (1-based, negative = from the end,
// "a/t/n" forms); polygons are fanned into triangles.
bool parseObj(const std::string& data, std::vector<Triangle>& tris) {
    std::istringstream in(data);
    std::string line;
    std::vector<gp_Pnt> v;
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        std::string tag;
        ls >> tag;
        if (tag == "v") {
            double x, y, z;
            if (ls >> x >> y >> z) v.emplace_back(x, y, z);
        } else if (tag == "f") {
            std::vector<int> idx;
            std::string tok;
            while (ls >> tok) {
                const int i = std::atoi(tok.substr(0, tok.find('/')).c_str());
                const int k = i < 0 ? static_cast<int>(v.size()) + i : i - 1;
                if (k < 0 || k >= static_cast<int>(v.size())) return false;
                idx.push_back(k);
            }
            for (std::size_t j = 1; j + 1 < idx.size(); ++j)
                tris.push_back({v[static_cast<std::size_t>(idx[0])], v[static_cast<std::size_t>(idx[j])],
                                v[static_cast<std::size_t>(idx[j + 1])]});
        }
    }
    return !tris.empty();
}

// PLY: ASCII or binary little-endian, vertices (x, y, z first) and faces
// (polygons fanned into triangles). Other elements and properties are skipped.
bool parsePly(const std::string& data, std::vector<Triangle>& tris) {
    const std::size_t end = data.find("end_header");
    if (data.rfind("ply", 0) != 0 || end == std::string::npos) return false;
    std::istringstream head(data.substr(0, end));
    std::string line, format;
    struct Element {
        std::string name;
        std::size_t count = 0;
        std::vector<std::pair<std::string, std::string>> props;  // type (or "list:<count>:<item>"), name
    };
    std::vector<Element> elements;
    while (std::getline(head, line)) {
        std::istringstream ls(line);
        std::string tag;
        ls >> tag;
        if (tag == "format") ls >> format;
        else if (tag == "element") {
            Element e;
            ls >> e.name >> e.count;
            elements.push_back(e);
        } else if (tag == "property" && !elements.empty()) {
            std::string type, name;
            ls >> type;
            if (type == "list") {
                std::string c, i;
                ls >> c >> i >> name;
                type = "list:" + c + ":" + i;
            } else {
                ls >> name;
            }
            elements.back().props.emplace_back(type, name);
        }
    }
    const bool ascii = format == "ascii";
    if (!ascii && format != "binary_little_endian") return false;
    std::size_t pos = data.find('\n', end);
    if (pos == std::string::npos) return false;
    ++pos;
    std::istringstream text(ascii ? data.substr(pos) : std::string());
    auto sizeOf = [](const std::string& t) -> std::size_t {
        if (t == "char" || t == "uchar" || t == "int8" || t == "uint8") return 1;
        if (t == "short" || t == "ushort" || t == "int16" || t == "uint16") return 2;
        if (t == "double" || t == "float64") return 8;
        return 4;
    };
    auto readValue = [&](const std::string& t, double& out) -> bool {
        if (ascii) return static_cast<bool>(text >> out);
        const std::size_t n = sizeOf(t);
        if (pos + n > data.size()) return false;
        const char* p = data.data() + pos;
        pos += n;
        if (t == "float" || t == "float32") { float v; std::memcpy(&v, p, 4); out = v; }
        else if (t == "double" || t == "float64") { double v; std::memcpy(&v, p, 8); out = v; }
        else if (n == 1) out = (t == "char" || t == "int8") ? double(std::int8_t(*p)) : double(std::uint8_t(*p));
        else if (n == 2) { std::uint16_t v; std::memcpy(&v, p, 2); out = (t == "short" || t == "int16") ? double(std::int16_t(v)) : double(v); }
        else { std::uint32_t v; std::memcpy(&v, p, 4); out = (t == "int" || t == "int32") ? double(std::int32_t(v)) : double(v); }
        return true;
    };
    std::vector<gp_Pnt> verts;
    for (const auto& e : elements) {
        for (std::size_t r = 0; r < e.count; ++r) {
            double xyz[3] = {0, 0, 0};
            std::vector<std::size_t> face;
            for (const auto& [type, name] : e.props) {
                if (type.rfind("list:", 0) == 0) {
                    const std::string countType = type.substr(5, type.find(':', 5) - 5);
                    const std::string itemType = type.substr(type.find(':', 5) + 1);
                    double n = 0;
                    if (!readValue(countType, n)) return false;
                    for (int k = 0; k < int(n); ++k) {
                        double v = 0;
                        if (!readValue(itemType, v)) return false;
                        if (e.name == "face") face.push_back(static_cast<std::size_t>(v));
                    }
                } else {
                    double v = 0;
                    if (!readValue(type, v)) return false;
                    if (name == "x") xyz[0] = v;
                    else if (name == "y") xyz[1] = v;
                    else if (name == "z") xyz[2] = v;
                }
            }
            if (e.name == "vertex") verts.emplace_back(xyz[0], xyz[1], xyz[2]);
            else if (e.name == "face")
                for (std::size_t j = 1; j + 1 < face.size(); ++j) {
                    if (face[0] >= verts.size() || face[j] >= verts.size() || face[j + 1] >= verts.size()) return false;
                    tris.push_back({verts[face[0]], verts[face[j]], verts[face[j + 1]]});
                }
        }
    }
    return !tris.empty();
}

std::string toBrep(const std::vector<Triangle>& tris, std::size_t& skipped) {
    TopoDS_Compound c;
    BRep_Builder bb;
    bb.MakeCompound(c);
    skipped = 0;
    for (const auto& t : tris) {
        // Degenerate triangles (repeated or collinear points) are left out.
        const gp_Vec a(t[0], t[1]), b(t[0], t[2]);
        if (a.Crossed(b).Magnitude() < 1e-12) {
            ++skipped;
            continue;
        }
        try {
            BRepBuilderAPI_MakePolygon poly(t[0], t[1], t[2], true);
            BRepBuilderAPI_MakeFace face(poly.Wire(), true);
            if (face.IsDone()) bb.Add(c, face.Face());
            else ++skipped;
        } catch (const Standard_Failure&) {
            ++skipped;
        }
    }
    std::ostringstream out;
    BRepTools::Write(c, out);
    return out.str();
}

class MeshImporter final : public IImporter {
public:
    MeshImporter(const char* id, const char* name, const char* ext, int kind) : id_(id), name_(name), ext_(ext), kind_(kind) {}
    const char* id() const override { return id_; }
    const char* displayName() const override { return name_; }
    const char* fileExtensions() const override { return ext_; }

    bool importFile(const char* path, IImportSink& sink, const char* /*optionsJson*/, IReporter& rep) override {
        std::string data;
        if (!readFile(path, data)) {
            rep.report(LogLevel::Error, "Cannot read the file");
            return false;
        }
        std::vector<Triangle> tris;
        const bool ok = kind_ == 1 ? parseObj(data, tris)
                        : kind_ == 2 ? parsePly(data, tris)
                                     : (parseBinaryStl(data, tris) || parseTextStl(data, tris));
        if (!ok || tris.empty()) {
            rep.report(LogLevel::Error, kind_ == 1 ? "Not a readable OBJ file" : kind_ == 2 ? "Not a readable PLY file" : "Not a readable STL file");
            return false;
        }
        if (tris.size() > 200000)
            rep.report(LogLevel::Warning, ("Large mesh: " + std::to_string(tris.size()) + " triangles; this may be slow").c_str());
        std::size_t skipped = 0;
        const std::string brep = toBrep(tris, skipped);
        if (skipped) rep.report(LogLevel::Warning, ("Skipped " + std::to_string(skipped) + " degenerate triangles").c_str());
        const std::string stem = stemOf(path);
        if (!sink.addBody(stem.c_str(), brep.c_str())) return false;
        rep.report(LogLevel::Info, ("Imported a mesh of " + std::to_string(tris.size() - skipped) +
                                    " triangles. Use Mesh to B-rep to make it a solid.").c_str());
        return true;
    }

private:
    const char* id_;
    const char* name_;
    const char* ext_;
    int kind_;
};

MeshImporter g_stl("org.modeler.mesh.stl", "STL mesh", "stl", 0);
MeshImporter g_obj("org.modeler.mesh.obj", "OBJ mesh", "obj", 1);
MeshImporter g_ply("org.modeler.mesh.ply", "PLY mesh", "ply", 2);

}  // namespace

std::vector<IImporter*> meshImporters() { return {&g_stl, &g_obj, &g_ply}; }

}  // namespace formats
