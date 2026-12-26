// Helical sweeps for printable threads and solids of revolution for holes.
//
// A thread is cut, never fused: an external thread is a cylinder with a
// helical groove taken out, an internal thread is a bore with a helical ridge
// taken out of the surrounding material. The groove is one sweep of a
// trapezoid along a helix, with the profile kept in the axial plane (the
// binormal of the sweep is the thread axis), so its flanks are true 60 degree
// helicoids and the crest is the untouched cylinder.
// SPDX-License-Identifier: MIT
#include "thread_geometry.h"

#include "modeler/features/model.h"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <GProp_GProps.hxx>
#include <BRepOffsetAPI_MakePipeShell.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <Geom2d_Line.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Wire.hxx>
#include <TopLoc_Location.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Trsf.hxx>
#include <gp_Pnt2d.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace modeler::generators::detail {

namespace {

constexpr double kTan30 = 0.57735026918962576;

gp_Pnt local(const gp_Ax3& f, double x, double y, double z) {
    return gp_Pnt(f.Location().XYZ() + f.XDirection().XYZ() * x + f.YDirection().XYZ() * y + f.Direction().XYZ() * z);
}

// A helix on the cylinder of `radius` about the frame's Z axis, from angle 0
// at zStart for `turns` turns.
TopoDS_Wire helix(const gp_Ax3& frame, double radius, double pitch, double zStart, double turns) {
    Handle(Geom_CylindricalSurface) surface = new Geom_CylindricalSurface(frame, radius);
    // On the cylinder (u = angle, v = height) a helix is a straight line.
    const gp_Dir2d dir(2 * std::numbers::pi, pitch);
    Handle(Geom2d_Line) line = new Geom2d_Line(gp_Pnt2d(0, zStart), dir);
    const double length = turns * std::hypot(2 * std::numbers::pi, pitch);
    TopoDS_Edge edge = BRepBuilderAPI_MakeEdge(line, surface, 0.0, length).Edge();
    // About 4 spans per turn keeps the 3D curve within a micrometre.
    const int segments = std::max(16, static_cast<int>(std::ceil(turns * 8)));
    BRepLib::BuildCurves3d(edge, 1e-6, GeomAbs_C2, 9, segments);
    return BRepBuilderAPI_MakeWire(edge).Wire();
}

}  // namespace

namespace {

// One right-hand sweep of `turns` turns of the helix that is at angle 0 at
// zStart, starting one radian later.
TopoDS_Shape sweepOnce(const HelixSweep& s, double zStart, double turns) {
    // Start a radian away from the frame X axis, where cylinders built in the
    // same frame have their seam: a thread piece end lying on a seam gives
    // the booleans a degenerate case. Turning the start only shifts the phase.
    gp_Ax3 f = s.frame;
    f.Rotate(gp_Ax1(f.Location(), f.Direction()), 1.0);
    zStart += s.pitch / (2 * std::numbers::pi);
    BRepBuilderAPI_MakePolygon poly;
    poly.Add(local(f, s.innerRadius, 0, zStart - s.innerWidth / 2));
    poly.Add(local(f, s.outerRadius, 0, zStart - s.outerWidth / 2));
    poly.Add(local(f, s.outerRadius, 0, zStart + s.outerWidth / 2));
    poly.Add(local(f, s.innerRadius, 0, zStart + s.innerWidth / 2));
    poly.Close();
    const TopoDS_Wire profile = poly.Wire();

    const TopoDS_Wire spine = helix(f, s.innerRadius, s.pitch, zStart, turns);
    BRepOffsetAPI_MakePipeShell pipe(spine);
    pipe.SetMode(f.Direction());  // binormal = axis: the profile stays in the axial plane
    pipe.SetTolerance(1e-5, 1e-5, 1e-3);
    pipe.Add(profile, false, false);
    pipe.Build();
    if (!pipe.IsDone()) throw features::FeatureError("Could not sweep the thread profile");
    if (!pipe.MakeSolid()) throw features::FeatureError("Could not close the thread sweep into a solid");
    TopExp_Explorer ex(pipe.Shape(), TopAbs_SOLID);
    if (!ex.More()) throw features::FeatureError("The thread sweep is not a solid");
    // The sweep may come out inside-out; a cut needs material inside.
    TopoDS_Shape solid = ex.Current();
    GProp_GProps props;
    BRepGProp::VolumeProperties(solid, props);
    if (props.Mass() < 0) solid.Reverse();
    return solid;
}

}  // namespace

std::vector<TopoDS_Shape> sweepThread(const HelixSweep& s) {
    if (s.leftHand) {
        // A left-hand thread is the mirror image of a right-hand one, mirrored
        // in the frame XZ plane (which holds the start profile). Sweeping the
        // helix the other way round directly leaves OCCT with a sweep the
        // booleans do not cut.
        HelixSweep right = s;
        right.leftHand = false;
        std::vector<TopoDS_Shape> pieces = sweepThread(right);
        gp_Trsf mirror;
        mirror.SetMirror(gp_Ax2(s.frame.Location(), s.frame.YDirection(), s.frame.XDirection()));
        for (auto& p : pieces) {
            p = BRepBuilderAPI_Transform(p, mirror, true).Shape();
            GProp_GProps props;
            BRepGProp::VolumeProperties(p, props);
            if (props.Mass() < 0) p.Reverse();
        }
        return pieces;
    }
    if (s.pitch <= 0 || s.innerRadius <= 0 || s.outerRadius <= s.innerRadius || s.innerWidth <= 0 || s.outerWidth <= 0)
        throw features::FeatureError("The thread profile is degenerate");
    if (s.innerWidth >= s.pitch || s.outerWidth >= s.pitch)
        throw features::FeatureError("The thread profile is wider than the pitch");
    // The sweep starts a radian into the first turn (see sweepOnce).
    const double turns = (s.zEnd - s.zStart) / s.pitch - 1.0 / (2 * std::numbers::pi);
    if (turns <= 0.05) throw features::FeatureError("The thread is too short");
    if (turns > 400) throw features::FeatureError("The thread has too many turns (at most 400)");
    if (s.turnsPerPiece < 1) throw features::FeatureError("A thread piece needs at least one turn");
    try {
        // Long sweeps make surfaces too complex for the booleans, so the
        // thread is built from pieces of a few whole turns. A piece moved by
        // its own length along the axis is the next piece exactly, so one
        // sweep serves all of them; the pieces meet on flat profile faces.
        const int whole = static_cast<int>(std::floor(turns / s.turnsPerPiece + 1e-9));
        std::vector<TopoDS_Shape> pieces;
        if (whole > 0) {
            const TopoDS_Shape piece = sweepOnce(s, s.zStart, s.turnsPerPiece);
            for (int i = 0; i < whole; ++i) {
                gp_Trsf shift;
                shift.SetTranslation(gp_Vec(s.frame.Direction()) * (i * s.turnsPerPiece * s.pitch));
                pieces.push_back(i == 0 ? piece : piece.Moved(TopLoc_Location(shift)));
            }
        }
        const double rest = turns - whole * s.turnsPerPiece;
        if (rest > 1e-6) pieces.push_back(sweepOnce(s, s.zStart + whole * s.turnsPerPiece * s.pitch, rest));
        return pieces;
    } catch (const Standard_Failure& e) {
        throw features::FeatureError(std::string("Could not build the thread: ") + e.what());
    }
}

HelixSweep externalGroove(const gp_Ax3& frame, double pitch, double crest, double root, double zStart, double zEnd,
                          bool leftHand) {
    HelixSweep s;
    s.frame = frame;
    s.pitch = pitch;
    s.innerRadius = root;
    s.innerWidth = pitch / 4;  // the root flat
    // Up to a little above the crest, so the cut never leaves a skin; the
    // flanks keep their 60 degrees through the overlap.
    s.outerRadius = crest + 0.06 * pitch;
    s.outerWidth = s.innerWidth + 2 * (s.outerRadius - root) * kTan30;
    s.zStart = zStart;
    s.zEnd = zEnd;
    s.leftHand = leftHand;
    return s;
}

HelixSweep internalRidge(const gp_Ax3& frame, double pitch, double crest, double root, double zStart, double zEnd,
                         bool leftHand) {
    HelixSweep s;
    s.frame = frame;
    s.pitch = pitch;
    s.outerRadius = root;
    s.outerWidth = pitch / 8;  // the root flat of the nut
    s.innerRadius = crest - 0.06 * pitch;  // a little inside the bore
    s.innerWidth = s.outerWidth + 2 * (root - s.innerRadius) * kTan30;
    s.zStart = zStart;
    s.zEnd = zEnd;
    s.leftHand = leftHand;
    return s;
}

TopoDS_Shape revolvePolygon(const gp_Ax3& frame, const std::vector<std::pair<double, double>>& rz) {
    if (rz.size() < 3) throw features::FeatureError("A profile of revolution needs three points");
    try {
        BRepBuilderAPI_MakePolygon poly;
        for (const auto& [r, z] : rz) poly.Add(local(frame, std::max(0.0, r), 0, z));
        poly.Close();
        BRepBuilderAPI_MakeFace face(poly.Wire(), true);
        if (!face.IsDone()) throw features::FeatureError("The profile of revolution is not flat");
        BRepPrimAPI_MakeRevol revol(face.Face(), gp_Ax1(frame.Location(), frame.Direction()), 2 * std::numbers::pi);
        revol.Build();
        if (!revol.IsDone()) throw features::FeatureError("Could not revolve the profile");
        TopExp_Explorer ex(revol.Shape(), TopAbs_SOLID);
        if (!ex.More()) throw features::FeatureError("The revolved profile is not a solid");
        return ex.Current();
    } catch (const Standard_Failure& e) {
        throw features::FeatureError(std::string("Could not build the hole: ") + e.what());
    }
}

}  // namespace modeler::generators::detail
