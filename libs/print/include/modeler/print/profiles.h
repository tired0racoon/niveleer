// Printer, material and process profiles. Each profile is one JSON file; the
// built-in presets ship in resources/print/{printers,materials,processes} and
// are also compiled into the library, user profiles live in a folder chosen by
// the caller (the application data folder in the app).
// SPDX-License-Identifier: MIT
#pragma once

#include <nlohmann/json.hpp>

#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace modeler::print {

using Json = nlohmann::json;

class ProfileError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

enum class BedShape { Rectangular, Circular };

struct PrinterProfile {
    std::string id;    // file stem, e.g. "generic-220"
    std::string name;  // shown to the user, e.g. "Generic 220 mm"
    BedShape bedShape = BedShape::Rectangular;
    double bedX = 220, bedY = 220;  // mm; a circular bed uses bedX as its diameter
    double bedZ = 250;              // build height, mm
    // Slicer coordinates put the origin at the bed centre (usual for round
    // beds) instead of the front-left corner. Layout coordinates in Niveleer
    // always start at the front-left corner of the bed's bounding rectangle.
    bool originAtCenter = false;
    double nozzleDiameter = 0.4;
    double minLayerHeight = 0.08, maxLayerHeight = 0.28;
    int maxPlates = 16;  // how many plates the layout may use

    bool builtin = false;            // loaded from the built-in presets (not saved)
    std::filesystem::path source;    // file it was loaded from (not saved)
};

enum class MaterialFamily { PLA, PETG, ABS, ASA, TPU, PA, Other };

struct MaterialProfile {
    std::string id, name;
    MaterialFamily family = MaterialFamily::PLA;
    double density = 1.24;            // g/cm^3
    double filamentDiameter = 1.75;   // mm
    double costPerKg = 20;            // in the user's currency
    std::string currency;             // optional label, e.g. "EUR"
    double shrinkageXY = 0, shrinkageZ = 0;  // percent
    double fitClearance = 0.2;        // recommended clearance for fits, mm
    std::string color = "#D0D0D0";    // #RRGGBB

    bool builtin = false;
    std::filesystem::path source;
};

struct ProcessProfile {
    std::string id, name;
    double layerHeight = 0.2;    // mm
    int wallCount = 2;
    double lineWidth = 0;        // mm; 0 = 1.125 x the nozzle diameter
    int topLayers = 4, bottomLayers = 4;
    double infillPercent = 15;   // 0..100

    bool builtin = false;
    std::filesystem::path source;
};

const char* toString(BedShape s);
const char* toString(MaterialFamily f);
MaterialFamily materialFamilyFromString(const std::string& s);  // unknown -> Other

// JSON conversion. Missing keys take the defaults above; wrong types or
// impossible values (negative sizes, a missing id) throw ProfileError.
Json toJson(const PrinterProfile& p);
Json toJson(const MaterialProfile& m);
Json toJson(const ProcessProfile& p);
PrinterProfile printerFromJson(const Json& j);
MaterialProfile materialFromJson(const Json& j);
ProcessProfile processFromJson(const Json& j);

// Files. The id defaults to the file stem when the JSON has none.
PrinterProfile loadPrinterProfile(const std::filesystem::path& file);
MaterialProfile loadMaterialProfile(const std::filesystem::path& file);
ProcessProfile loadProcessProfile(const std::filesystem::path& file);
void saveProfile(const std::filesystem::path& file, const PrinterProfile& p);
void saveProfile(const std::filesystem::path& file, const MaterialProfile& m);
void saveProfile(const std::filesystem::path& file, const ProcessProfile& p);

// Effective extrusion width of a process on a printer.
double lineWidth(const ProcessProfile& process, const PrinterProfile& printer);

// All profiles known to the program: the built-in presets merged with the
// user's. A user profile with the same id as a built-in one replaces it.
struct ProfileLibrary {
    std::vector<PrinterProfile> printers;
    std::vector<MaterialProfile> materials;
    std::vector<ProcessProfile> processes;
    std::vector<std::string> errors;  // files that could not be read, with the reason

    // Loads `<dir>/printers/*.json`, `<dir>/materials/*.json` and
    // `<dir>/processes/*.json` of both folders. An empty `builtinDir` uses the
    // presets compiled into the library; an empty or missing `userDir` is skipped.
    static ProfileLibrary load(const std::filesystem::path& builtinDir = {},
                               const std::filesystem::path& userDir = {});
    // Only the presets compiled into the library.
    static ProfileLibrary builtinPresets();

    // Adds or replaces (by id) one folder's profiles.
    void merge(const std::filesystem::path& dir, bool builtin);

    const PrinterProfile* printer(const std::string& id) const;
    const MaterialProfile* material(const std::string& id) const;
    const ProcessProfile* process(const std::string& id) const;
    // The profile with this id, else the default one (see defaultPrinterId()),
    // else the first, else a generic profile.
    PrinterProfile printerOrDefault(const std::string& id) const;
    MaterialProfile materialOrDefault(const std::string& id) const;
    ProcessProfile processOrDefault(const std::string& id) const;
};

// Ids used when a layout names no profile.
inline constexpr const char* kDefaultPrinterId = "generic-220";
inline constexpr const char* kDefaultMaterialId = "generic-pla";
inline constexpr const char* kDefaultProcessId = "standard-0.20";

}  // namespace modeler::print
