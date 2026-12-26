// Arithmetic expressions with units and parameter references, e.g.
//   "40 mm", "width * 2 + 5mm", "sqrt(a^2 + b^2)", "90 deg - angle".
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/core/quantity.h"

#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace modeler::core {

class ExpressionError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Resolves a parameter name to its value; returns nullopt for unknown names.
using SymbolResolver = std::function<std::optional<Quantity>(const std::string& name)>;

class Expression {
public:
    // Throws ExpressionError on syntax errors.
    static Expression parse(const std::string& text);

    // Throws ExpressionError on unknown names, dimension mismatch or math errors.
    Quantity evaluate(const SymbolResolver& resolver) const;

    // Evaluates and converts to the expected kind. Unitless results are scaled
    // by the default unit (mm or deg) for Length/Angle.
    double evaluateAs(ValueKind kind, const SymbolResolver& resolver) const;

    // Parameter names this expression refers to (for dependency tracking).
    std::vector<std::string> symbols() const;

    const std::string& text() const { return text_; }

    struct Node;

private:
    std::string text_;
    std::shared_ptr<const Node> root_;
};

// Convenience: parse + evaluateAs.
double evaluateExpression(const std::string& text, ValueKind kind, const SymbolResolver& resolver);

bool isValidIdentifier(const std::string& name);

}  // namespace modeler::core
