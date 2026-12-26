// Print analyzer: checks a design for problems that make it print badly on an
// FDM printer (thin walls, overhangs, horizontal holes, sharp bottom edges,
// tiny details, poor bed contact, oversize parts, parts printed in place too
// close together, loads across the layers), reports them with a severity,
// the faces involved and a suggested fix, and paints a value per triangle for
// a heat map.
//
// Frames. Bodies are given in model coordinates. Each may carry a placement
// (the orientation chosen in the print layout); the settings give the build
// direction. The checks work in the print frame: placement first, then the
// build direction turned onto +Z. The bed is the lowest point of all bodies
// in that frame. Everything reported (locations, meshes, fix parameters) is
// back in model coordinates.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/analysis/mesh.h"
#include "modeler/features/model.h"

#include <nlohmann/json.hpp>

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace modeler::analysis {

// Row-major 4x4 rigid transform (rotation and translation; the last row is 0 0 0 1).
using Matrix4 = std::array<double, 16>;
Matrix4 identityMatrix();
gp_Trsf toTrsf(const Matrix4& m);  // throws std::invalid_argument when not rigid
Matrix4 toMatrix(const gp_Trsf& t);

// The printer and process values the checks derive their thresholds from.
// Lengths in mm, angles in degrees.
struct PrintSettings {
    double bedX = 220, bedY = 220, bedZ = 250;  // build volume; a round bed uses bedX as diameter
    bool roundBed = false;
    double nozzle = 0.4;
    double layer = 0.2;
    double overhangAngle = 45;  // from vertical; steeper ceilings need support
    double minWall = 0.8;       // 2 x nozzle
    double minDetail = 0.4;     // nozzle
    double minClearance = 0.3;  // between parts printed in place
    Vec3 buildDirection{0, 0, 1};
};

nlohmann::json toJson(const PrintSettings& s);
// Missing keys keep their defaults. When only "nozzle" is given, minWall and
// minDetail follow it (2 x nozzle, nozzle).
PrintSettings settingsFromJson(const nlohmann::json& j);

struct BodyInput {
    kernel::Body body;
    std::optional<Matrix4> placement;   // model -> print layout
    std::optional<Vec3> loadDirection;  // model frame; the direction the part is pulled in use
};

struct AnalysisRequest {
    PrintSettings settings;
    std::vector<BodyInput> bodies;
    // Per check: {"<checkId>": {"enabled": false, "<option>": value, ...}}.
    // The options each check understands are listed by Check::defaultOptions.
    nlohmann::json checkOptions = nlohmann::json::object();
    MeshOptions mesh;
};

// The visible bodies of a model, without placements.
AnalysisRequest requestFromModel(const features::Model& model, const PrintSettings& settings = {});
// Applies a JSON options object to a request:
//   {"settings": {...}, "checks": {"<id>": {...}},
//    "bodies": {"<bodyId>": {"placement": [16 numbers], "load": [x, y, z]}},
//    "mesh": {"maxEdgeLength": mm, "maxTriangles": n}}
// Throws std::invalid_argument on malformed values.
void applyOptions(AnalysisRequest& request, const nlohmann::json& options);

enum class Severity { Info, Warning, Error };
const char* toString(Severity s);
Severity severityFromString(const std::string& s);

// A suggested repair.
//   Feature     : add a history feature `featureType` with `params` (the
//                 command `commandId` can open it for editing first).
//   EditFeature : change an existing feature, params {"feature": id, "type": new type, ...}.
//   Layout      : change the print layout of the body, params {"up": [x,y,z]}
//                 (the model direction that should point up) and/or
//                 {"rotateZ": degrees}.
//   Slicer      : a slicer setting, e.g. {"brimWidth": mm}.
//   Advice      : nothing to apply automatically; read the description.
enum class FixKind { Feature, EditFeature, Layout, Slicer, Advice };
const char* toString(FixKind k);
FixKind fixKindFromString(const std::string& s);

struct Fix {
    FixKind kind = FixKind::Feature;
    std::string commandId;
    std::string featureType;
    nlohmann::json params = nlohmann::json::object();
    std::string description;  // English
};

struct Issue {
    std::string checkId;
    Severity severity = Severity::Warning;
    std::string message;  // English
    std::string bodyId;
    std::vector<std::string> relatedBodies;  // other bodies involved (clearance)
    std::vector<std::string> faceNames;      // faces of bodyId
    Vec3 location;                           // model frame
    double value = 0;                        // the measured value, e.g. the wall thickness
    std::string unit;                        // "mm", "deg", "mm2", "" ...
    std::optional<Fix> fix;
    std::vector<Fix> alternatives;           // other fixes, less preferred
};

struct BodyReport {
    std::string bodyId, bodyName;
    AnalysisMesh mesh;     // model frame; heat values are per triangle of this mesh
    Matrix4 toPrint = identityMatrix();
    // Per check id: one value per triangle in 0..1 (0 = fine, 1 = worst).
    std::map<std::string, std::vector<float>> heat;
};

struct Report {
    PrintSettings settings;
    std::vector<std::string> checks;  // ids of the checks that ran
    std::vector<Issue> issues;
    std::vector<BodyReport> bodies;
    // Checks that failed to run: check id -> message.
    std::map<std::string, std::string> failures;

    BodyReport* body(const std::string& id);
    const BodyReport* body(const std::string& id) const;
    // The heat values of a check on a body, created as zeros on first use.
    std::vector<float>& heat(const std::string& bodyId, const std::string& checkId);
    std::size_t count(Severity s) const;
    std::vector<const Issue*> issuesOf(const std::string& checkId) const;
};

nlohmann::json toJson(const Fix& f);
Fix fixFromJson(const nlohmann::json& j);
nlohmann::json toJson(const Issue& i);
Issue issueFromJson(const nlohmann::json& j);
// includeMeshes = false leaves out meshes and heat values (a short report).
nlohmann::json toJson(const Report& r, bool includeMeshes = true);
Report reportFromJson(const nlohmann::json& j);

// ----- What the checks see -----

// A body ready for checking: placed in the print frame, meshed, indexed.
class PreparedBody {
public:
    std::string id, name;
    kernel::Body model;      // as given, model frame
    kernel::Body placed;     // print frame (its own copy of the geometry)
    gp_Trsf toPrint;         // model -> print
    AnalysisMesh mesh;       // print frame
    std::optional<Vec3> load;  // print frame, unit
    std::pair<Vec3, Vec3> box;  // of the mesh, print frame

    const Bvh& bvh() const { return bvh_; }
    Vec3 toModelPoint(const Vec3& p) const;
    Vec3 toModelDirection(const Vec3& d) const;
    // Wall thickness at every triangle (ray cast inwards from its centre
    // along the normal); +infinity where the ray leaves the mesh open.
    // Computed on first use.
    const std::vector<double>& thickness() const;
    // The triangle on the far side of the wall for each triangle (-1 when none).
    const std::vector<std::int32_t>& thicknessHits() const;

private:
    friend class Analyzer;
    Bvh bvh_;
    mutable std::vector<double> thickness_;
    mutable std::vector<std::int32_t> thicknessHits_;
    mutable bool thicknessDone_ = false;
};

class AnalysisInput {
public:
    const PrintSettings& settings() const { return settings_; }
    const std::vector<std::unique_ptr<PreparedBody>>& bodies() const { return bodies_; }
    // Lowest point of all bodies along the build direction (print frame z).
    double bedLevel() const { return bedLevel_; }
    // The effective options of a check: its defaults with the request's
    // overrides on top.
    const nlohmann::json& options(const std::string& checkId) const;
    double option(const std::string& checkId, const std::string& key) const;

private:
    friend class Analyzer;
    PrintSettings settings_;
    std::vector<std::unique_ptr<PreparedBody>> bodies_;
    double bedLevel_ = 0;
    std::map<std::string, nlohmann::json> options_;
};

class Check {
public:
    virtual ~Check() = default;
    virtual std::string id() const = 0;
    virtual std::string name() const = 0;         // English
    virtual std::string description() const = 0;  // English, one or two sentences
    // Thresholds and switches with their values for these settings. A request
    // overrides any of them per check.
    virtual nlohmann::json defaultOptions(const PrintSettings& settings) const;
    virtual void run(const AnalysisInput& input, Report& report) const = 0;
};

class CheckRegistry {
public:
    void add(std::unique_ptr<Check> check);  // replaces a check with the same id
    void remove(const std::string& id);
    const Check* find(const std::string& id) const;
    std::vector<const Check*> all() const;  // in registration order

    // Enabled unless switched off here or by the request ("enabled": false).
    void setEnabled(const std::string& id, bool enabled);
    bool enabled(const std::string& id) const;

    static CheckRegistry withBuiltins();

private:
    std::vector<std::unique_ptr<Check>> checks_;
    std::map<std::string, bool> enabled_;
};

void registerBuiltinChecks(CheckRegistry& registry);

// Prepares the bodies and runs every enabled check. A check that throws is
// recorded in Report::failures; the others still run.
Report analyze(const AnalysisRequest& request, const CheckRegistry& registry);
Report analyze(const AnalysisRequest& request);  // built-in checks

// Builds the prepared input (used by analyze; exposed for tests and tools).
class Analyzer {
public:
    static std::unique_ptr<AnalysisInput> prepare(const AnalysisRequest& request, const CheckRegistry& registry,
                                                  Report& report);
};

}  // namespace modeler::analysis
