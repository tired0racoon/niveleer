// SPDX-License-Identifier: MIT
#include "modeler/print/profiles.h"

#include "embedded_presets.h"
#include "util.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace modeler::print {

namespace fs = std::filesystem;

namespace {

double number(const Json& j, const char* key, double def, double lo, double hi) {
    if (!j.is_object() || !j.contains(key) || j[key].is_null()) return def;
    if (!j[key].is_number()) throw ProfileError(std::string("'") + key + "' must be a number");
    const double v = j[key].get<double>();
    if (!(v >= lo && v <= hi))
        throw ProfileError(std::string("'") + key + "' is out of range (" + util::formatNumber(lo) + " to " +
                           util::formatNumber(hi) + ")");
    return v;
}

int integer(const Json& j, const char* key, int def, int lo, int hi) {
    const double v = number(j, key, def, lo, hi);
    if (v != static_cast<double>(static_cast<int>(v))) throw ProfileError(std::string("'") + key + "' must be a whole number");
    return static_cast<int>(v);
}

std::string text(const Json& j, const char* key, const std::string& def) {
    if (!j.is_object() || !j.contains(key) || j[key].is_null()) return def;
    if (!j[key].is_string()) throw ProfileError(std::string("'") + key + "' must be a string");
    return j[key].get<std::string>();
}

bool flag(const Json& j, const char* key, bool def) {
    if (!j.is_object() || !j.contains(key) || j[key].is_null()) return def;
    if (!j[key].is_boolean()) throw ProfileError(std::string("'") + key + "' must be true or false");
    return j[key].get<bool>();
}

const Json& sub(const Json& j, const char* key) {
    static const Json empty = Json::object();
    if (j.is_object() && j.contains(key) && j[key].is_object()) return j[key];
    return empty;
}

void requireObject(const Json& j) {
    if (!j.is_object()) throw ProfileError("a profile must be a JSON object");
}

void requireIdName(std::string& id, std::string& name) {
    if (id.empty()) throw ProfileError("the profile has no id");
    if (name.empty()) name = id;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

Json readJsonFile(const fs::path& file) {
    std::ifstream f(file, std::ios::binary);
    if (!f) throw ProfileError("cannot open " + util::pathString(file));
    std::ostringstream ss;
    ss << f.rdbuf();
    Json j = Json::parse(ss.str(), nullptr, false, /*ignore_comments=*/true);
    if (j.is_discarded()) throw ProfileError(util::pathString(file) + ": not valid JSON");
    return j;
}

template <class P>
void withStemId(Json& j, const fs::path& file) {
    if (j.is_object() && (!j.contains("id") || j["id"] == "")) j["id"] = util::pathString(file.stem());
}

void writeJsonFile(const fs::path& file, const Json& j) {
    std::error_code ec;
    if (file.has_parent_path()) fs::create_directories(file.parent_path(), ec);
    std::ofstream f(file, std::ios::binary | std::ios::trunc);
    if (!f) throw ProfileError("cannot write " + util::pathString(file));
    f << j.dump(2) << "\n";
    if (!f) throw ProfileError("cannot write " + util::pathString(file));
}

template <class P>
void upsert(std::vector<P>& list, P p) {
    auto it = std::find_if(list.begin(), list.end(), [&](const P& q) { return q.id == p.id; });
    if (it != list.end()) *it = std::move(p);
    else list.push_back(std::move(p));
}

template <class P>
const P* findById(const std::vector<P>& list, const std::string& id) {
    for (const auto& p : list)
        if (p.id == id) return &p;
    return nullptr;
}

template <class P>
P orDefault(const std::vector<P>& list, const std::string& id, const char* defaultId) {
    if (const P* p = findById(list, id)) return *p;
    if (const P* p = findById(list, defaultId)) return *p;
    if (!list.empty()) return list.front();
    P generic;
    generic.id = defaultId;
    generic.name = "Generic";
    return generic;
}

template <class P>
void sortByName(std::vector<P>& list) {
    std::stable_sort(list.begin(), list.end(), [](const P& a, const P& b) {
        return util::naturalLess(lower(a.name), lower(b.name));
    });
}

}  // namespace

const char* toString(BedShape s) { return s == BedShape::Circular ? "circular" : "rectangular"; }

const char* toString(MaterialFamily f) {
    switch (f) {
        case MaterialFamily::PLA: return "PLA";
        case MaterialFamily::PETG: return "PETG";
        case MaterialFamily::ABS: return "ABS";
        case MaterialFamily::ASA: return "ASA";
        case MaterialFamily::TPU: return "TPU";
        case MaterialFamily::PA: return "PA";
        case MaterialFamily::Other: return "other";
    }
    return "other";
}

MaterialFamily materialFamilyFromString(const std::string& s) {
    const std::string l = lower(s);
    if (l == "pla") return MaterialFamily::PLA;
    if (l == "petg" || l == "pet") return MaterialFamily::PETG;
    if (l == "abs") return MaterialFamily::ABS;
    if (l == "asa") return MaterialFamily::ASA;
    if (l == "tpu" || l == "flex") return MaterialFamily::TPU;
    if (l == "pa" || l == "nylon") return MaterialFamily::PA;
    return MaterialFamily::Other;
}

// ----- Printer -----

Json toJson(const PrinterProfile& p) {
    return Json{{"kind", "printer"},
                {"id", p.id},
                {"name", p.name},
                {"bed",
                 {{"shape", toString(p.bedShape)},
                  {"x", p.bedX},
                  {"y", p.bedY},
                  {"z", p.bedZ},
                  {"originAtCenter", p.originAtCenter}}},
                {"nozzle", p.nozzleDiameter},
                {"layerHeight", {{"min", p.minLayerHeight}, {"max", p.maxLayerHeight}}},
                {"maxPlates", p.maxPlates}};
}

PrinterProfile printerFromJson(const Json& j) {
    requireObject(j);
    PrinterProfile p;
    p.id = text(j, "id", "");
    p.name = text(j, "name", "");
    requireIdName(p.id, p.name);
    const Json& bed = sub(j, "bed");
    const std::string shape = lower(text(bed, "shape", "rectangular"));
    if (shape == "circular" || shape == "round" || shape == "circle") p.bedShape = BedShape::Circular;
    else if (shape == "rectangular" || shape == "rectangle") p.bedShape = BedShape::Rectangular;
    else throw ProfileError("unknown bed shape '" + shape + "'");
    if (p.bedShape == BedShape::Circular) {
        // A round bed may be given by its diameter alone.
        const double d = number(bed, "diameter", number(bed, "x", 200, 1, 10000), 1, 10000);
        p.bedX = p.bedY = d;
    } else {
        p.bedX = number(bed, "x", p.bedX, 1, 10000);
        p.bedY = number(bed, "y", p.bedY, 1, 10000);
    }
    p.bedZ = number(bed, "z", p.bedZ, 1, 10000);
    p.originAtCenter = flag(bed, "originAtCenter", p.bedShape == BedShape::Circular);
    p.nozzleDiameter = number(j, "nozzle", p.nozzleDiameter, 0.05, 5);
    const Json& lh = sub(j, "layerHeight");
    p.minLayerHeight = number(lh, "min", p.minLayerHeight, 0.01, 5);
    p.maxLayerHeight = number(lh, "max", std::max(p.maxLayerHeight, p.minLayerHeight), 0.01, 5);
    if (p.maxLayerHeight < p.minLayerHeight) throw ProfileError("the largest layer height is below the smallest");
    p.maxPlates = integer(j, "maxPlates", p.maxPlates, 1, 1000);
    return p;
}

// ----- Material -----

Json toJson(const MaterialProfile& m) {
    Json j{{"kind", "material"},
           {"id", m.id},
           {"name", m.name},
           {"family", toString(m.family)},
           {"density", m.density},
           {"filamentDiameter", m.filamentDiameter},
           {"costPerKg", m.costPerKg},
           {"shrinkage", {{"xy", m.shrinkageXY}, {"z", m.shrinkageZ}}},
           {"fitClearance", m.fitClearance},
           {"color", m.color}};
    if (!m.currency.empty()) j["currency"] = m.currency;
    return j;
}

MaterialProfile materialFromJson(const Json& j) {
    requireObject(j);
    MaterialProfile m;
    m.id = text(j, "id", "");
    m.name = text(j, "name", "");
    requireIdName(m.id, m.name);
    m.family = materialFamilyFromString(text(j, "family", "PLA"));
    m.density = number(j, "density", m.density, 0.1, 25);
    m.filamentDiameter = number(j, "filamentDiameter", m.filamentDiameter, 0.5, 5);
    m.costPerKg = number(j, "costPerKg", m.costPerKg, 0, 1e6);
    m.currency = text(j, "currency", "");
    const Json& sh = sub(j, "shrinkage");
    m.shrinkageXY = number(sh, "xy", 0, -10, 10);
    m.shrinkageZ = number(sh, "z", m.shrinkageXY, -10, 10);
    m.fitClearance = number(j, "fitClearance", m.fitClearance, 0, 5);
    m.color = text(j, "color", m.color);
    if (!util::parseColor(m.color)) throw ProfileError("'color' must look like #RRGGBB");
    m.color = util::formatColor(*util::parseColor(m.color));
    return m;
}

// ----- Process -----

Json toJson(const ProcessProfile& p) {
    return Json{{"kind", "process"},     {"id", p.id},
                {"name", p.name},        {"layerHeight", p.layerHeight},
                {"walls", p.wallCount},  {"lineWidth", p.lineWidth},
                {"topLayers", p.topLayers}, {"bottomLayers", p.bottomLayers},
                {"infill", p.infillPercent}};
}

ProcessProfile processFromJson(const Json& j) {
    requireObject(j);
    ProcessProfile p;
    p.id = text(j, "id", "");
    p.name = text(j, "name", "");
    requireIdName(p.id, p.name);
    p.layerHeight = number(j, "layerHeight", p.layerHeight, 0.01, 5);
    p.wallCount = integer(j, "walls", p.wallCount, 0, 100);
    p.lineWidth = number(j, "lineWidth", p.lineWidth, 0, 5);
    p.topLayers = integer(j, "topLayers", p.topLayers, 0, 1000);
    p.bottomLayers = integer(j, "bottomLayers", p.bottomLayers, 0, 1000);
    p.infillPercent = number(j, "infill", p.infillPercent, 0, 100);
    return p;
}

double lineWidth(const ProcessProfile& process, const PrinterProfile& printer) {
    return process.lineWidth > 0 ? process.lineWidth : printer.nozzleDiameter * 1.125;
}

// ----- Files -----

namespace {

template <class P, class Parse>
P loadFile(const fs::path& file, Parse parse) {
    Json j = readJsonFile(file);
    withStemId<P>(j, file);
    try {
        P p = parse(j);
        p.source = file;
        return p;
    } catch (const ProfileError& e) {
        throw ProfileError(util::pathString(file) + ": " + e.what());
    }
}

}  // namespace

PrinterProfile loadPrinterProfile(const fs::path& file) { return loadFile<PrinterProfile>(file, printerFromJson); }
MaterialProfile loadMaterialProfile(const fs::path& file) { return loadFile<MaterialProfile>(file, materialFromJson); }
ProcessProfile loadProcessProfile(const fs::path& file) { return loadFile<ProcessProfile>(file, processFromJson); }
void saveProfile(const fs::path& file, const PrinterProfile& p) { writeJsonFile(file, toJson(p)); }
void saveProfile(const fs::path& file, const MaterialProfile& m) { writeJsonFile(file, toJson(m)); }
void saveProfile(const fs::path& file, const ProcessProfile& p) { writeJsonFile(file, toJson(p)); }

// ----- Library -----

namespace {

std::vector<fs::path> jsonFiles(const fs::path& dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec)) return out;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_regular_file(e2) && util::lowerAscii(util::pathString(it->path().extension())) == ".json")
            out.push_back(it->path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace

void ProfileLibrary::merge(const fs::path& dir, bool builtin) {
    for (const auto& f : jsonFiles(dir / "printers")) try {
            PrinterProfile p = loadPrinterProfile(f);
            p.builtin = builtin;
            upsert(printers, std::move(p));
        } catch (const std::exception& e) {
            errors.push_back(e.what());
        }
    for (const auto& f : jsonFiles(dir / "materials")) try {
            MaterialProfile p = loadMaterialProfile(f);
            p.builtin = builtin;
            upsert(materials, std::move(p));
        } catch (const std::exception& e) {
            errors.push_back(e.what());
        }
    for (const auto& f : jsonFiles(dir / "processes")) try {
            ProcessProfile p = loadProcessProfile(f);
            p.builtin = builtin;
            upsert(processes, std::move(p));
        } catch (const std::exception& e) {
            errors.push_back(e.what());
        }
    sortByName(printers);
    sortByName(materials);
    sortByName(processes);
}

ProfileLibrary ProfileLibrary::builtinPresets() {
    ProfileLibrary lib;
    for (std::size_t i = 0; i < detail::kEmbeddedPresetCount; ++i) {
        const auto& e = detail::kEmbeddedPresets[i];
        const std::string path = e.path;
        const fs::path stem = fs::path(path).stem();
        try {
            Json j = Json::parse(e.json, nullptr, false, true);
            if (j.is_discarded()) throw ProfileError("not valid JSON");
            if (j.is_object() && (!j.contains("id") || j["id"] == "")) j["id"] = util::pathString(stem);
            if (path.rfind("printers/", 0) == 0) {
                PrinterProfile p = printerFromJson(j);
                p.builtin = true;
                upsert(lib.printers, std::move(p));
            } else if (path.rfind("materials/", 0) == 0) {
                MaterialProfile p = materialFromJson(j);
                p.builtin = true;
                upsert(lib.materials, std::move(p));
            } else if (path.rfind("processes/", 0) == 0) {
                ProcessProfile p = processFromJson(j);
                p.builtin = true;
                upsert(lib.processes, std::move(p));
            }
        } catch (const std::exception& ex) {
            lib.errors.push_back("built-in " + path + ": " + ex.what());
        }
    }
    sortByName(lib.printers);
    sortByName(lib.materials);
    sortByName(lib.processes);
    return lib;
}

ProfileLibrary ProfileLibrary::load(const fs::path& builtinDir, const fs::path& userDir) {
    ProfileLibrary lib;
    if (builtinDir.empty()) lib = builtinPresets();
    else lib.merge(builtinDir, true);
    if (!userDir.empty()) lib.merge(userDir, false);
    return lib;
}

const PrinterProfile* ProfileLibrary::printer(const std::string& id) const { return findById(printers, id); }
const MaterialProfile* ProfileLibrary::material(const std::string& id) const { return findById(materials, id); }
const ProcessProfile* ProfileLibrary::process(const std::string& id) const { return findById(processes, id); }
PrinterProfile ProfileLibrary::printerOrDefault(const std::string& id) const {
    return orDefault(printers, id, kDefaultPrinterId);
}
MaterialProfile ProfileLibrary::materialOrDefault(const std::string& id) const {
    return orDefault(materials, id, kDefaultMaterialId);
}
ProcessProfile ProfileLibrary::processOrDefault(const std::string& id) const {
    return orDefault(processes, id, kDefaultProcessId);
}

}  // namespace modeler::print
