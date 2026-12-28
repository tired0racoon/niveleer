// Edits and reports of design settings that belong to other libraries (looks,
// print layout, render scene, publishing): each package registers its ops with
// an Extension, so libs/assist does not depend on them. The workspace hands
// the extensions to the tools; a batch may mix their ops with timeline edits.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/assist/assist.h"

#include <initializer_list>
#include <set>
#include <string>
#include <vector>

namespace modeler::assist {

// What an op handler works on: the scratch copy of the document and the
// geometry as it is at this point of the batch. Throw std::runtime_error with
// a plain message to refuse the op (and with it the whole batch).
class OpContext {
public:
    virtual ~OpContext() = default;
    virtual core::Document& document() = 0;
    virtual const features::Model& model() = 0;  // recomputed up to here

    // Body ids from one reference or a list: a body id, "${alias}", the name of
    // a body, a feature (all bodies it made), "@selection(bodies)" or "all".
    // Throws, naming the bodies there are, when nothing matches.
    virtual std::vector<std::string> bodies(const Json& refs) = 0;
    // "<bodyId>|<face>" references from references and face selectors.
    virtual std::vector<std::string> faces(const Json& refs) = 0;
    // The bodies of "body" or "bodies" of an op; throws when it has neither.
    std::vector<std::string> bodiesOf(const Json& op);

    // Something the assistant should know although the op worked ("notes" of the report).
    virtual void note(const std::string& text) = 0;
};

class Extension {
public:
    virtual ~Extension() = default;

    // Kinds of op this extension runs. run() returns a few words for the undo label.
    virtual std::vector<std::string> ops() const = 0;
    virtual std::string run(const std::string& kind, const Json& op, OpContext& ctx) const = 0;

    // Keys it adds to the "body" op, each set for every body of the op.
    virtual std::vector<std::string> bodyKeys() const { return {}; }
    virtual std::string runBodyKey(const std::string& key, const Json& op, const std::vector<std::string>& bodies,
                                   OpContext& ctx) const {
        (void)key, (void)op, (void)bodies, (void)ctx;
        return {};
    }

    // Short facts for inspect and status: about one body (into its entry), and
    // about the design (into "setup"); only what differs from the defaults.
    virtual void describeBody(const core::Document& doc, const std::string& bodyId, Json& out) const {
        (void)doc, (void)bodyId, (void)out;
    }
    virtual void describeDesign(const core::Document& doc, Json& out) const { (void)doc, (void)out; }

    // Subjects of the "report" tool and their answers.
    virtual std::vector<std::string> reports() const { return {}; }
    virtual Json report(const std::string& about, const Json& args, const features::Model& model,
                        const std::set<std::string>& hidden) const {
        (void)about, (void)args, (void)model, (void)hidden;
        return {};
    }
};

// Refuses keys an op does not know, listing those it does ("op" is always fine).
void checkKeys(const Json& op, const std::string& what, const std::vector<std::string>& known);
// "a, b, c" for messages.
std::string joined(const std::vector<std::string>& items);

// ----- Typed values of an op, with messages that say what is expected -----
double numberIn(const Json& op, const std::string& key, double min, double max);
bool flagIn(const Json& op, const std::string& key);
std::string textIn(const Json& op, const std::string& key);

// ----- Which objects are hidden -----
// Kept with the design in the extra "hidden": {"ids": [...], "step": n}. The
// window keeps its own live set (the eye in the browser is not an undo step);
// "step" goes up with every edit of an assistant, so that undoing one brings
// back the visibility it changed and undoing anything else leaves it alone.
struct HiddenState {
    std::set<std::string> ids;  // bodies, sketches, construction
    int step = 0;
};
HiddenState readHidden(const core::Document& doc);
void writeHidden(core::Document& doc, const HiddenState& state);

}  // namespace modeler::assist
