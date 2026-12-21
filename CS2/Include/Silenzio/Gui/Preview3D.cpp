#include "Preview3D.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace p3d {
namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kNearPlane = 0.05f;
constexpr int   kSuperSample = 1; // fast GUI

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

            const Vec3 nrm = normalize(p[0].n * a0 + p[1].n * a1 + p[2].n * a2);
            const Color base{ (p[0].c.r * a0 + p[1].c.r * a1 + p[2].c.r * a2) / asum,
                              (p[0].c.g * a0 + p[1].c.g * a1 + p[2].c.g * a2) / asum,
                              (p[0].c.b * a0 + p[1].c.b * a1 + p[2].c.b * a2) / asum };

            const float d1 = std::max(0.0f, dot(nrm, lightA));
            const float d2 = std::max(0.0f, dot(nrm, lightB));
            const float sky = 0.10f * (0.5f + 0.5f * nrm.y);
            const float rim = std::pow(1.0f - clampf(nrm.z, 0.0f, 1.0f), 3.0f) * 0.5f;
            const float lit = 0.24f + 0.95f * d1 + 0.35f * d2 + sky;

            const float r = base.r * lit + rim * 0.18f;
            const float g = base.g * lit + rim * 0.17f;
            const float bb = base.b * lit + rim * 0.15f;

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
    float dist = 3.9f;
    bool showSkeleton = false;
    bool autoRotate = false;
    bool externalModel = false;
    // chams-style mesh tint (multiply vertex albedo)
    float tintR = 1.0f;
    float tintG = 1.0f;
    float tintB = 1.0f;

    void build();
    void render(int ssWidth, int ssHeight);
};

void CharacterPreview::Impl::build()
{
    const Rig rig = makeRig();

    const Color suit      { 0.37f, 0.36f, 0.31f };
    const Color suitLight { 0.50f, 0.48f, 0.40f };
    const Color accent    { 0.55f, 0.45f, 0.30f };
    const Color skin      { 0.86f, 0.72f, 0.62f };
    const Color boot      { 0.14f, 0.16f, 0.21f };

    // torso
    addLimb(mesh, rig.pelvis, rig.spine, 0.150f, 0.165f, suit);
    addLimb(mesh, rig.spine, rig.chest, 0.165f, 0.185f, suit);
    addSphere(mesh, rig.pelvis, 0.155f, suit);
    addSphere(mesh, rig.chest, 0.183f, suitLight);
    addSphere(mesh, rig.spine, 0.160f, suit);

    // collar accent
    addLimb(mesh, rig.chest + vec(0.0f, 0.02f, 0.0f), rig.neck, 0.088f, 0.062f, accent);

    // neck + head
    addLimb(mesh, rig.neck, rig.head - vec(0.0f, 0.07f, 0.0f), 0.058f, 0.052f, skin);
    addSphere(mesh, rig.head, 0.122f, skin);

    // arms
    addSphere(mesh, rig.shoulderL, 0.075f, suitLight);
    addLimb(mesh, rig.shoulderL, rig.elbowL, 0.058f, 0.047f, suitLight);
    addSphere(mesh, rig.elbowL, 0.050f, suitLight);
    addLimb(mesh, rig.elbowL, rig.handL, 0.047f, 0.040f, suitLight);
    addSphere(mesh, rig.handL, 0.055f, skin);

    addSphere(mesh, rig.shoulderR, 0.075f, suitLight);
    addLimb(mesh, rig.shoulderR, rig.elbowR, 0.058f, 0.047f, suitLight);
    addSphere(mesh, rig.elbowR, 0.050f, suitLight);
    addLimb(mesh, rig.elbowR, rig.handR, 0.047f, 0.040f, suitLight);
    addSphere(mesh, rig.handR, 0.055f, skin);

    // legs
    addSphere(mesh, rig.hipL, 0.088f, suit);
    addLimb(mesh, rig.hipL, rig.kneeL, 0.080f, 0.062f, suit);
    addSphere(mesh, rig.kneeL, 0.064f, suit);
    addLimb(mesh, rig.kneeL, rig.footL, 0.062f, 0.050f, suit);
    addSphere(mesh, rig.footL, 0.060f, boot);
    addLimb(mesh, rig.footL, rig.footL + vec(0.0f, -0.02f, 0.13f), 0.058f, 0.050f, boot);

    addSphere(mesh, rig.hipR, 0.088f, suit);
    addLimb(mesh, rig.hipR, rig.kneeR, 0.080f, 0.062f, suit);
    addSphere(mesh, rig.kneeR, 0.064f, suit);
    addLimb(mesh, rig.kneeR, rig.footR, 0.062f, 0.050f, suit);
    addSphere(mesh, rig.footR, 0.060f, boot);
    addLimb(mesh, rig.footR, rig.footR + vec(0.0f, -0.02f, 0.13f), 0.058f, 0.050f, boot);

    // skeleton for the overlay
    joints = {
        rig.pelvis, rig.spine, rig.chest, rig.neck, rig.head,          // 0..4
        rig.shoulderL, rig.elbowL, rig.handL,                          // 5..7
        rig.shoulderR, rig.elbowR, rig.handR,                          // 8..10
        rig.hipL, rig.kneeL, rig.footL,                                // 11..13
        rig.hipR, rig.kneeR, rig.footR                                 // 14..16
    };

    bones = {
        { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 4 },
        { 2, 5 }, { 5, 6 }, { 6, 7 },
        { 2, 8 }, { 8, 9 }, { 9, 10 },
        { 0, 11 }, { 11, 12 }, { 12, 13 },
        { 0, 14 }, { 14, 15 }, { 15, 16 }
    };
}

void CharacterPreview::Impl::render(int ssWidth, int ssHeight)
{
    ssColor.assign(static_cast<std::size_t>(ssWidth) * static_cast<std::size_t>(ssHeight) * 4u, 0);
    ssDepth.assign(static_cast<std::size_t>(ssWidth) * static_cast<std::size_t>(ssHeight), 0.0f);

    const Vec3 target = vec(0.0f, 0.92f, 0.0f);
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
    const Vec3 lightA = normalize(vec(-0.35f, 0.78f, 0.55f));
    const Vec3 lightB = normalize(vec(0.60f, 0.20f, -0.65f));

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
}

int CharacterPreview::width() const { return m_impl->width; }
int CharacterPreview::height() const { return m_impl->height; }

void CharacterPreview::update(float deltaSeconds, const Input& input)
{
    Impl& s = *m_impl;
    if (s.width < 1 || s.height < 1) return;

    const bool dragging = std::fabs(input.dragX) > 0.0f || std::fabs(input.dragY) > 0.0f;

    if (dragging) {
        s.yaw -= input.dragX * 0.009f;
        s.pitch = clampf(s.pitch + input.dragY * 0.007f, -1.15f, 1.15f);
    }
    if (std::fabs(input.wheel) > 0.0f)
        s.dist = clampf(s.dist * std::exp(-input.wheel * 0.12f), 1.45f, 7.5f);

    if (s.autoRotate && !dragging)
        s.yaw += std::max(0.0f, deltaSeconds) * 0.45f;

    if (s.yaw > 2.0f * kPi) s.yaw -= 2.0f * kPi;
    if (s.yaw < -2.0f * kPi) s.yaw += 2.0f * kPi;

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
}

const std::uint8_t* CharacterPreview::pixels() const { return m_impl->pixels.data(); }

std::size_t CharacterPreview::pixelBytes() const { return m_impl->pixels.size(); }

bool CharacterPreview::loadObj(const char* path)
{
    if (!path || !*path) return false;
    std::ifstream file(path);
    if (!file) return false;

    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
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
            if (row >> p.x >> p.y >> p.z) positions.push_back(p);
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
                    loaded.vertices.push_back(Vertex{ triPos[k], n, modelColor });
                    loaded.indices.push_back(static_cast<std::uint32_t>(loaded.vertices.size() - 1));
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

    m_impl->mesh = std::move(loaded);
    m_impl->externalModel = true;
    resetView();
    m_impl->dist = 3.9f;
    return true;
}

bool CharacterPreview::hasExternalModel() const
{
    return m_impl->externalModel;
}

void CharacterPreview::resetView()
{
    m_impl->yaw = 0.62f;
    m_impl->pitch = 0.06f;
    m_impl->dist = 3.9f;
}

float CharacterPreview::zoom() const { return m_impl->dist; }
void CharacterPreview::setZoom(float distance) { m_impl->dist = clampf(distance, 1.45f, 7.5f); }

void CharacterPreview::setSkeletonVisible(bool visible) { m_impl->showSkeleton = visible; }
bool CharacterPreview::skeletonVisible() const { return m_impl->showSkeleton; }

const std::vector<ScreenJoint>& CharacterPreview::projectedJoints() const
{
    return m_impl->screenJoints;
}

ScreenBounds CharacterPreview::projectedBounds() const
{
    return m_impl->screenBounds;
}

void CharacterPreview::setAutoRotate(bool enabled) { m_impl->autoRotate = enabled; }
bool CharacterPreview::autoRotate() const { return m_impl->autoRotate; }

void CharacterPreview::setMeshTint(float r, float g, float b)
{
    m_impl->tintR = clampf(r, 0.0f, 1.5f);
    m_impl->tintG = clampf(g, 0.0f, 1.5f);
    m_impl->tintB = clampf(b, 0.0f, 1.5f);
}

void CharacterPreview::getMeshTint(float& r, float& g, float& b) const
{
    r = m_impl->tintR;
    g = m_impl->tintG;
    b = m_impl->tintB;
}

} // namespace p3d
