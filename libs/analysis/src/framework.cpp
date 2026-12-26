// Analyzer framework: settings, requests, the check registry, preparation of
// the bodies, the report and its JSON form.
// SPDX-License-Identifier: MIT
#include "modeler/analysis/analysis.h"

#include "geometry.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Ax1.hxx>
#include <gp_Quaternion.hxx>

#include <limits>
#include <stdexcept>

namespace modeler::analysis {

using namespace detail;
using nlohmann::json;

// ----- Matrices -----

Matrix4 identityMatrix() { return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; }

gp_Trsf toTrsf(const Matrix4& m) {
    if (std::abs(m[12]) > 1e-9 || std::abs(m[13]) > 1e-9 || std::abs(m[14]) > 1e-9 || std::abs(m[15] - 1) > 1e-9)
        throw std::invalid_argument("A placement must be a rigid transform (last row 0 0 0 1)");
    // Rows of the rotation must be orthonormal with determinant +1.
    const Vec3 r0{m[0], m[1], m[2]}, r1{m[4], m[5], m[6]}, r2{m[8], m[9], m[10]};
    const double tol = 1e-6;
    if (std::abs(dot(r0, r0) - 1) > tol || std::abs(dot(r1, r1) - 1) > tol || std::abs(dot(r2, r2) - 1) > tol ||
        std::abs(dot(r0, r1)) > tol || std::abs(dot(r0, r2)) > tol || std::abs(dot(r1, r2)) > tol ||
        dot(cross(r0, r1), r2) < 0)
        throw std::invalid_argument("A placement must be a rotation and a translation, without scaling or mirroring");
    gp_Trsf t;
    try {
        t.SetValues(m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11]);
    } catch (const Standard_Failure& e) {
        throw std::invalid_argument(std::string("Invalid placement: ") + e.what());
    }
    return t;
}

Matrix4 toMatrix(const gp_Trsf& t) {
    Matrix4 m = identityMatrix();
    for (int r = 1; r <= 3; ++r)
        for (int c = 1; c <= 4; ++c) m[std::size_t((r - 1) * 4 + (c - 1))] = t.Value(r, c);
    return m;
}

namespace {

Matrix4 matrixFromJson(const json& j) {
    if (!j.is_array() || j.size() != 16) throw std::invalid_argument("A placement must be an array of 16 numbers");
    Matrix4 m{};
    for (std::size_t i = 0; i < 16; ++i) {
        if (!j[i].is_number()) throw std::invalid_argument("A placement must be an array of 16 numbers");
        m[i] = j[i].get<double>();
    }
    return m;
}

Vec3 vecFromJson(const json& j, const char* what) {
    if (!j.is_array() || j.size() != 3 || !j[0].is_number() || !j[1].is_number() || !j[2].is_number())
        throw std::invalid_argument(std::string(what) + " must be an array [x, y, z]");
    return {j[0].get<double>(), j[1].get<double>(), j[2].get<double>()};
}

json matrixJson(const Matrix4& m) {
    json a = json::array();
    for (double v : m) a.push_back(v);
    return a;
}

}  // namespace

// ----- Settings -----

json toJson(const PrintSettings& s) {
    return {{"bedX", s.bedX},
            {"bedY", s.bedY},
            {"bedZ", s.bedZ},
            {"roundBed", s.roundBed},
            {"nozzle", s.nozzle},
            {"layer", s.layer},
            {"overhangAngle", s.overhangAngle},
            {"minWall", s.minWall},
            {"minDetail", s.minDetail},
            {"minClearance", s.minClearance},
            {"buildDirection", vecJson(s.buildDirection)}};
}

PrintSettings settingsFromJson(const json& j) {
    PrintSettings s;
    if (!j.is_object()) return s;
    auto num = [&](const char* key, double& out) {
        if (!j.contains(key)) return;
        if (!j[key].is_number()) throw std::invalid_argument(std::string("Setting '") + key + "' must be a number");
        out = j[key].get<double>();
    };
    num("bedX", s.bedX);
    num("bedY", s.bedY);
    num("bedZ", s.bedZ);
    num("nozzle", s.nozzle);
    if (j.contains("nozzle")) {
        s.minWall = 2 * s.nozzle;
        s.minDetail = s.nozzle;
    }
    num("layer", s.layer);
    num("overhangAngle", s.overhangAngle);
    num("minWall", s.minWall);
    num("minDetail", s.minDetail);
    num("minClearance", s.minClearance);
    if (j.contains("roundBed")) s.roundBed = j["roundBed"].get<bool>();
    if (j.contains("buildDirection")) {
        s.buildDirection = vecFromJson(j["buildDirection"], "buildDirection");
        if (length(s.buildDirection) < 1e-9) throw std::invalid_argument("buildDirection must not be zero");
    }
    if (s.nozzle <= 0 || s.layer <= 0 || s.minWall <= 0 || s.minDetail <= 0 || s.minClearance < 0 ||
        s.bedX <= 0 || s.bedY <= 0 || s.bedZ <= 0)
        throw std::invalid_argument("Print settings must be positive");
    if (s.overhangAngle <= 0 || s.overhangAngle >= 90)
        throw std::invalid_argument("The overhang angle must be between 0 and 90 degrees");
    return s;
}

// ----- Requests -----

AnalysisRequest requestFromModel(const features::Model& model, const PrintSettings& settings) {
    AnalysisRequest r;
    r.settings = settings;
    for (const auto& b : model.bodies()) {
        if (!b.visible || b.shape.IsNull() || kernel::isSurface(b)) continue;
        r.bodies.push_back({b, std::nullopt, std::nullopt});
    }
    return r;
}

void applyOptions(AnalysisRequest& request, const json& options) {
    if (options.is_null()) return;
    if (!options.is_object()) throw std::invalid_argument("Analysis options must be a JSON object");
    if (options.contains("settings")) {
        // Start from the current settings, then apply the keys given.
        json merged = toJson(request.settings);
        const json& s = options["settings"];
        if (!s.is_object()) throw std::invalid_argument("'settings' must be an object");
        if (s.contains("nozzle") && !s.contains("minWall")) merged["minWall"] = 2 * s["nozzle"].get<double>();
        if (s.contains("nozzle") && !s.contains("minDetail")) merged["minDetail"] = s["nozzle"].get<double>();
        for (auto it = s.begin(); it != s.end(); ++it) merged[it.key()] = it.value();
        request.settings = settingsFromJson(merged);
    }
    if (options.contains("checks")) {
        const json& c = options["checks"];
        if (!c.is_object()) throw std::invalid_argument("'checks' must be an object");
        for (auto it = c.begin(); it != c.end(); ++it) {
            if (!it.value().is_object()) throw std::invalid_argument("Options of check '" + it.key() + "' must be an object");
            json& dst = request.checkOptions[it.key()];
            if (!dst.is_object()) dst = json::object();
            for (auto o = it.value().begin(); o != it.value().end(); ++o) dst[o.key()] = o.value();
        }
    }
    if (options.contains("bodies")) {
        const json& b = options["bodies"];
        if (!b.is_object()) throw std::invalid_argument("'bodies' must be an object keyed by body id");
        for (auto it = b.begin(); it != b.end(); ++it) {
            BodyInput* target = nullptr;
            for (auto& in : request.bodies)
                if (in.body.id == it.key()) target = &in;
            if (!target) throw std::invalid_argument("No body '" + it.key() + "' to analyze");
            const json& o = it.value();
            if (o.contains("placement")) {
                Matrix4 m = matrixFromJson(o["placement"]);
                toTrsf(m);  // validates
                target->placement = m;
            }
            if (o.contains("load")) {
                Vec3 l = vecFromJson(o["load"], "load");
                if (length(l) < 1e-12) throw std::invalid_argument("A load direction must not be zero");
                target->loadDirection = l;
            }
        }
    }
    if (options.contains("mesh")) {
        const json& m = options["mesh"];
        if (m.contains("maxEdgeLength")) request.mesh.maxEdgeLength = m["maxEdgeLength"].get<double>();
        if (m.contains("maxTriangles")) request.mesh.maxTriangles = m["maxTriangles"].get<std::size_t>();
        if (m.contains("linearDeflection")) request.mesh.linearDeflection = m["linearDeflection"].get<double>();
    }
}

// ----- Enums -----

const char* toString(Severity s) {
    switch (s) {
        case Severity::Info: return "info";
        case Severity::Warning: return "warning";
        case Severity::Error: return "error";
    }
    return "warning";
}

Severity severityFromString(const std::string& s) {
    if (s == "info") return Severity::Info;
    if (s == "error") return Severity::Error;
    return Severity::Warning;
}

const char* toString(FixKind k) {
    switch (k) {
        case FixKind::Feature: return "feature";
        case FixKind::EditFeature: return "edit_feature";
        case FixKind::Layout: return "layout";
        case FixKind::Slicer: return "slicer";
        case FixKind::Advice: return "advice";
    }
    return "advice";
}

FixKind fixKindFromString(const std::string& s) {
    if (s == "feature") return FixKind::Feature;
    if (s == "edit_feature") return FixKind::EditFeature;
    if (s == "layout") return FixKind::Layout;
    if (s == "slicer") return FixKind::Slicer;
    return FixKind::Advice;
}

// ----- Report -----

BodyReport* Report::body(const std::string& id) {
    for (auto& b : bodies)
        if (b.bodyId == id) return &b;
    return nullptr;
}

const BodyReport* Report::body(const std::string& id) const {
    for (const auto& b : bodies)
        if (b.bodyId == id) return &b;
    return nullptr;
}

std::vector<float>& Report::heat(const std::string& bodyId, const std::string& checkId) {
    BodyReport* b = body(bodyId);
    if (!b) throw std::invalid_argument("No body '" + bodyId + "' in the report");
    auto& v = b->heat[checkId];
    if (v.size() != b->mesh.triangleCount()) v.assign(b->mesh.triangleCount(), 0.0f);
    return v;
}

std::size_t Report::count(Severity s) const {
    std::size_t n = 0;
    for (const auto& i : issues) n += i.severity == s;
    return n;
}

std::vector<const Issue*> Report::issuesOf(const std::string& checkId) const {
    std::vector<const Issue*> out;
    for (const auto& i : issues)
        if (i.checkId == checkId) out.push_back(&i);
    return out;
}

// ----- JSON -----

json toJson(const Fix& f) {
    return {{"kind", toString(f.kind)},
            {"commandId", f.commandId},
            {"featureType", f.featureType},
            {"params", f.params},
            {"description", f.description}};
}

Fix fixFromJson(const json& j) {
    Fix f;
    f.kind = fixKindFromString(j.value("kind", "advice"));
    f.commandId = j.value("commandId", "");
    f.featureType = j.value("featureType", "");
    f.params = j.value("params", json::object());
    f.description = j.value("description", "");
    return f;
}

json toJson(const Issue& i) {
    json j = {{"checkId", i.checkId},
              {"severity", toString(i.severity)},
              {"message", i.message},
              {"bodyId", i.bodyId},
              {"relatedBodies", i.relatedBodies},
              {"faces", i.faceNames},
              {"location", vecJson(i.location)},
              {"value", i.value},
              {"unit", i.unit}};
    if (i.fix) j["fix"] = toJson(*i.fix);
    json alts = json::array();
    for (const auto& a : i.alternatives) alts.push_back(toJson(a));
    j["alternatives"] = alts;
    return j;
}

Issue issueFromJson(const json& j) {
    Issue i;
    i.checkId = j.value("checkId", "");
    i.severity = severityFromString(j.value("severity", "warning"));
    i.message = j.value("message", "");
    i.bodyId = j.value("bodyId", "");
    i.relatedBodies = j.value("relatedBodies", std::vector<std::string>{});
    i.faceNames = j.value("faces", std::vector<std::string>{});
    if (j.contains("location")) i.location = vecFromJson(j["location"], "location");
    i.value = j.value("value", 0.0);
    i.unit = j.value("unit", "");
    if (j.contains("fix") && j["fix"].is_object()) i.fix = fixFromJson(j["fix"]);
    for (const auto& a : j.value("alternatives", json::array())) i.alternatives.push_back(fixFromJson(a));
    return i;
}

json toJson(const Report& r, bool includeMeshes) {
    json issues = json::array();
    for (const auto& i : r.issues) issues.push_back(toJson(i));
    json bodies = json::array();
    for (const auto& b : r.bodies) {
        json jb = {{"id", b.bodyId}, {"name", b.bodyName}, {"toPrint", matrixJson(b.toPrint)},
                   {"triangles", b.mesh.triangleCount()}};
        if (includeMeshes) {
            jb["mesh"] = {{"positions", b.mesh.positions},
                          {"indices", b.mesh.indices},
                          {"triangleFaces", b.mesh.triangleFace},
                          {"faceNames", b.mesh.faceNames},
                          {"coarseVertexCount", b.mesh.coarseVertexCount}};
            json heat = json::object();
            for (const auto& [id, values] : b.heat) heat[id] = values;
            jb["heat"] = heat;
        }
        bodies.push_back(std::move(jb));
    }
    json failures = json::object();
    for (const auto& [id, msg] : r.failures) failures[id] = msg;
    return {{"version", 1},
            {"settings", toJson(r.settings)},
            {"checks", r.checks},
            {"summary",
             {{"errors", r.count(Severity::Error)},
              {"warnings", r.count(Severity::Warning)},
              {"infos", r.count(Severity::Info)}}},
            {"issues", issues},
            {"bodies", bodies},
            {"failures", failures}};
}

Report reportFromJson(const json& j) {
    Report r;
    if (j.contains("settings")) r.settings = settingsFromJson(j["settings"]);
    r.checks = j.value("checks", std::vector<std::string>{});
    for (const auto& ji : j.value("issues", json::array())) r.issues.push_back(issueFromJson(ji));
    for (const auto& jb : j.value("bodies", json::array())) {
        BodyReport b;
        b.bodyId = jb.value("id", "");
        b.bodyName = jb.value("name", "");
        if (jb.contains("toPrint")) b.toPrint = matrixFromJson(jb["toPrint"]);
        if (jb.contains("mesh")) {
            const json& m = jb["mesh"];
            b.mesh.positions = m.value("positions", std::vector<double>{});
            b.mesh.indices = m.value("indices", std::vector<std::uint32_t>{});
            b.mesh.triangleFace = m.value("triangleFaces", std::vector<std::uint32_t>{});
            b.mesh.faceNames = m.value("faceNames", std::vector<std::string>{});
            b.mesh.coarseVertexCount = m.value("coarseVertexCount", std::size_t{0});
            if (b.mesh.triangleFace.size() != b.mesh.triangleCount())
                throw std::invalid_argument("Report mesh of '" + b.bodyId + "' has mismatched face ids");
            b.mesh.updateDerived();
        }
        if (jb.contains("heat"))
            for (auto it = jb["heat"].begin(); it != jb["heat"].end(); ++it)
                b.heat[it.key()] = it.value().get<std::vector<float>>();
        r.bodies.push_back(std::move(b));
    }
    if (j.contains("failures"))
        for (auto it = j["failures"].begin(); it != j["failures"].end(); ++it)
            r.failures[it.key()] = it.value().get<std::string>();
    return r;
}

// ----- Checks and registry -----

json Check::defaultOptions(const PrintSettings&) const { return json::object(); }

void CheckRegistry::add(std::unique_ptr<Check> check) {
    for (auto& c : checks_)
        if (c->id() == check->id()) {
            c = std::move(check);
            return;
        }
    checks_.push_back(std::move(check));
}

void CheckRegistry::remove(const std::string& id) {
    std::erase_if(checks_, [&](const std::unique_ptr<Check>& c) { return c->id() == id; });
    enabled_.erase(id);
}

const Check* CheckRegistry::find(const std::string& id) const {
    for (const auto& c : checks_)
        if (c->id() == id) return c.get();
    return nullptr;
}

std::vector<const Check*> CheckRegistry::all() const {
    std::vector<const Check*> out;
    for (const auto& c : checks_) out.push_back(c.get());
    return out;
}

void CheckRegistry::setEnabled(const std::string& id, bool enabled) { enabled_[id] = enabled; }

bool CheckRegistry::enabled(const std::string& id) const {
    auto it = enabled_.find(id);
    return it == enabled_.end() || it->second;
}

CheckRegistry CheckRegistry::withBuiltins() {
    CheckRegistry r;
    registerBuiltinChecks(r);
    return r;
}

// ----- Prepared bodies -----

Vec3 PreparedBody::toModelPoint(const Vec3& p) const {
    gp_Pnt q = toPnt(p);
    q.Transform(toPrint.Inverted());
    return toVec(q);
}

Vec3 PreparedBody::toModelDirection(const Vec3& d) const {
    gp_Vec v = toGpVec(d);
    v.Transform(toPrint.Inverted());
    return toVec(v);
}

const std::vector<double>& PreparedBody::thickness() const {
    if (thicknessDone_) return thickness_;
    const std::size_t nt = mesh.triangleCount();
    thickness_.assign(nt, std::numeric_limits<double>::infinity());
    thicknessHits_.assign(nt, -1);
    const double diag = distance(box.first, box.second);
    const double eps = std::max(1e-6, diag * 1e-7);
    for (std::size_t t = 0; t < nt; ++t) {
        const Vec3 n = mesh.normal(t);
        if (length(n) < 0.5) continue;  // degenerate triangle
        const Vec3 c = mesh.centroid(t);
        const auto hit = bvh_.raycast(c, -n, eps, 1e300, static_cast<std::int64_t>(t));
        if (!hit) continue;
        // A hit on a triangle facing the ray means the ray entered material
        // instead of leaving it (overlapping solids, a broken mesh): ignore.
        if (dot(mesh.normal(hit->triangle), -n) < -0.2) continue;
        thickness_[t] = hit->distance;
        thicknessHits_[t] = static_cast<std::int32_t>(hit->triangle);
    }
    thicknessDone_ = true;
    return thickness_;
}

const std::vector<std::int32_t>& PreparedBody::thicknessHits() const {
    thickness();
    return thicknessHits_;
}

// ----- AnalysisInput -----

const json& AnalysisInput::options(const std::string& checkId) const {
    static const json empty = json::object();
    auto it = options_.find(checkId);
    return it == options_.end() ? empty : it->second;
}

double AnalysisInput::option(const std::string& checkId, const std::string& key) const {
    const json& o = options(checkId);
    if (!o.contains(key) || !o[key].is_number())
        throw std::invalid_argument("Check '" + checkId + "' has no numeric option '" + key + "'");
    return o[key].get<double>();
}

// ----- Analyzer -----

namespace {

// True when the faces of the two bodies pair up in order (same surface type
// and area), as they do for a rigid copy.
bool sameFaceOrder(const kernel::Body& a, const kernel::Body& b) {
    ShapeMap fa, fb;
    TopExp::MapShapes(a.shape, TopAbs_FACE, fa);
    TopExp::MapShapes(b.shape, TopAbs_FACE, fb);
    if (fa.Extent() != fb.Extent() || static_cast<std::size_t>(fa.Extent()) != a.faceNames.size()) return false;
    for (int i = 1; i <= fa.Extent(); ++i) {
        const TopoDS_Face& x = TopoDS::Face(fa(i));
        const TopoDS_Face& y = TopoDS::Face(fb(i));
        if (BRepAdaptor_Surface(x, false).GetType() != BRepAdaptor_Surface(y, false).GetType()) return false;
        GProp_GProps gx, gy;
        BRepGProp::SurfaceProperties(x, gx);
        BRepGProp::SurfaceProperties(y, gy);
        if (std::abs(gx.Mass() - gy.Mass()) > 1e-6 * (1 + std::abs(gx.Mass()))) return false;
    }
    return true;
}

}  // namespace

std::unique_ptr<AnalysisInput> Analyzer::prepare(const AnalysisRequest& request, const CheckRegistry& registry,
                                                 Report& report) {
    auto input = std::make_unique<AnalysisInput>();
    input->settings_ = request.settings;
    report.settings = request.settings;

    for (const Check* c : registry.all()) {
        json o = c->defaultOptions(request.settings);
        o["enabled"] = true;
        if (request.checkOptions.contains(c->id())) {
            const json& over = request.checkOptions[c->id()];
            for (auto it = over.begin(); it != over.end(); ++it) o[it.key()] = it.value();
        }
        input->options_[c->id()] = std::move(o);
    }

    // Build direction onto +Z.
    gp_Trsf toUp;
    {
        const Vec3 d = normalized(request.settings.buildDirection);
        if (length(d) < 0.5) throw std::invalid_argument("The build direction must not be zero");
        if (!sameDirection(d, {0, 0, 1}, 1e-6)) {
            if (sameDirection(d, {0, 0, -1}, 1e-6)) {
                toUp.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)), std::numbers::pi);
            } else {
                gp_Quaternion q(gp_Vec(d.x, d.y, d.z), gp_Vec(0, 0, 1));
                toUp.SetRotation(q);
            }
        }
    }

    double bed = std::numeric_limits<double>::infinity();
    for (const auto& in : request.bodies) {
        if (in.body.shape.IsNull()) continue;
        auto pb = std::make_unique<PreparedBody>();
        pb->id = in.body.id;
        pb->name = in.body.name;
        pb->model = in.body;
        gp_Trsf place;
        if (in.placement) place = toTrsf(*in.placement);
        pb->toPrint = toUp * place;  // placement first, then the build direction
        pb->placed = kernel::transformed(in.body, pb->toPrint);
        // A rigid copy keeps the face order; report the model's own names
        // (the names carried through the copy can differ in their "#k").
        if (sameFaceOrder(in.body, pb->placed)) pb->placed.faceNames = in.body.faceNames;
        pb->mesh = buildAnalysisMesh(pb->placed, request.mesh);
        pb->bvh_ = Bvh(pb->mesh);
        if (in.loadDirection) {
            gp_Vec l = toGpVec(normalized(*in.loadDirection));
            l.Transform(pb->toPrint);
            pb->load = normalized(toVec(l));
        }
        Vec3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
        for (std::size_t i = 0; i < pb->mesh.vertexCount(); ++i) {
            const Vec3 p = pb->mesh.vertex(i);
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
        pb->box = {lo, hi};
        bed = std::min(bed, lo.z);

        BodyReport br;
        br.bodyId = pb->id;
        br.bodyName = pb->name;
        br.toPrint = toMatrix(pb->toPrint);
        br.mesh = pb->mesh.transformed(pb->toPrint.Inverted());
        report.bodies.push_back(std::move(br));
        input->bodies_.push_back(std::move(pb));
    }
    input->bedLevel_ = std::isfinite(bed) ? bed : 0.0;
    return input;
}

Report analyze(const AnalysisRequest& request, const CheckRegistry& registry) {
    Report report;
    auto input = Analyzer::prepare(request, registry, report);
    for (const Check* c : registry.all()) {
        if (!registry.enabled(c->id())) continue;
        const json& o = input->options(c->id());
        if (o.contains("enabled") && o["enabled"].is_boolean() && !o["enabled"].get<bool>()) continue;
        report.checks.push_back(c->id());
        // Every check gets a heat map on every body, even when it finds nothing.
        for (const auto& b : report.bodies) report.heat(b.bodyId, c->id());
        try {
            c->run(*input, report);
        } catch (const Standard_Failure& e) {
            report.failures[c->id()] = std::string("Geometry kernel error: ") + e.what();
        } catch (const std::exception& e) {
            report.failures[c->id()] = e.what();
        }
    }
    return report;
}

Report analyze(const AnalysisRequest& request) { return analyze(request, CheckRegistry::withBuiltins()); }

}  // namespace modeler::analysis
