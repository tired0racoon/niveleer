// Helpers shared by the kernel sources (not part of the public API).
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/kernel/kernel.h"

#include <BRepBuilderAPI_MakeShape.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_IndexedMap.hxx>
#include <NCollection_List.hxx>
#include <Standard_Failure.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>

#include <cmath>
#include <functional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace modeler::kernel::detail {

constexpr double kEps = 1e-7;

using ShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;
using ShapeList = NCollection_List<TopoDS_Shape>;
using EdgeFaceMap = NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher>;

inline gp_Pnt toPnt(const Vec3& v) { return {v.x, v.y, v.z}; }
inline Vec3 toVec(const gp_XYZ& p) { return {p.X(), p.Y(), p.Z()}; }

inline gp_Dir toDir(const Vec3& v) {
    double len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len < kEps) throw KernelError("Direction vector has zero length");
    return {v.x / len, v.y / len, v.z / len};
}

// Runs an OCCT operation, converting OCCT exceptions into KernelError.
template <class F>
auto guarded(const char* what, F&& fn) -> decltype(fn()) {
    try {
        return fn();
    } catch (const KernelError&) {
        throw;
    } catch (const Standard_Failure& e) {
        const char* msg = e.what();
        throw KernelError(std::string(what) + " failed: " + (msg && *msg ? msg : "geometry kernel error"));
    } catch (const std::exception& e) {
        throw KernelError(std::string(what) + " failed: " + e.what());
    }
}

ShapeMap mapOf(const TopoDS_Shape& s, TopAbs_ShapeEnum type);
gp_Pnt faceCentroid(const TopoDS_Shape& face);
std::tuple<long long, long long, long long> pointKey(const gp_Pnt& p);
std::vector<std::string> disambiguate(std::vector<std::string> names, const std::vector<gp_Pnt>& positions);
std::vector<std::string> finalizeFaceNames(const ShapeMap& faces, std::vector<std::string> names);
std::string baseName(const std::string& n);

struct NamedInput {
    const TopoDS_Shape* shape;
    const std::vector<std::string>* faceNames;
};
std::vector<std::string> transferNames(BRepBuilderAPI_MakeShape& algo, const TopoDS_Shape& result,
                                       const std::vector<NamedInput>& inputs,
                                       const std::vector<std::pair<TopoDS_Shape, std::string>>& generators,
                                       const std::string& fallback);

using FaceNamer = std::function<std::string(const TopoDS_Face&)>;
std::vector<std::string> nameFaces(const TopoDS_Shape& shape, const FaceNamer& namer);
TopoDS_Shape simplifyContainer(const TopoDS_Shape& s);
int solidCount(const TopoDS_Shape& s);
std::vector<std::string> subNames(const TopoDS_Shape& sub, const TopoDS_Shape& parent,
                                  const std::vector<std::string>& parentNames);

struct NamedEdge {
    TopoDS_Edge edge;
    std::string name;
};
std::vector<NamedEdge> namedEdges(const Body& body);
std::vector<NamedEdge> resolveEdges(const Body& body, const std::vector<std::string>& wanted);
// Faces of `body` with the given names (throws when one is missing).
std::vector<TopoDS_Face> resolveFaces(const Body& body, const std::vector<std::string>& wanted);

}  // namespace modeler::kernel::detail
