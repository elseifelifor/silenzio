#pragma once
// Silenzio — AimMath.h : pure functions, no Windows / ImGui / memory access.
// Checkable without the game (see CS2/Tests/aimmath_test.cpp).
//
// Conventions
//   view matrix : row-major float[16] as read from client.dll (rows 0..3).
//                 clip.x = row0.p + m[3], clip.w = row3.p + m[15]  (w = view depth)
//   screen      : pixels, origin top-left, +y down
//   angles      : degrees
//   bone slots  : EspSystem order (kBoneIndex in ESP.cpp), see enum Slot

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace Silenzio {
namespace AimMath {

constexpr int   kBones   = 16;
constexpr float kPi      = 3.14159265358979f;
constexpr float kDefaultYaw = 0.022f; // [MINE] m_yaw cvar default; counts*sens*yaw = degrees

enum Slot : int {
    Head = 0, Neck, Spine2, Spine, Pelvis,
    LUpper, LFore, LHand, RUpper, RFore, RHand,
    LThigh, LCalf, LFoot, RThigh, RCalf
};

enum ZoneBit : int { ZHead = 1, ZBody = 2, ZLegs = 4, ZArms = 8 };

struct Seg { int8_t a, b; };

inline constexpr Seg kBodySegs[] = { {Neck, Spine2}, {Spine2, Spine}, {Spine, Pelvis} };
inline constexpr Seg kLegSegs[]  = { {Pelvis, LThigh}, {LThigh, LCalf}, {LCalf, LFoot},
                                     {Pelvis, RThigh}, {RThigh, RCalf} };
inline constexpr Seg kArmSegs[]  = { {Neck, LUpper}, {LUpper, LFore}, {LFore, LHand},
                                     {Neck, RUpper}, {RUpper, RFore}, {RFore, RHand} };

// Aim-point candidates per zone (the bone nearest the crosshair wins).
inline constexpr int8_t kHeadAim[] = { Head };
inline constexpr int8_t kBodyAim[] = { Spine2, Spine, Pelvis };
inline constexpr int8_t kLegsAim[] = { LThigh, LCalf, RThigh, RCalf };
inline constexpr int8_t kArmsAim[] = { LUpper, LFore, RUpper, RFore };

// World-unit radii of the hit volumes. UNCALIBRATED starting values, tune in game.
struct Radii {
    float head = 4.0f;
    float body = 9.0f;
    float legs = 5.5f;
    float arms = 3.5f;
};

struct BoneSample {
    bool  ok = false;
    float sx = 0.f, sy = 0.f; // screen
    float w  = 0.f;           // clip-space depth, > 0 when in front of the camera
};

inline bool Finite2(float a, float b) { return std::isfinite(a) && std::isfinite(b); }

// ---- projection helpers -------------------------------------------------------

// Clip-space w of a world point.
inline float ClipW(const float* m, float x, float y, float z) {
    return m[12] * x + m[13] * y + m[14] * z + m[15];
}

// Pixels per unit tangent at the crosshair, i.e. (W/2) * |row0| / |row3|.
// Returns 0 when the matrix is unusable. Follows zoom/FOV changes automatically.
inline float FocalPx(const float* m, int screenW) {
    if (!m || screenW <= 0) return 0.f;
    const float r0 = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
    const float r3 = std::sqrt(m[12] * m[12] + m[13] * m[13] + m[14] * m[14]);
    if (!std::isfinite(r0) || !std::isfinite(r3) || r3 < 1e-4f || r0 < 1e-4f) return 0.f;
    return 0.5f * static_cast<float>(screenW) * r0 / r3;
}

// FOV given in degrees (angle from the crosshair, i.e. a radius) -> pixel radius.
inline float FovDegToPx(const float* m, float fovDeg, int screenW) {
    const float f = FocalPx(m, screenW);
    if (f <= 0.f) return 0.f;
    const float d = std::clamp(fovDeg, 0.01f, 85.f);
    return std::tan(d * kPi / 180.f) * f;
}

// Pixel offset from the crosshair -> angle in degrees.
inline float PxToDeg(float px, float focalPx) {
    return std::atan2(px, focalPx) * 180.f / kPi;
}

// Pixel offset -> raw mouse counts. Falls back to 1 count per pixel when focal or
// sensitivity is unknown (the behaviour before this change).
inline float PxToCounts(float px, float focalPx, float sens, float yaw = kDefaultYaw) {
    if (!(focalPx > 0.f) || !(sens > 0.f) || !(yaw > 0.f)) return px;
    return PxToDeg(px, focalPx) / (sens * yaw);
}

// ---- smoothing / sub-pixel -------------------------------------------------------

// Frame-rate independent smoothing. smooth <= 1 snaps. The mapping smooth -> rate
// (60/smooth per second) is a tuning choice, not a game value.
inline float SmoothAlpha(float smooth, float dt) {
    if (!(smooth > 1.01f)) return 1.f;
    const float d = std::clamp(dt, 0.0005f, 0.05f);
    return 1.f - std::exp(-(60.f / smooth) * d);
}

// Adds v to the residual and returns the whole part; the fractional rest stays in
// `residual` for the next frame (sub-pixel error accumulation).
inline int TakeWhole(float v, float& residual) {
    residual += v;
    const float whole = std::trunc(residual);
    residual -= whole;
    return static_cast<int>(whole);
}

// ---- geometry ----------------------------------------------------------------------

// Distance from point p to segment ab; t receives the clamped parameter on ab.
inline float DistPointSeg(float px, float py, float ax, float ay, float bx, float by, float& t) {
    const float vx = bx - ax, vy = by - ay;
    const float len2 = vx * vx + vy * vy;
    t = 0.f;
    if (len2 > 1e-6f) t = std::clamp(((px - ax) * vx + (py - ay) * vy) / len2, 0.f, 1.f);
    const float qx = ax + vx * t, qy = ay + vy * t;
    return std::hypot(px - qx, py - qy);
}

// Distance from a 3D point to segment ab; t receives the clamped parameter on ab.
inline float DistPointSeg3D(float px, float py, float pz,
                            float ax, float ay, float az,
                            float bx, float by, float bz, float& t) {
    const float vx = bx - ax, vy = by - ay, vz = bz - az;
    const float len2 = vx * vx + vy * vy + vz * vz;
    t = 0.f;
    if (len2 > 1e-6f)
        t = std::clamp(((px - ax) * vx + (py - ay) * vy + (pz - az) * vz) / len2, 0.f, 1.f);
    const float qx = ax + vx * t, qy = ay + vy * t, qz = az + vz * t;
    const float dx = px - qx, dy = py - qy, dz = pz - qz;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

inline float RadiusPx(float worldRadius, float focalPx, float w) {
    return (w > 0.001f) ? worldRadius * focalPx / w : 0.f;
}

// Normalised distance of the crosshair (cx,cy) to one sphere: <= 1 means inside.
inline float SphereNorm(const BoneSample& b, float cx, float cy, float worldR, float focalPx) {
    if (!b.ok || !Finite2(b.sx, b.sy)) return INFINITY;
    const float r = RadiusPx(worldR, focalPx, b.w);
    if (r < 0.5f) return INFINITY;
    return std::hypot(cx - b.sx, cy - b.sy) / r;
}

// Normalised distance to a capsule (segment + radius), radius taken at the closest point.
inline float CapsuleNorm(const BoneSample& a, const BoneSample& b, float cx, float cy,
                         float worldR, float focalPx) {
    if (!a.ok || !b.ok || !Finite2(a.sx, a.sy) || !Finite2(b.sx, b.sy)) return INFINITY;
    float t = 0.f;
    const float d = DistPointSeg(cx, cy, a.sx, a.sy, b.sx, b.sy, t);
    const float w = a.w + (b.w - a.w) * t;
    const float r = RadiusPx(worldR, focalPx, w);
    if (r < 0.5f) return INFINITY;
    return d / r;
}

template <size_t N>
inline float ChainNorm(const BoneSample* bones, const Seg (&segs)[N], float cx, float cy,
                       float worldR, float focalPx) {
    float best = INFINITY;
    for (const Seg& s : segs)
        best = std::min(best, CapsuleNorm(bones[s.a], bones[s.b], cx, cy, worldR, focalPx));
    return best;
}

// Smallest normalised distance over every zone enabled in `mask`. <= 1 means the
// crosshair is inside a hit volume. INFINITY when nothing usable.
inline float CrosshairNorm(const BoneSample* bones, int mask, float cx, float cy,
                           float focalPx, const Radii& r = Radii{}) {
    float best = INFINITY;
    if (mask & ZHead) best = std::min(best, SphereNorm(bones[Head], cx, cy, r.head, focalPx));
    if (mask & ZBody) best = std::min(best, ChainNorm(bones, kBodySegs, cx, cy, r.body, focalPx));
    if (mask & ZLegs) best = std::min(best, ChainNorm(bones, kLegSegs,  cx, cy, r.legs, focalPx));
    if (mask & ZArms) best = std::min(best, ChainNorm(bones, kArmSegs,  cx, cy, r.arms, focalPx));
    return best;
}

// Picks the aim bone among every zone enabled in `mask`: the one with the smallest
// screen distance to the crosshair. Returns -1 when none is usable.
template <size_t N>
inline void ConsiderBones(const BoneSample* bones, const int8_t (&slots)[N], float cx, float cy,
                          float& bestDist, int& bestSlot) {
    for (int8_t s : slots) {
        const BoneSample& b = bones[s];
        if (!b.ok || !Finite2(b.sx, b.sy)) continue;
        const float d = std::hypot(b.sx - cx, b.sy - cy);
        if (d < bestDist) { bestDist = d; bestSlot = s; }
    }
}

inline int PickAimBone(const BoneSample* bones, int mask, float cx, float cy, float& outDist) {
    float best = INFINITY;
    int slot = -1;
    if (mask & ZHead) ConsiderBones(bones, kHeadAim, cx, cy, best, slot);
    if (mask & ZBody) ConsiderBones(bones, kBodyAim, cx, cy, best, slot);
    if (mask & ZLegs) ConsiderBones(bones, kLegsAim, cx, cy, best, slot);
    if (mask & ZArms) ConsiderBones(bones, kArmsAim, cx, cy, best, slot);
    outDist = best;
    return slot;
}

} // namespace AimMath
} // namespace Silenzio
