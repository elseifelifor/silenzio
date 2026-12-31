#pragma once
// Silenzio - Misc/GrenadeTrajectory.h : pure CS2 grenade flight prediction.
//
// No Windows / ImGui / process access, so it can be unit-tested without the
// game. Physics constants are the measured CS2 values (2026):
//   * gravity 320 u/s^2 (0.4 * sv_gravity 800), no air drag, 2 substeps per tick
//   * bounce elasticity 0.45 on every surface
//   * base throw velocity 750 * 0.9 = 675 u/s; strength 1 / 0.5 / 0
//     -> 675 / 438.75 / 202.5 u/s (factor 0.3 + 0.7 * strength)
//   * +10 deg upward pitch bias at level aim, tapering to 0 at +-90 deg
//   * 1.25x player velocity inheritance, eye lowered by 12*(1-strength)
// The world collision uses a ground plane at the player's floor height plus
// optional AABB wall/prop colliders supplied by the map collider provider;
// rays are traced against boxes every substep and the velocity is reflected
// with the same elasticity, so throws aimed at walls bounce correctly.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Silenzio {
namespace GrenadeTrajectory {

struct Vec3 {
    float x = 0.f, y = 0.f, z = 0.f;
};

inline Vec3 Add(Vec3 a, Vec3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline Vec3 Sub(Vec3 a, Vec3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline Vec3 Mul(Vec3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
inline float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float Len(Vec3 a) { return std::sqrt(Dot(a, a)); }
inline bool Finite(Vec3 a) {
    return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z);
}

// CS2 item definition indices of the throwable grenades.
inline bool IsGrenadeDefIndex(int def) { return def >= 43 && def <= 48; }

// Impact-effect radius (world units) shown for grenades whose area matters:
// molotov/incendiary fire zone, flashbang blind radius and decoy sound radius.
// Smoke and HE deliberately return 0 (no radius overlay requested).
inline float ImpactRadiusForDefIndex(int def) {
    switch (def) {
    case 43: return 512.f; // flashbang
    case 46: return 150.f; // molotov fire area
    case 47: return 320.f; // decoy fake-sound radius
    case 48: return 150.f; // incendiary fire area
    default: return 0.f;   // HE / smoke: no radius display
    }
}

inline bool HasImpactRadius(int def) { return ImpactRadiusForDefIndex(def) > 0.f; }

inline void ColorForDefIndex(int def, float out[3]) {
    switch (def) {
    case 43: out[0] = 1.00f; out[1] = 0.93f; out[2] = 0.35f; break; // flashbang
    case 44: out[0] = 0.42f; out[1] = 0.90f; out[2] = 0.42f; break; // HE
    case 45: out[0] = 0.82f; out[1] = 0.86f; out[2] = 0.92f; break; // smoke
    case 46: out[0] = 1.00f; out[1] = 0.46f; out[2] = 0.14f; break; // molotov
    case 47: out[0] = 0.88f; out[1] = 0.50f; out[2] = 0.96f; break; // decoy
    case 48: out[0] = 1.00f; out[1] = 0.56f; out[2] = 0.15f; break; // incendiary
    default: out[0] = 0.90f; out[1] = 0.90f; out[2] = 0.95f; break;
    }
}

// Axis-aligned world collision box (walls/floors/props supplied by map
// colliders). Reflection uses the same elasticity as the ground.
struct Box {
    Vec3 min{};
    Vec3 max{};
};

struct CollisionHit {
    bool hit = false;
    float t = 0.f;      // 0..1 along the traced segment
    Vec3 point{};
    Vec3 normal{};
};

// Ray vs AABB slab test; returns the first entry point in (0,1].
inline bool TraceBoxes(const Box* boxes, int count, Vec3 from, Vec3 to, CollisionHit& out) {
    out = CollisionHit{};
    if (!boxes || count <= 0) return false;
    const Vec3 d = Sub(to, from);
    bool found = false;
    float bestT = 1.f + 1e-5f;
    Vec3 bestNormal{};
    for (int i = 0; i < count; ++i) {
        const Box& b = boxes[i];
        if (!Finite(b.min) || !Finite(b.max)) continue;
        float tmin = 0.f, tmax = 1.f;
        Vec3 n{};
        bool miss = false;
        const float orig[3] = { from.x, from.y, from.z };
        const float dir[3] = { d.x, d.y, d.z };
        const float lo[3] = { b.min.x, b.min.y, b.min.z };
        const float hi[3] = { b.max.x, b.max.y, b.max.z };
        for (int a = 0; a < 3; ++a) {
            if (std::fabs(dir[a]) < 1e-7f) {
                if (orig[a] < lo[a] || orig[a] > hi[a]) { miss = true; break; }
                continue;
            }
            const float inv = 1.f / dir[a];
            float t1 = (lo[a] - orig[a]) * inv;
            float t2 = (hi[a] - orig[a]) * inv;
            float face = -1.f;
            if (t1 > t2) { std::swap(t1, t2); face = 1.f; }
            if (t1 > tmin) {
                tmin = t1;
                n = { 0.f, 0.f, 0.f };
                if (a == 0) n.x = face; else if (a == 1) n.y = face; else n.z = face;
            }
            if (t2 < tmax) tmax = t2;
            if (tmin > tmax) { miss = true; break; }
        }
        if (miss) continue;
        // Origin inside the box: push out along the shallowest axis if possible.
        if (tmin <= 0.f) continue;
        if (tmin < bestT) {
            bestT = tmin;
            bestNormal = n;
            found = true;
        }
    }
    if (!found) return false;
    out.hit = true;
    out.t = std::clamp(bestT, 0.f, 1.f);
    out.point = Add(from, Mul(d, out.t));
    out.normal = bestNormal;
    return true;
}

struct Params {
    Vec3  eye{};                       // camera eye in world units
    Vec3  forward{ 1.f, 0.f, 0.f };   // camera forward (need not be normalized)
    Vec3  playerVel{};                 // local pawn velocity (u/s)
    float throwStrength = 1.f;         // 0 underhand, 0.5 medium, 1 full
    float groundZ = 0.f;               // floor plane under the player
    int   maxBounces = 5;
    float maxTime = 4.f;
    // Optional world wall/prop boxes. When present, the flight reflects off
    // them (wall bounce) before continuing; empty = ground-only fallback.
    const Box* boxes = nullptr;
    int        boxCount = 0;
};

struct Bounce {
    Vec3  pos{};
    float time = 0.f;
};

struct Result {
    static constexpr int kMaxPoints = 320;
    static constexpr int kMaxBounces = 8;
    Vec3  points[kMaxPoints]{};
    float times[kMaxPoints]{};
    int   pointCount = 0;
    Bounce bounces[kMaxBounces]{};
    int   bounceCount = 0;
    Vec3  spawn{};
    Vec3  initialVel{};
    Vec3  restPos{};
    float restTime = 0.f;
    bool  stopped = false;
    bool  valid = false;
};

inline Result Compute(const Params& in) {
    Result out{};
    const float fl = Len(in.forward);
    if (!(fl > 1e-5f) || !std::isfinite(fl)) return out;
    const Vec3 fwd = Mul(in.forward, 1.f / fl);

    // Camera angles from the forward vector (Source: +pitch looks down).
    const float eyePitchDeg = -std::asin(std::clamp(fwd.z, -1.f, 1.f)) * 57.29577951f;
    const float yaw = std::atan2(fwd.y, fwd.x);
    const float pitchDeg = eyePitchDeg - (90.f - std::fabs(eyePitchDeg)) * (10.f / 90.f);
    const float kDeg2Rad = 0.01745329251f;
    const float cp = std::cos(pitchDeg * kDeg2Rad);
    const Vec3 dir{ cp * std::cos(yaw), cp * std::sin(yaw), -std::sin(pitchDeg * kDeg2Rad) };

    float s = std::clamp(in.throwStrength, 0.f, 1.f);
    if (std::fabs(s - 0.5f) <= 0.1f + 1e-6f) s = 0.5f; // native midpoint snap
    const float factor = 0.3f + 0.7f * s;              // 1 / 0.5 / 0
    const float base = std::clamp(750.f * 0.9f, 15.f, 750.f);
    const float speed = base * factor;

    Vec3 src = in.eye;
    src.z -= 12.f * (1.f - s);
    out.spawn = Add(src, Mul(dir, 16.f));
    out.initialVel = Add(Mul(dir, speed), Mul(in.playerVel, 1.25f));
    if (!Finite(out.spawn) || !Finite(out.initialVel)) return out;
    out.valid = true;

    constexpr float kGravity = 320.f;
    constexpr float kElasticity = 0.45f;
    constexpr float kRestSpeed = 20.f;
    constexpr float kRadius = 2.f;
    // Mirror the post-throw landing prediction (WorldEsp SimulateBallistic):
    // 1/64 tick, semi-implicit Euler with midpoint z, exact ground-fraction
    // interpolation and the same bounce damping, so the arc drawn before the
    // throw matches the one drawn after it.
    constexpr float kDt = 1.f / 64.f;
    constexpr float kDampSpeedSqr = 96000.f;
    constexpr float kDampAlong = 0.5f;

    const float maxTime = std::clamp(in.maxTime, 0.1f, 8.f);
    const int maxSteps = static_cast<int>(maxTime / kDt);
    const int maxBounces = std::clamp(in.maxBounces, 0, Result::kMaxBounces);

    Vec3 p = out.spawn;
    Vec3 v = out.initialVel;
    float t = 0.f;
    auto pushPoint = [&](const Vec3& q, float tt) {
        if (out.pointCount >= Result::kMaxPoints) return;
        out.points[out.pointCount] = q;
        out.times[out.pointCount] = tt;
        ++out.pointCount;
    };
    pushPoint(p, 0.f);

    int bounces = 0;
    bool done = false;
    for (int step = 1; step <= maxSteps && !done; ++step) {
        // Semi-implicit Euler with midpoint z, identical to the post-throw sim.
        const float newVz = v.z - kGravity * kDt;
        const Vec3 delta{ v.x * kDt, v.y * kDt, (v.z + newVz) * 0.5f * kDt };
        v.z = newVz;
        t += kDt;
        const Vec3 next = Add(p, delta);
        if (!Finite(next)) break;

        // Wall/prop collision: reflect the velocity across the box normal and
        // continue the flight from the contact point (CS2 grenade bounce).
        if (in.boxes && in.boxCount > 0) {
            CollisionHit hit{};
            if (TraceBoxes(in.boxes, in.boxCount, p, next, hit) && hit.hit) {
                const float vn = Dot(v, hit.normal);
                if (vn < 0.f) {
                    v = Sub(v, Mul(hit.normal, (1.f + kElasticity) * vn));
                }
                p = Add(hit.point, Mul(hit.normal, kRadius));
                if (out.bounceCount < Result::kMaxBounces)
                    out.bounces[out.bounceCount++] = { p, t };
                const float after = Len(v);
                ++bounces;
                pushPoint(p, t);
                if (after < kRestSpeed || bounces > maxBounces) {
                    out.stopped = true;
                    out.restPos = p;
                    out.restTime = t;
                    done = true;
                    break;
                }
                if ((step & 1) == 0) pushPoint(p, t);
                continue;
            }
        }

        bool hitGround = false;
        if (next.z <= in.groundZ + kRadius && v.z <= 0.f) {
            hitGround = true;
            // Exact ground-fraction interpolation, same as the post-throw sim.
            float frac = 1.f;
            const float dz = next.z - p.z;
            if (dz < -1e-6f)
                frac = std::clamp((p.z - (in.groundZ + kRadius)) / -dz, 0.f, 1.f);
            const Vec3 hitPos{ p.x + delta.x * frac, p.y + delta.y * frac,
                               in.groundZ + kRadius };

            // Ground normal is straight up: reflect z, keep xy, elasticity,
            // then the same high-speed bounce damping.
            Vec3 bounced{ v.x * kElasticity, v.y * kElasticity,
                          -v.z * kElasticity };
            const float speedSqr = Dot(bounced, bounced);
            if (speedSqr < kRestSpeed * kRestSpeed) {
                bounced = { 0.f, 0.f, 0.f };
            } else if (speedSqr > kDampSpeedSqr && bounced.z > 0.f) {
                const float along = bounced.z / std::sqrt(speedSqr);
                if (along > kDampAlong) {
                    const float scale = 1.f - along + kDampAlong;
                    bounced.x *= scale;
                    bounced.y *= scale;
                    bounced.z *= scale;
                }
            }
            v = bounced;

            const float rest = (1.f - frac) * kDt;
            p = Add(hitPos, Mul(bounced, rest));
            if (p.z < in.groundZ + kRadius) p.z = in.groundZ + kRadius;
            if (out.bounceCount < Result::kMaxBounces)
                out.bounces[out.bounceCount++] = { p, t };
            const float after = Len(v);
            ++bounces;
            pushPoint(p, t);
            if (after < kRestSpeed || bounces > maxBounces) {
                out.stopped = true;
                out.restPos = p;
                out.restTime = t;
                done = true;
                break;
            }
        } else if (next.z < in.groundZ + kRadius) {
            // Already below the floor with upward velocity (started too low):
            // clamp to the floor instead of falling through the plane.
            p = next;
            p.z = in.groundZ + kRadius;
        } else {
            p = next;
        }
        if ((step & 1) == 0 && !hitGround) pushPoint(p, t);
    }
    if (!done) {
        out.restPos = p;
        out.restTime = t;
        pushPoint(p, t);
    }
    return out;
}

// Extracts the world-space camera eye and forward from CS2's row-major 4x4
// view-projection matrix (rows 0/1 = scaled right/up, row 3 = forward + w).
// The scaling is derived from row lengths, so it works for any FOV/aspect.
inline bool CameraFromViewMatrix(const float* m, Vec3& eye, Vec3& forward) {
    if (!m) return false;
    Vec3 r{ m[0], m[1], m[2] };
    Vec3 u{ m[4], m[5], m[6] };
    Vec3 f{ m[12], m[13], m[14] };
    const float rs = Len(r), us = Len(u), fs = Len(f);
    if (!(rs > 1e-6f) || !(us > 1e-6f) || !(fs > 1e-6f)) return false;
    if (!std::isfinite(rs) || !std::isfinite(us) || !std::isfinite(fs)) return false;
    r = Mul(r, 1.f / rs);
    u = Mul(u, 1.f / us);
    f = Mul(f, 1.f / fs);
    if (std::fabs(Dot(r, u)) > 0.05f || std::fabs(Dot(r, f)) > 0.05f ||
        std::fabs(Dot(u, f)) > 0.05f)
        return false;
    const float tr = -m[3] / rs;
    const float tu = -m[7] / us;
    const float tf = -m[15] / fs;
    eye = Add(Add(Mul(r, tr), Mul(u, tu)), Mul(f, tf));
    forward = f;
    return Finite(eye) && Finite(forward);
}

} // namespace GrenadeTrajectory
} // namespace Silenzio
