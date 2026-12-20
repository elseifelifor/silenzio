#pragma once
// Silenzio — reads CCSPlayer_AimPunchServices and extrapolates the exact current punch.
//
// Game logic (client.dll):
//   0x853ca0 -> PunchAt(baseTick 0x48, baseFrac 0x4C, baseAngle 0x50, baseVel 0x5C, now)
//   0x852aa0 -> "now" = global tickCount (CGlobalVarsBase+0x44) + sub-tick fraction
//               (+0x38) for a predictable local pawn.
// The base angle is only a snapshot re-based at each shot, so using its raw frame delta
// misses the velocity integration/decay between shots. Extrapolating to "now" gives the
// punch the game itself applies to the view and bullets.

#include <cmath>
#include <cstdint>

#include "Silenzio/Memory/Memory.h"
#include "Silenzio/Config/BuildOffsets.h"
#include "Silenzio/Misc/GameState.h"
#include "Silenzio/Misc/PunchAt.h"

namespace Silenzio {
namespace PunchState {

struct State {
    bool  valid = false;
    int   baseTick = 0;
    float baseFrac = 0.f;
    float basePitch = 0.f, baseYaw = 0.f;   // QAngle at baseTick+baseFrac
    float velPitch = 0.f, velYaw = 0.f;     // deg/s at the base time
    bool  velOk = false;
    int   nowTick = 0;
    float nowFrac = 0.f;
    float elapsed = 0.f;                    // seconds since the base time (>= 0)
    float pitch = 0.f, yaw = 0.f;           // extrapolated punch at now (QAngle)
    float curVelPitch = 0.f, curVelYaw = 0.f; // decayed velocity at now (deg/s)
};

// Current game time in the tick domain used by PunchAt.
inline bool ReadGameNow(const Memory::Process& proc, uintptr_t clientBase,
                        int& tick, float& frac) {
    if (!clientBase || !bo::IsSet(bo::dwGlobalVars)) return false;
    uintptr_t gv = 0;
    if (!GameState::ReadChecked(proc, clientBase + bo::dwGlobalVars, gv) ||
        !GameState::PlausiblePtr(gv))
        return false;

    int t = 0;
    if (!GameState::ReadChecked(proc, gv + bo::globalVars_tickCount, t)) return false;
    if (t <= 0 || t > 1000000000) return false;

    float f = 0.f;
    const bool fracOk = GameState::ReadChecked(proc, gv + bo::globalVars_tickFraction, f) &&
                        std::isfinite(f) && f >= 0.f && f < 1.f;
    if (!fracOk) {
        // Fallback to the alternate fraction slot (the engine's non-predicted path uses
        // the next tick with this fraction).
        float alt = 0.f;
        if (GameState::ReadChecked(proc, gv + bo::globalVars_tickFractionAlt, alt) &&
            std::isfinite(alt) && alt >= 0.f && alt < 1.f) {
            tick = t + 1;
            frac = alt;
            return true;
        }
        frac = 0.f;
    }
    tick = t;
    frac = f;
    return true;
}

inline bool Read(const Memory::Process& proc, uintptr_t clientBase,
                 uintptr_t punchSvc, State& out) {
    out = {};
    if (!GameState::PlausiblePtr(punchSvc) || !clientBase) return false;

    int baseTick = 0;
    if (!GameState::ReadChecked(proc, punchSvc + bo::aimPunchPredictableBaseTick, baseTick))
        return false;
    if (baseTick < 0) return false;

    float baseFrac = 0.f;
    if (!GameState::ReadChecked(proc, punchSvc + bo::aimPunchPredictableBaseTickInterpAmount,
                                baseFrac))
        return false;
    if (!std::isfinite(baseFrac) || baseFrac < 0.f || baseFrac >= 1.f) baseFrac = 0.f;

    float bp = 0.f, by = 0.f;
    if (!GameState::ReadChecked(proc, punchSvc + bo::aimPunchPredictableBaseAngle + 0, bp) ||
        !GameState::ReadChecked(proc, punchSvc + bo::aimPunchPredictableBaseAngle + 4, by))
        return false;
    if (!std::isfinite(bp) || !std::isfinite(by) || std::fabs(bp) > 360.f || std::fabs(by) > 360.f)
        return false;

    float vp = 0.f, vy = 0.f;
    const bool velOk =
        GameState::ReadChecked(proc, punchSvc + bo::aimPunchPredictableBaseAngleVel + 0, vp) &&
        GameState::ReadChecked(proc, punchSvc + bo::aimPunchPredictableBaseAngleVel + 4, vy) &&
        std::isfinite(vp) && std::isfinite(vy) && std::fabs(vp) < 5000.f && std::fabs(vy) < 5000.f;
    if (!velOk) { vp = 0.f; vy = 0.f; }

    int nowTick = 0;
    float nowFrac = 0.f;
    if (!ReadGameNow(proc, clientBase, nowTick, nowFrac)) return false;

    const float elapsedTicks = static_cast<float>(nowTick - baseTick) + (nowFrac - baseFrac);
    float elapsed = elapsedTicks * Punch::kTickInterval;
    if (elapsed < 0.f) elapsed = 0.f;
    if (elapsed > 10.f) elapsed = 10.f;

    float p = 0.f, y = 0.f;
    Punch::PunchAfter(bp, by, vp, vy, elapsed, p, y);
    float cvp = 0.f, cvy = 0.f;
    Punch::VelocityAfter(vp, vy, elapsed, cvp, cvy);

    out.valid = true;
    out.baseTick = baseTick;
    out.baseFrac = baseFrac;
    out.basePitch = bp;
    out.baseYaw = by;
    out.velPitch = vp;
    out.velYaw = vy;
    out.velOk = velOk;
    out.nowTick = nowTick;
    out.nowFrac = nowFrac;
    out.elapsed = elapsed;
    out.pitch = p;
    out.yaw = y;
    out.curVelPitch = cvp;
    out.curVelYaw = cvy;
    return true;
}

} // namespace PunchState
} // namespace Silenzio
