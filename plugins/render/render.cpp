// Render plugin: a progressive CPU path tracer. The scene is the visible bodies
// as triangle meshes with physically based materials (metallic-roughness, glass,
// clear coat), lit by a studio environment: a soft dome and a few soft boxes,
// sampled with multiple importance sampling. A floor under the model catches
// shadows over a clean backdrop.
//
// Options (JSON object, all optional):
//   "samples": 128          passes, one sample per pixel each
//   "bounces": 6
//   "environment": "studio" | "soft" | "contrast"
//   "background": "gradient" | "white" | "dark" | "transparent"
//   "floor": true           shadows on a floor under the model
//   "exposure": 1.0
//   "threads": 0            0 = all cores but one
//
// SPDX-License-Identifier: MIT
#include <modeler/sdk/plugin.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace modeler::sdk;

namespace {

constexpr float kPi = 3.14159265358979f;

// ----- Small vector maths -----

struct V3 {
    float x = 0, y = 0, z = 0;
    V3() = default;
    constexpr V3(float a, float b, float c) : x(a), y(b), z(c) {}
    V3 operator+(const V3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(const V3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(float s) const { return {x * s, y * s, z * s}; }
    V3 operator*(const V3& o) const { return {x * o.x, y * o.y, z * o.z}; }
    V3 operator/(float s) const { return {x / s, y / s, z / s}; }
    V3 operator-() const { return {-x, -y, -z}; }
    V3& operator+=(const V3& o) {
        x += o.x, y += o.y, z += o.z;
        return *this;
    }
    V3& operator*=(const V3& o) {
        x *= o.x, y *= o.y, z *= o.z;
        return *this;
    }
    float operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
};
float dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(const V3& a, const V3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float length(const V3& a) { return std::sqrt(dot(a, a)); }
V3 normalize(const V3& a) {
    const float l = length(a);
    return l > 0 ? a / l : V3(0, 0, 1);
}
V3 vmin(const V3& a, const V3& b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
V3 vmax(const V3& a, const V3& b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
float luminance(const V3& c) { return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z; }
V3 lerp(const V3& a, const V3& b, float t) { return a * (1 - t) + b * t; }
V3 reflect(const V3& v, const V3& n) { return n * (2 * dot(v, n)) - v; }  // v points away from the surface

// Orthonormal basis around n (Duff et al. 2017).
void basis(const V3& n, V3& t, V3& b) {
    const float s = std::copysign(1.0f, n.z);
    const float a = -1.0f / (s + n.z);
    const float c = n.x * n.y * a;
    t = {1 + s * n.x * n.x * a, s * c, -s * n.x};
    b = {c, s + n.y * n.y * a, -n.y};
}

// PCG32 random numbers.
struct Rng {
    std::uint64_t state;
    explicit Rng(std::uint64_t seed) : state(seed * 6364136223846793005ULL + 1442695040888963407ULL) { next(); }
    std::uint32_t next() {
        const std::uint64_t old = state;
        state = old * 6364136223846793005ULL + 1442695040888963407ULL;
        const auto x = static_cast<std::uint32_t>(((old >> 18u) ^ old) >> 27u);
        const auto r = static_cast<std::uint32_t>(old >> 59u);
        return (x >> r) | (x << ((32 - r) & 31));
    }
    float uniform() { return (next() >> 8) * (1.0f / 16777216.0f); }
};

std::uint64_t hash(std::uint64_t x) {
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ULL;
    return x ^ (x >> 33);
}

// ----- Options -----

std::string_view jsonValue(std::string_view json, std::string_view key) {
    const std::string quoted = "\"" + std::string(key) + "\"";
    std::size_t pos = json.find(quoted);
    if (pos == std::string_view::npos) return {};
    pos = json.find(':', pos + quoted.size());
    if (pos == std::string_view::npos) return {};
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\n' || json[pos] == '\r')) ++pos;
    if (pos < json.size() && json[pos] == '"') {
        const std::size_t end = json.find('"', pos + 1);
        return end == std::string_view::npos ? std::string_view() : json.substr(pos + 1, end - pos - 1);
    }
    std::size_t end = pos;
    while (end < json.size() && json[end] != ',' && json[end] != '}' && json[end] != ' ' && json[end] != '\n') ++end;
    return json.substr(pos, end - pos);
}
double jsonNumber(std::string_view json, std::string_view key, double fallback) {
    const auto v = jsonValue(json, key);
    if (v.empty()) return fallback;
    const std::string s(v);
    char* end = nullptr;
    const double d = std::strtod(s.c_str(), &end);
    return end != s.c_str() && std::isfinite(d) ? d : fallback;
}
std::string jsonString(std::string_view json, std::string_view key, const char* fallback) {
    const auto v = jsonValue(json, key);
    return v.empty() ? fallback : std::string(v);
}
bool jsonBool(std::string_view json, std::string_view key, bool fallback) {
    const auto v = jsonValue(json, key);
    return v == "true" ? true : v == "false" ? false : fallback;
}

// ----- Scene: triangles in a bounding volume hierarchy -----

struct Material {
    V3 base{0.8f, 0.8f, 0.8f};
    float metallic = 0, roughness = 0.5f, transmission = 0, ior = 1.5f, clearcoat = 0;
};

struct Tri {
    V3 v0, e1, e2;  // vertex and edges, for intersection
    V3 n0, n1, n2;  // vertex normals (shading)
    std::uint32_t material = 0;
};

struct Node {
    V3 lo, hi;
    std::uint32_t first = 0;  // first triangle (leaf) or right child (inner; the left one follows the node)
    std::uint32_t count = 0;  // triangles in a leaf, 0 for inner nodes
};

struct Hit {
    float t = 1e30f, u = 0, v = 0;
    std::uint32_t tri = ~0u;
};

class Bvh {
public:
    std::vector<Tri> tris;
    std::vector<Node> nodes;

    void build() {
        nodes.clear();
        if (tris.empty()) return;
        centroids_.resize(tris.size());
        for (std::size_t i = 0; i < tris.size(); ++i) {
            const Tri& t = tris[i];
            centroids_[i] = t.v0 + (t.e1 + t.e2) * (1.0f / 3.0f);
        }
        nodes.reserve(tris.size() * 2);
        nodes.push_back({});
        split(0, 0, static_cast<std::uint32_t>(tris.size()));
        centroids_.clear();
        centroids_.shrink_to_fit();
    }

    bool intersect(const V3& o, const V3& d, Hit& hit, bool any = false) const {
        if (nodes.empty()) return false;
        const V3 inv(1.0f / d.x, 1.0f / d.y, 1.0f / d.z);
        std::uint32_t stack[64];
        int sp = 0;
        stack[sp++] = 0;
        bool found = false;
        while (sp) {
            const std::uint32_t index = stack[--sp];
            const Node& n = nodes[index];
            if (!boxHit(n, o, inv, hit.t)) continue;
            if (n.count) {
                for (std::uint32_t i = n.first; i < n.first + n.count; ++i)
                    if (triHit(tris[i], o, d, hit, i)) {
                        found = true;
                        if (any) return true;
                    }
            } else {
                const std::uint32_t left = index + 1, right = n.first;
                if (sp + 2 > 64) continue;
                // Nearer child last, so it is visited first.
                if (boxDistance(nodes[left], o, inv) < boxDistance(nodes[right], o, inv))
                    stack[sp++] = right, stack[sp++] = left;
                else
                    stack[sp++] = left, stack[sp++] = right;
            }
        }
        return found;
    }

private:
    std::vector<V3> centroids_;

    static bool boxHit(const Node& n, const V3& o, const V3& inv, float tmax) {
        float t0 = 0, t1 = tmax;
        for (int a = 0; a < 3; ++a) {
            float tn = (n.lo[a] - o[a]) * inv[a], tf = (n.hi[a] - o[a]) * inv[a];
            if (tn > tf) std::swap(tn, tf);
            t0 = std::max(t0, tn);
            t1 = std::min(t1, tf);
            if (t0 > t1) return false;
        }
        return true;
    }
    static float boxDistance(const Node& n, const V3& o, const V3& inv) {
        float t0 = 0, t1 = 1e30f;
        for (int a = 0; a < 3; ++a) {
            float tn = (n.lo[a] - o[a]) * inv[a], tf = (n.hi[a] - o[a]) * inv[a];
            if (tn > tf) std::swap(tn, tf);
            t0 = std::max(t0, tn);
            t1 = std::min(t1, tf);
        }
        return t0 <= t1 ? t0 : 1e30f;
    }
    static bool triHit(const Tri& t, const V3& o, const V3& d, Hit& hit, std::uint32_t index) {
        // Moeller-Trumbore.
        const V3 p = cross(d, t.e2);
        const float det = dot(t.e1, p);
        if (std::abs(det) < 1e-12f) return false;
        const float inv = 1.0f / det;
        const V3 s = o - t.v0;
        const float u = dot(s, p) * inv;
        if (u < 0 || u > 1) return false;
        const V3 q = cross(s, t.e1);
        const float v = dot(d, q) * inv;
        if (v < 0 || u + v > 1) return false;
        const float dist = dot(t.e2, q) * inv;
        if (dist <= 0 || dist >= hit.t) return false;
        hit.t = dist;
        hit.u = u;
        hit.v = v;
        hit.tri = index;
        return true;
    }

    static void grow(const Tri& t, V3& lo, V3& hi) {
        const V3 a = t.v0, b = t.v0 + t.e1, c = t.v0 + t.e2;
        lo = vmin(lo, vmin(a, vmin(b, c)));
        hi = vmax(hi, vmax(a, vmax(b, c)));
    }
    static float area(const V3& lo, const V3& hi) {
        const V3 e = hi - lo;
        return e.x < 0 ? 0 : 2 * (e.x * e.y + e.y * e.z + e.z * e.x);
    }

    // Binned surface area heuristic.
    void split(std::uint32_t nodeIndex, std::uint32_t first, std::uint32_t count) {
        V3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
        for (std::uint32_t i = first; i < first + count; ++i) grow(tris[i], lo, hi);
        nodes[nodeIndex].lo = lo;
        nodes[nodeIndex].hi = hi;
        auto leaf = [&] {
            nodes[nodeIndex].first = first;
            nodes[nodeIndex].count = count;
        };
        if (count <= 4) return leaf();
        V3 clo(1e30f, 1e30f, 1e30f), chi(-1e30f, -1e30f, -1e30f);
        for (std::uint32_t i = first; i < first + count; ++i) clo = vmin(clo, centroids_[i]), chi = vmax(chi, centroids_[i]);
        constexpr int kBins = 12;
        float bestCost = 1e30f;
        int bestAxis = -1, bestSplit = 0;
        for (int axis = 0; axis < 3; ++axis) {
            const float extent = chi[axis] - clo[axis];
            if (extent < 1e-9f) continue;
            struct Bin {
                V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
                std::uint32_t n = 0;
            } bins[kBins];
            for (std::uint32_t i = first; i < first + count; ++i) {
                const int b = std::clamp(static_cast<int>((centroids_[i][axis] - clo[axis]) / extent * kBins), 0, kBins - 1);
                grow(tris[i], bins[b].lo, bins[b].hi);
                ++bins[b].n;
            }
            float leftArea[kBins - 1], rightArea[kBins - 1];
            std::uint32_t leftCount[kBins - 1], rightCount[kBins - 1];
            V3 l1(1e30f, 1e30f, 1e30f), h1(-1e30f, -1e30f, -1e30f), l2 = l1, h2 = h1;
            std::uint32_t n1 = 0, n2 = 0;
            for (int i = 0; i < kBins - 1; ++i) {
                n1 += bins[i].n;
                l1 = vmin(l1, bins[i].lo), h1 = vmax(h1, bins[i].hi);
                leftCount[i] = n1, leftArea[i] = area(l1, h1);
                const int j = kBins - 1 - i;
                n2 += bins[j].n;
                l2 = vmin(l2, bins[j].lo), h2 = vmax(h2, bins[j].hi);
                rightCount[j - 1] = n2, rightArea[j - 1] = area(l2, h2);
            }
            for (int i = 0; i < kBins - 1; ++i) {
                if (!leftCount[i] || !rightCount[i]) continue;
                const float cost = leftCount[i] * leftArea[i] + rightCount[i] * rightArea[i];
                if (cost < bestCost) bestCost = cost, bestAxis = axis, bestSplit = i;
            }
        }
        if (bestAxis < 0 || bestCost >= count * area(lo, hi)) return leaf();
        const float extent = chi[bestAxis] - clo[bestAxis];
        std::uint32_t mid = first;
        for (std::uint32_t i = first; i < first + count; ++i) {
            const int b = std::clamp(static_cast<int>((centroids_[i][bestAxis] - clo[bestAxis]) / extent * kBins), 0, kBins - 1);
            if (b <= bestSplit) {
                std::swap(tris[i], tris[mid]);
                std::swap(centroids_[i], centroids_[mid]);
                ++mid;
            }
        }
        if (mid == first || mid == first + count) return leaf();
        const auto left = static_cast<std::uint32_t>(nodes.size());
        nodes.push_back({});  // the left child follows its parent
        split(left, first, mid - first);
        const auto right = static_cast<std::uint32_t>(nodes.size());
        nodes.push_back({});
        split(right, mid, first + count - mid);
        nodes[nodeIndex].first = right;
        nodes[nodeIndex].count = 0;
    }
};

// ----- Lighting -----

struct SoftBox {
    V3 dir;        // towards the light
    float cosMax;  // angular size
    V3 radiance;
    float pdf() const { return 1.0f / (2 * kPi * (1 - cosMax)); }
};

struct Environment {
    V3 zenith, horizon, below;
    std::vector<SoftBox> lights;

    V3 dome(const V3& d) const {
        if (d.z >= 0) return lerp(horizon, zenith, std::sqrt(d.z));
        return lerp(horizon, below, std::min(1.0f, -d.z * 4));
    }
    V3 lightRadiance(const V3& d) const {
        V3 sum;
        for (const auto& l : lights)
            if (dot(d, l.dir) >= l.cosMax) sum += l.radiance;
        return sum;
    }
    float lightPdf(const V3& d) const {
        float p = 0;
        for (const auto& l : lights)
            if (dot(d, l.dir) >= l.cosMax) p += l.pdf();
        return lights.empty() ? 0 : p / lights.size();
    }
};

V3 fromAngles(float azimuth, float elevation) {
    return {std::cos(elevation) * std::cos(azimuth), std::cos(elevation) * std::sin(azimuth), std::sin(elevation)};
}

// The lights keep their place relative to the camera, so that any view is lit
// from the front left like a product photo.
Environment makeEnvironment(const std::string& name, const V3& viewDir) {
    const float camAz = std::atan2(-viewDir.y, -viewDir.x);  // azimuth of the camera seen from the model
    auto box = [&](float az, float el, float sizeDeg, float power, V3 tint = {1, 1, 1}) {
        SoftBox b;
        b.dir = fromAngles(camAz + az * kPi / 180, el * kPi / 180);
        b.cosMax = std::cos(sizeDeg * kPi / 180);
        b.radiance = tint * power;
        return b;
    };
    Environment e;
    if (name == "soft") {
        e.zenith = {1.0f, 1.0f, 1.02f};
        e.horizon = {0.9f, 0.9f, 0.9f};
        e.below = {0.35f, 0.35f, 0.35f};
        e.lights = {box(35, 50, 35, 1.6f), box(-110, 30, 40, 0.8f)};
    } else if (name == "contrast") {
        e.zenith = {0.08f, 0.08f, 0.1f};
        e.horizon = {0.05f, 0.05f, 0.06f};
        e.below = {0.02f, 0.02f, 0.02f};
        e.lights = {box(55, 40, 14, 12.0f, {1.0f, 0.96f, 0.9f}), box(-150, 35, 10, 9.0f, {0.85f, 0.92f, 1.0f})};
    } else {  // studio
        e.zenith = {0.40f, 0.42f, 0.46f};
        e.horizon = {0.44f, 0.44f, 0.44f};
        e.below = {0.18f, 0.18f, 0.18f};
        e.lights = {box(40, 45, 13, 5.5f, {1.0f, 0.98f, 0.95f}), box(-115, 25, 22, 1.2f, {0.92f, 0.95f, 1.0f}),
                    box(175, 60, 11, 4.0f)};
    }
    return e;
}

// ----- Materials (microfacet GGX + Lambert, smooth glass) -----

float ggxD(float nh, float a2) {
    const float d = nh * nh * (a2 - 1) + 1;
    return a2 / (kPi * d * d);
}
float smithG1(float nv, float a2) { return 2 * nv / (nv + std::sqrt(a2 + (1 - a2) * nv * nv)); }
V3 schlick(const V3& f0, float c) {
    const float m = std::pow(1 - std::clamp(c, 0.0f, 1.0f), 5.0f);
    return f0 + (V3(1, 1, 1) - f0) * m;
}

struct Lobes {
    V3 f0;
    float alpha2 = 0.25f, coatAlpha2 = 0.05f * 0.05f;
    float pDiffuse = 0.5f, pSpecular = 0.5f, pCoat = 0;
};

Lobes lobes(const Material& m, float nv) {
    Lobes l;
    const float r = (m.ior - 1) / (m.ior + 1), f0d = r * r;
    l.f0 = lerp(V3(f0d, f0d, f0d), m.base, m.metallic);
    const float a = std::max(0.02f, m.roughness * m.roughness);
    l.alpha2 = a * a;
    const float spec = luminance(schlick(l.f0, nv));
    const float diff = (1 - m.metallic) * luminance(m.base);
    float ps = spec / std::max(1e-4f, spec + diff);
    ps = m.metallic > 0.99f ? 1.0f : std::clamp(ps, 0.15f, 0.9f);
    l.pCoat = m.clearcoat * 0.25f;
    l.pSpecular = ps * (1 - l.pCoat);
    l.pDiffuse = (1 - ps) * (1 - l.pCoat);
    return l;
}

// f * cos(wi) and the pdf of sampling wi, for opaque materials.
V3 evalOpaque(const Material& m, const Lobes& l, const V3& n, const V3& wo, const V3& wi, float& pdf) {
    pdf = 0;
    const float nl = dot(n, wi), nv = dot(n, wo);
    if (nl <= 0 || nv <= 0) return {};
    const V3 h = normalize(wo + wi);
    const float nh = std::max(0.0f, dot(n, h)), vh = std::max(1e-4f, dot(wo, h));
    const V3 F = schlick(l.f0, vh);
    const float D = ggxD(nh, l.alpha2);
    const float G = smithG1(nv, l.alpha2) * smithG1(nl, l.alpha2);
    V3 f = F * (D * G / (4 * nv * nl));
    f += m.base * ((1 - m.metallic) / kPi * (1 - luminance(F)));
    pdf = l.pDiffuse * nl / kPi + l.pSpecular * D * nh / (4 * vh);
    if (m.clearcoat > 0) {
        const float Dc = ggxD(nh, l.coatAlpha2);
        const float Fc = 0.04f + 0.96f * std::pow(1 - vh, 5.0f);
        const float Gc = smithG1(nv, l.coatAlpha2) * smithG1(nl, l.coatAlpha2);
        f += V3(1, 1, 1) * (m.clearcoat * Fc * Dc * Gc / (4 * nv * nl));
        pdf += l.pCoat * Dc * nh / (4 * vh);
    }
    return f * nl;
}

V3 sampleGgx(const V3& n, const V3& wo, float a2, float u1, float u2) {
    const float cosT = std::sqrt((1 - u1) / (1 + (a2 - 1) * u1));
    const float sinT = std::sqrt(std::max(0.0f, 1 - cosT * cosT));
    const float phi = 2 * kPi * u2;
    V3 t, b;
    basis(n, t, b);
    const V3 h = t * (std::cos(phi) * sinT) + b * (std::sin(phi) * sinT) + n * cosT;
    return reflect(wo, h);
}

V3 sampleCosine(const V3& n, float u1, float u2) {
    const float r = std::sqrt(u1), phi = 2 * kPi * u2;
    V3 t, b;
    basis(n, t, b);
    return t * (r * std::cos(phi)) + b * (r * std::sin(phi)) + n * std::sqrt(std::max(0.0f, 1 - u1));
}

V3 sampleCone(const SoftBox& l, float u1, float u2) {
    const float cosT = 1 - u1 * (1 - l.cosMax);
    const float sinT = std::sqrt(std::max(0.0f, 1 - cosT * cosT));
    const float phi = 2 * kPi * u2;
    V3 t, b;
    basis(l.dir, t, b);
    return t * (std::cos(phi) * sinT) + b * (std::sin(phi) * sinT) + l.dir * cosT;
}

float powerHeuristic(float a, float b) { return a * a / std::max(1e-12f, a * a + b * b); }

V3 clampBright(V3 c) {  // rare very bright paths (fireflies)
    const float lum = luminance(c);
    return lum > 20 ? c * (20 / lum) : c;
}

// ----- The renderer -----

struct Pixel {
    V3 radiance;               // sum over samples that hit the model
    float model = 0;           // how many did
    float backdrop = 0;        // how many saw the backdrop
    float floor = 0;           // how many hit the floor
    float lit = 0, light = 0;  // floor: light reaching it with and without the model
};

class Renderer {
public:
    Bvh bvh;
    std::vector<Material> materials;
    Environment env;
    V3 eye, forward, right, up;
    float tanHalf = 0.3f, orthoHalf = 50;
    bool ortho = false;
    int width = 0, height = 0, bounces = 6;
    bool floorOn = true, transparent = false;
    float floorZ = 0, eps = 1e-3f, exposure = 1;
    V3 bgTop{0.94f, 0.95f, 0.97f}, bgBottom{0.80f, 0.82f, 0.86f};
    std::vector<Pixel> pixels;

    void cameraRay(float px, float py, V3& o, V3& d) const {
        const float aspect = float(width) / float(height);
        const float sx = (2 * px / width - 1) * aspect, sy = 1 - 2 * py / height;
        if (ortho) {
            o = eye + right * (sx * orthoHalf) + up * (sy * orthoHalf);
            d = forward;
        } else {
            o = eye;
            d = normalize(forward + right * (sx * tanHalf) + up * (sy * tanHalf));
        }
    }

    bool occluded(const V3& p, const V3& d) const {
        Hit h;
        return bvh.intersect(p, d, h, true);
    }

    float floorHit(const V3& o, const V3& d) const {
        if (!floorOn || o.z <= floorZ || d.z >= -1e-6f) return 1e30f;
        return (floorZ - o.z) / d.z;
    }

    // Light reaching a floor point with the model in place (lit) and without it.
    void floorLight(const V3& p, Rng& rng, float& lit, float& all) const {
        lit = all = 0;
        const V3 n(0, 0, 1);
        for (const auto& l : env.lights) {
            const V3 d = sampleCone(l, rng.uniform(), rng.uniform());
            if (d.z <= 0) continue;
            const float e = luminance(l.radiance) * d.z / l.pdf();
            all += e;
            if (!occluded(p + n * eps, d)) lit += e;
        }
        const V3 d = sampleCosine(n, rng.uniform(), rng.uniform());
        const float e = luminance(env.dome(d)) * kPi;
        all += e;
        if (!occluded(p + n * eps, d)) lit += e;
    }

    // Radiance along a camera ray that hit the model (`first`).
    V3 trace(V3 o, V3 d, Hit first, Rng& rng) const {
        V3 L, T(1, 1, 1);
        float lastPdf = 0;
        bool lastDelta = true;
        Hit hit = first;
        for (int bounce = 0;; ++bounce) {
            if (bounce > 0) {
                hit = Hit();
                bvh.intersect(o, d, hit);
                const float tf = floorHit(o, d);
                if (tf < hit.t) {
                    // The floor seen in a bounce: a light diffuse surface.
                    const V3 p = o + d * tf, n(0, 0, 1);
                    const V3 albedo(0.75f, 0.75f, 0.75f);
                    if (!env.lights.empty()) {
                        const SoftBox& l = env.lights[rng.next() % env.lights.size()];
                        const V3 wi = sampleCone(l, rng.uniform(), rng.uniform());
                        if (wi.z > 0 && !occluded(p + n * eps, wi))
                            L += clampBright(T * albedo * l.radiance * (wi.z / kPi / (l.pdf() / env.lights.size())));
                    }
                    if (bounce >= bounces) break;
                    T *= albedo;
                    o = p + n * eps;
                    d = sampleCosine(n, rng.uniform(), rng.uniform());
                    lastPdf = d.z / kPi;
                    lastDelta = false;
                    continue;
                }
                if (hit.tri == ~0u) {
                    const float w = lastDelta ? 1.0f : powerHeuristic(lastPdf, env.lightPdf(d));
                    L += clampBright(T * (env.dome(d) + env.lightRadiance(d) * w));
                    break;
                }
            }
            const Tri& tri = bvh.tris[hit.tri];
            const Material& m = materials[tri.material];
            const V3 p = o + d * hit.t;
            V3 ng = normalize(cross(tri.e1, tri.e2));
            V3 ns = normalize(tri.n0 * (1 - hit.u - hit.v) + tri.n1 * hit.u + tri.n2 * hit.v);
            if (dot(ns, ng) < 0) ns = -ns;
            const bool outside = dot(d, ng) < 0;
            const V3 wo = -d;

            // Glass: smooth reflection or refraction.
            if (m.transmission > 0 && rng.uniform() < m.transmission) {
                const V3 n = outside ? ns : -ns;
                const V3 g = outside ? ng : -ng;
                const float eta = outside ? 1 / m.ior : m.ior;
                const float c = std::clamp(dot(wo, n), 0.0f, 1.0f);
                const float k = 1 - eta * eta * (1 - c * c);
                const float r = (m.ior - 1) / (m.ior + 1), f0 = r * r;
                const float F = k < 0 ? 1.0f : f0 + (1 - f0) * std::pow(1 - c, 5.0f);
                if (rng.uniform() < F) {
                    d = reflect(wo, n);
                    o = p + g * eps;
                } else {
                    d = normalize(-wo * eta + n * (eta * c - std::sqrt(k)));
                    o = p - g * eps;
                    if (outside) T *= lerp(V3(1, 1, 1), m.base, 0.5f);  // tinted glass
                }
                lastDelta = true;
                if (bounce >= bounces + 4) break;
                continue;
            }

            if (!outside) ng = -ng;  // seen from inside a mesh: shade the near side
            const V3 n = dot(ns, ng) < 0 ? -ns : ns;
            const float nv = std::max(1e-4f, dot(n, wo));
            const Lobes lb = lobes(m, nv);

            // Next event: one soft box.
            if (!env.lights.empty()) {
                const SoftBox& l = env.lights[rng.next() % env.lights.size()];
                const V3 wi = sampleCone(l, rng.uniform(), rng.uniform());
                if (dot(wi, ng) > 0) {
                    float pdfB = 0;
                    const V3 f = evalOpaque(m, lb, n, wo, wi, pdfB);
                    if (luminance(f) > 0 && !occluded(p + ng * eps, wi)) {
                        const float pdfL = l.pdf() / env.lights.size();
                        L += clampBright(T * f * l.radiance * (powerHeuristic(pdfL, pdfB) / pdfL));
                    }
                }
            }
            if (bounce >= bounces) break;

            // Continue the path.
            const float u = rng.uniform();
            V3 wi;
            if (u < lb.pDiffuse) wi = sampleCosine(n, rng.uniform(), rng.uniform());
            else if (u < lb.pDiffuse + lb.pSpecular) wi = sampleGgx(n, wo, lb.alpha2, rng.uniform(), rng.uniform());
            else wi = sampleGgx(n, wo, lb.coatAlpha2, rng.uniform(), rng.uniform());
            if (dot(wi, ng) <= 0) break;
            float pdf = 0;
            const V3 f = evalOpaque(m, lb, n, wo, wi, pdf);
            if (pdf <= 1e-8f || luminance(f) <= 0) break;
            T *= f / pdf;
            if (bounce >= 3) {  // Russian roulette
                const float q = std::clamp(luminance(T), 0.05f, 0.95f);
                if (rng.uniform() > q) break;
                T = T / q;
            }
            o = p + ng * eps;
            d = wi;
            lastPdf = pdf;
            lastDelta = false;
        }
        return L;
    }

    void sample(int x, int y, int pass) {
        Rng rng(hash((std::uint64_t(y) * 65536 + std::uint64_t(x)) * 65536 + std::uint64_t(pass)));
        V3 o, d;
        cameraRay(x + rng.uniform(), y + rng.uniform(), o, d);
        Pixel& px = pixels[std::size_t(y) * width + x];
        Hit hit;
        bvh.intersect(o, d, hit);
        const float tf = floorHit(o, d);
        if (tf < hit.t) {
            float lit, all;
            floorLight(o + d * tf, rng, lit, all);
            px.floor += 1;
            px.lit += lit;
            px.light += all;
            return;
        }
        if (hit.tri == ~0u) {
            px.backdrop += 1;
            return;
        }
        px.radiance += trace(o, d, hit, rng);
        px.model += 1;
    }

    static float aces(float x) { return std::clamp(x * (2.51f * x + 0.03f) / (x * (2.43f * x + 0.59f) + 0.14f), 0.0f, 1.0f); }
    static float toSrgb(float x) {
        x = std::clamp(x, 0.0f, 1.0f);
        return x <= 0.0031308f ? 12.92f * x : 1.055f * std::pow(x, 1 / 2.4f) - 0.055f;
    }
    static std::uint8_t byte(float v) { return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); }

    void image(std::vector<std::uint8_t>& out) const {
        out.resize(std::size_t(width) * height * 4);
        for (int y = 0; y < height; ++y) {
            const V3 bg = lerp(bgTop, bgBottom, float(y) / std::max(1, height - 1));
            for (int x = 0; x < width; ++x) {
                const Pixel& p = pixels[std::size_t(y) * width + x];
                const float total = p.model + p.backdrop + p.floor;
                std::uint8_t* o = &out[(std::size_t(y) * width + x) * 4];
                if (total <= 0) {
                    o[0] = byte(bg.x), o[1] = byte(bg.y), o[2] = byte(bg.z), o[3] = transparent ? 0 : 255;
                    continue;
                }
                // The model in display colours (tone mapped); the backdrop and the
                // floor as they are, so a white backdrop stays white.
                V3 model;
                if (p.model > 0) {
                    const V3 c = p.radiance * (exposure / p.model);
                    model = {toSrgb(aces(c.x)), toSrgb(aces(c.y)), toSrgb(aces(c.z))};
                }
                const float shade = p.light > 0 ? std::clamp(p.lit / p.light, 0.0f, 1.0f) : 1.0f;
                const float shadow = 0.8f * (1 - shade);  // how dark the floor gets
                if (transparent) {
                    const float a = (p.model + p.floor * shadow) / total;
                    const V3 c = a > 0 ? model * (p.model / total / a) : V3();
                    o[0] = byte(c.x), o[1] = byte(c.y), o[2] = byte(c.z), o[3] = byte(a);
                    continue;
                }
                const V3 c = (model * p.model + bg * p.backdrop + bg * ((1 - shadow) * p.floor)) / total;
                o[0] = byte(c.x), o[1] = byte(c.y), o[2] = byte(c.z), o[3] = 255;
            }
        }
    }
};

V3 toV3(const double* v) { return {float(v[0]), float(v[1]), float(v[2])}; }

class PathTracer final : public IRenderer {
public:
    const char* id() const override { return "org.modeler.pathtracer"; }
    const char* displayName() const override { return "Render mode"; }

    bool render(IRenderScene& scene, IRenderTarget& target, const char* optionsJson, IReporter& rep) override {
        const std::string_view opts = optionsJson ? optionsJson : "{}";
        Renderer r;
        r.width = target.width();
        r.height = target.height();
        if (r.width <= 0 || r.height <= 0) return false;
        const int samples = std::clamp(int(jsonNumber(opts, "samples", 128)), 1, 100000);
        r.bounces = std::clamp(int(jsonNumber(opts, "bounces", 6)), 1, 32);
        r.exposure = float(std::clamp(jsonNumber(opts, "exposure", 1.0), 0.05, 20.0));
        r.floorOn = jsonBool(opts, "floor", true);
        const std::string background = jsonString(opts, "background", "gradient");
        if (background == "white") r.bgTop = r.bgBottom = {1, 1, 1};
        else if (background == "dark") r.bgTop = {0.20f, 0.21f, 0.24f}, r.bgBottom = {0.07f, 0.07f, 0.08f};
        r.transparent = background == "transparent";

        // The meshes, finely tessellated so that silhouettes stay round.
        TessellationOptions tess;
        tess.linearDeflection = jsonNumber(opts, "deflection", 0.0006);
        tess.angularDeflection = jsonNumber(opts, "angle", 0.15);
        tess.relative = true;
        V3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
        for (std::size_t b = 0; b < scene.bodyCount(); ++b) {
            if (target.cancelled()) return false;
            MeshView mv;
            if (!scene.tessellate(b, tess, &mv) || !mv.triangleCount) {
                rep.report(LogLevel::Warning, (std::string("Could not mesh body '") + scene.bodyName(b) + "'").c_str());
                continue;
            }
            const RenderMaterial rm = scene.material(b);
            Material m;
            m.base = {rm.baseColor[0], rm.baseColor[1], rm.baseColor[2]};
            m.metallic = std::clamp(rm.metallic, 0.0f, 1.0f);
            m.roughness = std::clamp(rm.roughness, 0.0f, 1.0f);
            m.transmission = std::clamp(rm.transmission, 0.0f, 1.0f);
            m.ior = std::clamp(rm.ior, 1.0f, 3.0f);
            m.clearcoat = std::clamp(rm.clearcoat, 0.0f, 1.0f);
            const auto mat = static_cast<std::uint32_t>(r.materials.size());
            r.materials.push_back(m);
            auto vert = [&](std::uint32_t i) { return V3(mv.positions[i * 3], mv.positions[i * 3 + 1], mv.positions[i * 3 + 2]); };
            auto norm = [&](std::uint32_t i) {
                return normalize(V3(mv.normals[i * 3], mv.normals[i * 3 + 1], mv.normals[i * 3 + 2]));
            };
            for (std::size_t t = 0; t < mv.triangleCount; ++t) {
                const std::uint32_t a = mv.indices[t * 3], b2 = mv.indices[t * 3 + 1], c = mv.indices[t * 3 + 2];
                if (a >= mv.vertexCount || b2 >= mv.vertexCount || c >= mv.vertexCount) continue;
                Tri tri;
                tri.v0 = vert(a);
                tri.e1 = vert(b2) - tri.v0;
                tri.e2 = vert(c) - tri.v0;
                const V3 cr = cross(tri.e1, tri.e2);
                if (length(cr) < 1e-14f) continue;
                const V3 ng = normalize(cr);
                tri.n0 = mv.normals ? norm(a) : ng;
                tri.n1 = mv.normals ? norm(b2) : ng;
                tri.n2 = mv.normals ? norm(c) : ng;
                tri.material = mat;
                lo = vmin(lo, vmin(tri.v0, vmin(tri.v0 + tri.e1, tri.v0 + tri.e2)));
                hi = vmax(hi, vmax(tri.v0, vmax(tri.v0 + tri.e1, tri.v0 + tri.e2)));
                r.bvh.tris.push_back(tri);
            }
        }
        if (r.bvh.tris.empty()) {
            rep.report(LogLevel::Error, "Nothing to render: no visible bodies");
            return false;
        }
        r.bvh.build();
        const float size = length(hi - lo);
        r.eps = std::max(1e-5f, size * 2e-5f);
        r.floorZ = lo.z;

        const RenderCamera cam = scene.camera();
        r.eye = toV3(cam.eye);
        r.forward = normalize(toV3(cam.target) - r.eye);
        r.right = normalize(cross(r.forward, toV3(cam.up)));
        r.up = cross(r.right, r.forward);
        r.ortho = cam.orthographic;
        r.tanHalf = float(std::tan(std::clamp(cam.fovY, 0.01, 3.0) / 2));
        r.orthoHalf = float(cam.orthoHeight / 2);
        if (r.ortho) r.eye = r.eye - r.forward * (size * 4);  // in front of everything
        r.env = makeEnvironment(jsonString(opts, "environment", "studio"), r.forward);
        r.pixels.assign(std::size_t(r.width) * r.height, Pixel{});

        int threads = int(jsonNumber(opts, "threads", 0));
        if (threads <= 0) threads = std::max(1, int(std::thread::hardware_concurrency()) - 1);
        std::vector<std::uint8_t> rgba;
        auto lastPresent = std::chrono::steady_clock::now() - std::chrono::seconds(10);
        for (int pass = 0; pass < samples; ++pass) {
            std::atomic<int> nextRow{0};
            auto work = [&] {
                for (int y; (y = nextRow.fetch_add(1)) < r.height;) {
                    if (target.cancelled()) return;
                    for (int x = 0; x < r.width; ++x) r.sample(x, y, pass);
                }
            };
            std::vector<std::thread> pool;
            for (int i = 1; i < threads; ++i) pool.emplace_back(work);
            work();
            for (auto& t : pool) t.join();
            if (target.cancelled()) {
                r.image(rgba);
                target.present(rgba.data(), pass, samples);
                return false;
            }
            const auto now = std::chrono::steady_clock::now();
            if (pass + 1 == samples || pass < 4 || now - lastPresent > std::chrono::milliseconds(400)) {
                r.image(rgba);
                target.present(rgba.data(), pass + 1, samples);
                lastPresent = now;
            }
        }
        return true;
    }
};

PathTracer g_renderer;

bool initialize(IPluginHost* host) { return host->sdkVersion() >= 3 && host->registerRenderer(&g_renderer); }
void shutdown() {}

const PluginInfo g_info{
    kSdkVersion, "org.modeler.render", "Render", "1.0.0", "MIT", &initialize, &shutdown,
    "Render mode: photo-like pictures of the model in the view, computed on the graphics card, with physically "
    "based materials (plastic, metal, ceramic, glass), studio lighting and soft shadows. Switched off, the Render "
    "command disappears.",
};

}  // namespace

MODELER_PLUGIN_EXPORT const PluginInfo* modeler_plugin_entry(std::uint32_t hostSdkVersion) {
    return hostSdkVersion >= 3 ? &g_info : nullptr;
}
