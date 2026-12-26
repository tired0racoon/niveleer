// Fasteners and fits for 3D printing: printable metric threads, heat-set insert
// holes, nut traps, clearance bolt holes and the tolerance test piece.
//
// Every feature here reads the fit clearance with features::fitClearance():
// the feature's own "clearance" param, else the document parameter
// "fit_clearance", else 0.2 mm. The clearance is the radial gap per side
// between two mating surfaces: a hole for a peg of diameter D is D + 2 * c
// wide; an external thread shrinks by c on every radius, an internal one grows
// by c.
//
// Feature types (params in brackets, see the command descriptors for defaults):
//   thread         [mode: external|internal|tapped|rod|bolt, size, series, pitch,
//                   length, depth, hand, chamfer, head, body, face, position, ...]
//   insert_hole    [size: M2..M5|custom, diameter, depth, chamfer, relief, ...]
//   nut_trap       [size, depth, nutHeight, style: pocket|slot, slotAngle,
//                   boltHole, holeDepth, sacrificialLayer, layerSide, ...]
//   bolt_hole      [size, fit: fit|fine|normal|coarse, head: none|counterbore|
//                   countersink, depth (0 = through), cbDiameter, cbDepth, ...]
//   tolerance_test [style: pegs|slots, start, stop, step, pegDiameter, ...]
//
// Placement (all hole-like features): `body` is the target body, `face` a
// planar face "<bodyId>|<faceName>", `position` a point on the face (default:
// the face centre), `rotation` an angle about the face normal. Holes cut into
// the body, which keeps its id.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/document.h"
#include "modeler/features/command_descriptor.h"
#include "modeler/features/model.h"

#include <optional>
#include <string>
#include <vector>

namespace modeler::generators {

// ----- Registration -----

// Adds thread, insert_hole, nut_trap, bolt_hole and tolerance_test.
void registerFastenerFeatures(features::FeatureRegistry& registry);
// One command per feature type (group "Fasteners", the test piece in "Print").
std::vector<features::CommandDescriptor> fastenerCommands();

// ----- Metric sizes (ISO tables; all lengths in mm) -----

struct MetricSize {
    std::string name;        // "M3"
    double diameter = 0;     // nominal (major) diameter d
    double coarsePitch = 0;  // ISO 261 coarse series
    double finePitch = 0;    // the most common fine pitch
    // ISO 273 clearance holes: fine, medium (normal), coarse series.
    double holeFine = 0, holeNormal = 0, holeCoarse = 0;
    // ISO 4762 socket head cap screw: head diameter, head height, hex key, socket depth.
    double socketHeadDiameter = 0, socketHeadHeight = 0, socketKey = 0, socketDepth = 0;
    // Countersunk head diameter (ISO 10642, ISO 7046 below M3), 90 degrees.
    double countersunkHeadDiameter = 0;
    // ISO 4032 hex nut / ISO 4017 hex head: width across flats, nut height, head height.
    double nutAcrossFlats = 0, nutHeight = 0, hexHeadHeight = 0;
};

// M2, M2.5, M3, M4, M5, M6, M8, M10, M12, M14, M16, M20.
const std::vector<MetricSize>& metricSizes();
// The size by name ("M3", case-insensitive); nullopt for unknown names.
std::optional<MetricSize> findMetricSize(const std::string& name);

// Typical hole for a brass heat-set insert, as printed with the default fit
// clearance (0.2 mm). A different calibrated clearance moves the diameter by
// twice the difference, like every other hole.
struct InsertSize {
    std::string name;      // "M3"
    double holeDiameter = 0;
    double insertLength = 0;
    double holeDepth = 0;  // insert length plus room for the screw tip
};
// M2, M2.5, M3, M4, M5.
const std::vector<InsertSize>& insertSizes();
std::optional<InsertSize> findInsertSize(const std::string& name);

// ----- Printable thread profile -----

// Radii of a printable ISO metric thread (basic profile with a flat crest of
// P/8 and a flat root of P/4, 60 degree flanks), with the fit clearance
// applied: external threads lose `clearance` on every radius, internal
// threads gain it.
struct ThreadRadii {
    double crest = 0;  // external: outer radius; internal: the bore (inner) radius
    double root = 0;   // external: core radius; internal: the outer radius of the groove
};
ThreadRadii externalThreadRadii(double diameter, double pitch, double clearance);
ThreadRadii internalThreadRadii(double diameter, double pitch, double clearance);
// Depth of the basic profile, 5/8 of the fundamental triangle height.
double threadDepth(double pitch);

// ----- Tolerance calibration -----

// Clearances of a test piece: start, start + step, ... up to stop (inclusive
// within a small tolerance). Throws std::invalid_argument for bad ranges.
std::vector<double> testClearances(double start, double stop, double step);
// The clearance of station `index` (0-based) of a test piece.
double clearanceForTestIndex(double start, double step, int index);
// Stores the chosen clearance as the document parameter "fit_clearance"
// ("0.25 mm"). Every fastener and fit feature picks it up on recompute.
void setDocumentFitClearance(core::Document& doc, double clearanceMm);
// The document's fit clearance; nullopt when the parameter is missing or invalid.
std::optional<double> documentFitClearance(const core::Document& doc);

}  // namespace modeler::generators
