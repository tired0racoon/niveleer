// SPDX-License-Identifier: MIT
#include "modeler/print/threemf.h"

#include "util.h"
#include "xml.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <stdexcept>

namespace modeler::print {

namespace {

constexpr const char* kCoreNs = "http://schemas.microsoft.com/3dmanufacturing/core/2015/02";
constexpr const char* kModelPath = "3D/3dmodel.model";
constexpr const char* kPrusaConfig = "Metadata/Slic3r_PE_model.config";
constexpr const char* kOrcaConfig = "Metadata/model_settings.config";

// Locale-independent shortest text of a number (the C locale may use commas
// once a GUI toolkit has set the user's locale).
void appendNumber(std::string& out, double v, int precision) {
    if (std::abs(v) < 1e-12 || !std::isfinite(v)) v = 0;
    char buf[64];
    const auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::general, precision);
    out.append(buf, r.ptr);
}

std::string transformText(const Matrix4& m) {
    // 3MF uses row vectors: the twelve values are the 3x3 part column by
    // column (as rows of the transposed matrix), then the translation.
    const int order[12] = {0, 4, 8, 1, 5, 9, 2, 6, 10, 3, 7, 11};
    std::string s;
    for (int i = 0; i < 12; ++i) {
        if (i) s += ' ';
        appendNumber(s, m[static_cast<std::size_t>(order[i])], 10);
    }
    return s;
}

Matrix4 transformFromText(const std::string& s) {
    double v[12];
    const char* p = s.data();
    const char* end = s.data() + s.size();
    for (int i = 0; i < 12; ++i) {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p;
        const auto r = std::from_chars(p, end, v[i]);
        if (r.ec != std::errc()) throw std::runtime_error("3MF: bad transform '" + s + "'");
        p = r.ptr;
    }
    Matrix4 m = identityMatrix();
    const int order[12] = {0, 4, 8, 1, 5, 9, 2, 6, 10, 3, 7, 11};
    for (int i = 0; i < 12; ++i) m[static_cast<std::size_t>(order[i])] = v[i];
    return m;
}

std::string colorWithAlpha(const std::string& c) {
    const auto rgba = util::parseColor(c);
    return rgba ? util::formatColor(*rgba, true) : std::string("#D0D0D0FF");
}

// Plate placement on a grid, the way multi-plate slicers lay plates out.
std::pair<double, double> plateOrigin(int plate, int plates, const ThreeMfOptions& o) {
    if (plate <= 0) return {0, 0};
    const int cols = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(plates)))));
    return {o.plateOffsetX * (plate % cols), -o.plateOffsetY * (plate / cols)};
}

}  // namespace

std::vector<std::pair<std::string, std::string>> threeMfPackage(const std::vector<ThreeMfObject>& objects,
                                                                const ThreeMfOptions& options) {
    // One base material per distinct colour.
    std::vector<std::string> bases;
    std::map<std::string, std::size_t> baseIndex;
    auto materialOf = [&](const std::string& c) -> std::size_t {
        const std::string key = colorWithAlpha(c);
        auto [it, inserted] = baseIndex.emplace(key, bases.size());
        if (inserted) bases.push_back(key);
        return it->second;
    };
    std::vector<long long> objectMaterial(objects.size(), -1);
    std::vector<std::vector<std::size_t>> paletteMaterial(objects.size());
    for (std::size_t i = 0; i < objects.size(); ++i) {
        const auto& o = objects[i];
        for (const auto& c : o.palette) paletteMaterial[i].push_back(materialOf(c));
        if (!o.color.empty()) objectMaterial[i] = static_cast<long long>(materialOf(o.color));
        else if (!paletteMaterial[i].empty()) objectMaterial[i] = static_cast<long long>(paletteMaterial[i].front());
    }
    const bool haveMaterials = !bases.empty();
    const int materialsId = 1;
    const int firstObjectId = haveMaterials ? 2 : 1;
    int plates = 1;
    for (const auto& o : objects) plates = std::max(plates, o.plate + 1);

    std::string model;
    model.reserve(1 << 16);
    model += "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    model += std::string("<model unit=\"millimeter\" xml:lang=\"en-US\" xmlns=\"") + kCoreNs + "\">\n";
    if (!options.title.empty()) model += " <metadata name=\"Title\">" + util::xmlEscape(options.title) + "</metadata>\n";
    if (!options.application.empty())
        model += " <metadata name=\"Application\">" + util::xmlEscape(options.application) + "</metadata>\n";
    model += " <resources>\n";
    if (haveMaterials) {
        model += "  <basematerials id=\"" + std::to_string(materialsId) + "\">\n";
        for (const auto& b : bases) model += "   <base name=\"" + b + "\" displaycolor=\"" + b + "\"/>\n";
        model += "  </basematerials>\n";
    }
    std::vector<std::size_t> triangleCounts(objects.size(), 0);
    for (std::size_t i = 0; i < objects.size(); ++i) {
        const auto& o = objects[i];
        const Mesh mesh = options.bakeTransforms ? transformedMesh(o.mesh, o.transform) : o.mesh;
        const int id = firstObjectId + static_cast<int>(i);
        model += "  <object id=\"" + std::to_string(id) + "\" type=\"model\" name=\"" + util::xmlEscape(o.name) + "\"";
        if (objectMaterial[i] >= 0)
            model += " pid=\"" + std::to_string(materialsId) + "\" pindex=\"" + std::to_string(objectMaterial[i]) + "\"";
        model += ">\n   <mesh>\n    <vertices>\n";
        for (std::size_t v = 0; v + 2 < mesh.positions.size(); v += 3) {
            model += "     <vertex x=\"";
            appendNumber(model, mesh.positions[v], 8);
            model += "\" y=\"";
            appendNumber(model, mesh.positions[v + 1], 8);
            model += "\" z=\"";
            appendNumber(model, mesh.positions[v + 2], 8);
            model += "\"/>\n";
        }
        model += "    </vertices>\n    <triangles>\n";
        const bool perTriangle = !o.triangleColors.empty() && !paletteMaterial[i].empty();
        std::size_t written = 0;
        for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            const std::uint32_t a = mesh.indices[t], b = mesh.indices[t + 1], c = mesh.indices[t + 2];
            if (a == b || b == c || a == c) continue;  // 3MF forbids degenerate triangles
            model += "     <triangle v1=\"" + std::to_string(a) + "\" v2=\"" + std::to_string(b) + "\" v3=\"" +
                     std::to_string(c) + "\"";
            const std::size_t tri = t / 3;
            if (perTriangle && tri < o.triangleColors.size() && o.triangleColors[tri] < paletteMaterial[i].size())
                model += " pid=\"" + std::to_string(materialsId) + "\" p1=\"" +
                         std::to_string(paletteMaterial[i][o.triangleColors[tri]]) + "\"";
            model += "/>\n";
            ++written;
        }
        triangleCounts[i] = written;
        model += "    </triangles>\n   </mesh>\n  </object>\n";
    }
    model += " </resources>\n <build>\n";
    for (std::size_t i = 0; i < objects.size(); ++i) {
        const auto& o = objects[i];
        const auto [ox, oy] = plateOrigin(o.plate, plates, options);
        Matrix4 m = options.bakeTransforms ? identityMatrix() : o.transform;
        m = multiply(translationMatrix(ox, oy, 0), m);
        model += "  <item objectid=\"" + std::to_string(firstObjectId + static_cast<int>(i)) + "\"";
        if (!nearlyEqual(m, identityMatrix(), 0)) model += " transform=\"" + transformText(m) + "\"";
        model += "/>\n";
    }
    model += " </build>\n</model>\n";

    std::vector<std::pair<std::string, std::string>> files;
    std::string types =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
        "<Default Extension=\"model\" ContentType=\"application/vnd.ms-package.3dmanufacturing-3dmodel+xml\"/>";
    if (options.slicerMetadata) types += "<Default Extension=\"config\" ContentType=\"text/xml\"/>";
    types += "</Types>\n";
    files.emplace_back("[Content_Types].xml", types);
    files.emplace_back("_rels/.rels",
                       "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                       "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                       "<Relationship Target=\"/3D/3dmodel.model\" Id=\"rel0\" "
                       "Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\"/></Relationships>\n");
    files.emplace_back(kModelPath, std::move(model));

    if (options.slicerMetadata) {
        // Object names and one part per object, with its triangle range.
        std::string prusa = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<config>\n";
        for (std::size_t i = 0; i < objects.size(); ++i) {
            const std::string name = util::xmlEscape(objects[i].name);
            prusa += " <object id=\"" + std::to_string(firstObjectId + static_cast<int>(i)) + "\" instances_count=\"1\">\n";
            prusa += "  <metadata type=\"object\" key=\"name\" value=\"" + name + "\"/>\n";
            if (triangleCounts[i] > 0) {
                prusa += "  <volume firstid=\"0\" lastid=\"" + std::to_string(triangleCounts[i] - 1) + "\">\n";
                prusa += "   <metadata type=\"volume\" key=\"name\" value=\"" + name + "\"/>\n";
                prusa += "   <metadata type=\"volume\" key=\"volume_type\" value=\"ModelPart\"/>\n";
                prusa += "  </volume>\n";
            }
            prusa += " </object>\n";
        }
        prusa += "</config>\n";
        files.emplace_back(kPrusaConfig, std::move(prusa));

        // Object names and plates.
        std::string orca = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<config>\n";
        for (std::size_t i = 0; i < objects.size(); ++i) {
            orca += "  <object id=\"" + std::to_string(firstObjectId + static_cast<int>(i)) + "\">\n";
            orca += "    <metadata key=\"name\" value=\"" + util::xmlEscape(objects[i].name) + "\"/>\n";
            orca += "    <metadata key=\"extruder\" value=\"1\"/>\n";
            orca += "  </object>\n";
        }
        for (int p = 0; p < plates; ++p) {
            orca += "  <plate>\n";
            orca += "    <metadata key=\"plater_id\" value=\"" + std::to_string(p + 1) + "\"/>\n";
            orca += "    <metadata key=\"plater_name\" value=\"\"/>\n";
            orca += "    <metadata key=\"locked\" value=\"false\"/>\n";
            for (std::size_t i = 0; i < objects.size(); ++i) {
                if (objects[i].plate != p) continue;
                orca += "    <model_instance>\n";
                orca += "      <metadata key=\"object_id\" value=\"" + std::to_string(firstObjectId + static_cast<int>(i)) + "\"/>\n";
                orca += "      <metadata key=\"instance_id\" value=\"0\"/>\n";
                orca += "    </model_instance>\n";
            }
            orca += "  </plate>\n";
        }
        orca += "</config>\n";
        files.emplace_back(kOrcaConfig, std::move(orca));
    }
    return files;
}

std::string writeThreeMf(const std::filesystem::path& path, const std::vector<ThreeMfObject>& objects,
                         const ThreeMfOptions& options) {
    if (objects.empty()) return "Nothing to export";
    return util::writeZip(path, threeMfPackage(objects, options));
}

ThreeMfReadResult readThreeMf(const std::filesystem::path& path) {
    ThreeMfReadResult result;
    std::string model;
    for (auto& [name, data] : util::readZip(path)) {
        result.files.push_back(name);
        if (name == kModelPath) model = std::move(data);
        else if (name == kPrusaConfig) result.metadataPrusa = std::move(data);
        else if (name == kOrcaConfig) result.metadataOrca = std::move(data);
    }
    if (model.empty()) throw std::runtime_error("3MF: the package has no 3D/3dmodel.model");
    std::string error;
    if (!xml::wellFormed(model, &error)) throw std::runtime_error("3MF: " + error);

    // Materials: base groups and colour groups, by id.
    std::map<int, std::vector<std::string>> groups;
    int currentGroup = -1;
    ThreeMfReadObject* obj = nullptr;
    auto toInt = [](const std::map<std::string, std::string>& a, const char* key, int def) {
        auto it = a.find(key);
        if (it == a.end()) return def;
        int v = def;
        std::from_chars(it->second.data(), it->second.data() + it->second.size(), v);
        return v;
    };
    auto toFloat = [](const std::map<std::string, std::string>& a, const char* key) {
        auto it = a.find(key);
        double v = 0;
        if (it == a.end() || std::from_chars(it->second.data(), it->second.data() + it->second.size(), v).ec != std::errc())
            throw std::runtime_error(std::string("3MF: vertex without a valid '") + key + "'");
        return static_cast<float>(v);
    };
    std::vector<std::pair<std::size_t, std::pair<int, int>>> objectColorRefs;   // object index -> (pid, pindex)
    std::vector<std::pair<std::size_t, std::vector<std::pair<int, int>>>> triangleColorRefs;
    std::vector<std::pair<int, int>> triRefs;
    bool anyTriangleColor = false;

    xml::scan(model, [&](const xml::Tag& t) {
        if (t.name == "model" && !t.closing) {
            auto it = t.attributes.find("unit");
            result.unit = it != t.attributes.end() ? it->second : "millimeter";
        } else if ((t.name == "basematerials" || t.name == "colorgroup") && !t.closing) {
            currentGroup = toInt(t.attributes, "id", -1);
            groups[currentGroup];
            if (t.selfClosing) currentGroup = -1;
        } else if ((t.name == "basematerials" || t.name == "colorgroup") && t.closing) {
            currentGroup = -1;
        } else if (t.name == "base" && currentGroup >= 0) {
            auto it = t.attributes.find("displaycolor");
            groups[currentGroup].push_back(it != t.attributes.end() ? it->second : std::string());
        } else if (t.name == "color" && currentGroup >= 0) {
            auto it = t.attributes.find("color");
            groups[currentGroup].push_back(it != t.attributes.end() ? it->second : std::string());
        } else if (t.name == "object" && !t.closing) {
            result.objects.emplace_back();
            obj = &result.objects.back();
            obj->id = toInt(t.attributes, "id", 0);
            auto n = t.attributes.find("name");
            if (n != t.attributes.end()) obj->name = n->second;
            const int pid = toInt(t.attributes, "pid", -1);
            if (pid >= 0) objectColorRefs.push_back({result.objects.size() - 1, {pid, toInt(t.attributes, "pindex", 0)}});
            triRefs.clear();
            anyTriangleColor = false;
            if (t.selfClosing) obj = nullptr;
        } else if (t.name == "object" && t.closing) {
            if (obj && anyTriangleColor) triangleColorRefs.push_back({result.objects.size() - 1, triRefs});
            obj = nullptr;
        } else if (t.name == "vertex" && obj) {
            obj->mesh.positions.insert(obj->mesh.positions.end(),
                                       {toFloat(t.attributes, "x"), toFloat(t.attributes, "y"), toFloat(t.attributes, "z")});
            ++obj->vertexCount;
        } else if (t.name == "triangle" && obj) {
            const int a = toInt(t.attributes, "v1", -1), b = toInt(t.attributes, "v2", -1), c = toInt(t.attributes, "v3", -1);
            const int nv = static_cast<int>(obj->vertexCount);
            if (a < 0 || b < 0 || c < 0 || a >= nv || b >= nv || c >= nv)
                throw std::runtime_error("3MF: triangle refers to a missing vertex");
            obj->mesh.indices.insert(obj->mesh.indices.end(),
                                     {static_cast<std::uint32_t>(a), static_cast<std::uint32_t>(b), static_cast<std::uint32_t>(c)});
            ++obj->triangleCount;
            const int pid = toInt(t.attributes, "pid", -1);
            const int p1 = toInt(t.attributes, "p1", -1);
            triRefs.push_back({pid, p1});
            if (p1 >= 0) anyTriangleColor = true;
        } else if (t.name == "item" && !t.closing) {
            ThreeMfReadItem item;
            item.objectId = toInt(t.attributes, "objectid", 0);
            auto it = t.attributes.find("transform");
            if (it != t.attributes.end()) item.transform = transformFromText(it->second);
            result.items.push_back(item);
        }
    });

    auto lookup = [&](int pid, int index) -> std::string {
        auto g = groups.find(pid);
        if (g == groups.end() || index < 0 || index >= static_cast<int>(g->second.size())) return {};
        return g->second[static_cast<std::size_t>(index)];
    };
    for (const auto& [i, ref] : objectColorRefs) result.objects[i].color = lookup(ref.first, ref.second);
    for (const auto& [i, refs] : triangleColorRefs) {
        auto& o = result.objects[i];
        int objPidValue = -1;
        for (const auto& [oi, ref] : objectColorRefs)
            if (oi == i) objPidValue = ref.first;
        for (const auto& [pid, p1] : refs) {
            const int group = pid >= 0 ? pid : objPidValue;
            o.triangleColors.push_back(p1 >= 0 ? lookup(group, p1) : o.color);
        }
    }
    for (const auto& item : result.items)
        if (std::none_of(result.objects.begin(), result.objects.end(), [&](const auto& o) { return o.id == item.objectId; }))
            throw std::runtime_error("3MF: build item refers to a missing object");
    return result;
}

}  // namespace modeler::print

namespace modeler::print {

bool xmlWellFormed(const std::string& text, std::string* error) { return xml::wellFormed(text, error); }

}  // namespace modeler::print
