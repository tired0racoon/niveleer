// Purchased standard parts as real bodies: screws, nuts, washers, heat-set
// inserts, ball and linear bearings, aluminium extrusion profiles, stepper
// motors and miniature linear rails. Each is a history feature that adds new
// solid bodies (at the origin, or on a picked flat face with the common
// placement params face / position / rotation) and a command descriptor.
//
// Dimensions come from published standards (ISO 4762, ISO 7380, ISO 10642,
// ISO 4017, ISO 4032, ISO 4035, ISO 10511, ISO 7089, ISO 15) and from nominal
// public sizes of generic components; see docs/parts.md.
//
// Picking the round wall (or a round edge) of a hole instead of a flat face
// drops a screw, nut, washer, insert or bearing into the hole: coaxial, a head
// on the counterbore floor or the face, a countersunk head or an insert flush,
// a nut in its trap, a bearing in its pocket. Sizes left on "auto" follow the
// hole diameter.
//
// Feature types:
//   part_screw       socket head, button head, countersunk or hex head screw
//   part_nut         hex nut, thin nut or nylon-insert lock nut
//   part_washer      plain washer
//   part_insert      heat-set threaded insert
//   part_bearing     deep-groove ball bearing
//   part_linear_bearing  linear ball bearing (shell)
//   part_profile     T-slot aluminium extrusion
//   part_stepper     stepper motor, 42 or 56 mm frame
//   part_rail        miniature linear rail with carriage
//   part_pulley      timing pulley, 2 mm pitch, 6 mm belt
//   part_corner_bracket  corner bracket for T-slot profiles
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/command_descriptor.h"
#include "modeler/features/model.h"

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <vector>

namespace modeler::generators::parts {

struct PartInfo {
    std::string name;      // human name, English: "M3×10 socket head cap screw"
    std::string standard;  // e.g. "ISO 4762", empty if none
    std::string size;      // e.g. "M3×10", "608", "20×20×300"
    int quantity = 1;      // bodies made by this feature (patterns/counts)
};
// Description of a parts feature for a bill of materials; nullopt if `type` is not a parts feature.
std::optional<PartInfo> describe(const std::string& type, const nlohmann::json& params);
// True for feature types of this package.
bool isPartType(const std::string& type);
// The same with the model: a size left on "auto" follows the hole the part
// was dropped into (without the model it is the default size).
std::optional<PartInfo> describe(const std::string& type, const nlohmann::json& params,
                                 const features::ModelState& state);
// Params of a new part command filled from the selection: when a hole was
// picked, an "auto" size becomes the size that fits it and the position is
// set to the hole entry (where the drag arrows start).
nlohmann::json prefill(const std::string& type, nlohmann::json params, const features::ModelState& state);

void registerPartFeatures(features::FeatureRegistry& registry);
std::vector<features::CommandDescriptor> partCommands();

// ----- Tables (exposed for tests and drawings) -----

// Screw heads. Values in mm for one metric size.
struct ScrewSize {
    std::string name;     // "M3"
    double d = 0;         // nominal diameter
    double pitch = 0;     // coarse pitch
    double socketHead = 0, socketHeadH = 0, socketKey = 0, socketDepth = 0;  // ISO 4762: dk, k, s, t
    double buttonHead = 0, buttonHeadH = 0, buttonKey = 0;   // ISO 7380: dk, k, s (0 = not in the table)
    double csinkHead = 0, csinkKey = 0;                      // ISO 10642: dk (theoretical), s
    double hexAcross = 0, hexHeadH = 0;                      // ISO 4017 / ISO 4032: s; ISO 4017: k
    double nutH = 0, thinNutH = 0, nylocH = 0;               // ISO 4032 m, ISO 4035 m, ISO 10511 h
    double washerInner = 0, washerOuter = 0, washerT = 0;    // ISO 7089 d1, d2, h
};
const std::vector<ScrewSize>& screwTable();
const ScrewSize* findScrew(const std::string& name);
// Standard lengths offered for screws of a size and head kind.
std::vector<double> screwLengths(const std::string& size, const std::string& head);

struct InsertSize {
    std::string name;   // "M3"
    double outer = 0;   // knurl outer diameter
    double length = 0;
    double bore = 0;    // thread minor diameter (shown plain)
};
const std::vector<InsertSize>& insertTable();

struct ProfileSize {
    std::string name;   // "20x20"
    double width = 0, height = 0;
    double slot = 0;    // slot opening
    double centreBore = 0;
};
const std::vector<ProfileSize>& profileTable();

struct StepperSize {
    std::string name;   // "42"
    double frame = 0;       // square body side
    double holeSpacing = 0; // mounting hole square
    double holeDiameter = 0;
    double pilot = 0, pilotHeight = 0;
    double shaft = 0, shaftLength = 0;
    double defaultLength = 0;
};
const std::vector<StepperSize>& stepperTable();

struct RailSize {
    std::string name;   // "12"
    double width = 0, height = 0;          // rail section
    double pitch = 0, holeDiameter = 0;    // mounting holes
    double cbDiameter = 0, cbDepth = 0;    // their counterbores
    double carriageWidth = 0, carriageLength = 0, totalHeight = 0;
    double carriageHoleAcross = 0, carriageHoleAlong = 0, carriageHoleDiameter = 0;
};
const std::vector<RailSize>& railTable();

struct LinearBearingSize {
    std::string name;   // "8"
    double bore = 0, outer = 0, length = 0;
};
const std::vector<LinearBearingSize>& linearBearingTable();

}  // namespace modeler::generators::parts
