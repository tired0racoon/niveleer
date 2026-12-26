// SPDX-License-Identifier: MIT
#include "modeler/print/plan.h"

#include "modeler/features/model.h"
#include "modeler/print/stl_zip.h"
#include "modeler/print/threemf.h"
#include "util.h"

#include <algorithm>
#include <cmath>

namespace modeler::print {

namespace fs = std::filesystem;

namespace {

std::string renderColor(const core::Json& render, const std::string& bodyId) {
    if (!render.is_object() || !render.contains("materials") || !render["materials"].is_object()) return {};
    const auto& mats = render["materials"];
    if (!mats.contains(bodyId) || !mats[bodyId].is_object()) return {};
    const auto& m = mats[bodyId];
    if (!m.contains("color") || !m["color"].is_string()) return {};
    const auto c = util::parseColor(m["color"].get<std::string>());
    return c ? util::formatColor(*c) : std::string();
}

bool hasVolume(const kernel::Body& body) {
    if (body.shape.IsNull() || kernel::isSurface(body)) return false;
    try {
        return kernel::massProperties(body).volume > 1e-9;
    } catch (const std::exception&) {
        return false;
    }
}

// Work data of one body while the plan is built.
struct Work {
    const kernel::Body* body = nullptr;
    BodyPlacement* placement = nullptr;
    Matrix4 rotation = identityMatrix();  // rest orientation, then the turn about Z
    Mesh designMesh;                      // design coordinates
    Mesh turned;                          // rotated, not moved
    Vec2 centre;                          // centre of the footprint's bounding box (turned mesh)
    double zmin = 0;
    std::vector<Vec2> footprint;          // centred
};

void turnMesh(Work& w, const Matrix4& restRotation, double rotationZ) {
    w.rotation = multiply(rotationZMatrix(rotationZ), restRotation);
    w.turned = transformedMesh(w.designMesh, w.rotation);
    w.footprint = centredFootprint(w.turned, &w.centre);
    const Box3 b = meshBounds(w.turned);
    w.zmin = b.empty ? 0 : b.min.z;
}

double normalizedAngle(double deg) {
    double a = std::fmod(deg, 360.0);
    if (a < 0) a += 360.0;
    if (std::abs(a - 360.0) < 1e-9) a = 0;
    return a;
}

}  // namespace

const PlannedBody* PrintPlan::find(const std::string& bodyId) const {
    for (const auto& b : bodies)
        if (b.id == bodyId) return &b;
    return nullptr;
}

std::vector<const PlannedBody*> PrintPlan::onPlate(int plate) const {
    std::vector<const PlannedBody*> out;
    for (const auto& b : bodies)
        if (b.solid && !b.excluded && b.placed && b.plate == plate) out.push_back(&b);
    return out;
}

Matrix4 inverseRigid(const Matrix4& m) {
    Matrix4 r = identityMatrix();
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r[static_cast<std::size_t>(i * 4 + j)] = m[static_cast<std::size_t>(j * 4 + i)];
    for (int i = 0; i < 3; ++i) {
        double s = 0;
        for (int j = 0; j < 3; ++j) s -= r[static_cast<std::size_t>(i * 4 + j)] * m[static_cast<std::size_t>(j * 4 + 3)];
        r[static_cast<std::size_t>(i * 4 + 3)] = s;
    }
    return r;
}

PrintPlan buildPlan(const std::vector<kernel::Body>& bodies, const PrintLayout& layoutIn, const ProfileLibrary& profiles,
                    const PlanOptions& options, const core::Json& render) {
    PrintPlan plan;
    plan.layout = layoutIn;
    plan.printer = profiles.printerOrDefault(layoutIn.printerId);
    plan.material = profiles.materialOrDefault(layoutIn.materialId);
    plan.process = profiles.processOrDefault(layoutIn.processId);
    if (!layoutIn.printerId.empty() && !profiles.printer(layoutIn.printerId))
        plan.warnings.push_back("Printer profile '" + layoutIn.printerId + "' not found; using " + plan.printer.name);
    if (!layoutIn.materialId.empty() && !profiles.material(layoutIn.materialId))
        plan.warnings.push_back("Material profile '" + layoutIn.materialId + "' not found; using " + plan.material.name);
    if (!layoutIn.processId.empty() && !profiles.process(layoutIn.processId))
        plan.warnings.push_back("Process profile '" + layoutIn.processId + "' not found; using " + plan.process.name);
    plan.sync = syncLayout(plan.layout, bodies);

    OrientationOptions orient = options.orientation;
    orient.overhangAngle = plan.layout.overhangAngle;

    std::vector<Work> work(plan.layout.bodies.size());
    plan.bodies.resize(plan.layout.bodies.size());
    std::vector<Matrix4> restRotations(plan.layout.bodies.size(), identityMatrix());

    for (std::size_t i = 0; i < plan.layout.bodies.size(); ++i) {
        BodyPlacement& pl = plan.layout.bodies[i];
        PlannedBody& pb = plan.bodies[i];
        const auto bit = std::find_if(bodies.begin(), bodies.end(), [&](const kernel::Body& b) { return b.id == pl.bodyId; });
        Work& w = work[i];
        w.body = &*bit;
        w.placement = &pl;
        pb.id = pl.bodyId;
        pb.name = bit->name.empty() ? bit->id : bit->name;
        pb.excluded = pl.excluded;
        pb.rest = pl.rest;
        pb.plate = pl.plate;
        pb.color = !pl.color.empty() && util::parseColor(pl.color) ? util::formatColor(*util::parseColor(pl.color))
                                                                    : renderColor(render, pl.bodyId);
        if (pb.color.empty()) pb.color = plan.material.color;
        pb.solid = hasVolume(*bit);
        if (!pb.solid) {
            pb.warnings.push_back("not a solid; it is not printed");
            continue;
        }
        try {
            const Mesh scoring = scoringMesh(*bit, orient);
            switch (pl.rest) {
                case RestMode::Face: {
                    auto o = restOnFace(*bit, scoring, pl.restFace, orient);
                    if (o) {
                        pb.orientation = *o;
                    } else {
                        pb.warnings.push_back("the face it rested on is gone; it lies on its largest flat face");
                        pb.orientation = largestFlatFace(*bit, scoring, orient);
                    }
                    break;
                }
                case RestMode::AutoFlat: pb.orientation = largestFlatFace(*bit, scoring, orient); break;
                case RestMode::AutoOverhang: pb.orientation = leastOverhang(*bit, scoring, orient); break;
                case RestMode::AsDesigned: pb.orientation = asDesigned(scoring, orient); break;
            }
            w.designMesh = kernel::tessellate(*bit, options.tessellation);
        } catch (const std::exception& e) {
            pb.solid = false;
            pb.warnings.push_back(std::string("cannot be meshed: ") + e.what());
            continue;
        }
        restRotations[i] = pb.orientation.rotation;
        turnMesh(w, restRotations[i], pl.rotationZ);
    }

    // A body that came back keeps its old place only while that place is free
    // (another part may have taken it meanwhile) and on the bed.
    for (const auto& id : plan.sync.restored) {
        const auto idx = static_cast<std::size_t>(
            std::find_if(plan.layout.bodies.begin(), plan.layout.bodies.end(),
                         [&](const BodyPlacement& p) { return p.bodyId == id; }) -
            plan.layout.bodies.begin());
        if (idx >= plan.layout.bodies.size()) continue;
        BodyPlacement& pl = plan.layout.bodies[idx];
        if (!pl.placed || pl.pinned || !plan.bodies[idx].solid) continue;
        const auto hull = placeFootprint(work[idx].footprint, {pl.x, pl.y});
        bool blocked = !insideBed(hull, plan.printer, 0);
        for (std::size_t j = 0; j < plan.layout.bodies.size() && !blocked; ++j) {
            const BodyPlacement& other = plan.layout.bodies[j];
            if (j == idx || !other.placed || other.excluded || !plan.bodies[j].solid || other.plate != pl.plate) continue;
            if (std::find(plan.sync.restored.begin(), plan.sync.restored.end(), other.bodyId) != plan.sync.restored.end())
                continue;
            blocked = convexOverlap(hull, placeFootprint(work[j].footprint, {other.x, other.y}), 0);
        }
        if (blocked) pl.placed = false;
    }

    // Arrange the parts that need a place (or all unpinned ones).
    std::vector<ArrangeItem> items;
    std::vector<std::size_t> itemIndex;
    bool anyToPlace = false;
    for (std::size_t i = 0; i < plan.bodies.size(); ++i) {
        const PlannedBody& pb = plan.bodies[i];
        const BodyPlacement& pl = plan.layout.bodies[i];
        if (!pb.solid || pb.excluded) continue;
        ArrangeItem it;
        it.id = pl.bodyId;
        it.footprint = work[i].footprint;
        it.fixed = pl.placed && (pl.pinned || !options.rearrange);
        it.plate = pl.plate;
        it.position = {pl.x, pl.y};
        // Pinned parts keep their turn; so do parts turned by a free angle.
        it.allowRotation = options.allowRotation;
        if (!it.fixed) anyToPlace = true;
        items.push_back(std::move(it));
        itemIndex.push_back(i);
    }
    if (anyToPlace) {
        ArrangeOptions ao;
        ao.spacing = plan.layout.spacing;
        ao.margin = plan.layout.margin;
        ao.allowRotation = options.allowRotation;
        ao.centerOnPlate = options.centerOnPlate;
        const ArrangeResult res = arrange(items, plan.printer, ao);
        for (std::size_t k = 0; k < items.size(); ++k) {
            if (items[k].fixed) continue;
            const std::size_t i = itemIndex[k];
            BodyPlacement& pl = plan.layout.bodies[i];
            const ArrangedItem& r = res.items[k];
            if (!r.placed) {
                pl.placed = false;
                plan.bodies[i].warnings.push_back("not placed: " + r.reason);
                continue;
            }
            pl.placed = true;
            pl.plate = r.plate;
            pl.x = r.position.x;
            pl.y = r.position.y;
            if (r.rotation != 0) {
                pl.rotationZ = normalizedAngle(pl.rotationZ + r.rotation);
                turnMesh(work[i], restRotations[i], pl.rotationZ);
            }
        }
    }

    // Final transforms, meshes on the bed and estimates.
    for (std::size_t i = 0; i < plan.bodies.size(); ++i) {
        PlannedBody& pb = plan.bodies[i];
        const BodyPlacement& pl = plan.layout.bodies[i];
        Work& w = work[i];
        pb.plate = pl.plate;
        pb.placed = pl.placed && pb.solid;
        if (!pb.solid) continue;
        const double x = pl.placed ? pl.x : w.centre.x, y = pl.placed ? pl.y : w.centre.y;
        const Matrix4 move = translationMatrix(x - w.centre.x, y - w.centre.y, -w.zmin);
        pb.transform = multiply(move, w.rotation);
        pb.mesh = transformedMesh(w.turned, move);
        pb.footprint = placeFootprint(w.footprint, {x, y});
        pb.estimate = estimateMesh(pb.mesh, plan.printer, plan.material, plan.process);
        const Box3 b = meshBounds(pb.mesh);
        const double height = b.empty ? 0 : b.max.z - b.min.z;
        pb.fitsBed = pb.placed && insideBed(pb.footprint, plan.printer, 0) && height <= plan.printer.bedZ + 1e-6;
        if (pb.placed && !pb.excluded && height > plan.printer.bedZ + 1e-6)
            pb.warnings.push_back("taller than the build height (" + util::formatNumber(height) + " mm)");
        else if (pb.placed && !pb.excluded && !insideBed(pb.footprint, plan.printer, 0))
            pb.warnings.push_back("not inside the bed");
    }

    // Parts placed by hand may overlap.
    for (std::size_t i = 0; i < plan.bodies.size(); ++i)
        for (std::size_t j = i + 1; j < plan.bodies.size(); ++j) {
            const auto& a = plan.bodies[i];
            const auto& b = plan.bodies[j];
            if (!a.placed || !b.placed || a.excluded || b.excluded || a.plate != b.plate) continue;
            if (convexOverlap(a.footprint, b.footprint, 0))
                plan.warnings.push_back(a.name + " and " + b.name + " overlap on plate " + std::to_string(a.plate + 1));
        }

    plan.plateCount = 1;
    for (const auto& b : plan.bodies)
        if (b.placed && !b.excluded) plan.plateCount = std::max(plan.plateCount, b.plate + 1);
    plan.plateEstimates.assign(static_cast<std::size_t>(plan.plateCount), Estimate{});
    for (const auto& b : plan.bodies) {
        if (!b.solid || b.excluded) continue;
        if (!b.placed) plan.notPlaced.push_back(b.id);
        for (const auto& w : b.warnings) plan.warnings.push_back(b.name + ": " + w);
        if (!b.placed) continue;
        plan.plateEstimates[static_cast<std::size_t>(b.plate)] += b.estimate;
        plan.total += b.estimate;
    }
    for (const auto& b : plan.bodies)
        if (!b.solid)
            for (const auto& w : b.warnings) plan.warnings.push_back(b.name + ": " + w);
    return plan;
}

PrintPlan planDocument(const features::Model& model, const ProfileLibrary& profiles, const PlanOptions& options) {
    const core::Document& doc = model.document();
    return buildPlan(model.bodies(), readLayout(doc), profiles, options, doc.extra("render"));
}

// ----- Exports -----

namespace {

struct ExportPart {
    const PlannedBody* body;
    Mesh mesh;          // on the bed, compensated when asked
    int plate;          // in the output (0-based)
};

std::vector<ExportPart> exportParts(const PrintPlan& plan, const PlanExportOptions& o) {
    std::vector<ExportPart> parts;
    const double sxy = o.compensateShrinkage ? 1 + plan.material.shrinkageXY / 100.0 : 1;
    const double sz = o.compensateShrinkage ? 1 + plan.material.shrinkageZ / 100.0 : 1;
    for (const auto& b : plan.bodies) {
        if (!b.solid || b.excluded || !b.placed) continue;
        if (o.plate >= 0 && b.plate != o.plate) continue;
        ExportPart p{&b, b.mesh, o.plate >= 0 ? 0 : b.plate};
        if (sxy != 1 || sz != 1) {
            // Scale about the centre of the footprint on the bed.
            const Box3 box = meshBounds(b.mesh);
            const double cx = (box.min.x + box.max.x) / 2, cy = (box.min.y + box.max.y) / 2;
            Matrix4 s = identityMatrix();
            s[0] = sxy;
            s[5] = sxy;
            s[10] = sz;
            p.mesh = transformedMesh(b.mesh, multiply(translationMatrix(cx, cy, 0),
                                                      multiply(s, translationMatrix(-cx, -cy, 0))));
        }
        parts.push_back(std::move(p));
    }
    return parts;
}

fs::path plateFile(const fs::path& path, int plate) {
    fs::path p = path;
    p.replace_filename(util::pathFromUtf8(util::pathString(path.stem()) + "-plate" + std::to_string(plate + 1) +
                                          util::pathString(path.extension())));
    return p;
}

}  // namespace

PlanExportResult exportThreeMf(const PrintPlan& plan, const fs::path& path, const PlanExportOptions& options) {
    PlanExportResult result;
    const auto parts = exportParts(plan, options);
    if (parts.empty()) {
        result.error = "No placed parts to export";
        return result;
    }
    // Bed coordinates of the slicer: the origin may be the bed centre.
    const Matrix4 toSlicer = plan.printer.originAtCenter
                                 ? translationMatrix(-plan.printer.bedX / 2, -plan.printer.bedY / 2, 0)
                                 : identityMatrix();
    auto makeObject = [&](const ExportPart& p) {
        ThreeMfObject o;
        o.name = p.body->name;
        o.color = p.body->color;
        o.palette = p.body->palette;
        o.triangleColors = p.body->triangleColors;
        o.plate = p.plate;
        o.sourceId = p.body->id;
        if (options.designCoordinates && !options.compensateShrinkage) {
            o.mesh = transformedMesh(p.mesh, inverseRigid(p.body->transform));
            o.transform = multiply(toSlicer, p.body->transform);
        } else {
            // The part in its print orientation, centred on its footprint, on z = 0.
            const Box3 b = meshBounds(p.mesh);
            const double cx = (b.min.x + b.max.x) / 2, cy = (b.min.y + b.max.y) / 2;
            o.mesh = transformedMesh(p.mesh, translationMatrix(-cx, -cy, -b.min.z));
            o.transform = multiply(toSlicer, translationMatrix(cx, cy, b.min.z));
        }
        return o;
    };
    ThreeMfOptions to;
    to.title = options.title;
    to.slicerMetadata = options.slicerMetadata;
    to.plateOffsetX = plan.printer.bedX * 1.2;
    to.plateOffsetY = plan.printer.bedY * 1.2;

    if (options.separateFiles && options.plate < 0) {
        int plates = 0;
        for (const auto& p : parts) plates = std::max(plates, p.plate + 1);
        for (int k = 0; k < plates; ++k) {
            std::vector<ThreeMfObject> objects;
            for (const auto& p : parts)
                if (p.plate == k) {
                    objects.push_back(makeObject(p));
                    objects.back().plate = 0;
                }
            if (objects.empty()) continue;
            const fs::path file = plateFile(path, k);
            if (auto err = writeThreeMf(file, objects, to); !err.empty()) {
                result.error = err;
                return result;
            }
            result.files.push_back(file);
            result.objectCount += objects.size();
        }
        return result;
    }
    std::vector<ThreeMfObject> objects;
    for (const auto& p : parts) objects.push_back(makeObject(p));
    if (auto err = writeThreeMf(path, objects, to); !err.empty()) {
        result.error = err;
        return result;
    }
    result.files.push_back(path);
    result.objectCount = objects.size();
    return result;
}

PlanExportResult exportStlZip(const PrintPlan& plan, const fs::path& path, const PlanExportOptions& options) {
    PlanExportResult result;
    const auto parts = exportParts(plan, options);
    if (parts.empty()) {
        result.error = "No placed parts to export";
        return result;
    }
    std::vector<StlZipEntry> entries;
    for (const auto& p : parts) entries.push_back({p.body->name, p.mesh, p.plate});
    StlZipOptions so;
    so.title = options.title;
    so.printerName = plan.printer.name;
    so.materialName = plan.material.name;
    if (auto err = writeStlZip(path, entries, so); !err.empty()) {
        result.error = err;
        return result;
    }
    result.files.push_back(path);
    result.objectCount = entries.size();
    return result;
}

}  // namespace modeler::print
