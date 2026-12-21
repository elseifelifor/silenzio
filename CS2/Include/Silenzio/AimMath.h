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

struct ScreenPoint {
    bool  ok = false;
    float x = 0.f, y = 0.f; // pixels, origin top-left
    float w = 0.f;          // clip-space depth (> 0 when in front)
};

// Projects one world point through the row-major view matrix. Off-screen points
// still project (finite pixel coordinates) as long as w > 0; callers decide if
// the point is inside the viewport.
inline ScreenPoint ProjectPoint(const float* m, float x, float y, float z, int screenW, int screenH) {
    ScreenPoint out;
    if (!m || screenW <= 0 || screenH <= 0) return out;
    const float cw = ClipW(m, x, y, z);
    if (!(cw > 0.001f)) return out;
    const float cx = m[0] * x + m[1] * y + m[2] * z + m[3];
    const float cy = m[4] * x + m[5] * y + m[6] * z + m[7];
    const float invW = 1.f / cw;
    const float sx = static_cast<float>(screenW) * 0.5f +
                     cx * invW * (static_cast<float>(screenW) * 0.5f);
    const float sy = static_cast<float>(screenH) * 0.5f -
                     cy * invW * (static_cast<float>(screenH) * 0.5f);
    if (!Finite2(sx, sy) || !std::isfinite(cw)) return out;
    out.ok = true;
    out.x = sx;
    out.y = sy;
    out.w = cw;
    return out;
}

// Perspective-correct view-relative direction to a world point, in degrees.
// yawDeg   : + = target is to the right of the view centre
// pitchDeg : + = target is above the view centre
// angleDeg : total angle between the view forward and the target direction
struct AimAngles {
    bool  ok = false;
    float yawDeg = 0.f;
    float pitchDeg = 0.f;
    float angleDeg = 0.f;
};

inline AimAngles AnglesToPoint(const float* m, float x, float y, float z) {
    AimAngles out;
    if (!m) return out;
    const float lx = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
    const float ly = std::sqrt(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]);
    const float lw = std::sqrt(m[12] * m[12] + m[13] * m[13] + m[14] * m[14]);
    if (!(lx > 1e-5f) || !(ly > 1e-5f) || !(lw > 1e-5f)) return out;
    const float cx = m[0] * x + m[1] * y + m[2] * z + m[3];
    const float cy = m[4] * x + m[5] * y + m[6] * z + m[7];
    const float cw = m[12] * x + m[13] * y + m[14] * z + m[15];
    // Camera-local components after undoing the row scales.
    const float vx = cx / lx;
    const float vy = cy / ly;
    const float vz = cw / lw;
    if (!(vz > 1e-4f) || !std::isfinite(vx) || !std::isfinite(vy) || !std::isfinite(vz))
        return out;
    const float flat = std::sqrt(vx * vx + vz * vz);
    out.yawDeg   = std::atan2(vx, vz) * 180.f / kPi;
    out.pitchDeg = std::atan2(vy, flat) * 180.f / kPi;
    out.angleDeg = std::atan2(std::hypot(vx, vy), vz) * 180.f / kPi;
    out.ok = std::isfinite(out.yawDeg) && std::isfinite(out.pitchDeg) &&
             std::isfinite(out.angleDeg);
    return out;
}

// Angular radius (degrees) of a sphere of worldRadius at camera-space depth.
inline float AngularRadiusDeg(float worldRadius, float depth) {
    if (!(worldRadius > 0.f) || !(depth > 0.001f)) return 0.f;
    return std::atan2(worldRadius, depth) * 180.f / kPi;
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

// Convert a linear interpolation parameter on a projected segment to the
// corresponding parameter on the original world segment.
inline float ScreenSegmentToWorldT(float screenT, float aW, float bW) {
    screenT = std::clamp(screenT, 0.f, 1.f);
    if (!(aW > 0.f) || !(bW > 0.f) || !std::isfinite(aW) || !std::isfinite(bW))
        return screenT;
    const float denom = bW * (1.f - screenT) + aW * screenT;
    return (denom > 1e-6f)
        ? std::clamp(screenT * aW / denom, 0.f, 1.f)
        : screenT;
}

// Normalised distance of the crosshair (cx,cy) to one sphere: <= 1 means inside.
inline float SphereNorm(const BoneSample& b, float cx, float cy, float worldR, float focalPx) {
    if (!b.ok || !(b.w > 0.f) || !std::isfinite(b.w) || !Finite2(b.sx, b.sy)) return INFINITY;
    const float r = RadiusPx(worldR, focalPx, b.w);
    if (r < 0.5f) return INFINITY;
    return std::hypot(cx - b.sx, cy - b.sy) / r;
}

// Normalised distance to a capsule (segment + radius), radius taken at the closest point.
inline float CapsuleNorm(const BoneSample& a, const BoneSample& b, float cx, float cy,
                         float worldR, float focalPx) {
    if (!a.ok || !b.ok || !(a.w > 0.f) || !(b.w > 0.f) ||
        !std::isfinite(a.w) || !std::isfinite(b.w) ||
        !Finite2(a.sx, a.sy) || !Finite2(b.sx, b.sy)) return INFINITY;
    float screenT = 0.f;
    const float d = DistPointSeg(cx, cy, a.sx, a.sy, b.sx, b.sy, screenT);
    const float worldT = ScreenSegmentToWorldT(screenT, a.w, b.w);
    const float w = a.w + (b.w - a.w) * worldT;
    const float r = RadiusPx(worldR, focalPx, w);
    if (r < 0.5f) return INFINITY;
    return d / r;
}

// Actual crosshair hit: which bone/segment produced the best normalised distance
// and the perspective-correct world-segment parameter t (0..1) at the closest point.
// norm may be > 1 when
// nothing is hit; a/b are still the closest valid segment so callers can find
// the real world point under the crosshair (e.g. for smoke occlusion).
struct HitResult {
    bool    hit = false;
    int8_t  a = -1, b = -1;
    float   t = 0.f;
    float   norm = INFINITY;
};

inline void ConsiderSphereHit(const BoneSample& bone, float cx, float cy,
                              float worldR, float focalPx, HitResult& out) {
    const float n = SphereNorm(bone, cx, cy, worldR, focalPx);
    if (n < out.norm) {
        out.norm = n;
        out.a = out.b = static_cast<int8_t>(Head);
        out.t = 0.f;
    }
}

inline void ConsiderCapsuleHit(const BoneSample* bones, const Seg& s, float cx, float cy,
                               float worldR, float focalPx, HitResult& out) {
    const BoneSample& a = bones[s.a];
    const BoneSample& b = bones[s.b];
    const float n = CapsuleNorm(a, b, cx, cy, worldR, focalPx);
    if (!std::isfinite(n) || n >= out.norm) return;
    float screenT = 0.f;
    DistPointSeg(cx, cy, a.sx, a.sy, b.sx, b.sy, screenT);
    // The nearest point was found on the projected segment. Convert its screen
    // interpolation parameter back to the world segment parameter before the
    // caller interpolates world positions (important when endpoint depths differ).
    const float worldT = ScreenSegmentToWorldT(screenT, a.w, b.w);
    out.norm = n;
    out.a = s.a;
    out.b = s.b;
    out.t = worldT;
}

template <size_t N>
inline void ConsiderChainHits(const BoneSample* bones, const Seg (&segs)[N], float cx, float cy,
                              float worldR, float focalPx, HitResult& out) {
    for (const Seg& s : segs)
        ConsiderCapsuleHit(bones, s, cx, cy, worldR, focalPx, out);
}

inline HitResult CrosshairHit(const BoneSample* bones, int mask, float cx, float cy,
                              float focalPx, const Radii& r = Radii{}) {
    HitResult out;
    if (!bones || !(focalPx > 0.f)) return out;
    if (mask & ZHead) ConsiderSphereHit(bones[Head], cx, cy, r.head, focalPx, out);
    if (mask & ZBody) ConsiderChainHits(bones, kBodySegs, cx, cy, r.body, focalPx, out);
    if (mask & ZLegs) ConsiderChainHits(bones, kLegSegs,  cx, cy, r.legs, focalPx, out);
    if (mask & ZArms) ConsiderChainHits(bones, kArmSegs,  cx, cy, r.arms, focalPx, out);
    out.hit = out.norm <= 1.f;
    return out;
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
    return CrosshairHit(bones, mask, cx, cy, focalPx, r).norm;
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
