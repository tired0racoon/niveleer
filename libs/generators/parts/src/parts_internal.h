// Internals of the parts package: a parameter reader shared by the features
// and describe(), the part resolvers (size + name), the placement of finished
// part shapes and the feature / command factories.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/command_descriptor.h"
#include "modeler/features/model.h"
#include "modeler/generators/parts.h"

#include "hole_seat.h"

#include <TopoDS_Shape.hxx>

#include <functional>
#include <memory>
#include <string>

namespace modeler::generators::parts {

// Reads parameters either from a feature context (validated, throws) or from
// the raw JSON of a document (describe(): never throws, defaults on errors).
struct ParamReader {
    std::function<std::string(const std::string& key, const std::string& fallback)> text;
    std::function<double(const std::string& key, double fallback, double min, double max, const std::string& label)> length;
    std::function<bool(const std::string& key, bool fallback)> flag;
    // Choice with validation; the context version throws for unknown values.
    std::function<std::string(const std::string& key, const std::string& fallback, const std::vector<std::string>& allowed,
                              const std::string& label)>
        choice;
    // The hole the part is dropped into (the picked round wall or edge), if any.
    std::optional<HoleSeat> hole;
    // A size choice whose "auto" value follows the hole (else `fallback`).
    std::string size(const std::string& key, const std::string& fallback, const std::string& type) const;
};
ParamReader readerOf(features::FeatureContext& ctx);
ParamReader readerOf(const nlohmann::json& params);
// With the model, so "auto" sizes follow the picked hole like in the feature.
ParamReader readerOf(const nlohmann::json& params, const features::ModelState& state);

// "3", "2.5": the shortest form of a number.
std::string num(double v);
inline const char* kTimes = "\xC3\x97";  // U+00D7 multiplication sign

// Feature types and their resolvers (also compute the name for describe()).
PartInfo describeScrew(const ParamReader& p);
PartInfo describeNut(const ParamReader& p);
PartInfo describeWasher(const ParamReader& p);
PartInfo describeInsert(const ParamReader& p);
PartInfo describeBearing(const ParamReader& p);
PartInfo describeLinearBearing(const ParamReader& p);
PartInfo describeProfile(const ParamReader& p);
PartInfo describeStepper(const ParamReader& p);
PartInfo describeRail(const ParamReader& p);
PartInfo describePulley(const ParamReader& p);
PartInfo describeCornerBracket(const ParamReader& p);

// Number of copies: 1 + the points of "points".
int copiesOf(const nlohmann::json& params);

// One body of a part, built in the seated local frame: x, y on the face, z
// along its outward normal, z = 0 on the face.
struct PartBody {
    std::string suffix;  // "" for the main body, ".carriage" ...
    std::string name;
    TopoDS_Shape shape;
};

// Adds the bodies at the placement (picked face or the origin) and at every
// point of "points". With no face, the part is turned over when
// `flipStandalone` (xor the "flip" param) and lifted to rest on z = 0.
// In a hole (`hole` set) the part goes in coaxially, z = 0 at `seatDepth`
// below the hole entry; copies at more points are not made then.
void placeParts(features::FeatureContext& ctx, const std::vector<PartBody>& bodies, bool flipStandalone,
                const std::string& rolePrefix, const HoleSeat* hole = nullptr, double seatDepth = 0);
// Throws when a part that only stands on flat faces was given a hole.
void requireFlatPlacement(const ParamReader& p);

std::unique_ptr<features::FeatureType> makeScrewFeature();
std::unique_ptr<features::FeatureType> makeNutFeature();
std::unique_ptr<features::FeatureType> makeWasherFeature();
std::unique_ptr<features::FeatureType> makeInsertFeature();
std::unique_ptr<features::FeatureType> makeBearingFeature();
std::unique_ptr<features::FeatureType> makeLinearBearingFeature();
std::unique_ptr<features::FeatureType> makeProfileFeature();
std::unique_ptr<features::FeatureType> makeStepperFeature();
std::unique_ptr<features::FeatureType> makeRailFeature();
std::unique_ptr<features::FeatureType> makePulleyFeature();
std::unique_ptr<features::FeatureType> makeCornerBracketFeature();

features::CommandDescriptor screwCommand();
features::CommandDescriptor nutCommand();
features::CommandDescriptor washerCommand();
features::CommandDescriptor insertCommand();
features::CommandDescriptor bearingCommand();
features::CommandDescriptor linearBearingCommand();
features::CommandDescriptor profileCommand();
features::CommandDescriptor stepperCommand();
features::CommandDescriptor railCommand();
features::CommandDescriptor pulleyCommand();
features::CommandDescriptor cornerBracketCommand();

}  // namespace modeler::generators::parts
