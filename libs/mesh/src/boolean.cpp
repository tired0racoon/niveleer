// Mesh booleans through Manifold (Apache-2.0, linked from vcpkg).
// SPDX-License-Identifier: MIT
#include "modeler/mesh/boolean.h"

#include <manifold/manifold.h>

#include <climits>

namespace modeler::mesh {

MeshBooleanOp meshBooleanOpFromString(const std::string& s) {
    if (s == "join" || s == "union" || s == "add") return MeshBooleanOp::Union;
    if (s == "cut" || s == "difference" || s == "subtract") return MeshBooleanOp::Difference;
    if (s == "intersect" || s == "intersection") return MeshBooleanOp::Intersection;
    throw MeshError("Unknown operation '" + s + "' (use join, cut or intersect)");
}

namespace {

const char* errorText(manifold::Manifold::Error e) {
    using E = manifold::Manifold::Error;
    switch (e) {
        case E::NoError: return "no error";
        case E::NonFiniteVertex: return "it has a vertex at infinity or not a number";
        case E::NotManifold: return "it is not a closed manifold mesh";
        case E::VertexOutOfBounds: return "a triangle uses a vertex that does not exist";
        case E::ResultTooLarge: return "the result is too large";
        case E::InvalidConstruction: return "it could not be built";
        default: return "it is not a valid mesh";
    }
}

std::string inputName(const TriMesh& m, const std::string& role) {
    return m.bodyId.empty() ? role : role + " '" + m.bodyId + "'";
}

// faceBase: global face id of the mesh's face 0; triangles without a face
// get faceBase + faces.size().
manifold::Manifold toManifold(const TriMesh& m, std::uint32_t faceBase, const std::string& role) {
    const MeshCheck c = checkMesh(m);
    if (!c.manifold)
        throw MeshError("The " + inputName(m, role) + " is not a closed mesh (" + describe(c) +
                        "). Repair it, or close its holes, before a mesh boolean.");
    if (c.misorientedEdges)
        throw MeshError("The " + inputName(m, role) + " has triangles facing opposite ways (" + describe(c) + ")");
    manifold::MeshGL64 gl;
    gl.numProp = 3;
    gl.vertProperties.reserve(m.positions.size() * 3);
    for (const auto& p : m.positions) gl.vertProperties.insert(gl.vertProperties.end(), {p.x, p.y, p.z});
    gl.triVerts.reserve(m.triangles.size() * 3);
    gl.faceID.reserve(m.triangles.size());
    const bool inside = c.volume < 0;  // inside out: turn it round
    for (std::size_t t = 0; t < m.triangles.size(); ++t) {
        const auto& tri = m.triangles[t];
        if (inside) gl.triVerts.insert(gl.triVerts.end(), {tri[0], tri[2], tri[1]});
        else gl.triVerts.insert(gl.triVerts.end(), {tri[0], tri[1], tri[2]});
        const std::int32_t f = t < m.triangleFace.size() ? m.triangleFace[t] : -1;
        gl.faceID.push_back(faceBase + (f < 0 ? static_cast<std::uint32_t>(m.faces.size()) : static_cast<std::uint32_t>(f)));
    }
    manifold::Manifold out(gl);
    if (out.Status() != manifold::Manifold::Error::NoError)
        throw MeshError("The " + inputName(m, role) + " cannot be used in a mesh boolean: " + errorText(out.Status()));
    return out;
}

}  // namespace

TriMesh booleanMeshes(MeshBooleanOp op, const TriMesh& target, const std::vector<TriMesh>& tools) {
    if (tools.empty()) throw MeshError("Select at least one tool body");
    // Global face ids: each input gets faces.size() + 1 slots (the last for "no face").
    std::vector<const TriMesh*> inputs{&target};
    for (const auto& t : tools) inputs.push_back(&t);
    std::vector<std::uint32_t> base;
    std::uint64_t next = 0;
    for (const auto* in : inputs) {
        base.push_back(static_cast<std::uint32_t>(next));
        next += in->faces.size() + 1;
    }
    if (next > static_cast<std::uint64_t>(INT_MAX)) throw MeshError("Too many faces for a mesh boolean");

    manifold::Manifold result = toManifold(target, base[0], "target");
    std::vector<manifold::Manifold> toolSolids;
    for (std::size_t i = 0; i < tools.size(); ++i) toolSolids.push_back(toManifold(tools[i], base[i + 1], "tool"));
    try {
        if (op == MeshBooleanOp::Union) {
            toolSolids.insert(toolSolids.begin(), result);
            result = manifold::Manifold::BatchBoolean(toolSolids, manifold::OpType::Add);
        } else if (op == MeshBooleanOp::Difference) {
            const manifold::Manifold all = manifold::Manifold::BatchBoolean(toolSolids, manifold::OpType::Add);
            result = result - all;
        } else {
            for (const auto& t : toolSolids) result = result ^ t;
        }
    } catch (const std::exception& e) {
        throw MeshError(std::string("The mesh boolean failed: ") + e.what());
    }
    if (result.Status() != manifold::Manifold::Error::NoError)
        throw MeshError(std::string("The mesh boolean failed: ") + errorText(result.Status()));
    if (result.IsEmpty()) throw MeshError("The mesh boolean left nothing");

    const manifold::MeshGL64 gl = result.GetMeshGL64();
    TriMesh out;
    out.bodyId = target.bodyId;
    // Faces of all inputs, in order; triangles map back through the global ids.
    std::vector<std::int32_t> globalToLocal(static_cast<std::size_t>(next), -1);
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        for (std::size_t f = 0; f < inputs[i]->faces.size(); ++f) {
            globalToLocal[base[i] + f] = static_cast<std::int32_t>(out.faces.size());
            FaceInfo info = inputs[i]->faces[f];
            info.face.Nullify();  // the result no longer lies on the source B-rep faces exactly
            out.faces.push_back(std::move(info));
        }
    }
    const std::size_t nv = gl.vertProperties.size() / gl.numProp;
    out.positions.reserve(nv);
    for (std::size_t v = 0; v < nv; ++v)
        out.positions.push_back({gl.vertProperties[v * gl.numProp], gl.vertProperties[v * gl.numProp + 1],
                                 gl.vertProperties[v * gl.numProp + 2]});
    const std::size_t ntri = gl.triVerts.size() / 3;
    out.triangles.reserve(ntri);
    for (std::size_t t = 0; t < ntri; ++t) {
        out.triangles.push_back({static_cast<std::uint32_t>(gl.triVerts[3 * t]), static_cast<std::uint32_t>(gl.triVerts[3 * t + 1]),
                                 static_cast<std::uint32_t>(gl.triVerts[3 * t + 2])});
        std::int32_t f = -1;
        if (t < gl.faceID.size() && gl.faceID[t] < globalToLocal.size()) f = globalToLocal[static_cast<std::size_t>(gl.faceID[t])];
        out.triangleFace.push_back(f);
    }
    // Manifold keeps merge vectors for seams of properties; with positions
    // only, vertices are already shared. Weld anyway to be safe.
    if (!gl.mergeFromVert.empty()) weld(out, 0);
    return out;
}

kernel::Body booleanBodies(MeshBooleanOp op, const kernel::Body& target, const std::vector<kernel::Body>& tools,
                           const MeshBooleanOptions& options) {
    const TriMesh a = weldedMesh(target, options.meshing);
    std::vector<TriMesh> b;
    for (const auto& t : tools) {
        if (t.id == target.id) throw MeshError("A body cannot be combined with itself");
        b.push_back(weldedMesh(t, options.meshing));
    }
    const TriMesh r = booleanMeshes(op, a, b);
    kernel::Body body = meshToBody(r, target.id, options.toBody);
    body.name = target.name;
    body.visible = target.visible;
    return body;
}

}  // namespace modeler::mesh
