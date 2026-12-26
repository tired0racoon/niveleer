// Shared helpers of the fastener tests.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/features/model.h"
#include "modeler/generators/fasteners.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <Bnd_Box.hxx>
#include <TopExp.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

namespace fastener_tests {

using namespace modeler;
using core::Json;
using Catch::Approx;

inline features::FeatureRegistry& registry() {
    static features::FeatureRegistry reg = [] {
        auto r = features::FeatureRegistry::withBuiltins();
        generators::registerFastenerFeatures(r);
        return r;
    }();
    return reg;
}

struct Fixture {
    core::Document doc;
    std::unique_ptr<features::Model> model;

    features::Model& compute() {
        if (!model) model = std::make_unique<features::Model>(doc, registry());
        model->recompute();
        return *model;
    }
    // Computes and requires the feature to be healthy (warnings allowed).
    features::Model& computeOk(const std::string& id) {
        features::Model& m = compute();
        const auto st = m.status(id);
        INFO("feature " << id << ": " << st.message);
        REQUIRE((st.health == features::FeatureHealth::Ok || st.health == features::FeatureHealth::Warning));
        return m;
    }
    std::string box(double w, double d, double h, double x = 0, double y = 0, double z = 0) {
        return doc.addFeature("box", {{"corner", Json::array({x, y, z})}, {"width", w}, {"depth", d}, {"height", h}});
    }
};

inline const kernel::Body& body(const features::Model& m, const std::string& id) {
    const kernel::Body* b = m.body(id);
    REQUIRE(b != nullptr);
    return *b;
}

inline double volume(const kernel::Body& b) { return kernel::massProperties(b).volume; }

// Radii of every cylindrical face.
inline std::vector<double> cylinderRadii(const kernel::Body& b) {
    std::vector<double> out;
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> faces;
    TopExp::MapShapes(b.shape, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i) {
        BRepAdaptor_Surface s(TopoDS::Face(faces(i)));
        if (s.GetType() == GeomAbs_Cylinder) out.push_back(s.Cylinder().Radius());
    }
    return out;
}

inline bool hasRadius(const kernel::Body& b, double r, double tol = 1e-4) {
    for (double x : cylinderRadii(b))
        if (std::abs(x - r) < tol) return true;
    return false;
}

// Bounding box of the faces whose names start with `prefix`.
inline Bnd_Box facesBox(const kernel::Body& b, const std::string& prefix, int* count = nullptr) {
    Bnd_Box box;
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> faces;
    TopExp::MapShapes(b.shape, TopAbs_FACE, faces);
    int n = 0;
    for (int i = 1; i <= faces.Extent(); ++i) {
        const std::string& name = b.faceNames[static_cast<std::size_t>(i - 1)];
        if (name.rfind(prefix, 0) == 0) {
            BRepBndLib::AddOptimal(faces(i), box, false, false);
            ++n;
        }
    }
    if (count) *count = n;
    return box;
}

inline int countFaces(const kernel::Body& b, const std::string& contains, const std::string& endsWith = {}) {
    int n = 0;
    for (const auto& name : b.faceNames) {
        if (name.find(contains) == std::string::npos) continue;
        if (!endsWith.empty()) {
            std::string base = name;
            if (auto h = base.rfind('#'); h != std::string::npos) base = base.substr(0, h);
            if (base.size() < endsWith.size() || base.compare(base.size() - endsWith.size(), endsWith.size(), endsWith) != 0)
                continue;
        }
        ++n;
    }
    return n;
}

inline bool inside(const kernel::Body& b, double x, double y, double z) {
    BRepClass3d_SolidClassifier cls(b.shape, gp_Pnt(x, y, z), 1e-7);
    return cls.State() == TopAbs_IN;
}

inline double sizeX(const Bnd_Box& b) {
    double x0, y0, z0, x1, y1, z1;
    b.Get(x0, y0, z0, x1, y1, z1);
    return x1 - x0;
}
inline double sizeY(const Bnd_Box& b) {
    double x0, y0, z0, x1, y1, z1;
    b.Get(x0, y0, z0, x1, y1, z1);
    return y1 - y0;
}

}  // namespace fastener_tests

namespace fastener_tests {

// Tight bounding box ({min, max}); kernel::boundingBox may be loose on curved faces.
inline std::pair<kernel::Vec3, kernel::Vec3> tightBox(const kernel::Body& b) {
    Bnd_Box box;
    BRepBndLib::AddOptimal(b.shape, box, false, false);
    double x0, y0, z0, x1, y1, z1;
    box.Get(x0, y0, z0, x1, y1, z1);
    return {{x0, y0, z0}, {x1, y1, z1}};
}

}  // namespace fastener_tests
