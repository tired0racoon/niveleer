// SPDX-License-Identifier: MIT
#include "modeler/print/estimate.h"
#include "test_util.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <numbers>

using namespace modeler;
using namespace modeler::print;
using Catch::Approx;

TEST_CASE("The solid volume matches the kernel within 1 %", "[print][estimate]") {
    PrinterProfile printer;
    MaterialProfile pla;
    ProcessProfile process;
    for (const auto& body : {kernel::makeBox("b", {3, 4, 5}, 20, 30, 40), kernel::makeCylinder("c", {0, 0, 0}, {0, 1, 1}, 8, 25),
                             kernel::makeSphere("s", {10, 0, 0}, 12), print_test::mushroom(), print_test::overhangingBracket()}) {
        const Mesh mesh = kernel::tessellate(body, {0.01, 0.5, false});
        const Estimate e = estimateMesh(mesh, printer, pla, process);
        const double exact = kernel::massProperties(body).volume;
        INFO(body.id);
        CHECK(e.solidVolume == Approx(exact).epsilon(0.01));
        CHECK(e.printedVolume <= e.solidVolume + 1e-9);
        CHECK(e.printedVolume > 0);
    }
}

TEST_CASE("Printed volume, mass, length and cost of a cube", "[print][estimate]") {
    PrinterProfile printer;  // 0.4 mm nozzle: 0.45 mm lines
    MaterialProfile pla;
    pla.density = 1.24;
    pla.filamentDiameter = 1.75;
    pla.costPerKg = 20;
    ProcessProfile process;
    process.layerHeight = 0.2;
    process.wallCount = 2;
    process.topLayers = 5;
    process.bottomLayers = 4;
    process.infillPercent = 15;
    const Mesh cube = kernel::tessellate(kernel::makeBox("b", {0, 0, 0}, 20, 20, 20), {0.01, 0.5, false});
    const Estimate e = estimateMesh(cube, printer, pla, process);
    // Walls 4 x 400 x 0.9, top 400 x 1.0, bottom 400 x 0.8.
    CHECK(e.shellVolume == Approx(1440 + 400 + 320));
    CHECK(e.infillVolume == Approx((8000 - 2160) * 0.15));
    CHECK(e.printedVolume == Approx(3036));
    CHECK(e.mass == Approx(3036 * 1.24 / 1000));
    CHECK(e.filamentLength == Approx(3036 / (std::numbers::pi * 0.875 * 0.875)));
    CHECK(e.cost == Approx(3036 * 1.24 / 1000 / 1000 * 20));

    // Solid infill prints the whole volume.
    process.infillPercent = 100;
    CHECK(estimateMesh(cube, printer, pla, process).printedVolume == Approx(8000));

    Estimate sum = e;
    sum += e;
    CHECK(sum.mass == Approx(2 * e.mass));
}
