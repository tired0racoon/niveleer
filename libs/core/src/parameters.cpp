// SPDX-License-Identifier: MIT
#include "modeler/core/parameters.h"

#include <algorithm>
#include <functional>
#include <set>

namespace modeler::core {

bool operator==(const Parameter& a, const Parameter& b) {
    return a.name == b.name && a.expression == b.expression && a.kind == b.kind && a.comment == b.comment;
}

bool operator==(const ParameterTable& a, const ParameterTable& b) { return a.params_ == b.params_; }

const Parameter* ParameterTable::find(const std::string& name) const {
    auto it = std::find_if(params_.begin(), params_.end(), [&](const Parameter& p) { return p.name == name; });
    return it == params_.end() ? nullptr : &*it;
}

bool ParameterTable::hasCycleWith(const Parameter& candidate) const {
    auto refs = [&](const std::string& name) -> std::vector<std::string> {
        const Parameter* p = name == candidate.name ? &candidate : find(name);
        if (!p) return {};
        try {
            return Expression::parse(p->expression).symbols();
        } catch (const ExpressionError&) {
            return {};
        }
    };
    // DFS from the candidate; a path back to it is a cycle.
    std::set<std::string> visited;
    std::function<bool(const std::string&)> reaches = [&](const std::string& from) {
        for (const auto& r : refs(from)) {
            if (r == candidate.name) return true;
            if (visited.insert(r).second && reaches(r)) return true;
        }
        return false;
    };
    return reaches(candidate.name);
}

void ParameterTable::set(const Parameter& p) {
    if (!isValidIdentifier(p.name)) throw ExpressionError("Invalid parameter name '" + p.name + "'");
    Expression::parse(p.expression);  // throws on syntax errors
    if (hasCycleWith(p)) throw ExpressionError("Parameter '" + p.name + "' would reference itself");
    auto it = std::find_if(params_.begin(), params_.end(), [&](const Parameter& q) { return q.name == p.name; });
    if (it != params_.end()) *it = p;
    else params_.push_back(p);
}

bool ParameterTable::remove(const std::string& name) {
    auto it = std::find_if(params_.begin(), params_.end(), [&](const Parameter& p) { return p.name == name; });
    if (it == params_.end()) return false;
    params_.erase(it);
    return true;
}

std::map<std::string, ParameterValue> ParameterTable::evaluate() const {
    std::map<std::string, ParameterValue> out;
    std::set<std::string> inProgress;

    std::function<const ParameterValue&(const Parameter&)> eval = [&](const Parameter& p) -> const ParameterValue& {
        if (auto it = out.find(p.name); it != out.end()) return it->second;
        ParameterValue v;
        if (!inProgress.insert(p.name).second) {
            v.error = "Reference cycle";
            return out[p.name] = v;
        }
        SymbolResolver resolve = [&](const std::string& name) -> std::optional<Quantity> {
            const Parameter* dep = find(name);
            if (!dep) return std::nullopt;
            const ParameterValue& dv = eval(*dep);
            if (!dv.value) throw ExpressionError("Parameter '" + name + "' has an error");
            return dv.value;
        };
        try {
            // Normalize to the declared kind so "10" for a length becomes 10 mm.
            double val = Expression::parse(p.expression).evaluateAs(p.kind, resolve);
            v.value = Quantity{val, dimensionOf(p.kind)};
        } catch (const ExpressionError& ex) {
            v.error = ex.what();
        }
        inProgress.erase(p.name);
        return out[p.name] = v;
    };

    for (const auto& p : params_) eval(p);
    return out;
}

std::vector<std::string> ParameterTable::dependents(const std::string& name) const {
    std::set<std::string> result;
    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto& p : params_) {
            if (result.count(p.name)) continue;
            std::vector<std::string> syms;
            try {
                syms = Expression::parse(p.expression).symbols();
            } catch (const ExpressionError&) {
                continue;
            }
            for (const auto& s : syms) {
                if (s == name || result.count(s)) {
                    result.insert(p.name);
                    changed = true;
                    break;
                }
            }
        }
    }
    return {result.begin(), result.end()};
}

SymbolResolver makeResolver(const std::map<std::string, ParameterValue>& values) {
    return [&values](const std::string& name) -> std::optional<Quantity> {
        auto it = values.find(name);
        if (it == values.end()) return std::nullopt;
        if (!it->second.value) throw ExpressionError("Parameter '" + name + "' has an error");
        return it->second.value;
    };
}

}  // namespace modeler::core
