// The print layout as ops and reports: profiles, where each part lies, the
// arrangement on the plates, the filament estimate and the print check.
// SPDX-License-Identifier: MIT
#include "settings.h"

#include "modeler/analysis/analysis.h"
#include "modeler/kernel/kernel.h"
#include "modeler/print/plan.h"

#include <algorithm>
#include <cmath>

namespace modeler::assist::settings {

namespace {

// Meshing writes into shapes, and those of the window are on screen: work on copies.
std::vector<kernel::Body> copies(const features::Model& model) {
    std::vector<kernel::Body> out;
    for (const auto& b : model.bodies())
        if (!b.shape.IsNull()) out.push_back(kernel::detachedCopy(b));
    return out;
}

print::PrintPlan planFor(const features::Model& model, const print::PrintLayout& layout, const print::ProfileLibrary& lib,
                         bool rearrange = false, bool rotate = true) {
    print::PlanOptions o;
    o.tessellation = {0.05, 0.5, false};
    o.rearrange = rearrange;
    o.allowRotation = rotate;
    return print::buildPlan(copies(model), layout, lib, o, model.document().extra("render"));
}

// A profile id from an id or a shown name.
template <class Profile>
std::string profileId(const char* what, const std::string& given, const std::vector<Profile>& list) {
    std::vector<std::string> ids;
    for (const auto& p : list) {
        if (p.name == given) return p.id;
        ids.push_back(p.id);
    }
    return oneOf(what, given, ids);
}

void noteUnplaced(const print::PrintPlan& plan, OpContext& ctx) {
    for (const auto& id : plan.notPlaced) {
        const auto* b = plan.find(id);
        std::string why;
        if (b)
            for (const auto& w : b->warnings) why += (why.empty() ? "" : "; ") + w;
        ctx.note(id + " (" + (b ? b->name : id) + ") has no place on a plate" + (why.empty() ? "" : ": " + why));
    }
}

double turned(double degrees) {
    const double a = std::fmod(degrees, 360.0);
    return a < 0 ? a + 360 : a;
}

std::string faceLyingDown(const kernel::Body& body, const kernel::Vec3& up) {
    std::string best;
    double area = 0;
    for (const auto& f : print::planarFaces(body))
        if (print::dot(f.normal, print::normalized(up)) < -0.999 && f.area > area) best = f.name, area = f.area;
    return best;
}

}  // namespace

std::string runPrint(const Json& op, OpContext& ctx, const print::ProfileLibrary& lib) {
    checkKeys(op, "\"print\"", {"printer", "material", "process", "spacing", "margin", "overhangAngle", "defaultRest"});
    if (op.size() < 2) throw std::runtime_error("\"print\" changes nothing: give \"printer\", \"material\", \"process\", \"spacing\", ... (one part is moved with \"place\")");
    core::Document& doc = ctx.document();
    print::PrintLayout layout = print::readLayout(doc);
    const std::string oldPrinter = lib.printerOrDefault(layout.printerId).id;
    if (op.contains("printer")) layout.printerId = profileId("printer", textIn(op, "printer"), lib.printers);
    if (op.contains("material")) layout.materialId = profileId("print material", textIn(op, "material"), lib.materials);
    if (op.contains("process")) layout.processId = profileId("print process", textIn(op, "process"), lib.processes);
    if (op.contains("spacing")) layout.spacing = numberIn(op, "spacing", 0, 200);
    if (op.contains("margin")) layout.margin = numberIn(op, "margin", 0, 100);
    if (op.contains("overhangAngle")) layout.overhangAngle = numberIn(op, "overhangAngle", 1, 89);
    if (op.contains("defaultRest"))
        layout.defaultRest = *print::restModeFromString(oneOf("rest", textIn(op, "defaultRest"), {"auto-flat", "auto-overhang", "as-designed"}));
    // Another bed: spread the parts again, as the print panel does (pinned ones stay).
    const std::string printer = lib.printerOrDefault(layout.printerId).id;
    if (printer != oldPrinter && !ctx.model().bodies().empty()) {
        const auto plan = planFor(ctx.model(), layout, lib, true);
        layout = plan.layout;
        noteUnplaced(plan, ctx);
    }
    print::writeLayout(doc, layout);
    return printer != oldPrinter ? "print on " + printer : "print settings";
}

std::string runPlace(const Json& op, OpContext& ctx, const print::ProfileLibrary& lib) {
    checkKeys(op, "\"place\"", {"body", "bodies", "plate", "x", "y", "rest", "face", "rotation", "pinned", "excluded"});
    const auto ids = ctx.bodiesOf(op);
    if (op.size() < 3) throw std::runtime_error("\"place\" changes nothing: give \"plate\", \"x\" and \"y\", \"rest\", \"face\", \"rotation\", \"pinned\" or \"excluded\"");
    const features::Model& model = ctx.model();
    // The present places first, so that changing one part leaves the others where they are shown.
    print::PrintLayout layout = planFor(model, print::readLayout(ctx.document()), lib).layout;
    const print::PrinterProfile printer = lib.printerOrDefault(layout.printerId);

    const bool xy = op.contains("x") || op.contains("y");
    if (xy && ids.size() > 1) throw std::runtime_error("\"x\" and \"y\" place one body at a time");
    if (op.contains("rest") && op.contains("face")) throw std::runtime_error("Give either \"rest\" or \"face\", not both");
    std::vector<std::string> faces;
    if (op.contains("face")) {
        faces = ctx.faces(op["face"]);
        if (faces.size() != 1 || ids.size() != 1) throw std::runtime_error("\"face\" rests one body on one of its faces");
        const auto [owner, name] = print::splitFaceRef(faces.front());
        if (owner != ids.front()) throw std::runtime_error("The face " + faces.front() + " is not a face of " + ids.front());
        std::vector<std::string> flat;
        for (const auto& f : print::planarFaces(*model.body(owner))) flat.push_back(f.name);
        if (std::find(flat.begin(), flat.end(), name) == flat.end())
            throw std::runtime_error("Only a flat face can lie on the bed; flat faces of " + owner + ": " + joined(flat));
    }
    std::vector<std::string> moved;  // need a free spot on the plate asked for
    for (const auto& id : ids) {
        print::BodyPlacement* pl = layout.find(id);
        if (!pl || kernel::isSurface(*model.body(id))) throw std::runtime_error(id + " is a surface; only solids are printed");
        if (op.contains("rest")) {
            pl->rest = *print::restModeFromString(oneOf("rest", textIn(op, "rest"), {"auto-flat", "auto-overhang", "as-designed"}));
            pl->restFace.clear();
            pl->rotationZ = 0;
        }
        if (!faces.empty()) {
            pl->rest = print::RestMode::Face;
            pl->restFace = faces.front();
            pl->rotationZ = 0;
        }
        if (op.contains("rotation")) pl->rotationZ = turned(numberIn(op, "rotation", -3600, 3600));
        if (op.contains("excluded")) {
            const bool out = flagIn(op, "excluded");
            if (pl->excluded && !out) pl->placed = false;  // back in: a free spot
            pl->excluded = out;
        }
        if (op.contains("plate")) {
            const double n = numberIn(op, "plate", 1, printer.maxPlates);
            if (n != std::floor(n)) throw std::runtime_error("\"plate\" is a whole number, 1 is the first plate");
            const int plate = static_cast<int>(n) - 1;
            if (plate != pl->plate && !xy) moved.push_back(id);
            pl->plate = plate;
            pl->pinned = true;
        }
        if (xy) {
            const double bedY = printer.bedShape == print::BedShape::Circular ? printer.bedX : printer.bedY;
            if (op.contains("x")) pl->x = numberIn(op, "x", 0, printer.bedX);
            if (op.contains("y")) pl->y = numberIn(op, "y", 0, bedY);
            pl->placed = pl->pinned = true;
        }
        if (op.contains("pinned")) pl->pinned = flagIn(op, "pinned");
    }
    // Free spots on that plate or, when it is full, on a later one.
    for (const auto& id : moved) {
        if (layout.find(id)->excluded) continue;
        layout.find(id)->placed = false;
        const print::PrintPlan plan = planFor(model, layout, lib);
        std::vector<print::ArrangeItem> items;
        std::size_t self = 0;
        for (const auto& b : plan.bodies) {
            if (!b.solid || b.excluded || b.footprint.empty()) continue;
            const auto* pl = layout.find(b.id);
            if (b.id != id && (!pl || !pl->placed)) continue;
            print::ArrangeItem it;
            it.id = b.id;
            it.footprint = print::centredFootprint(b.mesh);
            it.allowRotation = false;
            if (b.id == id) self = items.size();
            else it.fixed = true, it.plate = pl->plate, it.position = {pl->x, pl->y};
            items.push_back(std::move(it));
        }
        print::ArrangeOptions o;
        o.spacing = layout.spacing;
        o.margin = layout.margin;
        o.allowRotation = o.centerOnPlate = false;
        o.firstPlate = layout.find(id)->plate;
        const auto r = print::arrange(items, printer, o);
        auto* pl = layout.find(id);
        if (self >= r.items.size() || !r.items[self].placed)
            throw std::runtime_error(id + " does not fit on the bed of " + printer.name);
        if (r.items[self].plate != pl->plate)
            ctx.note(id + " did not fit on plate " + std::to_string(pl->plate + 1) + "; it is on plate " + std::to_string(r.items[self].plate + 1));
        pl->plate = r.items[self].plate;
        pl->x = r.items[self].position.x;
        pl->y = r.items[self].position.y;
        pl->placed = true;
    }
    const print::PrintPlan plan = planFor(model, layout, lib);
    for (const auto& id : ids)
        if (const auto* b = plan.find(id); b && !b->excluded)
            for (const auto& w : b->warnings) ctx.note(id + " (" + b->name + "): " + w);
    for (const auto& w : plan.warnings)
        if (w.find(" overlap ") != std::string::npos) ctx.note(w);
    print::writeLayout(ctx.document(), plan.layout);
    const std::string name = ids.size() == 1 ? model.body(ids.front())->name : std::to_string(ids.size()) + " bodies";
    if (op.size() == 3 && op.contains("excluded")) return (flagIn(op, "excluded") ? "leave out of the print " : "print ") + name;
    return "place " + name;
}

std::string runArrange(const Json& op, OpContext& ctx, const print::ProfileLibrary& lib) {
    checkKeys(op, "\"arrange\"", {"unpin", "rotate"});
    if (ctx.model().bodies().empty()) throw std::runtime_error("There is nothing to arrange: the design has no bodies");
    print::PrintLayout layout = print::readLayout(ctx.document());
    if (op.contains("unpin") && flagIn(op, "unpin"))
        for (auto& b : layout.bodies) b.pinned = false;
    const auto plan = planFor(ctx.model(), layout, lib, true, !op.contains("rotate") || flagIn(op, "rotate"));
    noteUnplaced(plan, ctx);
    print::writeLayout(ctx.document(), plan.layout);
    return "arrange on " + std::to_string(plan.plateCount) + (plan.plateCount == 1 ? " plate" : " plates");
}

void describePrintBody(const core::Document& doc, const std::string& bodyId, Json& out) {
    const print::PrintLayout layout = print::readLayout(doc);
    const print::BodyPlacement* pl = layout.find(bodyId);
    if (!pl) return;
    if (pl->excluded) out["print"] = "excluded";
    else if (pl->placed) out["plate"] = pl->plate + 1;
}

void describePrint(const core::Document& doc, Json& out) {
    if (!doc.extra(print::kLayoutExtraKey).is_object()) return;
    const print::PrintLayout l = print::readLayout(doc);
    auto id = [](const std::string& s, const char* fallback) { return s.empty() ? std::string(fallback) : s; };
    out["print"] = {{"printer", id(l.printerId, print::kDefaultPrinterId)}, {"material", id(l.materialId, print::kDefaultMaterialId)},
                    {"process", id(l.processId, print::kDefaultProcessId)}, {"plates", l.plateCount()}};
}

Json printReport(const Json& args, const features::Model& model, const print::ProfileLibrary& lib) {
    const print::PrintPlan plan = planFor(model, print::readLayout(model.document()), lib);
    auto estimate = [&](const print::Estimate& e, Json j = Json::object()) {
        j["grams"] = round2(e.mass);
        j["filamentMetres"] = round2(e.filamentLength / 1000);
        if (e.cost > 0) j["cost"] = round2(e.cost);
        return j;
    };
    Json plates = Json::array();
    for (int p = 0; p < plan.plateCount; ++p) {
        Json parts = Json::array();
        for (const auto* b : plan.onPlate(p)) {
            const auto* pl = plan.layout.find(b->id);
            Json j = {{"id", b->id}, {"name", b->name}, {"x", round2(pl->x)}, {"y", round2(pl->y)}, {"rotation", round2(pl->rotationZ)},
                      {"rest", print::toString(b->rest)}, {"height", round2(b->orientation.score.height)},
                      {"overhangArea", round2(b->orientation.score.overhangArea)}, {"grams", round2(b->estimate.mass)}};
            if (!b->orientation.face.empty()) j["onFace"] = b->id + "|" + b->orientation.face;
            if (pl->pinned) j["pinned"] = true;
            if (!b->fitsBed) j["fits"] = false;
            parts.push_back(std::move(j));
        }
        plates.push_back(estimate(plan.plateEstimates[static_cast<std::size_t>(p)], {{"plate", p + 1}, {"parts", parts}}));
    }
    const auto& pr = plan.printer;
    Json out = {{"printer", {{"id", pr.id}, {"name", pr.name}, {"bed", {pr.bedX, pr.bedY, pr.bedZ}}, {"nozzle", pr.nozzleDiameter}}},
                {"material", {{"id", plan.material.id}, {"name", plan.material.name}}},
                {"process", {{"id", plan.process.id}, {"layer", plan.process.layerHeight}, {"walls", plan.process.wallCount},
                             {"infill", plan.process.infillPercent}}},
                {"spacing", plan.layout.spacing}, {"margin", plan.layout.margin}, {"overhangAngle", plan.layout.overhangAngle},
                {"plates", plates}, {"total", estimate(plan.total)}};
    if (pr.bedShape == print::BedShape::Circular) out["printer"]["round"] = true;
    Json excluded = Json::array();
    for (const auto& b : plan.bodies)
        if (b.excluded) excluded.push_back(b.id);
    if (!excluded.empty()) out["excluded"] = excluded;
    if (!plan.notPlaced.empty()) out["notPlaced"] = plan.notPlaced;
    if (!plan.warnings.empty()) out["warnings"] = plan.warnings;
    // The estimate has no print time: that depends on the slicer's speeds.
    out["time"] = "not estimated (the slicer knows its speeds)";
    if (args.value("choices", false)) {
        auto list = [](const auto& profiles) {
            Json j = Json::object();
            for (const auto& p : profiles) j[p.id] = p.name;
            return j;
        };
        out["choices"] = {{"printer", list(lib.printers)}, {"material", list(lib.materials)}, {"process", list(lib.processes)},
                          {"rest", {"auto-flat", "auto-overhang", "as-designed"}}};
    }
    return out;
}

// ----- Print check -----

std::string runCheckSettings(const Json& op, OpContext& ctx) {
    checkKeys(op, "\"check_settings\"", {"nozzle", "overhangAngle", "minWall", "checks"});
    if (op.size() < 2) throw std::runtime_error("\"check_settings\" changes nothing: give \"nozzle\", \"overhangAngle\", \"minWall\" or \"checks\"");
    Json e = objectExtra(ctx.document(), "analysis");
    Json s = e.contains("settings") && e["settings"].is_object() ? e["settings"] : Json::object();
    const std::vector<std::tuple<const char*, double, double>> numbers = {{"nozzle", 0.05, 3}, {"overhangAngle", 1, 89}, {"minWall", 0.05, 50}};
    for (const auto& [key, lo, hi] : numbers) {
        if (!op.contains(key)) continue;
        if (op[key].is_null()) s.erase(key);  // back to the printer's
        else s[key] = numberIn(op, key, lo, hi);
    }
    if (s.empty()) e.erase("settings");
    else e["settings"] = s;
    if (op.contains("checks")) {
        if (!op["checks"].is_object()) throw std::runtime_error("\"checks\" is {\"<check>\": {\"enabled\": false}, ...}");
        const auto registry = analysis::CheckRegistry::withBuiltins();
        std::vector<std::string> ids;
        for (const auto* c : registry.all()) ids.push_back(c->id());
        Json checks = e.contains("checks") && e["checks"].is_object() ? e["checks"] : Json::object();
        for (auto it = op["checks"].begin(); it != op["checks"].end(); ++it) {
            const std::string id = oneOf("check", it.key(), ids);
            if (it.value().is_null()) {
                checks.erase(id);
                continue;
            }
            if (!it.value().is_object()) throw std::runtime_error("The options of check '" + id + "' are an object, or null for the defaults");
            const Json defaults = registry.find(id)->defaultOptions({});
            std::vector<std::string> known = {"enabled"};
            for (auto o = defaults.begin(); o != defaults.end(); ++o) known.push_back(o.key());
            checkKeys(it.value(), "Check " + id, known);
            Json merged = checks.contains(id) && checks[id].is_object() ? checks[id] : Json::object();
            for (auto o = it.value().begin(); o != it.value().end(); ++o) {
                const bool flag = o.key() == "enabled" || defaults[o.key()].is_boolean();
                if (flag ? !o.value().is_boolean() : !o.value().is_number())
                    throw std::runtime_error("\"" + o.key() + "\" of check " + id + " must be " + (flag ? "true or false" : "a number"));
                merged[o.key()] = o.value();
            }
            checks[id] = merged;
        }
        if (checks.empty()) e.erase("checks");
        else e["checks"] = checks;
    }
    storeExtra(ctx.document(), "analysis", e);
    return "print check settings";
}

Json checkReport(const Json& args, const features::Model& model, const std::set<std::string>& hidden,
                 const print::ProfileLibrary& lib) {
    const core::Document& doc = model.document();
    const bool haveLayout = doc.extra(print::kLayoutExtraKey).is_object();
    const print::PrintLayout layout = print::readLayout(doc);
    const print::PrinterProfile printer = lib.printerOrDefault(layout.printerId);
    // The thresholds the window uses: the printer's, then what the design sets itself.
    Json s = {{"bedX", printer.bedX}, {"bedY", printer.bedY}, {"bedZ", printer.bedZ},
              {"roundBed", printer.bedShape == print::BedShape::Circular}, {"layer", lib.processOrDefault(layout.processId).layerHeight},
              {"nozzle", printer.nozzleDiameter}, {"overhangAngle", layout.overhangAngle}};
    const Json own = objectExtra(doc, "analysis");
    if (own.contains("settings") && own["settings"].is_object())
        for (const char* k : {"nozzle", "overhangAngle", "minWall"})
            if (own["settings"].contains(k) && own["settings"][k].is_number()) s[k] = own["settings"][k];

    analysis::AnalysisRequest request;
    request.settings = analysis::settingsFromJson(s);
    for (const auto& b : copies(model))
        if (!hidden.count(b.id) && !kernel::isSurface(b)) request.bodies.push_back({b, std::nullopt, std::nullopt});
    if (own.contains("checks") && own["checks"].is_object()) analysis::applyOptions(request, {{"checks", own["checks"]}});
    if (haveLayout) {
        const print::PrintPlan plan = planFor(model, layout, lib);
        for (auto& b : request.bodies)
            if (const auto* pb = plan.find(b.body.id); pb && pb->solid && !pb->excluded) b.placement = pb->transform;
    }
    const analysis::Report report = analysis::analyze(request);

    std::vector<const analysis::Issue*> sorted;
    for (const auto& i : report.issues) sorted.push_back(&i);
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto* a, const auto* b) { return int(a->severity) > int(b->severity); });
    const std::size_t limit = args.contains("limit") ? static_cast<std::size_t>(numberIn(args, "limit", 1, 1000)) : 20;
    Json issues = Json::array();
    for (const auto* i : sorted) {
        if (issues.size() >= limit) break;
        Json j = {{"check", i->checkId}, {"severity", analysis::toString(i->severity)}, {"body", i->bodyId}, {"message", i->message}};
        Json faces = Json::array();
        for (std::size_t k = 0; k < i->faceNames.size() && k < 6; ++k) faces.push_back(i->bodyId + "|" + i->faceNames[k]);
        if (!faces.empty()) j["faces"] = faces;
        if (i->fix) {
            const auto& f = *i->fix;
            j["fix"] = f.description;
            // Ready to send back in an apply.
            if (f.kind == analysis::FixKind::Feature) {
                j["op"] = {{"op", "add"}, {"type", f.featureType}, {"params", f.params}};
            } else if (f.kind == analysis::FixKind::Layout && f.params.contains("up") && f.params["up"].is_array() && f.params["up"].size() == 3) {
                const auto& u = f.params["up"];
                const kernel::Body* b = model.body(i->bodyId);
                const std::string face = b ? faceLyingDown(*b, {u[0].get<double>(), u[1].get<double>(), u[2].get<double>()}) : "";
                if (!face.empty()) j["op"] = {{"op", "place"}, {"body", i->bodyId}, {"face", i->bodyId + "|" + face}};
            }
        }
        issues.push_back(std::move(j));
    }
    Json out = {{"errors", report.count(analysis::Severity::Error)}, {"warnings", report.count(analysis::Severity::Warning)},
                {"infos", report.count(analysis::Severity::Info)}, {"issues", issues}, {"checks", report.checks},
                {"thresholds", {{"nozzle", request.settings.nozzle}, {"minWall", request.settings.minWall}, {"overhangAngle", request.settings.overhangAngle}}}};
    if (sorted.size() > issues.size()) out["omitted"] = sorted.size() - issues.size();
    if (!hidden.empty()) out["note"] = "Hidden bodies are not checked";
    if (!report.failures.empty()) out["failures"] = report.failures;
    return out;
}

}  // namespace modeler::assist::settings
