// User parameter table: named expressions that features can reference.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/expression.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace modeler::core {

struct Parameter {
    std::string name;
    std::string expression;  // e.g. "40 mm", "width / 2"
    ValueKind kind = ValueKind::Length;
    std::string comment;
};

struct ParameterValue {
    std::optional<Quantity> value;  // empty if evaluation failed
    std::string error;
};

class ParameterTable {
public:
    // Adds or replaces a parameter. Throws ExpressionError if the name is invalid,
    // the expression does not parse, or the change would create a reference cycle.
    void set(const Parameter& p);
    bool remove(const std::string& name);
    const Parameter* find(const std::string& name) const;
    const std::vector<Parameter>& all() const { return params_; }
    bool empty() const { return params_.empty(); }

    // Evaluates every parameter. Errors are reported per parameter.
    std::map<std::string, ParameterValue> evaluate() const;

    // Names that reference `name` directly or indirectly (used before removal).
    std::vector<std::string> dependents(const std::string& name) const;

    friend bool operator==(const ParameterTable&, const ParameterTable&);

private:
    bool hasCycleWith(const Parameter& candidate) const;
    std::vector<Parameter> params_;  // insertion order is the display order
};

bool operator==(const Parameter& a, const Parameter& b);

// Builds a resolver over evaluated parameters; failed parameters resolve to an error.
SymbolResolver makeResolver(const std::map<std::string, ParameterValue>& values);

}  // namespace modeler::core
