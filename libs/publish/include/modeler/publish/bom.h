// Bill of materials for a published design: the hardware to buy (screws,
// nuts and inserts the fastener features were made for, standard parts placed
// as bodies) and the printed parts. Also decides which bodies are printed and
// which are left out of the files.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/document.h"
#include "modeler/kernel/kernel.h"

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace modeler::features {
class Model;
}

namespace modeler::publish {

struct BomItem {
    std::string kind;      // "purchased" or "printed"
    std::string name;      // "Heat-set threaded insert M3"
    std::string standard;  // "ISO 4032", may be empty
    std::string size;      // "M3", "M3 x length to choose"
    int quantity = 1;
    std::vector<std::string> featureIds;  // where it comes from
    std::string note;
};

nlohmann::json toJson(const BomItem& item);

// True when the parts package (standard purchased parts as bodies) is linked in.
bool partsPackageAvailable();

// Hardware from the active, not suppressed features of the timeline: fastener
// features (insert_hole, nut_trap, bolt_hole, printed thread bolts and rods)
// and standard parts. Equal items are merged and their quantities added.
std::vector<BomItem> hardwareBom(const core::Document& doc);
// The same with the computed model: a standard part whose size is left on
// "auto" gets the size of the hole it was dropped into.
std::vector<BomItem> hardwareBom(const features::Model& model);
// Hardware plus one "printed" item per printable body.
std::vector<BomItem> buildBom(const features::Model& model);

std::string bomMarkdown(const std::vector<BomItem>& items);  // a table
std::string bomCsv(const std::vector<BomItem>& items);

// Which bodies go into the files.
struct BodySplit {
    std::vector<const kernel::Body*> printable;
    struct Skipped {
        std::string bodyId, name, reason;  // reason: "hidden", "purchased part", "reference only", "no redistribution", "not solid"
    };
    std::vector<Skipped> skipped;
};
// Printable = visible, solid, not made by a standard-part feature and not a
// provenance entry that is reference-only or may not be redistributed.
BodySplit splitBodies(const features::Model& model);

}  // namespace modeler::publish
