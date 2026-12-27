// Recursive-descent parser and evaluator for parameter expressions.
//
// Grammar:
//   expr    := term (('+' | '-') term)*
//   term    := unary (('*' | '/') unary)*
//   unary   := ('+' | '-') unary | power
//   power   := primary ('^' unary)?
//   primary := NUMBER [UNIT] | IDENT '(' [expr (',' expr)*] ')' | IDENT | '(' expr ')'
//
// Convenience rules (match what users of CAD tools expect):
//   - a unitless operand added to a dimensioned one takes the default unit (mm / deg);
//   - trigonometric functions interpret unitless arguments as degrees.
//
// SPDX-License-Identifier: MIT
#include "modeler/core/expression.h"
#include "modeler/core/number_text.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <numbers>
#include <set>
#include <sstream>

namespace modeler::core {

namespace {
constexpr double kDeg = std::numbers::pi / 180.0;
}

struct Expression::Node {
    enum class Kind { Number, Symbol, Negate, Binary, Call } kind;
    Quantity number{};
    std::string name;  // Symbol / Call
    char op = 0;       // Binary: + - * / ^
    std::vector<std::shared_ptr<const Node>> children;
};

using NodePtr = std::shared_ptr<const Expression::Node>;

namespace {

bool isIdentStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool isIdentChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

const std::set<std::string>& functionNames() {
    static const std::set<std::string> names = {"sin",  "cos", "tan", "asin", "acos",  "atan", "atan2",
                                                "sqrt", "abs", "min", "max",  "floor", "ceil", "round"};
    return names;
}

class Parser {
public:
    explicit Parser(const std::string& text) : s_(text) {}

    NodePtr parseAll() {
        NodePtr n = parseExpr();
        skipSpace();
        if (pos_ != s_.size()) fail("unexpected '" + std::string(1, s_[pos_]) + "'");
        return n;
    }

private:
    [[noreturn]] void fail(const std::string& msg) const {
        throw ExpressionError("Syntax error at position " + std::to_string(pos_ + 1) + ": " + msg);
    }

    void skipSpace() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }

    bool accept(char c) {
        skipSpace();
        if (pos_ < s_.size() && s_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }

    void expect(char c) {
        if (!accept(c)) fail(std::string("expected '") + c + "'");
    }

    std::string peekIdent() {
        skipSpace();
        std::size_t p = pos_;
        if (p >= s_.size() || !isIdentStart(s_[p])) return {};
        while (p < s_.size() && isIdentChar(s_[p])) ++p;
        return s_.substr(pos_, p - pos_);
    }

    static NodePtr binary(char op, NodePtr a, NodePtr b) {
        auto n = std::make_shared<Expression::Node>();
        n->kind = Expression::Node::Kind::Binary;
        n->op = op;
        n->children = {std::move(a), std::move(b)};
        return n;
    }

    NodePtr parseExpr() {
        NodePtr left = parseTerm();
        for (;;) {
            if (accept('+')) left = binary('+', left, parseTerm());
            else if (accept('-')) left = binary('-', left, parseTerm());
            else return left;
        }
    }

    NodePtr parseTerm() {
        NodePtr left = parseUnary();
        for (;;) {
            if (accept('*')) left = binary('*', left, parseUnary());
            else if (accept('/')) left = binary('/', left, parseUnary());
            else return left;
        }
    }

    NodePtr parseUnary() {
        if (accept('+')) return parseUnary();
        if (accept('-')) {
            auto n = std::make_shared<Expression::Node>();
            n->kind = Expression::Node::Kind::Negate;
            n->children = {parseUnary()};
            return n;
        }
        return parsePower();
    }

    NodePtr parsePower() {
        NodePtr base = parsePrimary();
        if (accept('^')) return binary('^', base, parseUnary());
        return base;
    }

    NodePtr parsePrimary() {
        skipSpace();
        if (pos_ >= s_.size()) fail("unexpected end of expression");
        char c = s_[pos_];
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '.') return parseNumber();
        if (accept('(')) {
            NodePtr n = parseExpr();
            expect(')');
            return n;
        }
        std::string id = peekIdent();
        if (id.empty()) fail(std::string("unexpected '") + c + "'");
        pos_ += id.size();
        if (accept('(')) {
            if (!functionNames().count(id)) fail("unknown function '" + id + "'");
            auto n = std::make_shared<Expression::Node>();
            n->kind = Expression::Node::Kind::Call;
            n->name = id;
            if (!accept(')')) {
                do {
                    n->children.push_back(parseExpr());
                } while (accept(','));
                expect(')');
            }
            return n;
        }
        if (findUnit(id)) fail("unit '" + id + "' must follow a number");
        auto n = std::make_shared<Expression::Node>();
        n->kind = Expression::Node::Kind::Symbol;
        n->name = id;
        return n;
    }

    NodePtr parseNumber() {
        // parseDouble is locale-independent ('.' is always the decimal separator).
        const char* begin = s_.data() + pos_;
        double v = 0.0;
        const char* end = parseDouble(begin, s_.data() + s_.size(), v);
        if (!end) fail("invalid number");
        pos_ += static_cast<std::size_t>(end - begin);
        auto n = std::make_shared<Expression::Node>();
        n->kind = Expression::Node::Kind::Number;
        n->number = {v, Dimension::unitless()};
        // Optional unit suffix, only directly after a literal: "10mm", "10 mm".
        std::string id = peekIdent();
        if (!id.empty()) {
            if (auto unit = findUnit(id)) {
                pos_ += id.size();
                n->number = {v * unit->factor, unit->dim};
            }
        }
        return n;
    }

    const std::string& s_;
    std::size_t pos_ = 0;
};

[[noreturn]] void evalFail(const std::string& msg) { throw ExpressionError(msg); }

// Brings a unitless operand to the other operand's dimension using default units.
void promote(Quantity& a, const Quantity& other) {
    if (!a.dim.isUnitless() || other.dim.isUnitless()) return;
    if (other.dim == Dimension::ang()) a.value *= kDeg;
    if (other.dim == Dimension::ang() || other.dim == Dimension::len()) a.dim = other.dim;
}

double angleArg(const Quantity& q, const std::string& fn) {
    if (q.dim.isUnitless()) return q.value * kDeg;
    if (q.dim == Dimension::ang()) return q.value;
    evalFail(fn + "() expects an angle, got " + toString(q.dim));
}

void requireSameDim(const Quantity& a, const Quantity& b, const std::string& what) {
    if (!(a.dim == b.dim))
        evalFail("Incompatible units in " + what + ": " + toString(a.dim) + " vs " + toString(b.dim));
}

Quantity evalNode(const Expression::Node& n, const SymbolResolver& resolve);

Quantity evalCall(const Expression::Node& n, const SymbolResolver& resolve) {
    std::vector<Quantity> a;
    for (const auto& c : n.children) a.push_back(evalNode(*c, resolve));
    const std::string& f = n.name;
    auto arity = [&](std::size_t k) {
        if (a.size() != k) evalFail(f + "() takes " + std::to_string(k) + " argument(s)");
    };
    const Dimension none = Dimension::unitless();
    if (f == "sin" || f == "cos" || f == "tan") {
        arity(1);
        double x = angleArg(a[0], f);
        return {f == "sin" ? std::sin(x) : f == "cos" ? std::cos(x) : std::tan(x), none};
    }
    if (f == "asin" || f == "acos" || f == "atan") {
        arity(1);
        if (!a[0].dim.isUnitless()) evalFail(f + "() expects a unitless value");
        double x = a[0].value;
        return {f == "asin" ? std::asin(x) : f == "acos" ? std::acos(x) : std::atan(x), Dimension::ang()};
    }
    if (f == "atan2") {
        arity(2);
        requireSameDim(a[0], a[1], "atan2()");
        return {std::atan2(a[0].value, a[1].value), Dimension::ang()};
    }
    if (f == "sqrt") {
        arity(1);
        if (a[0].dim.length % 2 || a[0].dim.angle % 2) evalFail("sqrt() of " + toString(a[0].dim));
        if (a[0].value < 0) evalFail("sqrt() of a negative value");
        return {std::sqrt(a[0].value), {a[0].dim.length / 2, a[0].dim.angle / 2}};
    }
    if (f == "abs") {
        arity(1);
        return {std::abs(a[0].value), a[0].dim};
    }
    if (f == "floor" || f == "ceil" || f == "round") {
        arity(1);
        double x = a[0].value;
        return {f == "floor" ? std::floor(x) : f == "ceil" ? std::ceil(x) : std::round(x), a[0].dim};
    }
    if (f == "min" || f == "max") {
        if (a.empty()) evalFail(f + "() needs at least one argument");
        Quantity r = a[0];
        for (std::size_t i = 1; i < a.size(); ++i) {
            Quantity x = a[i];
            promote(x, r);
            promote(r, x);
            requireSameDim(r, x, f + "()");
            r.value = (f == "min") ? std::min(r.value, x.value) : std::max(r.value, x.value);
        }
        return r;
    }
    evalFail("unknown function '" + f + "'");
}

Quantity evalNode(const Expression::Node& n, const SymbolResolver& resolve) {
    using K = Expression::Node::Kind;
    switch (n.kind) {
        case K::Number: return n.number;
        case K::Symbol: {
            if (n.name == "pi") return {std::numbers::pi, Dimension::unitless()};
            if (n.name == "e") return {std::numbers::e, Dimension::unitless()};
            std::optional<Quantity> v = resolve ? resolve(n.name) : std::nullopt;
            if (!v) evalFail("Unknown parameter '" + n.name + "'");
            return *v;
        }
        case K::Negate: {
            Quantity q = evalNode(*n.children[0], resolve);
            q.value = -q.value;
            return q;
        }
        case K::Call: return evalCall(n, resolve);
        case K::Binary: {
            Quantity a = evalNode(*n.children[0], resolve);
            Quantity b = evalNode(*n.children[1], resolve);
            switch (n.op) {
                case '+':
                case '-':
                    promote(a, b);
                    promote(b, a);
                    requireSameDim(a, b, std::string("'") + n.op + "'");
                    return {n.op == '+' ? a.value + b.value : a.value - b.value, a.dim};
                case '*': return {a.value * b.value, a.dim + b.dim};
                case '/':
                    if (b.value == 0.0) evalFail("Division by zero");
                    return {a.value / b.value, a.dim - b.dim};
                case '^': {
                    if (!b.dim.isUnitless()) evalFail("Exponent must be unitless");
                    if (a.dim.isUnitless()) return {std::pow(a.value, b.value), a.dim};
                    double k = std::round(b.value);
                    if (std::abs(k - b.value) > 1e-12) evalFail("Dimensioned value raised to a non-integer power");
                    return {std::pow(a.value, k), a.dim * static_cast<int>(k)};
                }
                default: break;
            }
            break;
        }
    }
    evalFail("Internal error: bad expression node");
}

void collectSymbols(const Expression::Node& n, std::set<std::string>& out) {
    if (n.kind == Expression::Node::Kind::Symbol && n.name != "pi" && n.name != "e") out.insert(n.name);
    for (const auto& c : n.children) collectSymbols(*c, out);
}

}  // namespace

Expression Expression::parse(const std::string& text) {
    Expression e;
    e.text_ = text;
    Parser p(text);
    e.root_ = p.parseAll();
    return e;
}

Quantity Expression::evaluate(const SymbolResolver& resolver) const {
    if (!root_) throw ExpressionError("Empty expression");
    Quantity q = evalNode(*root_, resolver);
    if (!std::isfinite(q.value)) throw ExpressionError("Result is not a finite number");
    return q;
}

double Expression::evaluateAs(ValueKind kind, const SymbolResolver& resolver) const {
    Quantity q = evaluate(resolver);
    if (q.dim.isUnitless()) return kind == ValueKind::Angle ? q.value * kDeg : q.value;
    if (!(q.dim == dimensionOf(kind)))
        throw ExpressionError("Expected " + toString(dimensionOf(kind)) + ", got " + toString(q.dim));
    return q.value;
}

std::vector<std::string> Expression::symbols() const {
    std::set<std::string> s;
    if (root_) collectSymbols(*root_, s);
    return {s.begin(), s.end()};
}

double evaluateExpression(const std::string& text, ValueKind kind, const SymbolResolver& resolver) {
    return Expression::parse(text).evaluateAs(kind, resolver);
}

bool isValidIdentifier(const std::string& name) {
    if (name.empty() || !isIdentStart(name[0])) return false;
    if (!std::all_of(name.begin(), name.end(), isIdentChar)) return false;
    if (findUnit(name) || functionNames().count(name) || name == "pi" || name == "e") return false;
    return true;
}

}  // namespace modeler::core
