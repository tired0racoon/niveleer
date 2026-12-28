// The pose a model takes when it is put down on a table or hung on a wall in a
// render scene: all visible bodies move together as one rigid group, and the
// group rests on a face of its convex hull with its centre of mass above the
// support (curved bases count through their ring of contact points).
// SPDX-License-Identifier: MIT
#pragma once

#include <TopoDS_Shape.hxx>
#include <gp_Dir.hxx>

#include <vector>

namespace modeler::app::pose {

struct Rest {
    gp_Dir side;            // outward direction of the side that goes down (table) or into the wall (+y)
    bool designPose = false;  // the design's own orientation was kept
    bool stable = false;      // the centre of mass is over the support
};

// Tables: the design's own orientation (z up) when it stands, otherwise the
// stable hull face with the most support for the lowest centre of mass.
// Walls: the design's back (+y) or front (-y) when it lies flat, otherwise the
// largest hull face.
Rest restingSide(const std::vector<TopoDS_Shape>& shapes, bool wall);

}  // namespace modeler::app::pose
