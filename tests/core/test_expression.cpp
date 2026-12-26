// SPDX-License-Identifier: MIT
#include "modeler/core/expression.h"
#include "modeler/core/parameters.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <numbers>

using namespace modeler::core;
using Catch::Approx;

namespace {
double len(const std::string& s) { return evaluateExpression(s, ValueKind::Length, {}); }
double ang(const std::string& s) { return evaluateExpression(s, ValueKind::Angle, {}); }
}  // namespace

TEST_CASE("Numbers and length units", "[expression]") {
    CHECK(len("10") == Approx(10));
    CHECK(len("10 mm") == Approx(10));
    CHECK(len("10mm") == Approx(10));
    CHECK(len("2.5 cm") == Approx(25));
    CHECK(len("1 in") == Approx(25.4));
    CHECK(len("0.001 m") == Approx(1));
    CHECK(len(".5") == Approx(0.5));
    CHECK(len("1e2 mm") == Approx(100));
}

TEST_CASE("Operator precedence", "[expression]") {
    CHECK(len("2 + 3 * 4") == Approx(14));
    CHECK(len("(2 + 3) * 4") == Approx(20));
    CHECK(len("-2^2") == Approx(-4));
    CHECK(len("2^3^2") == Approx(512));
    CHECK(len("10 - 4 - 3") == Approx(3));
    CHECK(len("12 / 3 / 2") == Approx(2));
}

TEST_CASE("Dimension arithmetic", "[expression]") {
    CHECK(len("10 mm + 1 cm") == Approx(20));
    CHECK(len("10 mm + 5") == Approx(15));  // unitless takes the default unit
    CHECK(len("sqrt(3mm^2 + 4mm^2)") == Approx(5));  // "3mm^2" is (3 mm)^2
    CHECK(len("sqrt(9 mm * 1 mm)") == Approx(3));
    CHECK(len("20 mm * 2") == Approx(40));
    CHECK(evaluateExpression("10 mm / 2 mm", ValueKind::Unitless, {}) == Approx(5));
    CHECK_THROWS_AS(len("10 mm * 2 mm"), ExpressionError);
    CHECK_THROWS_AS(len("10 mm + 1 deg"), ExpressionError);
    CHECK_THROWS_AS(len("90 deg"), ExpressionError);
}

TEST_CASE("Angles and trigonometry", "[expression]") {
    CHECK(ang("90 deg") == Approx(std::numbers::pi / 2));
    CHECK(ang("90") == Approx(std::numbers::pi / 2));
    CHECK(ang("1 rad") == Approx(1));
    CHECK(evaluateExpression("sin(30 deg)", ValueKind::Unitless, {}) == Approx(0.5));
    CHECK(evaluateExpression("cos(60)", ValueKind::Unitless, {}) == Approx(0.5));
    CHECK(ang("atan(1)") == Approx(std::numbers::pi / 4));
    CHECK(ang("90 deg - 30") == Approx(std::numbers::pi / 3));
}

TEST_CASE("Functions", "[expression]") {
    CHECK(len("max(1 cm, 5 mm, 3)") == Approx(10));
    CHECK(len("min(1 cm, 5 mm)") == Approx(5));
    CHECK(len("abs(-3 mm)") == Approx(3));
    CHECK(len("round(2.6)") == Approx(3));
    CHECK(len("pi") == Approx(std::numbers::pi));
}

TEST_CASE("Syntax and evaluation errors", "[expression]") {
    CHECK_THROWS_AS(Expression::parse("2 +"), ExpressionError);
    CHECK_THROWS_AS(Expression::parse("(2"), ExpressionError);
    CHECK_THROWS_AS(Expression::parse("2 3"), ExpressionError);
    CHECK_THROWS_AS(Expression::parse("foo(2)"), ExpressionError);
    CHECK_THROWS_AS(Expression::parse("mm"), ExpressionError);
    CHECK_THROWS_AS(len("1 / 0"), ExpressionError);
    CHECK_THROWS_AS(len("sqrt(-1)"), ExpressionError);
    CHECK_THROWS_AS(len("width"), ExpressionError);
}

TEST_CASE("Symbols are collected", "[expression]") {
    auto e = Expression::parse("width * 2 + max(height, depth) + pi");
    CHECK(e.symbols() == std::vector<std::string>{"depth", "height", "width"});
}

TEST_CASE("Identifiers", "[expression]") {
    CHECK(isValidIdentifier("width"));
    CHECK(isValidIdentifier("_d2"));
    CHECK_FALSE(isValidIdentifier("2d"));
    CHECK_FALSE(isValidIdentifier("mm"));
    CHECK_FALSE(isValidIdentifier("sin"));
    CHECK_FALSE(isValidIdentifier("a-b"));
}

TEST_CASE("Parameter table evaluates dependencies", "[parameters]") {
    ParameterTable t;
    t.set({"width", "40 mm", ValueKind::Length, ""});
    t.set({"height", "width / 2", ValueKind::Length, ""});
    t.set({"area", "width * height", ValueKind::Unitless, ""});  // wrong kind on purpose
    t.set({"tilt", "15", ValueKind::Angle, ""});

    auto v = t.evaluate();
    REQUIRE(v.at("height").value);
    CHECK(v.at("height").value->value == Approx(20));
    CHECK(v.at("tilt").value->value == Approx(15 * std::numbers::pi / 180));
    CHECK_FALSE(v.at("area").value);  // mm^2 is not unitless
    CHECK_FALSE(v.at("area").error.empty());

    CHECK(t.dependents("width") == std::vector<std::string>{"area", "height"});
}

TEST_CASE("Parameter table rejects cycles and bad names", "[parameters]") {
    ParameterTable t;
    t.set({"a", "10", ValueKind::Length, ""});
    t.set({"b", "a + 1", ValueKind::Length, ""});
    CHECK_THROWS_AS(t.set({"a", "b + 1", ValueKind::Length, ""}), ExpressionError);
    CHECK_THROWS_AS(t.set({"c", "c", ValueKind::Length, ""}), ExpressionError);
    CHECK_THROWS_AS(t.set({"mm", "1", ValueKind::Length, ""}), ExpressionError);
    CHECK(t.find("a")->expression == "10");
}

TEST_CASE("Missing dependency is a per-parameter error", "[parameters]") {
    ParameterTable t;
    t.set({"a", "missing * 2", ValueKind::Length, ""});
    t.set({"b", "a + 1", ValueKind::Length, ""});
    t.set({"c", "5", ValueKind::Length, ""});
    auto v = t.evaluate();
    CHECK_FALSE(v.at("a").value);
    CHECK_FALSE(v.at("b").value);
    CHECK(v.at("c").value);
}
