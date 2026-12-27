// SPDX-License-Identifier: MIT
#include "modeler/core/number_text.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <clocale>
#include <string>

using modeler::core::formatDouble;
using modeler::core::parseDouble;

namespace {
// Parses all of `s`; returns how many characters were used, -1 for none.
int parse(const std::string& s, double& v) {
    const char* end = parseDouble(s.data(), s.data() + s.size(), v);
    return end ? static_cast<int>(end - s.data()) : -1;
}
}  // namespace

TEST_CASE("Numbers parse with a dot whatever the locale", "[core][numbers]") {
    std::setlocale(LC_ALL, "");  // a user locale may use the comma
    double v = 0;
    REQUIRE(parse("12.5mm", v) == 4);
    CHECK(v == Catch::Approx(12.5));
    REQUIRE(parse("-0.25", v) == 5);
    CHECK(v == Catch::Approx(-0.25));
    REQUIRE(parse("1e-3 ", v) == 4);
    CHECK(v == Catch::Approx(0.001));
    CHECK(parse("", v) == -1);
    CHECK(parse("mm", v) == -1);
    CHECK(parse(" 1", v) == -1);   // no leading spaces, like from_chars
    CHECK(parse("+1", v) == -1);   // no plus sign, like from_chars
    REQUIRE(parse("0x10", v) == 1);  // no hex: just the zero
    CHECK(v == 0);
    std::setlocale(LC_ALL, "C");
}

TEST_CASE("Numbers format with a dot and the given precision", "[core][numbers]") {
    CHECK(formatDouble(0.5, 10) == "0.5");
    CHECK(formatDouble(-12.25, 10) == "-12.25");
    CHECK(formatDouble(1.0 / 3.0, 4) == "0.3333");
    CHECK(formatDouble(100, 10) == "100");
    double back = 0;
    const std::string s = formatDouble(0.1 + 0.2, 17);
    REQUIRE(parse(s, back) == static_cast<int>(s.size()));
    CHECK(back == 0.1 + 0.2);
}
