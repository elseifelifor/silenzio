#include "Preview3D.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace p3d {
namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kNearPlane = 0.05f;
constexpr int   kSuperSample = 2; // 2x supersampling + box downsample

// ------------------------------------------------------------------ math

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

inline Vec3 vec(float x, float y, float z) { return Vec3{ x, y, z }; }
inline Vec3 operator+(const Vec3& a, const Vec3& b) { return vec(a.x + b.x, a.y + b.y, a.z + b.z); }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return vec(a.x - b.x, a.y - b.y, a.z - b.z); }
inline Vec3 operator*(const Vec3& a, float s) { return vec(a.x * s, a.y * s, a.z * s); }
inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(const Vec3& a) { return std::sqrt(dot(a, a)); }
inline Vec3 cross(const Vec3& a, const Vec3& b)
{
    return vec(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
inline Vec3 normalize(const Vec3& a)
{
    const float l = length(a);
    return l > 1e-8f ? a * (1.0f / l) : Vec3{};
}

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

struct Color {
    float r = 1.0f, g = 1.0f, b = 1.0f;
};

// ------------------------------------------------------------------ mesh

struct Vertex {
    Vec3 p;
    Vec3 n;
    Color c;
};

struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
};

void addQuad(Mesh& m, std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d)
{
    m.indices.push_back(a);
    m.indices.push_back(b);
    m.indices.push_back(c);
    m.indices.push_back(a);
    m.indices.push_back(c);
    m.indices.push_back(d);
}

void addSphere(Mesh& m, const Vec3& center, float radius, const Color& color, int rings = 14, int segments = 20)
{
    const std::uint32_t base = static_cast<std::uint32_t>(m.vertices.size());
    for (int i = 0; i <= rings; ++i) {
        const float phi = kPi * static_cast<float>(i) / static_cast<float>(rings);
        const float sy = std::cos(phi);
        const float sr = std::sin(phi);
        for (int j = 0; j <= segments; ++j) {
            const float theta = 2.0f * kPi * static_cast<float>(j) / static_cast<float>(segments);
            const Vec3 n = vec(sr * std::cos(theta), sy, sr * std::sin(theta));
            m.vertices.push_back(Vertex{ center + n * radius, n, color });
        }
    }
    const std::uint32_t stride = static_cast<std::uint32_t>(segments + 1);
    for (int i = 0; i < rings; ++i) {
        for (int j = 0; j < segments; ++j) {
            const std::uint32_t a = base + static_cast<std::uint32_t>(i) * stride + static_cast<std::uint32_t>(j);
            const std::uint32_t b = a + 1;
            const std::uint32_t c = a + stride;
            const std::uint32_t d = c + 1;
            addQuad(m, a, b, d, c);
        }
    }
}

void addBox(Mesh& m, const Vec3& c, const Vec3& h, const Color& color)
{
    const Vec3 p[8] = {
        vec(c.x - h.x, c.y - h.y, c.z - h.z), vec(c.x + h.x, c.y - h.y, c.z - h.z),
        vec(c.x + h.x, c.y + h.y, c.z - h.z), vec(c.x - h.x, c.y + h.y, c.z - h.z),
        vec(c.x - h.x, c.y - h.y, c.z + h.z), vec(c.x + h.x, c.y - h.y, c.z + h.z),
        vec(c.x + h.x, c.y + h.y, c.z + h.z), vec(c.x - h.x, c.y + h.y, c.z + h.z)
    };
    struct Face { int a, b, c, d; Vec3 n; };
    const Face faces[6] = {
        { 0, 1, 2, 3, vec(0, 0, -1) }, { 5, 4, 7, 6, vec(0, 0, 1) },
        { 4, 0, 3, 7, vec(-1, 0, 0) }, { 1, 5, 6, 2, vec(1, 0, 0) },
        { 3, 2, 6, 7, vec(0, 1, 0) },  { 4, 5, 1, 0, vec(0, -1, 0) }
    };
    for (const Face& f : faces) {
        const std::uint32_t base = static_cast<std::uint32_t>(m.vertices.size());
        m.vertices.push_back(Vertex{ p[f.a], f.n, color });
        m.vertices.push_back(Vertex{ p[f.b], f.n, color });
        m.vertices.push_back(Vertex{ p[f.c], f.n, color });
        m.vertices.push_back(Vertex{ p[f.d], f.n, color });
        addQuad(m, base, base + 1, base + 2, base + 3);
    }
}

void addLimb(Mesh& m, const Vec3& a, const Vec3& b, float radiusA, float radiusB,
             const Color& color, int segments = 16)
{
    const float len = length(b - a);
    if (len < 1e-4f) return;

    const Vec3 axis = (b - a) * (1.0f / len);
    const Vec3 helper = (std::fabs(axis.y) > 0.9f) ? vec(1.0f, 0.0f, 0.0f) : vec(0.0f, 1.0f, 0.0f);
    const Vec3 u = normalize(cross(axis, helper));
    const Vec3 w = cross(axis, u);
    const float slope = (radiusA - radiusB) / len;

    const std::uint32_t base = static_cast<std::uint32_t>(m.vertices.size());
    for (int j = 0; j <= segments; ++j) {
        const float t = 2.0f * kPi * static_cast<float>(j) / static_cast<float>(segments);
        const Vec3 dir = u * std::cos(t) + w * std::sin(t);
        const Vec3 n = normalize(dir + axis * slope);
        m.vertices.push_back(Vertex{ a + dir * radiusA, n, color });
        m.vertices.push_back(Vertex{ b + dir * radiusB, n, color });
    }
    for (int j = 0; j < segments; ++j) {
        const std::uint32_t a0 = base + static_cast<std::uint32_t>(j) * 2;
        addQuad(m, a0, a0 + 2, a0 + 3, a0 + 1);
    }
}

// ------------------------------------------------------------------ rig

struct Rig {
    Vec3 pelvis, spine, chest, neck, head;
    Vec3 shoulderL, elbowL, handL;
    Vec3 shoulderR, elbowR, handR;
    Vec3 hipL, kneeL, footL;
    Vec3 hipR, kneeR, footR;
};

Rig makeRig()
{
    Rig r{};
    r.pelvis = vec(0.00f, 0.98f, 0.00f);
    r.spine  = vec(0.00f, 1.15f, 0.00f);
    r.chest  = vec(0.00f, 1.34f, 0.00f);
    r.neck   = vec(0.00f, 1.46f, 0.00f);
    r.head   = vec(0.00f, 1.60f, 0.00f);

    r.shoulderL = vec( 0.19f, 1.38f, 0.00f);
    r.elbowL    = vec( 0.40f, 1.16f, 0.02f);
    r.handL     = vec( 0.50f, 0.94f, 0.06f);

    r.shoulderR = vec(-0.19f, 1.38f, 0.00f);
    r.elbowR    = vec(-0.40f, 1.16f, 0.02f);
    r.handR     = vec(-0.50f, 0.94f, 0.06f);

    r.hipL  = vec( 0.10f, 0.95f, 0.00f);
    r.kneeL = vec( 0.12f, 0.55f, 0.02f);
    r.footL = vec( 0.12f, 0.11f, 0.05f);

    r.hipR  = vec(-0.10f, 0.95f, 0.00f);
    r.kneeR = vec(-0.12f, 0.55f, 0.02f);
    r.footR = vec(-0.12f, 0.11f, 0.05f);
    return r;
}

// ------------------------------------------------------------------ camera

struct Basis {
    Vec3 pos, right, up, fwd;
    float focal = 1.0f;
    int width = 0, height = 0;
};

Basis makeBasis(const Vec3& target, float yaw, float pitch, float dist, int width, int height)
{
    Basis b{};
    const Vec3 offset = vec(std::cos(pitch) * std::sin(yaw), std::sin(pitch),
                            std::cos(pitch) * std::cos(yaw)) * dist;
    b.pos = target + offset;
    b.fwd = normalize(target - b.pos);
    b.right = normalize(cross(b.fwd, vec(0.0f, 1.0f, 0.0f)));
    b.up = cross(b.right, b.fwd);
    const float fov = 34.0f * kPi / 180.0f;
    b.focal = 0.5f * static_cast<float>(height) / std::tan(fov * 0.5f);
    b.width = width;
    b.height = height;
    return b;
}

inline Vec3 toView(const Basis& b, const Vec3& p)
{
    const Vec3 d = p - b.pos;
    return vec(dot(d, b.right), dot(d, b.up), dot(d, b.fwd));
}

inline Vec3 normalToView(const Basis& b, const Vec3& n)
{
    return vec(dot(n, b.right), dot(n, b.up), dot(n, b.fwd));
}

// ------------------------------------------------------------------ pixels

inline void blendPixel(std::vector<std::uint8_t>& color, int w, int h, int x, int y,
                       const Color& c, float a)
{
    if (a <= 0.0f || x < 0 || y < 0 || x >= w || y >= h) return;
    const std::size_t i = (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) +
                           static_cast<std::size_t>(x)) * 4u;
    const float ia = 1.0f - a;
    color[i + 0] = static_cast<std::uint8_t>(clampf(color[i + 0] * ia + c.r * 255.0f * a, 0.0f, 255.0f));
    color[i + 1] = static_cast<std::uint8_t>(clampf(color[i + 1] * ia + c.g * 255.0f * a, 0.0f, 255.0f));
    color[i + 2] = static_cast<std::uint8_t>(clampf(color[i + 2] * ia + c.b * 255.0f * a, 0.0f, 255.0f));
    color[i + 3] = static_cast<std::uint8_t>(clampf(color[i + 3] * ia + 255.0f * a, 0.0f, 255.0f));
}

void drawLine(std::vector<std::uint8_t>& color, std::vector<float>& depth, int w, int h,
              const Basis& b, const Vec3& worldA, const Vec3& worldB,
              const Color& col, float alpha, float thickness, float bias, bool writeDepth)
{
    Vec3 a = toView(b, worldA);
    Vec3 c = toView(b, worldB);

    if (a.z < kNearPlane && c.z < kNearPlane) return;
    if (a.z < kNearPlane) { const float t = (kNearPlane - a.z) / (c.z - a.z); a = a + (c - a) * t; a.z = kNearPlane; }
    else if (c.z < kNearPlane) { const float t = (kNearPlane - c.z) / (a.z - c.z); c = c + (a - c) * t; c.z = kNearPlane; }

    const float izA = 1.0f / a.z;
    const float izC = 1.0f / c.z;
    const float x0 = 0.5f * b.width + b.focal * a.x * izA;
    const float y0 = 0.5f * b.height - b.focal * a.y * izA;
    const float x1 = 0.5f * b.width + b.focal * c.x * izC;
    const float y1 = 0.5f * b.height - b.focal * c.y * izC;

    const float steps = std::max(std::fabs(x1 - x0), std::fabs(y1 - y0));
    const int n = static_cast<int>(std::min(4000.0f, steps));
    const int radius = std::max(0, static_cast<int>(thickness * 0.5f));

    for (int i = 0; i <= n; ++i) {
        const float t = (n > 0) ? static_cast<float>(i) / static_cast<float>(n) : 0.0f;
        const float px = x0 + (x1 - x0) * t;
        const float py = y0 + (y1 - y0) * t;
        const float iz = izA + (izC - izA) * t;

        for (int oy = -radius; oy <= radius; ++oy) {
            for (int ox = -radius; ox <= radius; ++ox) {
                const int x = static_cast<int>(px) + ox;
                const int y = static_cast<int>(py) + oy;
                if (x < 0 || y < 0 || x >= w || y >= h) continue;
                const std::size_t idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(w) +
                                        static_cast<std::size_t>(x);
                if (iz * bias < depth[idx]) continue;
                if (writeDepth) depth[idx] = std::max(depth[idx], iz);
                blendPixel(color, w, h, x, y, col, alpha);
            }
        }
    }
}

struct ProjVert {
    float x = 0.0f, y = 0.0f, iz = 0.0f;
    Vec3 n;
    Color c;
};

struct ViewVert {
    Vec3 p;
    Vec3 n;
    Color c;
};

void rasterTriangle(std::vector<std::uint8_t>& color, std::vector<float>& depth, int w, int h,
                    const Basis& b, const ViewVert& v0, const ViewVert& v1, const ViewVert& v2,
                    const Vec3& lightA, const Vec3& lightB)
{
    ProjVert p[3];
    const ViewVert* src[3] = { &v0, &v1, &v2 };
    for (int i = 0; i < 3; ++i) {
        const float iz = 1.0f / std::max(src[i]->p.z, 1e-4f);
        p[i].x = 0.5f * b.width + b.focal * src[i]->p.x * iz;
        p[i].y = 0.5f * b.height - b.focal * src[i]->p.y * iz;
        p[i].iz = iz;
        p[i].n = src[i]->n;
        p[i].c = src[i]->c;
    }

    const float area = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[2].x - p[0].x) * (p[1].y - p[0].y);
    if (std::fabs(area) < 1e-6f) return;

    int minX = static_cast<int>(std::floor(std::min(std::min(p[0].x, p[1].x), p[2].x)));
    int maxX = static_cast<int>(std::ceil(std::max(std::max(p[0].x, p[1].x), p[2].x)));
    int minY = static_cast<int>(std::floor(std::min(std::min(p[0].y, p[1].y), p[2].y)));
    int maxY = static_cast<int>(std::ceil(std::max(std::max(p[0].y, p[1].y), p[2].y)));
    minX = std::max(minX, 0); minY = std::max(minY, 0);
    maxX = std::min(maxX, w - 1); maxY = std::min(maxY, h - 1);

    const float invArea = 1.0f / area;

    for (int y = minY; y <= maxY; ++y) {
        const float py = static_cast<float>(y) + 0.5f;
        for (int x = minX; x <= maxX; ++x) {
            const float px = static_cast<float>(x) + 0.5f;

            const float w0 = ((p[1].x - px) * (p[2].y - py) - (p[2].x - px) * (p[1].y - py)) * invArea;
            const float w1 = ((p[2].x - px) * (p[0].y - py) - (p[0].x - px) * (p[2].y - py)) * invArea;
            const float w2 = 1.0f - w0 - w1;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;

            const float iz = w0 * p[0].iz + w1 * p[1].iz + w2 * p[2].iz;
            if (iz <= 0.0f) continue;

            const std::size_t idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(w) +
                                    static_cast<std::size_t>(x);
            if (iz <= depth[idx]) continue;

            const float a0 = w0 * p[0].iz, a1 = w1 * p[1].iz, a2 = w2 * p[2].iz;
            const float asum = a0 + a1 + a2;
            if (asum <= 1e-8f) continue;

            Vec3 nrm = normalize(p[0].n * a0 + p[1].n * a1 + p[2].n * a2);
            // View space: +z points away from the camera, so a camera-facing
            // surface normal has negative z. Flip inward/back-facing normals to
            // shade both sides of thin/open meshes consistently.
            if (nrm.z > 0.0f) nrm = nrm * -1.0f;
            const Color base{ (p[0].c.r * a0 + p[1].c.r * a1 + p[2].c.r * a2) / asum,
                              (p[0].c.g * a0 + p[1].c.g * a1 + p[2].c.g * a2) / asum,
                              (p[0].c.b * a0 + p[1].c.b * a1 + p[2].c.b * a2) / asum };

            const float d1 = std::max(0.0f, dot(nrm, lightA));
            const float d2 = std::max(0.0f, dot(nrm, lightB));
            const float sky = 0.12f * (0.5f + 0.5f * nrm.y);
            float facing = clampf(-nrm.z, 0.0f, 1.0f);
            const float invF = 1.0f - facing;
            const float rim = invF * invF * invF * 0.45f;
            const Vec3 viewDir = vec(0.0f, 0.0f, -1.0f); // fragment -> camera
            const Vec3 halfV = normalize(lightA + viewDir);
            const float sd = std::max(0.0f, dot(nrm, halfV));
            const float s2 = sd * sd;
            const float s4 = s2 * s2;
            const float s8 = s4 * s4;
            const float s16 = s8 * s8;
            const float spec = s16 * s8 * s4 * 0.34f;
            const float lit = 0.22f + 1.00f * d1 + 0.32f * d2 + sky;

            const float r = base.r * lit + rim * 0.16f + spec;
            const float g = base.g * lit + rim * 0.15f + spec;
            const float bb = base.b * lit + rim * 0.14f + spec;

            depth[idx] = iz;
            color[idx * 4 + 0] = static_cast<std::uint8_t>(clampf(r, 0.0f, 1.0f) * 255.0f + 0.5f);
            color[idx * 4 + 1] = static_cast<std::uint8_t>(clampf(g, 0.0f, 1.0f) * 255.0f + 0.5f);
            color[idx * 4 + 2] = static_cast<std::uint8_t>(clampf(bb, 0.0f, 1.0f) * 255.0f + 0.5f);
            color[idx * 4 + 3] = 255;
        }
    }
}

void emitTriangle(std::vector<std::uint8_t>& color, std::vector<float>& depth, int w, int h,
                  const Basis& b, const ViewVert& a, const ViewVert& c, const ViewVert& d,
                  const Vec3& lightA, const Vec3& lightB)
{
    const ViewVert in[3] = { a, c, d };
    ViewVert poly[4];
    int count = 0;

    for (int i = 0; i < 3; ++i) {
        const ViewVert& cur = in[i];
        const ViewVert& nxt = in[(i + 1) % 3];
        const bool curIn = cur.p.z >= kNearPlane;
        const bool nxtIn = nxt.p.z >= kNearPlane;

        if (curIn) poly[count++] = cur;

        if (curIn != nxtIn) {
            const float t = (kNearPlane - cur.p.z) / (nxt.p.z - cur.p.z);
            ViewVert m;
            m.p = cur.p + (nxt.p - cur.p) * t;
            m.p.z = kNearPlane;
            m.n = normalize(cur.n + (nxt.n - cur.n) * t);
            m.c = Color{ cur.c.r + (nxt.c.r - cur.c.r) * t,
                         cur.c.g + (nxt.c.g - cur.c.g) * t,
                         cur.c.b + (nxt.c.b - cur.c.b) * t };
            poly[count++] = m;
        }
    }

    for (int i = 1; i + 1 < count; ++i)
        rasterTriangle(color, depth, w, h, b, poly[0], poly[i], poly[i + 1], lightA, lightB);
}

// ------------------------------------------------------------------ shared geometry

struct ObjGeometry {
    Mesh mesh;
    std::vector<std::uint32_t> sourceIndex;
    std::vector<Color> colors;
};

bool loadObjGeometry(const char* path, ObjGeometry& out)
{
    if (!path || !*path) return false;
    std::ifstream file(path);
    if (!file) return false;

    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<Color> colors;
    std::vector<std::uint32_t> sourceIndex;
    Mesh loaded;
    const Color modelColor{ 0.68f, 0.66f, 0.62f };
    std::string line;

    struct ObjRef { int position = -1; int normal = -1; };
    auto resolveIndex = [](int index, std::size_t count) -> int {
        if (index > 0) return index - 1;
        if (index < 0) return static_cast<int>(count) + index;
        return -1;
    };
    auto parseRef = [&](const std::string& token) -> ObjRef {
        ObjRef ref;
        const std::size_t slash1 = token.find('/');
        const std::string v = token.substr(0, slash1);
        if (!v.empty()) {
            try { ref.position = resolveIndex(std::stoi(v), positions.size()); }
            catch (...) { ref.position = -1; }
        }
        if (slash1 != std::string::npos) {
            const std::size_t slash2 = token.find('/', slash1 + 1);
            if (slash2 != std::string::npos && slash2 + 1 < token.size()) {
                try { ref.normal = resolveIndex(std::stoi(token.substr(slash2 + 1)), normals.size()); }
                catch (...) { ref.normal = -1; }
            }
        }
        if (ref.position < 0 || static_cast<std::size_t>(ref.position) >= positions.size()) ref.position = -1;
        if (ref.normal < 0 || static_cast<std::size_t>(ref.normal) >= normals.size()) ref.normal = -1;
        return ref;
    };

    while (std::getline(file, line)) {
        std::istringstream row(line);
        std::string kind;
        row >> kind;
        if (kind == "v") {
            Vec3 p;
            if (row >> p.x >> p.y >> p.z) {
                positions.push_back(p);
                // Vertex colors (r g b 0..1) are written by the extracted CS2
                // model converter; plain OBJ vertices keep the default gray.
                Color c = modelColor;
                float r = 0.f, g = 0.f, b = 0.f;
                std::string extra;
                const std::streampos save = row.tellg();
                if (row >> r >> g >> b) {
                    c = Color{ clampf(r, 0.f, 1.f), clampf(g, 0.f, 1.f), clampf(b, 0.f, 1.f) };
                } else {
                    row.clear();
                    row.seekg(save);
                }
                colors.push_back(c);
            }
        } else if (kind == "vn") {
            Vec3 n;
            if (row >> n.x >> n.y >> n.z) normals.push_back(normalize(n));
        } else if (kind == "f") {
            std::vector<ObjRef> face;
            std::string token;
            while (row >> token) {
                if (!token.empty() && token[0] == '#') break;
                face.push_back(parseRef(token));
            }
            if (face.size() < 3) continue;
            for (std::size_t i = 1; i + 1 < face.size(); ++i) {
                const ObjRef refs[3] = { face[0], face[i], face[i + 1] };
                if (refs[0].position < 0 || refs[1].position < 0 || refs[2].position < 0) continue;
                const Vec3 a = positions[static_cast<std::size_t>(refs[0].position)];
                const Vec3 b = positions[static_cast<std::size_t>(refs[1].position)];
                const Vec3 c = positions[static_cast<std::size_t>(refs[2].position)];
                const Vec3 faceNormal = normalize(cross(b - a, c - a));
                const Vec3 triPos[3] = { a, b, c };
                for (int k = 0; k < 3; ++k) {
                    const Vec3 n = refs[k].normal >= 0 ? normals[static_cast<std::size_t>(refs[k].normal)] : faceNormal;
                    const Color c = (static_cast<std::size_t>(refs[k].position) < colors.size())
                                        ? colors[static_cast<std::size_t>(refs[k].position)]
                                        : modelColor;
                    loaded.vertices.push_back(Vertex{ triPos[k], n, c });
                    loaded.indices.push_back(static_cast<std::uint32_t>(loaded.vertices.size() - 1));
                    sourceIndex.push_back(static_cast<std::uint32_t>(refs[k].position));
                }
            }
        }
    }
    if (loaded.vertices.empty()) return false;

    Vec3 lo = loaded.vertices.front().p, hi = lo;
    for (const Vertex& v : loaded.vertices) {
        lo.x = std::min(lo.x, v.p.x); lo.y = std::min(lo.y, v.p.y); lo.z = std::min(lo.z, v.p.z);
        hi.x = std::max(hi.x, v.p.x); hi.y = std::max(hi.y, v.p.y); hi.z = std::max(hi.z, v.p.z);
    }
    const float sourceHeight = hi.y - lo.y;
    if (sourceHeight < 1e-5f) return false;
    const float scale = 1.72f / sourceHeight;
    const Vec3 center = vec((lo.x + hi.x) * 0.5f, lo.y, (lo.z + hi.z) * 0.5f);
    for (Vertex& v : loaded.vertices) {
        v.p = (v.p - center) * scale;
        v.p.y += 0.04f;
        v.n = normalize(v.n);
    }

    out.mesh = std::move(loaded);
    out.sourceIndex = std::move(sourceIndex);
    out.colors = std::move(colors);
    return true;
}

// Builds the procedural humanoid mesh around an arbitrary rig pose so the
// same primitives can be reused for static and animated mannequins.
void addHumanoidRigMesh(Mesh& mesh, const Rig& rig, const Color& suit, const Color& suitLight,
                        const Color& accent, const Color& skin, const Color& boot, int variant)
{
    addSphere(mesh, rig.pelvis, 0.155f, suit);
    addLimb(mesh, rig.pelvis, rig.spine, 0.150f, 0.165f, suit);
    addLimb(mesh, rig.spine, rig.chest, 0.165f, 0.185f, suit);
    addSphere(mesh, rig.chest, 0.183f, suitLight);
    addSphere(mesh, rig.spine, 0.160f, suit);

    // Tactical vest / team accent panel (follows the chest joint).
    addBox(mesh, rig.chest + vec(0.0f, -0.06f, 0.155f), vec(0.145f, 0.155f, 0.05f), accent);
    addBox(mesh, rig.chest + vec(0.0f, -0.06f, -0.155f), vec(0.145f, 0.155f, 0.05f), suitLight);
    // collar accent
    addLimb(mesh, rig.chest + vec(0.0f, 0.02f, 0.0f), rig.neck, 0.088f, 0.062f, accent);

    // neck + head + agent variant headwear
    addLimb(mesh, rig.neck, rig.head - vec(0.0f, 0.07f, 0.0f), 0.058f, 0.052f, skin);
    addSphere(mesh, rig.head, 0.122f, skin);
    if ((variant % 3) == 0) {
        addSphere(mesh, rig.head + vec(0.0f, 0.055f, 0.0f), 0.128f, accent); // helmet/cap
        addBox(mesh, rig.head + vec(0.0f, 0.055f, 0.13f), vec(0.105f, 0.012f, 0.06f), accent);
    } else if ((variant % 3) == 1) {
        addSphere(mesh, rig.head + vec(0.0f, 0.045f, -0.02f), 0.126f, boot); // balaclava/hood
    } else {
        addBox(mesh, rig.head + vec(0.0f, 0.09f, 0.0f), vec(0.095f, 0.035f, 0.11f), accent);
    }

    // arms
    addSphere(mesh, rig.shoulderL, 0.075f, suitLight);
    addLimb(mesh, rig.shoulderL, rig.elbowL, 0.058f, 0.047f, suitLight);
    addSphere(mesh, rig.elbowL, 0.050f, suitLight);
    addLimb(mesh, rig.elbowL, rig.handL, 0.047f, 0.040f, suitLight);
    addSphere(mesh, rig.handL, 0.055f, accent); // gloves

    addSphere(mesh, rig.shoulderR, 0.075f, suitLight);
    addLimb(mesh, rig.shoulderR, rig.elbowR, 0.058f, 0.047f, suitLight);
    addSphere(mesh, rig.elbowR, 0.050f, suitLight);
    addLimb(mesh, rig.elbowR, rig.handR, 0.047f, 0.040f, suitLight);
    addSphere(mesh, rig.handR, 0.055f, accent);

    // legs
    addSphere(mesh, rig.hipL, 0.088f, suit);
    addLimb(mesh, rig.hipL, rig.kneeL, 0.080f, 0.062f, suit);
    addSphere(mesh, rig.kneeL, 0.064f, boot);
    addLimb(mesh, rig.kneeL, rig.footL, 0.062f, 0.050f, suit);
    addSphere(mesh, rig.footL, 0.060f, boot);
    addLimb(mesh, rig.footL, rig.footL + vec(0.0f, -0.02f, 0.13f), 0.058f, 0.050f, boot);

    addSphere(mesh, rig.hipR, 0.088f, suit);
    addLimb(mesh, rig.hipR, rig.kneeR, 0.080f, 0.062f, suit);
    addSphere(mesh, rig.kneeR, 0.064f, boot);
    addLimb(mesh, rig.kneeR, rig.footR, 0.062f, 0.050f, suit);
    addSphere(mesh, rig.footR, 0.060f, boot);
    addLimb(mesh, rig.footR, rig.footR + vec(0.0f, -0.02f, 0.13f), 0.058f, 0.050f, boot);
}

std::vector<Vec3> rigJoints(const Rig& rig)
{
    return {
        rig.pelvis, rig.spine, rig.chest, rig.neck, rig.head,
        rig.shoulderL, rig.elbowL, rig.handL,
        rig.shoulderR, rig.elbowR, rig.handR,
        rig.hipL, rig.kneeL, rig.footL,
        rig.hipR, rig.kneeR, rig.footR
    };
}

const std::vector<std::pair<int, int>>& rigBones()
{
    static const std::vector<std::pair<int, int>> bones = {
        { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 4 },
        { 2, 5 }, { 5, 6 }, { 6, 7 },
        { 2, 8 }, { 8, 9 }, { 9, 10 },
        { 0, 11 }, { 11, 12 }, { 12, 13 },
        { 0, 14 }, { 14, 15 }, { 15, 16 }
    };
    return bones;
}

// ------------------------------------------------------------------ stage poses

inline Vec3 rotateAboutX(const Vec3& p, const Vec3& pivot, float angle)
{
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    const Vec3 d = p - pivot;
    return pivot + vec(d.x, d.y * c - d.z * s, d.y * s + d.z * c);
}

inline float smoothStep01(float u)
{
    u = clampf(u, 0.0f, 1.0f);
    return u * u * (3.0f - 2.0f * u);
}

// Returns the rig transformed for the given pose. Angles are about the world X
// axis; a negative angle swings a hanging limb forward (+Z).
Rig poseRig(const Rig& base, StagePose pose, float t)
{
    if (pose == StagePose::Idle) return base;

    Rig r = base;

    auto transformUpper = [&](float lean, float bob) {
        auto apply = [&](Vec3& p) {
            p = rotateAboutX(p, base.pelvis, lean) + vec(0.0f, bob, 0.0f);
        };
        apply(r.spine);
        apply(r.chest);
        apply(r.neck);
        apply(r.head);
        apply(r.shoulderL);
        apply(r.elbowL);
        apply(r.handL);
        apply(r.shoulderR);
        apply(r.elbowR);
        apply(r.handR);
    };
    auto poseArm = [&](const Vec3& shoulder, Vec3& elbow, Vec3& hand,
                       float shoulderAngle, float elbowBend) {
        elbow = rotateAboutX(elbow, shoulder, shoulderAngle);
        hand = rotateAboutX(hand, shoulder, shoulderAngle);
        hand = rotateAboutX(hand, elbow, elbowBend);
    };

    if (pose == StagePose::Step) {
        // Walking in place: one full left+right cycle per second, alternating
        // leg lifts with opposite arm swing and a small torso bob.
        const float phase = 2.0f * kPi * t;
        const float s = std::sin(phase);
        const float liftL = std::max(0.0f, s);
        const float liftR = std::max(0.0f, -s);

        auto poseLeg = [&](const Vec3& hip, Vec3& knee, Vec3& foot,
                           float lift, float otherLift) {
            const float hipAngle = -(0.55f * lift - 0.18f * otherLift);
            knee = rotateAboutX(knee, hip, hipAngle);
            foot = rotateAboutX(foot, hip, hipAngle);
            foot = rotateAboutX(foot, knee, 0.95f * lift + 0.10f * otherLift);
        };
        poseLeg(r.hipL, r.kneeL, r.footL, liftL, liftR);
        poseLeg(r.hipR, r.kneeR, r.footR, liftR, liftL);

        const float bob = -0.020f * (0.5f + 0.5f * std::fabs(s));
        transformUpper(0.07f + 0.03f * std::fabs(s), bob);
        poseArm(r.shoulderL, r.elbowL, r.handL, 0.45f * s, -0.32f);
        poseArm(r.shoulderR, r.elbowR, r.handR, -0.45f * s, -0.32f);
        return r;
    }

    if (pose != StagePose::Throw) return base;

    // Throw progress: 0..0.35 wind-up, 0.35..0.55 forward snap,
    // 0.55..1 follow-through. The right arm throws.
    const float p = clampf(t, 0.0f, 1.0f);
    float lean = 0.0f;
    float armR = 0.0f, elbowR = 0.0f;
    float armL = 0.0f, elbowL = 0.0f;
    if (p <= 0.35f) {
        const float u = smoothStep01(p / 0.35f);
        lean = -0.28f * u;
        armR = 2.35f * u;
        elbowR = -1.15f * u;
        armL = -0.95f * u;
        elbowL = -0.55f * u;
    } else if (p <= 0.55f) {
        const float u = smoothStep01((p - 0.35f) / 0.20f);
        lean = -0.28f + 0.60f * u;
        armR = 2.35f - 4.30f * u;
        elbowR = -1.15f + 1.00f * u;
        armL = -0.95f + 1.40f * u;
        elbowL = -0.55f + 0.30f * u;
    } else {
        const float u = smoothStep01((p - 0.55f) / 0.45f);
        lean = 0.32f - 0.22f * u;
        armR = -1.95f + 1.40f * u;
        elbowR = -0.15f - 0.20f * u;
        armL = 0.45f - 0.30f * u;
        elbowL = -0.25f - 0.05f * u;
    }
    transformUpper(lean, 0.0f);
    poseArm(r.shoulderR, r.elbowR, r.handR, armR, elbowR);
    poseArm(r.shoulderL, r.elbowL, r.handL, armL, elbowL);
    return r;
}

// ------------------------------------------------------------------ obj rigid pose

inline Vec3 rotateAboutY(const Vec3& p, const Vec3& pivot, float angle)
{
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    const Vec3 d = p - pivot;
    return pivot + vec(d.x * c + d.z * s, d.y, -d.x * s + d.z * c);
}

inline Vec3 rotateAboutZ(const Vec3& p, const Vec3& pivot, float angle)
{
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    const Vec3 d = p - pivot;
    return pivot + vec(d.x * c - d.y * s, d.x * s + d.y * c, d.z);
}

// An external OBJ cannot bend its limbs, so Step and Throw are applied as a
// rigid whole-body motion around the pelvis: sway/bob for walking and a
// wind-up -> snap -> follow-through lean and twist for the throw.
void objPoseAngles(StagePose pose, float t, float& rx, float& ry, float& rz, float& ty)
{
    rx = 0.0f; ry = 0.0f; rz = 0.0f; ty = 0.0f;
    if (pose == StagePose::Step) {
        const float ph = 2.0f * kPi * t;
        const float sway = std::sin(ph);
        rx = 0.05f + 0.02f * std::sin(2.0f * ph);
        ry = 0.16f * sway;
        rz = 0.075f * sway;
        ty = 0.030f * std::fabs(sway);
        return;
    }
    if (pose != StagePose::Throw) return;
    const float p = clampf(t, 0.0f, 1.0f);
    if (p <= 0.35f) {
        const float u = smoothStep01(p / 0.35f);
        rx = -0.30f * u;
        ry = 0.32f * u;
        ty = 0.015f * u;
    } else if (p <= 0.55f) {
        const float u = smoothStep01((p - 0.35f) / 0.20f);
        rx = -0.30f + 0.62f * u;
        ry = 0.32f - 0.62f * u;
        ty = 0.015f - 0.035f * u;
    } else {
        const float u = smoothStep01((p - 0.55f) / 0.45f);
        rx = 0.32f - 0.24f * u;
        ry = -0.30f + 0.18f * u;
        ty = -0.020f + 0.020f * u;
    }
}

Vec3 objPosePoint(const Vec3& p, float rx, float ry, float rz, float ty)
{
    const Vec3 pivot = vec(0.0f, 0.95f, 0.0f);
    Vec3 q = rotateAboutX(p, pivot, rx);
    q = rotateAboutZ(q, pivot, rz);
    q = rotateAboutY(q, pivot, ry);
    q.y += ty;
    return q;
}

Vec3 objPoseDir(const Vec3& n, float rx, float ry, float rz)
{
    const Vec3 o = vec(0.0f, 0.0f, 0.0f);
    Vec3 q = rotateAboutX(n, o, rx);
    q = rotateAboutZ(q, o, rz);
    q = rotateAboutY(q, o, ry);
    return q;
}

} // namespace

// ------------------------------------------------------------------ impl

struct CharacterPreview::Impl
{
    Mesh mesh;
    std::vector<Vec3> joints;
    std::vector<std::pair<int, int>> bones;
    std::vector<ScreenJoint> screenJoints;
    ScreenBounds screenBounds;
    std::vector<std::uint8_t> pixels;
    std::vector<std::uint8_t> ssColor;
    std::vector<float> ssDepth;

    int width = 0;
    int height = 0;
    float yaw = 0.62f;
    float pitch = 0.06f;
    float zoomMul = 1.0f;
    float fitDist = 3.9f;
    Vec3 boundsCenter{ 0.0f, 0.92f, 0.0f };
    float boundsRadius = 1.0f;
    bool showSkeleton = false;
    bool autoRotate = false;
    bool externalModel = false;
    // chams-style mesh tint (multiply vertex albedo)
    float tintR = 1.0f;
    float tintG = 1.0f;
    float tintB = 1.0f;
    // Real per-skin vertex colors loaded from an SKNC pack. vertexObjIndex maps
    // each render vertex back to the compact OBJ vertex whose color it uses.
    std::vector<std::uint32_t> vertexObjIndex;
    std::vector<Color> baseObjColors;
    std::unordered_map<int, std::vector<Color>> skinPack;
    bool skinPackLoaded = false;
    int activeSkinPaintKit = 0;
    // Dirty tracking: CPU raster only runs when something actually changed.
    bool dirty = true;
    int lastW = -1, lastH = -1;
    float lastYaw = 0.0f, lastPitch = 0.0f, lastZoom = 0.0f;
    float lastTintR = -1.0f, lastTintG = -1.0f, lastTintB = -1.0f;
    bool lastSkeleton = false;

    void build();
    void buildHumanoid(const Color& suit, const Color& suitLight, const Color& accent,
                       const Color& skin, const Color& boot, int variant);
    void updateBounds();
    void render(int ssWidth, int ssHeight);
};

void CharacterPreview::Impl::updateBounds()
{
    if (mesh.vertices.empty()) {
        boundsCenter = vec(0.0f, 0.92f, 0.0f);
        boundsRadius = 1.0f;
        return;
    }
    Vec3 lo = mesh.vertices.front().p, hi = lo;
    for (const Vertex& v : mesh.vertices) {
        lo.x = std::min(lo.x, v.p.x); lo.y = std::min(lo.y, v.p.y); lo.z = std::min(lo.z, v.p.z);
        hi.x = std::max(hi.x, v.p.x); hi.y = std::max(hi.y, v.p.y); hi.z = std::max(hi.z, v.p.z);
    }
    boundsCenter = vec((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f);
    float r2 = 0.0f;
    for (const Vertex& v : mesh.vertices) {
        const Vec3 d = v.p - boundsCenter;
        const float l2 = dot(d, d);
        if (l2 > r2) r2 = l2;
    }
    boundsRadius = std::max(0.05f, std::sqrt(r2));
}

void CharacterPreview::Impl::build()
{
    const Color suit      { 0.37f, 0.36f, 0.31f };
    const Color suitLight { 0.50f, 0.48f, 0.40f };
    const Color accent    { 0.55f, 0.45f, 0.30f };
    const Color skin      { 0.86f, 0.72f, 0.62f };
    const Color boot      { 0.14f, 0.16f, 0.21f };
    buildHumanoid(suit, suitLight, accent, skin, boot, 0);
}

void CharacterPreview::Impl::buildHumanoid(const Color& suit, const Color& suitLight,
                                           const Color& accent, const Color& skin,
                                           const Color& boot, int variant)
{
    mesh.vertices.clear();
    mesh.indices.clear();
    vertexObjIndex.clear();
    baseObjColors.clear();
    skinPack.clear();
    skinPackLoaded = false;
    activeSkinPaintKit = 0;
    const Rig rig = makeRig();
    addHumanoidRigMesh(mesh, rig, suit, suitLight, accent, skin, boot, variant);

    // skeleton for the overlay
    joints = {
        rig.pelvis, rig.spine, rig.chest, rig.neck, rig.head,
        rig.shoulderL, rig.elbowL, rig.handL,
        rig.shoulderR, rig.elbowR, rig.handR,
        rig.hipL, rig.kneeL, rig.footL,
        rig.hipR, rig.kneeR, rig.footR
    };
    bones = {
        { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 4 },
        { 2, 5 }, { 5, 6 }, { 6, 7 },
        { 2, 8 }, { 8, 9 }, { 9, 10 },
        { 0, 11 }, { 11, 12 }, { 12, 13 },
        { 0, 14 }, { 14, 15 }, { 15, 16 }
    };
    updateBounds();
}

void CharacterPreview::Impl::render(int ssWidth, int ssHeight)
{
    ssColor.assign(static_cast<std::size_t>(ssWidth) * static_cast<std::size_t>(ssHeight) * 4u, 0);
    ssDepth.assign(static_cast<std::size_t>(ssWidth) * static_cast<std::size_t>(ssHeight), 0.0f);

    const Vec3 target = boundsCenter;
    const float dist = fitDist * zoomMul;
    const Basis basis = makeBasis(target, yaw, pitch, dist, ssWidth, ssHeight);

    // ---- screen-space joints + model bounds for the shared ESP overlay -------
    {
        const float invSS = 1.0f / static_cast<float>(kSuperSample);
        screenJoints.assign(joints.size(), ScreenJoint{});
        for (std::size_t i = 0; i < joints.size(); ++i) {
            const Vec3 v = toView(basis, joints[i]);
            if (v.z <= kNearPlane) continue;
            const float px = (0.5f * static_cast<float>(ssWidth) + basis.focal * v.x / v.z) * invSS;
            const float py = (0.5f * static_cast<float>(ssHeight) - basis.focal * v.y / v.z) * invSS;
            if (!std::isfinite(px) || !std::isfinite(py)) continue;
            screenJoints[i].x = px;
            screenJoints[i].y = py;
            screenJoints[i].depth = v.z;
            screenJoints[i].visible = true;
        }

        screenBounds = ScreenBounds{};
        float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;
        bool any = false;
        for (const Vertex& vert : mesh.vertices) {
            const Vec3 v = toView(basis, vert.p);
            if (v.z <= kNearPlane) continue;
            const float px = (0.5f * static_cast<float>(ssWidth) + basis.focal * v.x / v.z) * invSS;
            const float py = (0.5f * static_cast<float>(ssHeight) - basis.focal * v.y / v.z) * invSS;
            if (!std::isfinite(px) || !std::isfinite(py)) continue;
            if (!any) {
                minX = maxX = px;
                minY = maxY = py;
                any = true;
            } else {
                minX = std::min(minX, px); maxX = std::max(maxX, px);
                minY = std::min(minY, py); maxY = std::max(maxY, py);
            }
        }
        if (any) {
            screenBounds.valid = true;
            screenBounds.minX = minX; screenBounds.minY = minY;
            screenBounds.maxX = maxX; screenBounds.maxY = maxY;
        }
    }

    // ---- floor grid
    const Color gridColor{ 0.42f, 0.56f, 0.72f };
    const int gridHalf = 8;
    const float step = 0.22f;
    for (int i = -gridHalf; i <= gridHalf; ++i) {
        for (int j = -gridHalf; j < gridHalf; ++j) {
            const float xi = static_cast<float>(i) * step;
            const float z0 = static_cast<float>(j) * step;
            const float z1 = z0 + step;
            const float r1 = std::sqrt(xi * xi + 0.25f * (z0 + z1) * (z0 + z1));
            const float a1 = 0.30f * (1.0f - std::min(1.0f, r1 / 2.2f));
            if (a1 > 0.004f)
                drawLine(ssColor, ssDepth, ssWidth, ssHeight, basis,
                         vec(xi, 0.0f, z0), vec(xi, 0.0f, z1), gridColor, a1, 1.2f, 1.0f, false);

            const float zj = xi;
            const float x0 = z0;
            const float x1 = z1;
            const float r2 = std::sqrt(zj * zj + 0.25f * (x0 + x1) * (x0 + x1));
            const float a2 = 0.30f * (1.0f - std::min(1.0f, r2 / 2.2f));
            if (a2 > 0.004f)
                drawLine(ssColor, ssDepth, ssWidth, ssHeight, basis,
                         vec(x0, 0.0f, zj), vec(x1, 0.0f, zj), gridColor, a2, 1.2f, 1.0f, false);
        }
    }

    // ---- character
    const Vec3 lightA = normalize(vec(-0.40f, 0.78f, -0.52f));
    const Vec3 lightB = normalize(vec(0.62f, 0.18f, -0.48f));

    for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const Vertex& a = mesh.vertices[mesh.indices[t + 0]];
        const Vertex& b = mesh.vertices[mesh.indices[t + 1]];
        const Vertex& c = mesh.vertices[mesh.indices[t + 2]];

        // apply chams tint to albedo (keeps lighting gradients)
        Color ca{ a.c.r * tintR, a.c.g * tintG, a.c.b * tintB };
        Color cb{ b.c.r * tintR, b.c.g * tintG, b.c.b * tintB };
        Color cc{ c.c.r * tintR, c.c.g * tintG, c.c.b * tintB };
        // when tint is strong/saturated, lean toward flat fill look
        const float sat = std::max(tintR, std::max(tintG, tintB));
        if (sat > 0.01f && (tintR + tintG + tintB) < 2.85f) {
            // blend base gray into pure tint for solid chams feel
            const float flat = 0.55f;
            ca = Color{ ca.r * (1.f - flat) + tintR * flat,
                        ca.g * (1.f - flat) + tintG * flat,
                        ca.b * (1.f - flat) + tintB * flat };
            cb = Color{ cb.r * (1.f - flat) + tintR * flat,
                        cb.g * (1.f - flat) + tintG * flat,
                        cb.b * (1.f - flat) + tintB * flat };
            cc = Color{ cc.r * (1.f - flat) + tintR * flat,
                        cc.g * (1.f - flat) + tintG * flat,
                        cc.b * (1.f - flat) + tintB * flat };
        }

        const ViewVert va{ toView(basis, a.p), normalToView(basis, a.n), ca };
        const ViewVert vb{ toView(basis, b.p), normalToView(basis, b.n), cb };
        const ViewVert vc{ toView(basis, c.p), normalToView(basis, c.n), cc };

        emitTriangle(ssColor, ssDepth, ssWidth, ssHeight, basis, va, vb, vc, lightA, lightB);
    }

    // ---- skeleton overlay
    if (showSkeleton) {
        const Color boneColor{ 0.30f, 0.95f, 1.00f };
        for (const auto& bone : bones) {
            const Vec3& pa = joints[static_cast<std::size_t>(bone.first)];
            const Vec3& pb = joints[static_cast<std::size_t>(bone.second)];
            drawLine(ssColor, ssDepth, ssWidth, ssHeight, basis, pa, pb, boneColor, 0.95f, 2.4f, 1.04f, false);
        }
        const Color jointColor{ 1.00f, 0.86f, 0.35f };
        for (const Vec3& j : joints) {
            // small cross at each joint, drawn as two short 3D segments
            drawLine(ssColor, ssDepth, ssWidth, ssHeight, basis,
                     j + vec(-0.012f, 0.0f, 0.0f), j + vec(0.012f, 0.0f, 0.0f), jointColor, 0.95f, 2.0f, 1.05f, false);
            drawLine(ssColor, ssDepth, ssWidth, ssHeight, basis,
                     j + vec(0.0f, -0.012f, 0.0f), j + vec(0.0f, 0.012f, 0.0f), jointColor, 0.95f, 2.0f, 1.05f, false);
        }
    }
}

// ------------------------------------------------------------------ api

CharacterPreview::CharacterPreview() : m_impl(new Impl())
{
    m_impl->build();
}

CharacterPreview::~CharacterPreview()
{
    delete m_impl;
}

void CharacterPreview::resize(int width, int height)
{
    if (width < 1) width = 1;
    if (height < 1) height = 1;
    if (width == m_impl->width && height == m_impl->height) return;
    m_impl->width = width;
    m_impl->height = height;
    m_impl->pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u, 0);
    m_impl->dirty = true;
}

int CharacterPreview::width() const { return m_impl->width; }
int CharacterPreview::height() const { return m_impl->height; }

bool CharacterPreview::update(float deltaSeconds, const Input& input)
{
    Impl& s = *m_impl;
    if (s.width < 1 || s.height < 1) return false;

    const bool dragging = std::fabs(input.dragX) > 0.0f || std::fabs(input.dragY) > 0.0f;

    if (dragging) {
        s.yaw -= input.dragX * 0.009f;
        s.pitch = clampf(s.pitch + input.dragY * 0.007f, -1.15f, 1.15f);
    }
    if (std::fabs(input.wheel) > 0.0f)
        s.zoomMul = clampf(s.zoomMul * std::exp(-input.wheel * 0.12f), 0.45f, 2.5f);

    if (s.autoRotate && !dragging)
        s.yaw += std::max(0.0f, deltaSeconds) * 0.45f;

    if (s.yaw > 2.0f * kPi) s.yaw -= 2.0f * kPi;
    if (s.yaw < -2.0f * kPi) s.yaw += 2.0f * kPi;

    const bool viewChanged = s.width != s.lastW || s.height != s.lastH ||
                             std::fabs(s.yaw - s.lastYaw) > 1e-5f ||
                             std::fabs(s.pitch - s.lastPitch) > 1e-5f ||
                             std::fabs(s.zoomMul - s.lastZoom) > 1e-5f;
    const bool lookChanged = s.dirty ||
                             s.showSkeleton != s.lastSkeleton ||
                             std::fabs(s.tintR - s.lastTintR) > 1e-5f ||
                             std::fabs(s.tintG - s.lastTintG) > 1e-5f ||
                             std::fabs(s.tintB - s.lastTintB) > 1e-5f;
    if (!viewChanged && !lookChanged) return false;

    // Auto-fit camera: fit the mesh bounding sphere with a small margin into the
    // narrower of the vertical/horizontal fields of view for the current aspect.
    const float fov = 34.0f * kPi / 180.0f;
    const float aspect = static_cast<float>(s.width) / static_cast<float>(s.height);
    const float hfov = 2.0f * std::atan(std::tan(fov * 0.5f) * aspect);
    const float halfMin = 0.5f * std::min(fov, hfov);
    s.fitDist = clampf(s.boundsRadius / std::max(0.05f, std::sin(halfMin)) * 1.06f,
                       1.20f, 14.0f);

    const int ssW = s.width * kSuperSample;
    const int ssH = s.height * kSuperSample;
    s.render(ssW, ssH);

    // box-filter downsample; colour is averaged premultiplied by alpha so the
    // transparent background does not bleed dark fringes into the silhouette
    s.pixels.resize(static_cast<std::size_t>(s.width) * static_cast<std::size_t>(s.height) * 4u);
    const float inv = 1.0f / static_cast<float>(kSuperSample * kSuperSample);

    for (int y = 0; y < s.height; ++y) {
        for (int x = 0; x < s.width; ++x) {
            float sr = 0.0f, sg = 0.0f, sb = 0.0f, sa = 0.0f;
            for (int oy = 0; oy < kSuperSample; ++oy) {
                for (int ox = 0; ox < kSuperSample; ++ox) {
                    const int sx = x * kSuperSample + ox;
                    const int sy = y * kSuperSample + oy;
                    const std::size_t si = (static_cast<std::size_t>(sy) * static_cast<std::size_t>(ssW) +
                                            static_cast<std::size_t>(sx)) * 4u;
                    const float a = static_cast<float>(s.ssColor[si + 3]) / 255.0f;
                    sr += static_cast<float>(s.ssColor[si + 0]) * a;
                    sg += static_cast<float>(s.ssColor[si + 1]) * a;
                    sb += static_cast<float>(s.ssColor[si + 2]) * a;
                    sa += a;
                }
            }
            const std::size_t di = (static_cast<std::size_t>(y) * static_cast<std::size_t>(s.width) +
                                    static_cast<std::size_t>(x)) * 4u;
            if (sa > 1e-4f) {
                s.pixels[di + 0] = static_cast<std::uint8_t>(clampf(sr / sa, 0.0f, 255.0f));
                s.pixels[di + 1] = static_cast<std::uint8_t>(clampf(sg / sa, 0.0f, 255.0f));
                s.pixels[di + 2] = static_cast<std::uint8_t>(clampf(sb / sa, 0.0f, 255.0f));
                s.pixels[di + 3] = static_cast<std::uint8_t>(clampf(sa * inv * 255.0f, 0.0f, 255.0f));
            } else {
                s.pixels[di + 0] = 0;
                s.pixels[di + 1] = 0;
                s.pixels[di + 2] = 0;
                s.pixels[di + 3] = 0;
            }
        }
    }

    s.lastW = s.width;
    s.lastH = s.height;
    s.lastYaw = s.yaw;
    s.lastPitch = s.pitch;
    s.lastZoom = s.zoomMul;
    s.lastTintR = s.tintR;
    s.lastTintG = s.tintG;
    s.lastTintB = s.tintB;
    s.lastSkeleton = s.showSkeleton;
    s.dirty = false;
    return true;
}

const std::uint8_t* CharacterPreview::pixels() const { return m_impl->pixels.data(); }

std::size_t CharacterPreview::pixelBytes() const { return m_impl->pixels.size(); }

bool CharacterPreview::loadObj(const char* path)
{
    ObjGeometry geom;
    if (!loadObjGeometry(path, geom)) return false;
    m_impl->mesh = std::move(geom.mesh);
    m_impl->vertexObjIndex = std::move(geom.sourceIndex);
    m_impl->baseObjColors = std::move(geom.colors);
    m_impl->skinPack.clear();
    m_impl->skinPackLoaded = false;
    m_impl->activeSkinPaintKit = 0;
    m_impl->externalModel = true;
    m_impl->updateBounds();
    resetView();
    return true;
}

bool CharacterPreview::hasExternalModel() const
{
    return m_impl->externalModel;
}

bool CharacterPreview::loadSkinPack(const char* path)
{
    if (!path || !*path) return false;
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    char magic[4]{};
    file.read(magic, 4);
    if (!file || std::memcmp(magic, "SKNC", 4) != 0) return false;
    auto readU32 = [&](std::uint32_t& out) -> bool {
        unsigned char b[4]{};
        file.read(reinterpret_cast<char*>(b), 4);
        if (!file) return false;
        out = static_cast<std::uint32_t>(b[0]) | (static_cast<std::uint32_t>(b[1]) << 8) |
              (static_cast<std::uint32_t>(b[2]) << 16) | (static_cast<std::uint32_t>(b[3]) << 24);
        return true;
    };
    std::uint32_t version = 0, vertexCount = 0, entryCount = 0;
    if (!readU32(version) || !readU32(vertexCount) || !readU32(entryCount)) return false;
    if (version != 1 || vertexCount != m_impl->baseObjColors.size() || entryCount > 4096) return false;
    if (m_impl->vertexObjIndex.empty()) return false;
    std::unordered_map<int, std::vector<Color>> loaded;
    loaded.reserve(entryCount);
    std::vector<unsigned char> raw(static_cast<std::size_t>(vertexCount) * 3u);
    for (std::uint32_t i = 0; i < entryCount; ++i) {
        unsigned char pkb[4]{};
        file.read(reinterpret_cast<char*>(pkb), 4);
        if (!file) return false;
        const int pk = static_cast<int>(static_cast<std::uint32_t>(pkb[0]) |
                                        (static_cast<std::uint32_t>(pkb[1]) << 8) |
                                        (static_cast<std::uint32_t>(pkb[2]) << 16) |
                                        (static_cast<std::uint32_t>(pkb[3]) << 24));
        file.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
        if (!file) return false;
        std::vector<Color> cols(vertexCount);
        for (std::uint32_t v = 0; v < vertexCount; ++v) {
            cols[v] = Color{ static_cast<float>(raw[v * 3u + 0u]) / 255.0f,
                             static_cast<float>(raw[v * 3u + 1u]) / 255.0f,
                             static_cast<float>(raw[v * 3u + 2u]) / 255.0f };
        }
        loaded[pk] = std::move(cols);
    }
    m_impl->skinPack = std::move(loaded);
    m_impl->skinPackLoaded = true;
    m_impl->activeSkinPaintKit = 0;
    return true;
}

bool CharacterPreview::setSkinPaintKit(int paintKit)
{
    Impl& s = *m_impl;
    if (s.vertexObjIndex.empty() || s.baseObjColors.empty()) return false;
    auto restoreBase = [&]() {
        for (std::size_t i = 0; i < s.mesh.vertices.size() && i < s.vertexObjIndex.size(); ++i) {
            const std::uint32_t idx = s.vertexObjIndex[i];
            if (idx < s.baseObjColors.size()) s.mesh.vertices[i].c = s.baseObjColors[idx];
        }
        s.activeSkinPaintKit = 0;
        s.dirty = true;
    };
    if (paintKit <= 0) {
        if (s.activeSkinPaintKit == 0) return true;
        restoreBase();
        return true;
    }
    if (!s.skinPackLoaded) return false;
    const auto it = s.skinPack.find(paintKit);
    if (it == s.skinPack.end() || it->second.size() != s.baseObjColors.size()) return false;
    if (s.activeSkinPaintKit == paintKit) return true;
    for (std::size_t i = 0; i < s.mesh.vertices.size() && i < s.vertexObjIndex.size(); ++i) {
        const std::uint32_t idx = s.vertexObjIndex[i];
        if (idx < it->second.size()) s.mesh.vertices[i].c = it->second[idx];
    }
    s.activeSkinPaintKit = paintKit;
    s.dirty = true;
    return true;
}

bool CharacterPreview::loadProceduralAgent(int team, const float suitIn[3], const float accentIn[3],
                                           const float skinIn[3], int agentVariant)
{
    if (!suitIn || !accentIn || !skinIn) return false;
    Color suit{ suitIn[0], suitIn[1], suitIn[2] };
    Color accent{ accentIn[0], accentIn[1], accentIn[2] };
    Color skin{ skinIn[0], skinIn[1], skinIn[2] };
    // Team base color influences the uniform so CT/T read clearly in the preview.
    if (team == 2) {
        suit.r = std::min(1.f, suit.r * 1.10f + 0.03f);
        suit.g = std::min(1.f, suit.g * 0.94f + 0.02f);
        suit.b = std::max(0.f, suit.b * 0.72f);
    } else {
        suit.r = std::max(0.f, suit.r * 0.58f);
        suit.g = std::min(1.f, suit.g * 0.85f + 0.06f);
        suit.b = std::min(1.f, suit.b * 1.12f + 0.08f);
    }
    Color suitLight{ std::min(1.f, suit.r * 1.32f + 0.06f),
                     std::min(1.f, suit.g * 1.32f + 0.06f),
                     std::min(1.f, suit.b * 1.32f + 0.06f) };
    Color boot{ 0.10f, 0.11f, 0.14f };
    m_impl->mesh.vertices.clear();
    m_impl->mesh.indices.clear();
    m_impl->buildHumanoid(suit, suitLight, accent, skin, boot, agentVariant);
    m_impl->externalModel = true;
    m_impl->dirty = true;
    resetView();
    m_impl->yaw = 0.40f;
    m_impl->dirty = true;
    return true;
}

bool CharacterPreview::loadProceduralWeapon(const char* kind, const float baseIn[3],
                                            const float accentIn[3], int pattern)
{
    if (!kind || !baseIn || !accentIn) return false;
    Mesh w;
    const Color base{ baseIn[0], baseIn[1], baseIn[2] };
    const Color accent{ accentIn[0], accentIn[1], accentIn[2] };
    const Color dark{ 0.12f, 0.13f, 0.16f };
    const Color metal{ 0.22f, 0.24f, 0.28f };
    const Color light{ std::min(1.f, base.r * 1.25f + 0.08f),
                       std::min(1.f, base.g * 1.25f + 0.08f),
                       std::min(1.f, base.b * 1.25f + 0.08f) };
    const std::string k = kind;
    auto stripe = [&](const Vec3& c, const Vec3& h) {
        addBox(w, c, h, accent);
    };
    if (k == "knife") {
        // Blade + guard + handle.
        addBox(w, vec(0.28f, 0.02f, 0.0f), vec(0.38f, 0.075f, 0.018f), base);
        addBox(w, vec(0.64f, 0.02f, 0.0f), vec(0.10f, 0.052f, 0.012f), light);
        addBox(w, vec(-0.12f, 0.02f, 0.0f), vec(0.025f, 0.105f, 0.03f), dark);
        addBox(w, vec(-0.34f, 0.02f, 0.0f), vec(0.20f, 0.055f, 0.028f), dark);
        if (pattern != 0) stripe(vec(0.25f, 0.085f, 0.0f), vec(0.28f, 0.012f, 0.022f));
    } else if (k == "gloves") {
        // Pair of padded gloves: back, fingers, knuckle accent, cuff.
        for (int side = -1; side <= 1; side += 2) {
            const float z = side * 0.16f;
            addBox(w, vec(0.0f, 0.0f, z), vec(0.18f, 0.20f, 0.075f), base);
            addSphere(w, vec(0.0f, 0.0f, z), 0.15f, light);
            for (int f = 0; f < 4; ++f) {
                const float fx = -0.14f + f * 0.095f;
                addLimb(w, vec(fx, 0.13f, z), vec(fx, 0.33f, z), 0.030f, 0.026f, base);
            }
            addLimb(w, vec(-0.18f, 0.02f, z), vec(-0.34f, 0.14f, z), 0.040f, 0.032f, base);
            addBox(w, vec(0.0f, -0.19f, z), vec(0.18f, 0.055f, 0.08f), accent);
            stripe(vec(0.0f, 0.14f, z), vec(0.145f, 0.016f, 0.062f));
        }
    } else if (k == "zeus") {
        // Taser body + coil + bright accent.
        addBox(w, vec(0.05f, 0.08f, 0.0f), vec(0.32f, 0.12f, 0.055f), base);
        addBox(w, vec(0.48f, 0.08f, 0.0f), vec(0.16f, 0.07f, 0.04f), metal);
        addBox(w, vec(0.66f, 0.08f, 0.0f), vec(0.045f, 0.055f, 0.03f), accent);
        addBox(w, vec(-0.16f, -0.20f, 0.0f), vec(0.09f, 0.23f, 0.05f), dark);
        addBox(w, vec(-0.10f, 0.05f, 0.0f), vec(0.08f, 0.10f, 0.06f), accent);
        stripe(vec(0.05f, 0.205f, 0.0f), vec(0.24f, 0.015f, 0.035f));
    } else if (k == "pistol") {
        addBox(w, vec(0.05f, 0.16f, 0.0f), vec(0.34f, 0.10f, 0.045f), base);
        addLimb(w, vec(0.36f, 0.16f, 0.0f), vec(0.52f, 0.16f, 0.0f), 0.038f, 0.032f, metal);
        addBox(w, vec(-0.15f, -0.14f, 0.0f), vec(0.09f, 0.24f, 0.045f), dark);
        addBox(w, vec(-0.02f, -0.03f, 0.0f), vec(0.025f, 0.04f, 0.04f), dark);
        if (pattern != 0) stripe(vec(0.05f, 0.265f, 0.0f), vec(0.28f, 0.012f, 0.045f));
    } else if (k == "smg") {
        addBox(w, vec(0.0f, 0.10f, 0.0f), vec(0.36f, 0.13f, 0.055f), base);
        addLimb(w, vec(0.36f, 0.11f, 0.0f), vec(0.66f, 0.11f, 0.0f), 0.038f, 0.034f, metal);
        addBox(w, vec(-0.18f, -0.20f, 0.0f), vec(0.065f, 0.24f, 0.045f), dark);
        addBox(w, vec(0.06f, -0.21f, 0.0f), vec(0.07f, 0.25f, 0.045f), metal);
        addBox(w, vec(-0.48f, 0.03f, 0.0f), vec(0.14f, 0.055f, 0.045f), dark);
        if (pattern != 0) stripe(vec(0.02f, 0.225f, 0.0f), vec(0.30f, 0.013f, 0.055f));
    } else if (k == "sniper") {
        addBox(w, vec(0.0f, 0.10f, 0.0f), vec(0.46f, 0.13f, 0.055f), base);
        addLimb(w, vec(0.46f, 0.12f, 0.0f), vec(1.18f, 0.12f, 0.0f), 0.030f, 0.024f, metal);
        addBox(w, vec(-0.58f, 0.08f, 0.0f), vec(0.30f, 0.12f, 0.05f), base);
        addBox(w, vec(-0.86f, 0.02f, 0.0f), vec(0.12f, 0.08f, 0.045f), dark);
        addLimb(w, vec(-0.05f, 0.28f, 0.0f), vec(0.55f, 0.28f, 0.0f), 0.055f, 0.055f, dark);
        addLimb(w, vec(0.55f, 0.28f, 0.0f), vec(0.68f, 0.28f, 0.0f), 0.065f, 0.055f, metal);
        addBox(w, vec(-0.14f, -0.21f, 0.0f), vec(0.07f, 0.19f, 0.045f), dark);
        addBox(w, vec(0.15f, -0.16f, 0.0f), vec(0.055f, 0.16f, 0.04f), metal);
        if (pattern != 0) stripe(vec(-0.02f, 0.225f, 0.0f), vec(0.40f, 0.013f, 0.055f));
    } else if (k == "shotgun") {
        addBox(w, vec(0.0f, 0.10f, 0.0f), vec(0.36f, 0.10f, 0.045f), base);
        addLimb(w, vec(0.34f, 0.14f, 0.0f), vec(1.05f, 0.14f, 0.0f), 0.036f, 0.032f, metal);
        addLimb(w, vec(0.34f, 0.06f, 0.0f), vec(0.85f, 0.06f, 0.0f), 0.032f, 0.028f, dark);
        addBox(w, vec(-0.55f, 0.04f, 0.0f), vec(0.26f, 0.11f, 0.045f), base);
        addBox(w, vec(0.15f, -0.03f, 0.0f), vec(0.18f, 0.055f, 0.055f), accent);
        addBox(w, vec(-0.22f, -0.12f, 0.0f), vec(0.055f, 0.14f, 0.04f), dark);
        if (pattern != 0) stripe(vec(0.0f, 0.20f, 0.0f), vec(0.30f, 0.013f, 0.045f));
    } else if (k == "lmg") {
        addBox(w, vec(0.0f, 0.10f, 0.0f), vec(0.44f, 0.16f, 0.065f), base);
        addLimb(w, vec(0.44f, 0.12f, 0.0f), vec(1.02f, 0.12f, 0.0f), 0.040f, 0.036f, metal);
        addBox(w, vec(-0.10f, -0.18f, 0.0f), vec(0.18f, 0.25f, 0.060f), metal);
        addBox(w, vec(-0.48f, 0.04f, 0.0f), vec(0.24f, 0.11f, 0.05f), base);
        addBox(w, vec(-0.20f, -0.03f, 0.0f), vec(0.055f, 0.12f, 0.045f), dark);
        addLimb(w, vec(0.78f, 0.08f, 0.0f), vec(0.78f, -0.22f, 0.11f), 0.022f, 0.018f, metal);
        addLimb(w, vec(0.78f, 0.08f, 0.0f), vec(0.78f, -0.22f, -0.11f), 0.022f, 0.018f, metal);
        if (pattern != 0) stripe(vec(0.0f, 0.26f, 0.0f), vec(0.36f, 0.013f, 0.06f));
    } else { // rifle (AK/M4/etc.)
        addBox(w, vec(0.0f, 0.10f, 0.0f), vec(0.40f, 0.12f, 0.055f), base);
        addLimb(w, vec(0.40f, 0.12f, 0.0f), vec(0.92f, 0.12f, 0.0f), 0.034f, 0.030f, metal);
        addBox(w, vec(-0.52f, 0.06f, 0.0f), vec(0.22f, 0.10f, 0.045f), dark);
        addBox(w, vec(-0.74f, 0.02f, 0.0f), vec(0.10f, 0.075f, 0.04f), base);
        addBox(w, vec(0.08f, -0.18f, 0.0f), vec(0.075f, 0.23f, 0.045f), metal);
        addBox(w, vec(-0.18f, -0.14f, 0.0f), vec(0.06f, 0.17f, 0.042f), dark);
        addBox(w, vec(-0.11f, 0.02f, 0.0f), vec(0.03f, 0.04f, 0.04f), dark);
        if (pattern != 0) stripe(vec(0.26f, 0.20f, 0.0f), vec(0.30f, 0.013f, 0.055f));
    }
    if (w.vertices.empty()) return false;
    // Normalize the weapon to a compact preview height, centered at origin.
    Vec3 lo = w.vertices.front().p, hi = lo;
    for (const Vertex& v : w.vertices) {
        lo.x = std::min(lo.x, v.p.x); lo.y = std::min(lo.y, v.p.y); lo.z = std::min(lo.z, v.p.z);
        hi.x = std::max(hi.x, v.p.x); hi.y = std::max(hi.y, v.p.y); hi.z = std::max(hi.z, v.p.z);
    }
    const Vec3 c = vec((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f);
    for (Vertex& v : w.vertices) v.p = v.p - c;
    m_impl->mesh = std::move(w);
    m_impl->vertexObjIndex.clear();
    m_impl->baseObjColors.clear();
    m_impl->skinPack.clear();
    m_impl->skinPackLoaded = false;
    m_impl->activeSkinPaintKit = 0;
    m_impl->externalModel = true;
    m_impl->dirty = true;
    resetView();
    m_impl->yaw = 1.15f;
    m_impl->pitch = 0.16f;
    m_impl->dirty = true;
    return true;
}

void CharacterPreview::resetView()
{
    m_impl->yaw = 0.62f;
    m_impl->pitch = 0.06f;
    m_impl->zoomMul = 1.0f;
    m_impl->dirty = true;
}

float CharacterPreview::zoom() const { return m_impl->zoomMul; }
void CharacterPreview::setZoom(float distance) { m_impl->zoomMul = clampf(distance, 0.45f, 2.5f); m_impl->dirty = true; }

void CharacterPreview::setSkeletonVisible(bool visible)
{
    if (m_impl->showSkeleton != visible) { m_impl->showSkeleton = visible; m_impl->dirty = true; }
}
bool CharacterPreview::skeletonVisible() const { return m_impl->showSkeleton; }

const std::vector<ScreenJoint>& CharacterPreview::projectedJoints() const
{
    return m_impl->screenJoints;
}

ScreenBounds CharacterPreview::projectedBounds() const
{
    return m_impl->screenBounds;
}

void CharacterPreview::setAutoRotate(bool enabled)
{
    if (m_impl->autoRotate != enabled) { m_impl->autoRotate = enabled; m_impl->dirty = true; }
}
bool CharacterPreview::autoRotate() const { return m_impl->autoRotate; }

void CharacterPreview::setMeshTint(float r, float g, float b)
{
    const float nr = clampf(r, 0.0f, 1.5f);
    const float ng = clampf(g, 0.0f, 1.5f);
    const float nb = clampf(b, 0.0f, 1.5f);
    if (std::fabs(nr - m_impl->tintR) > 1e-5f ||
        std::fabs(ng - m_impl->tintG) > 1e-5f ||
        std::fabs(nb - m_impl->tintB) > 1e-5f) {
        m_impl->tintR = nr;
        m_impl->tintG = ng;
        m_impl->tintB = nb;
        m_impl->dirty = true;
    }
}

void CharacterPreview::getMeshTint(float& r, float& g, float& b) const
{
    r = m_impl->tintR;
    g = m_impl->tintG;
    b = m_impl->tintB;
}

// ------------------------------------------------------------------ stage impl

struct Stage::Impl
{
    Mesh mesh;
    bool hasModel = false;
    bool mannequin = false;

    Rig baseRig{};
    std::vector<Vec3> anchors;
    std::vector<std::pair<int, int>> bones;

    Color suit{ 0.37f, 0.36f, 0.31f };
    Color suitLight{ 0.50f, 0.48f, 0.40f };
    Color accent{ 0.55f, 0.45f, 0.30f };
    Color skin{ 0.86f, 0.72f, 0.62f };
    Color boot{ 0.14f, 0.16f, 0.21f };

    StagePose pose = StagePose::Idle;
    float poseT = 0.0f;

    int width = 0;
    int height = 0;
    float yaw = 0.55f;
    float pitch = 0.14f;
    float dist = 5.2f;
    Vec3 target{ 0.0f, 0.9f, 0.0f };

    float tintR = 1.0f;
    float tintG = 1.0f;
    float tintB = 1.0f;
    bool showSkeleton = false;
    bool showGrid = true;

    bool dirty = true;
    bool rendered = false;
    std::vector<std::uint8_t> pixels;
    std::vector<std::uint8_t> ssColor;
    std::vector<float> ssDepth;

    void rebuildMannequin();
    void rebuildObjAnchors();
    Vec3 posedPoint(const Vec3& p) const
    {
        if (mannequin || pose == StagePose::Idle) return p;
        float rx, ry, rz, ty;
        objPoseAngles(pose, poseT, rx, ry, rz, ty);
        return objPosePoint(p, rx, ry, rz, ty);
    }
    Vec3 posedNormal(const Vec3& n) const
    {
        if (mannequin || pose == StagePose::Idle) return n;
        float rx, ry, rz, ty;
        objPoseAngles(pose, poseT, rx, ry, rz, ty);
        return objPoseDir(n, rx, ry, rz);
    }
    void renderFrame();
};

void Stage::Impl::rebuildMannequin()
{
    const Rig rig = poseRig(baseRig, pose, poseT);
    mesh.vertices.clear();
    mesh.indices.clear();
    addHumanoidRigMesh(mesh, rig, suit, suitLight, accent, skin, boot, 0);
    anchors = rigJoints(rig);
}

void Stage::Impl::rebuildObjAnchors()
{
    anchors = rigJoints(baseRig);
    for (Vec3& a : anchors) a = posedPoint(a);
}

void Stage::Impl::renderFrame()
{
    const int ssW = width * kSuperSample;
    const int ssH = height * kSuperSample;
    ssColor.assign(static_cast<std::size_t>(ssW) * static_cast<std::size_t>(ssH) * 4u, 0);
    ssDepth.assign(static_cast<std::size_t>(ssW) * static_cast<std::size_t>(ssH), 0.0f);

    const Basis basis = makeBasis(target, yaw, pitch, dist, ssW, ssH);

    // ---- floor grid
    if (showGrid) {
        const Color gridColor{ 0.42f, 0.56f, 0.72f };
        const int gridHalf = 8;
        const float step = 0.22f;
        for (int i = -gridHalf; i <= gridHalf; ++i) {
            for (int j = -gridHalf; j < gridHalf; ++j) {
                const float xi = static_cast<float>(i) * step;
                const float z0 = static_cast<float>(j) * step;
                const float z1 = z0 + step;
                const float r1 = std::sqrt(xi * xi + 0.25f * (z0 + z1) * (z0 + z1));
                const float a1 = 0.30f * (1.0f - std::min(1.0f, r1 / 2.2f));
                if (a1 > 0.004f)
                    drawLine(ssColor, ssDepth, ssW, ssH, basis,
                             vec(xi, 0.0f, z0), vec(xi, 0.0f, z1), gridColor, a1, 1.2f, 1.0f, false);

                const float zj = xi;
                const float x0 = z0;
                const float x1 = z1;
                const float r2 = std::sqrt(zj * zj + 0.25f * (x0 + x1) * (x0 + x1));
                const float a2 = 0.30f * (1.0f - std::min(1.0f, r2 / 2.2f));
                if (a2 > 0.004f)
                    drawLine(ssColor, ssDepth, ssW, ssH, basis,
                             vec(x0, 0.0f, zj), vec(x1, 0.0f, zj), gridColor, a2, 1.2f, 1.0f, false);
            }
        }
    }

    // ---- actor mesh (same shading and tint logic as CharacterPreview)
    if (hasModel) {
        const Vec3 lightA = normalize(vec(-0.40f, 0.78f, -0.52f));
        const Vec3 lightB = normalize(vec(0.62f, 0.18f, -0.48f));
        const float sat = std::max(tintR, std::max(tintG, tintB));
        const bool flatTint = sat > 0.01f && (tintR + tintG + tintB) < 2.85f;
        auto tintColor = [&](const Color& c) -> Color {
            Color out{ c.r * tintR, c.g * tintG, c.b * tintB };
            if (flatTint) {
                const float flat = 0.55f;
                out = Color{ out.r * (1.f - flat) + tintR * flat,
                             out.g * (1.f - flat) + tintG * flat,
                             out.b * (1.f - flat) + tintB * flat };
            }
            return out;
        };

        for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            const Vertex& a = mesh.vertices[mesh.indices[t + 0]];
            const Vertex& b = mesh.vertices[mesh.indices[t + 1]];
            const Vertex& c = mesh.vertices[mesh.indices[t + 2]];
            const ViewVert va{ toView(basis, posedPoint(a.p)), normalToView(basis, posedNormal(a.n)), tintColor(a.c) };
            const ViewVert vb{ toView(basis, posedPoint(b.p)), normalToView(basis, posedNormal(b.n)), tintColor(b.c) };
            const ViewVert vc{ toView(basis, posedPoint(c.p)), normalToView(basis, posedNormal(c.n)), tintColor(c.c) };
            emitTriangle(ssColor, ssDepth, ssW, ssH, basis, va, vb, vc, lightA, lightB);
        }
    }

    // ---- skeleton overlay
    if (showSkeleton && !bones.empty()) {
        const Color boneColor{ 0.30f, 0.95f, 1.00f };
        for (const auto& bone : bones) {
            const Vec3& pa = anchors[static_cast<std::size_t>(bone.first)];
            const Vec3& pb = anchors[static_cast<std::size_t>(bone.second)];
            drawLine(ssColor, ssDepth, ssW, ssH, basis, pa, pb, boneColor, 0.95f, 2.4f, 1.04f, false);
        }
        const Color jointColor{ 1.00f, 0.86f, 0.35f };
        for (const Vec3& j : anchors) {
            drawLine(ssColor, ssDepth, ssW, ssH, basis,
                     j + vec(-0.012f, 0.0f, 0.0f), j + vec(0.012f, 0.0f, 0.0f),
                     jointColor, 0.95f, 2.0f, 1.05f, false);
            drawLine(ssColor, ssDepth, ssW, ssH, basis,
                     j + vec(0.0f, -0.012f, 0.0f), j + vec(0.0f, 0.012f, 0.0f),
                     jointColor, 0.95f, 2.0f, 1.05f, false);
        }
    }

    // ---- box-filter downsample; colour is averaged premultiplied by alpha so
    // the transparent background does not bleed dark fringes into the silhouette
    pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u);
    const float inv = 1.0f / static_cast<float>(kSuperSample * kSuperSample);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float sr = 0.0f, sg = 0.0f, sb = 0.0f, sa = 0.0f;
            for (int oy = 0; oy < kSuperSample; ++oy) {
                for (int ox = 0; ox < kSuperSample; ++ox) {
                    const int sx = x * kSuperSample + ox;
                    const int sy = y * kSuperSample + oy;
                    const std::size_t si = (static_cast<std::size_t>(sy) * static_cast<std::size_t>(ssW) +
                                            static_cast<std::size_t>(sx)) * 4u;
                    const float a = static_cast<float>(ssColor[si + 3]) / 255.0f;
                    sr += static_cast<float>(ssColor[si + 0]) * a;
                    sg += static_cast<float>(ssColor[si + 1]) * a;
                    sb += static_cast<float>(ssColor[si + 2]) * a;
                    sa += a;
                }
            }
            const std::size_t di = (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                                    static_cast<std::size_t>(x)) * 4u;
            if (sa > 1e-4f) {
                pixels[di + 0] = static_cast<std::uint8_t>(clampf(sr / sa, 0.0f, 255.0f));
                pixels[di + 1] = static_cast<std::uint8_t>(clampf(sg / sa, 0.0f, 255.0f));
                pixels[di + 2] = static_cast<std::uint8_t>(clampf(sb / sa, 0.0f, 255.0f));
                pixels[di + 3] = static_cast<std::uint8_t>(clampf(sa * inv * 255.0f, 0.0f, 255.0f));
            } else {
                pixels[di + 0] = 0;
                pixels[di + 1] = 0;
                pixels[di + 2] = 0;
                pixels[di + 3] = 0;
            }
        }
    }
}

// ------------------------------------------------------------------ stage api

Stage::Stage() : m_impl(new Impl()) {}

Stage::~Stage()
{
    delete m_impl;
}

void Stage::resize(int width, int height)
{
    Impl& s = *m_impl;
    width = std::max(32, width);
    height = std::max(32, height);
    if (width == s.width && height == s.height) return;
    s.width = width;
    s.height = height;
    s.pixels.clear();
    s.rendered = false;
    s.dirty = true;
}

int Stage::width() const { return m_impl->width; }
int Stage::height() const { return m_impl->height; }

bool Stage::loadObj(const char* path)
{
    Impl& s = *m_impl;
    ObjGeometry geom;
    if (!loadObjGeometry(path, geom)) return false;
    s.mesh = std::move(geom.mesh);
    s.baseRig = makeRig();
    s.bones = rigBones();
    s.pose = StagePose::Idle;
    s.poseT = 0.0f;
    s.rebuildObjAnchors();
    s.hasModel = true;
    s.mannequin = false;
    s.dirty = true;
    return true;
}

bool Stage::loadMannequin(int team)
{
    Impl& s = *m_impl;
    Color suit, accent;
    if (team == 2) {
        suit = Color{ 0.42f, 0.26f, 0.16f };
        accent = Color{ 0.85f, 0.45f, 0.18f };
    } else {
        suit = Color{ 0.16f, 0.23f, 0.33f };
        accent = Color{ 0.20f, 0.55f, 0.90f };
    }
    // Same team palette shaping as CharacterPreview::loadProceduralAgent.
    if (team == 2) {
        suit.r = std::min(1.f, suit.r * 1.10f + 0.03f);
        suit.g = std::min(1.f, suit.g * 0.94f + 0.02f);
        suit.b = std::max(0.f, suit.b * 0.72f);
    } else {
        suit.r = std::max(0.f, suit.r * 0.58f);
        suit.g = std::min(1.f, suit.g * 0.85f + 0.06f);
        suit.b = std::min(1.f, suit.b * 1.12f + 0.08f);
    }
    s.suit = suit;
    s.suitLight = Color{ std::min(1.f, suit.r * 1.32f + 0.06f),
                         std::min(1.f, suit.g * 1.32f + 0.06f),
                         std::min(1.f, suit.b * 1.32f + 0.06f) };
    s.accent = accent;
    s.skin = Color{ 0.86f, 0.72f, 0.62f };
    s.boot = Color{ 0.10f, 0.11f, 0.14f };
    s.baseRig = makeRig();
    s.pose = StagePose::Idle;
    s.poseT = 0.0f;
    s.bones = rigBones();
    s.rebuildMannequin();
    s.hasModel = true;
    s.mannequin = true;
    s.dirty = true;
    return true;
}

bool Stage::hasModel() const { return m_impl->hasModel; }

void Stage::setCamera(float yaw, float pitch, float distance, float tx, float ty, float tz)
{
    Impl& s = *m_impl;
    const bool changed = std::fabs(s.yaw - yaw) > 1e-5f ||
                         std::fabs(s.pitch - pitch) > 1e-5f ||
                         std::fabs(s.dist - distance) > 1e-5f ||
                         std::fabs(s.target.x - tx) > 1e-5f ||
                         std::fabs(s.target.y - ty) > 1e-5f ||
                         std::fabs(s.target.z - tz) > 1e-5f;
    s.yaw = yaw;
    s.pitch = pitch;
    s.dist = distance;
    s.target = vec(tx, ty, tz);
    if (changed) s.dirty = true;
}

void Stage::orbit(float deltaYaw, float deltaPitch)
{
    Impl& s = *m_impl;
    const float nyaw = s.yaw + deltaYaw;
    const float npitch = clampf(s.pitch + deltaPitch, -1.15f, 1.15f);
    if (std::fabs(nyaw - s.yaw) > 1e-5f || std::fabs(npitch - s.pitch) > 1e-5f) {
        s.yaw = nyaw;
        s.pitch = npitch;
        s.dirty = true;
    }
}

void Stage::zoomBy(float factor)
{
    Impl& s = *m_impl;
    const float ndist = clampf(s.dist * factor, 2.0f, 12.0f);
    if (std::fabs(ndist - s.dist) > 1e-5f) {
        s.dist = ndist;
        s.dirty = true;
    }
}

float Stage::camYaw() const { return m_impl->yaw; }
float Stage::camPitch() const { return m_impl->pitch; }
float Stage::camDistance() const { return m_impl->dist; }

void Stage::cameraTarget(float& tx, float& ty, float& tz) const
{
    tx = m_impl->target.x;
    ty = m_impl->target.y;
    tz = m_impl->target.z;
}

void Stage::setPose(StagePose pose, float t)
{
    Impl& s = *m_impl;
    if (!s.hasModel) return;
    if (!std::isfinite(t)) t = 0.0f;
    if (pose == StagePose::Throw) t = clampf(t, 0.0f, 1.0f);
    if (s.pose == pose && s.poseT == t) return;
    s.pose = pose;
    s.poseT = t;
    if (s.mannequin) s.rebuildMannequin();
    else s.rebuildObjAnchors();
    s.dirty = true;
}

bool Stage::render()
{
    Impl& s = *m_impl;
    if (s.width < 1 || s.height < 1) return false;
    if (!s.dirty && s.rendered) return false;
    s.renderFrame();
    s.dirty = false;
    s.rendered = true;
    return true;
}

const std::uint8_t* Stage::pixels() const
{
    return m_impl->pixels.empty() ? nullptr : m_impl->pixels.data();
}

bool Stage::project(float wx, float wy, float wz, ProjectedPoint& out) const
{
    const Impl& s = *m_impl;
    out = ProjectedPoint{};
    if (s.width <= 0 || s.height <= 0) return false;
    const Basis b = makeBasis(s.target, s.yaw, s.pitch, s.dist, s.width, s.height);
    const Vec3 v = toView(b, vec(wx, wy, wz));
    out.depth = v.z;
    if (v.z <= kNearPlane) return false;
    const float px = 0.5f * static_cast<float>(s.width) + b.focal * v.x / v.z;
    const float py = 0.5f * static_cast<float>(s.height) - b.focal * v.y / v.z;
    if (!std::isfinite(px) || !std::isfinite(py)) return false;
    out.x = px;
    out.y = py;
    out.visible = px >= 0.0f && px <= static_cast<float>(s.width) &&
                  py >= 0.0f && py <= static_cast<float>(s.height);
    return out.visible;
}

bool Stage::project(const StagePoint& p, ProjectedPoint& out) const
{
    return project(p.x, p.y, p.z, out);
}

ScreenBounds Stage::bounds() const
{
    const Impl& s = *m_impl;
    ScreenBounds out;
    if (!s.hasModel || s.mesh.vertices.empty() || s.width <= 0 || s.height <= 0) return out;
    const Basis b = makeBasis(s.target, s.yaw, s.pitch, s.dist, s.width, s.height);
    float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;
    bool any = false;
    for (const Vertex& vert : s.mesh.vertices) {
        const Vec3 v = toView(b, s.posedPoint(vert.p));
        if (v.z <= kNearPlane) continue;
        const float px = 0.5f * static_cast<float>(s.width) + b.focal * v.x / v.z;
        const float py = 0.5f * static_cast<float>(s.height) - b.focal * v.y / v.z;
        if (!std::isfinite(px) || !std::isfinite(py)) continue;
        if (!any) {
            minX = maxX = px;
            minY = maxY = py;
            any = true;
        } else {
            minX = std::min(minX, px); maxX = std::max(maxX, px);
            minY = std::min(minY, py); maxY = std::max(maxY, py);
        }
    }
    if (any) {
        out.valid = true;
        out.minX = minX; out.minY = minY;
        out.maxX = maxX; out.maxY = maxY;
    }
    return out;
}

int Stage::anchorCount() const { return static_cast<int>(m_impl->anchors.size()); }

bool Stage::anchor(int index, StagePoint& out) const
{
    const Impl& s = *m_impl;
    if (index < 0 || static_cast<std::size_t>(index) >= s.anchors.size()) return false;
    const Vec3& a = s.anchors[static_cast<std::size_t>(index)];
    out.x = a.x; out.y = a.y; out.z = a.z;
    return true;
}

void Stage::setMeshTint(float r, float g, float b)
{
    Impl& s = *m_impl;
    const float nr = clampf(r, 0.0f, 1.5f);
    const float ng = clampf(g, 0.0f, 1.5f);
    const float nb = clampf(b, 0.0f, 1.5f);
    if (std::fabs(nr - s.tintR) > 1e-5f ||
        std::fabs(ng - s.tintG) > 1e-5f ||
        std::fabs(nb - s.tintB) > 1e-5f) {
        s.tintR = nr;
        s.tintG = ng;
        s.tintB = nb;
        s.dirty = true;
    }
}

void Stage::getMeshTint(float& r, float& g, float& b) const
{
    r = m_impl->tintR;
    g = m_impl->tintG;
    b = m_impl->tintB;
}

void Stage::setSkeletonVisible(bool visible)
{
    Impl& s = *m_impl;
    if (s.showSkeleton != visible) {
        s.showSkeleton = visible;
        s.dirty = true;
    }
}

bool Stage::skeletonVisible() const { return m_impl->showSkeleton; }

void Stage::setShowGrid(bool show)
{
    Impl& s = *m_impl;
    if (s.showGrid != show) {
        s.showGrid = show;
        s.dirty = true;
    }
}

} // namespace p3d
