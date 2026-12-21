#pragma once
// Silenzio - RecoilTracker.h : pure recoil-control state machine.
//
// No Windows / process / ImGui dependencies: this is the part of Aimbot's RCS that
// turns consecutive extrapolated punch samples into per-frame degree deltas. Keeping
// it pure lets recoil_punch_test exercise stop / restart behavior without the game.
//
// Rules:
//   * corrections are emitted only while shots > 0 and shots >= startBullet;
//   * shots == 0 resets the tracker immediately (no decaying-tail deltas);
//   * the first tracked frame of a spray only seeds the previous punch (no jump);
//   * a decreasing shot count is treated as a missed zero frame / new spray.

#include <cmath>
#include <algorithm>

namespace Silenzio {
namespace RecoilTracking {

struct Tracker {
    float prevPitch = 0.f;
    float prevYaw   = 0.f;
    int   lastShots = 0;
    bool  tracking  = false;

    void Reset() {
        prevPitch = 0.f;
        prevYaw   = 0.f;
        lastShots = 0;
        tracking  = false;
    }

    // Feeds one frame of sampled punch (degrees). Returns true when a delta was emitted;
    // degX/degY are always cleared first. `punchValid` is false when the game memory
    // could not be read this frame.
    bool Update(int shots, int startBullet, bool punchValid, float pitch, float yaw,
                float strengthX, float strengthY, float& degX, float& degY) {
        degX = 0.f;
        degY = 0.f;
        if (!std::isfinite(strengthX) || !std::isfinite(strengthY)) {
            Reset();
            return false;
        }
        strengthX = std::clamp(strengthX, 0.f, 1.f);
        strengthY = std::clamp(strengthY, 0.f, 1.f);
        if (startBullet < 1) startBullet = 1;

        if (shots <= 0 || shots < startBullet) {
            Reset();
            return false;
        }
        if (!punchValid || !std::isfinite(pitch) || !std::isfinite(yaw)) {
            Reset();
            return false;
        }

        // A new spray can start without us seeing a zero frame (fast tap / dropped
        // sample). Seed fresh instead of applying the whole jump as one giant delta.
        if (tracking && shots < lastShots) Reset();
        lastShots = shots;

        if (!tracking) {
            prevPitch = pitch;
            prevYaw = yaw;
            tracking = true;
            return false;
        }

        const float nextX = (yaw - prevYaw) * 2.f * strengthX;
        const float nextY = (pitch - prevPitch) * 2.f * strengthY;
        prevPitch = pitch;
        prevYaw = yaw;
        if (!std::isfinite(nextX) || !std::isfinite(nextY)) {
            Reset();
            return false;
        }
        degX = nextX;
        degY = nextY;
        return true;
    }
};

} // namespace RecoilTracking
} // namespace Silenzio
