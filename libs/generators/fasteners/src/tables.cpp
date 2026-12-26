// Metric fastener tables (ISO 261, 273, 4032, 4017, 4762, 10642, 7046), the
// heat-set insert table, the printable thread profile and the calibration
// helpers. The numbers are standard engineering values.
// SPDX-License-Identifier: MIT
#include "modeler/generators/fasteners.h"

#include "modeler/features/fit.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace modeler::generators {

namespace {

std::string upper(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

const std::vector<MetricSize>& metricSizes() {
    // name, d, coarse P, fine P, ISO 273 fine/normal/coarse,
    // socket head dk, k, key, socket depth, countersunk dk, nut s, nut m, hex head k
    static const std::vector<MetricSize> sizes = {
        {"M2", 2.0, 0.40, 0.25, 2.2, 2.4, 2.6, 3.8, 2.0, 1.5, 1.0, 3.8, 4.0, 1.6, 1.4},
        {"M2.5", 2.5, 0.45, 0.35, 2.7, 2.9, 3.1, 4.5, 2.5, 2.0, 1.1, 4.7, 5.0, 2.0, 1.7},
        {"M3", 3.0, 0.50, 0.35, 3.2, 3.4, 3.6, 5.5, 3.0, 2.5, 1.3, 6.72, 5.5, 2.4, 2.0},
        {"M4", 4.0, 0.70, 0.50, 4.3, 4.5, 4.8, 7.0, 4.0, 3.0, 2.0, 8.96, 7.0, 3.2, 2.8},
        {"M5", 5.0, 0.80, 0.50, 5.3, 5.5, 5.8, 8.5, 5.0, 4.0, 2.5, 11.2, 8.0, 4.7, 3.5},
        {"M6", 6.0, 1.00, 0.75, 6.4, 6.6, 7.0, 10.0, 6.0, 5.0, 3.0, 13.44, 10.0, 5.2, 4.0},
        {"M8", 8.0, 1.25, 1.00, 8.4, 9.0, 10.0, 13.0, 8.0, 6.0, 4.0, 17.92, 13.0, 6.8, 5.3},
        {"M10", 10.0, 1.50, 1.25, 10.5, 11.0, 12.0, 16.0, 10.0, 8.0, 5.0, 22.4, 16.0, 8.4, 6.4},
        {"M12", 12.0, 1.75, 1.50, 13.0, 13.5, 14.5, 18.0, 12.0, 10.0, 6.0, 26.88, 18.0, 10.8, 7.5},
        {"M14", 14.0, 2.00, 1.50, 15.0, 15.5, 16.5, 21.0, 14.0, 12.0, 7.0, 30.8, 21.0, 12.8, 8.8},
        {"M16", 16.0, 2.00, 1.50, 17.0, 17.5, 18.5, 24.0, 16.0, 14.0, 8.0, 33.6, 24.0, 14.8, 10.0},
        {"M20", 20.0, 2.50, 1.50, 21.0, 22.0, 24.0, 30.0, 20.0, 17.0, 10.0, 40.32, 30.0, 18.0, 12.5},
    };
    return sizes;
}

std::optional<MetricSize> findMetricSize(const std::string& name) {
    const std::string key = upper(name);
    for (const auto& s : metricSizes())
        if (upper(s.name) == key) return s;
    return std::nullopt;
}

const std::vector<InsertSize>& insertSizes() {
    // Typical values for common brass heat-set inserts in printed plastic.
    static const std::vector<InsertSize> sizes = {
        {"M2", 3.2, 3.0, 4.0},  {"M2.5", 3.6, 4.0, 5.0}, {"M3", 4.0, 5.7, 6.7},
        {"M4", 5.6, 8.1, 9.1},  {"M5", 6.4, 9.5, 10.5},
    };
    return sizes;
}

std::optional<InsertSize> findInsertSize(const std::string& name) {
    const std::string key = upper(name);
    for (const auto& s : insertSizes())
        if (upper(s.name) == key) return s;
    return std::nullopt;
}

double threadDepth(double pitch) {
    const double h = std::sqrt(3.0) / 2.0 * pitch;  // fundamental triangle height
    return 5.0 / 8.0 * h;
}

ThreadRadii externalThreadRadii(double diameter, double pitch, double clearance) {
    return {diameter / 2 - clearance, diameter / 2 - threadDepth(pitch) - clearance};
}

ThreadRadii internalThreadRadii(double diameter, double pitch, double clearance) {
    return {diameter / 2 - threadDepth(pitch) + clearance, diameter / 2 + clearance};
}

std::vector<double> testClearances(double start, double stop, double step) {
    if (!(step > 0)) throw std::invalid_argument("The clearance step must be positive");
    if (!(start >= 0) || !(stop >= start)) throw std::invalid_argument("The clearance range is empty");
    std::vector<double> out;
    for (int i = 0;; ++i) {
        const double c = clearanceForTestIndex(start, step, i);
        if (c > stop + 1e-9) break;
        out.push_back(c);
        if (out.size() > 100) throw std::invalid_argument("Too many test stations (at most 100)");
    }
    return out;
}

double clearanceForTestIndex(double start, double step, int index) {
    // Rounded to a micrometre so 0.1 + 3 * 0.05 is exactly 0.25.
    return std::round((start + step * index) * 1000.0) / 1000.0;
}

void setDocumentFitClearance(core::Document& doc, double clearanceMm) {
    if (!(clearanceMm >= 0) || clearanceMm > 5) throw std::invalid_argument("The fit clearance must be between 0 and 5 mm");
    char buf[48];
    std::snprintf(buf, sizeof buf, "%g mm", std::round(clearanceMm * 1000.0) / 1000.0);
    doc.setParameter({features::kFitClearanceParameter, buf, core::ValueKind::Length,
                      "Fit clearance per side for holes, threads and fits (from the tolerance test)"});
}

std::optional<double> documentFitClearance(const core::Document& doc) {
    const auto values = doc.parameters().evaluate();
    auto it = values.find(features::kFitClearanceParameter);
    if (it == values.end() || !it->second.value) return std::nullopt;
    return it->second.value->value;
}

}  // namespace modeler::generators
