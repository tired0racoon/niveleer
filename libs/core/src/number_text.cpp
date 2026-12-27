// SPDX-License-Identifier: MIT
#include "modeler/core/number_text.h"

#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <system_error>

// libc++ (macOS) has no floating-point from_chars/to_chars yet: fall back to the
// C library with an explicit "C" locale there.
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
#  define NIVELEER_FLOAT_CHARCONV 1
#else
#  define NIVELEER_FLOAT_CHARCONV 0
#  include <clocale>
#  if defined(__APPLE__)
#    include <xlocale.h>
#  endif
#  if !defined(_WIN32)
#    include <locale.h>
#  endif
#endif

namespace modeler::core {

#if !NIVELEER_FLOAT_CHARCONV
namespace {
#  if defined(_WIN32)
_locale_t cLocale() {
    static _locale_t c = _create_locale(LC_ALL, "C");
    return c;
}
#  else
locale_t cLocale() {
    static locale_t c = newlocale(LC_ALL_MASK, "C", nullptr);
    return c;
}
#  endif
}  // namespace
#endif

const char* parseDouble(const char* begin, const char* end, double& value) {
#if NIVELEER_FLOAT_CHARCONV
    const auto r = std::from_chars(begin, end, value);
    return r.ec == std::errc() && r.ptr != begin ? r.ptr : nullptr;
#else
    // from_chars accepts neither leading spaces, a '+' sign nor hex: keep strtod in line.
    if (begin == end || *begin == ' ' || *begin == '\t' || *begin == '\n' || *begin == '\r' || *begin == '+')
        return nullptr;
    std::string text(begin, end);
    if (text.size() > 1 && (text[0] == '0' || (text[0] == '-' && text[1] == '0'))) {
        const std::size_t x = text[0] == '-' ? 1 : 0;
        if (text.size() > x + 1 && (text[x + 1] == 'x' || text[x + 1] == 'X')) text.resize(x + 1);
    }
    char* stop = nullptr;
#  if defined(_WIN32)
    const double v = _strtod_l(text.c_str(), &stop, cLocale());
#  else
    const double v = strtod_l(text.c_str(), &stop, cLocale());
#  endif
    if (stop == text.c_str()) return nullptr;
    value = v;
    return begin + (stop - text.c_str());
#endif
}

std::string formatDouble(double value, int precision) {
    char buf[64];
#if NIVELEER_FLOAT_CHARCONV
    const auto r = std::to_chars(buf, buf + sizeof buf, value, std::chars_format::general, precision);
    return std::string(buf, r.ptr);
#else
#  if defined(_WIN32)
    const int n = _snprintf_l(buf, sizeof buf, "%.*g", cLocale(), precision, value);
#  else
    const int n = snprintf_l(buf, sizeof buf, cLocale(), "%.*g", precision, value);
#  endif
    return std::string(buf, n > 0 ? static_cast<std::size_t>(n) : 0);
#endif
}

}  // namespace modeler::core
