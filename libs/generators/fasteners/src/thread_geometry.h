// Helical thread geometry in a local frame (thread axis = local Z).
// SPDX-License-Identifier: MIT
#pragma once

#include <TopoDS_Shape.hxx>
#include <gp_Ax3.hxx>

#include <utility>
#include <vector>

namespace modeler::generators::detail {

// A thread groove (external thread) or a thread ridge (the tool that cuts an
// internal thread), swept along a helix about the Z axis of `frame`.
//
// The cross-section in the axial half-plane is a trapezoid between the radii
// `innerRadius` and `outerRadius`; its axial width is `innerWidth` at the inner
// radius and `outerWidth` at the outer one. It is centred on z = zStart at the
// start of the sweep and advances by `pitch` per turn up to zEnd.
struct HelixSweep {
    gp_Ax3 frame;
    double pitch = 1;
    double innerRadius = 0, outerRadius = 0;
    double innerWidth = 0, outerWidth = 0;
    double zStart = 0, zEnd = 0;
    bool leftHand = false;
    int turnsPerPiece = 2;  // whole turns per swept piece (see sweepThread)
};

// The swept solid as pieces of a few turns each, touching end to end (cut
// them all at once). Throws FeatureError when OCCT cannot build it.
std::vector<TopoDS_Shape> sweepThread(const HelixSweep& spec);

// The groove that cuts an external thread from a cylinder of radius `crest`
// (with a little overlap above it). Root flat P/4, 60 degree flanks.
HelixSweep externalGroove(const gp_Ax3& frame, double pitch, double crest, double root, double zStart, double zEnd,
                          bool leftHand);
// The ridge that cuts an internal thread into the wall of a bore of radius
// `crest` (with a little overlap inside it). Root flat of the nut P/8.
HelixSweep internalRidge(const gp_Ax3& frame, double pitch, double crest, double root, double zStart, double zEnd,
                         bool leftHand);

// Solid of revolution about the Z axis of `frame` from a closed polygon of
// (radius, z) points (radius >= 0; the polygon may run along the axis).
TopoDS_Shape revolvePolygon(const gp_Ax3& frame, const std::vector<std::pair<double, double>>& rz);

}  // namespace modeler::generators::detail
