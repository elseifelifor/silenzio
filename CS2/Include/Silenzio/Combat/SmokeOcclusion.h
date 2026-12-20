#pragma once
// Silenzio — SmokeOcclusion.h : active smoke spheres from memory + segment/sphere test.
//
// Entity class comes from the same CEntityInstance -> identity -> designer name path
// ESP.cpp uses for dropped weapons ("smokegrenade_projectile"). Smoke offsets in
// BuildOffsets.h are [DUMP] and not verified live: on mismatch Collect finds nothing and
// the gate falls back to visibility only.

#include <cmath>
#include <cstdint>
#include <cstring>

#include "Silenzio/Memory/Memory.h"
#include "Silenzio/Misc/GameState.h"
#include "Silenzio/AimMath.h"

namespace Silenzio {
namespace SmokeOcclusion {

constexpr int kMaxSpheres = 24;

struct Sphere { float x, y, z, r; };

struct List {
    Sphere s[kMaxSpheres]{};
    int count = 0;
};

struct Vec3f { float x, y, z; };

inline bool InWorld(float x, float y, float z) {
    return std::isfinite(x) && std::isfinite(y) && std::isfinite(z) &&
           x > -20000.f && x < 20000.f &&
           y > -20000.f && y < 20000.f &&
           z > -2000.f  && z < 20000.f;
}

// True when the segment eye -> target passes through any active smoke sphere.
inline bool Occluded(const Vec3f& eye, const Vec3f& target, const List& list) {
    for (int i = 0; i < list.count && i < kMaxSpheres; ++i) {
        const Sphere& s = list.s[i];
        if (!(s.r > 0.f)) continue;
        float t = 0.f;
        const float d = AimMath::DistPointSeg3D(s.x, s.y, s.z,
                                                eye.x, eye.y, eye.z,
                                                target.x, target.y, target.z, t);
        if (d <= s.r) return true;
    }
    return false;
}

// Scans non-player entity indices 64..1024 and fills `out` with active smoke spheres.
inline int Collect(const Memory::Process& proc, uintptr_t entityList, float radius, List& out) {
    out.count = 0;
    if (!GameState::PlausiblePtr(entityList) || !(radius > 0.f)) return 0;

    for (int i = 64; i <= 1024 && out.count < kMaxSpheres; ++i) {
        const uintptr_t ent = GameState::EntityByIndex(proc, entityList, static_cast<uint32_t>(i));
        if (!ent) continue;

        // The effect flag is the cheapest reject: most entities fail here.
        uint8_t did = 0;
        if (!GameState::ReadChecked(proc, ent + bo::m_bDidSmokeEffect, did) || !did) continue;

        // designer name through CEntityInstance -> identity (same path as ESP.cpp)
        char cname[64]{};
        bool isSmoke = false;
        const uintptr_t identity = proc.Read<uintptr_t>(ent + bo::CEntityInstance_m_pEntity);
        if (GameState::PlausiblePtr(identity)) {
            for (uintptr_t noff : bo::identityNameCandidates) {
                const uintptr_t np = proc.Read<uintptr_t>(identity + noff);
                if (!GameState::PlausiblePtr(np)) continue;
                if (!proc.Read(np, cname, sizeof(cname) - 1)) continue;
                cname[sizeof(cname) - 1] = '\0';
                if (std::strstr(cname, "smokegrenade_projectile") ||
                    std::strstr(cname, "SmokeGrenadeProjectile")) {
                    isSmoke = true;
                    break;
                }
            }
        }
        if (!isSmoke) continue;

        Vec3f pos{}; // 3 floats, same layout as the game's Vector
        if (!GameState::ReadChecked(proc, ent + bo::m_vSmokeDetonationPos, pos)) continue;
        if (!InWorld(pos.x, pos.y, pos.z)) continue;
        out.s[out.count++] = { pos.x, pos.y, pos.z, radius };
    }
    return out.count;
}

// Throttled refresh: the scan is ~1k entity reads and smoke positions are static while
// the effect is active, so re-scan at most every `intervalMs`.
inline void UpdateCached(const Memory::Process& proc, uintptr_t entityList, float radius,
                         double nowMs, double& lastMs, List& list, int intervalMs = 150) {
    if (!entityList) {
        list.count = 0;
        lastMs = nowMs;
        return;
    }
    if (lastMs < 0.0 || nowMs - lastMs >= static_cast<double>(intervalMs)) {
        lastMs = nowMs;
        Collect(proc, entityList, radius, list);
    }
}

} // namespace SmokeOcclusion
} // namespace Silenzio
