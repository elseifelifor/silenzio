#pragma once
// Silenzio — CS2 aim-punch extrapolation (pure math, no Windows/game dependencies).
//
// Port of the game's PunchAt (client.dll 0x84daf0), validated against
// cs-spray-patterns/src/model/punch-cs2.ts and the CS2 demos (agreement ~1e-6 deg).
//
// The punch state is a base angle + base velocity stored at a base tick; the punch at any
// later time is computed on a fixed 128 Hz grid:
//   p = p * exp(-8/128)                   exponential decay per sample
//   p = p * (1 - (18/128)/|p|)            linear decay per sample (zero below 18/128)
//   p += (V(i-1) + V(i)) / 256            trapezoid of velocity, V(t)=vel*exp(-4.5 t)
//   |p| < 1/32 -> 0 ; each component clamped to +/-89 deg
// The bullet applies 2 * PunchAt; the game's reader flag doubles pitch/yaw/roll.

#include <algorithm>
#include <cmath>

namespace Silenzio {
namespace Punch {

constexpr float kTickInterval    = 1.f / 64.f;
constexpr float kSampleInterval  = 1.f / 128.f;
constexpr int   kSamplesCached   = 128;
constexpr float kPunchDecayExp   = 8.f;
constexpr float kPunchDecayLin   = 18.f;
constexpr float kVelocityDecay   = 4.5f;
constexpr float kVelocityCutoff  = 1.f / 32.f;
constexpr float kPunchLimit      = 89.f;

// Velocity after `t` seconds of exponential decay, zeroed below the engine cutoff.
inline void VelocityAfter(float velPitch, float velYaw, float t,
                          float& outPitch, float& outYaw) {
    const float dt = (t > 0.f) ? t : 0.f;
    const float scale = std::exp(-kVelocityDecay * dt);
    const float p = velPitch * scale;
    const float y = velYaw * scale;
    if (std::sqrt(p * p + y * y) < kVelocityCutoff) {
        outPitch = 0.f;
        outYaw   = 0.f;
        return;
    }
    outPitch = p;
    outYaw   = y;
}

// One 128 Hz decay step of the punch angle.
inline void DecayPunch(float& pitch, float& yaw, float expScale, float linearAmount) {
    pitch *= expScale;
    yaw   *= expScale;
    const float len = std::sqrt(pitch * pitch + yaw * yaw);
    if (len <= linearAmount) {
        pitch = 0.f;
        yaw   = 0.f;
        return;
    }
    const float s = 1.f - linearAmount / len;
    pitch *= s;
    yaw   *= s;
}

// Punch angle `elapsed` seconds after a base state (base pitch/yaw and base velocity).
// outPitch is the QAngle pitch (positive = down), outYaw the QAngle yaw (positive = left).
inline void PunchAfter(float basePitch, float baseYaw,
                       float velPitch, float velYaw,
                       float elapsed, float& outPitch, float& outYaw) {
    const float position = ((elapsed > 0.f) ? elapsed : 0.f) / kSampleInterval;
    const int   index    = static_cast<int>(std::floor(position));
    const float fraction = position - static_cast<float>(index);

    const float expScale = std::exp(-kPunchDecayExp * kSampleInterval);
    const float linear   = kPunchDecayLin * kSampleInterval;

    // Samples are generated up to min(index+1, kSamplesCached). Beyond the cache the
    // engine applies the exponential decay alone.
    const int maxI = std::min(index + 1, kSamplesCached);

    float sp = basePitch, sy = baseYaw;  // running sample
    float ap = basePitch, ay = baseYaw;  // sample[index]
    float bp = basePitch, by = baseYaw;  // sample[index + 1]

    if (index == 0) {
        ap = basePitch;
        ay = baseYaw;
    }

    for (int i = 1; i <= maxI; ++i) {
        DecayPunch(sp, sy, expScale, linear);
        float v0p = 0.f, v0y = 0.f, v1p = 0.f, v1y = 0.f;
        VelocityAfter(velPitch, velYaw, static_cast<float>(i - 1) * kSampleInterval, v0p, v0y);
        VelocityAfter(velPitch, velYaw, static_cast<float>(i) * kSampleInterval, v1p, v1y);
        sp += (v0p + v1p) * kSampleInterval * 0.5f;
        sy += (v0y + v1y) * kSampleInterval * 0.5f;
        if (i == index) {
            ap = sp;
            ay = sy;
        }
        if (i == index + 1) {
            bp = sp;
            by = sy;
        }
    }

    if (index >= maxI) {
        // Beyond the generated/cached samples: last sample decayed by expScale per step.
        const int extraA = index - maxI;       // >= 0
        const float scaleA = std::pow(expScale, static_cast<float>(extraA));
        const float scaleB = scaleA * expScale;
        ap = sp * scaleA;
        ay = sy * scaleA;
        bp = sp * scaleB;
        by = sy * scaleB;
    } else if (index + 1 > maxI) {
        // Defensive: should be covered by index >= maxI, kept for clarity.
        bp = sp;
        by = sy;
    }

    float pitch = ap + (bp - ap) * fraction;
    float yaw   = ay + (by - ay) * fraction;
    pitch = std::max(-kPunchLimit, std::min(kPunchLimit, pitch));
    yaw   = std::max(-kPunchLimit, std::min(kPunchLimit, yaw));

    if (std::sqrt(pitch * pitch + yaw * yaw) < kVelocityCutoff) {
        outPitch = 0.f;
        outYaw   = 0.f;
        return;
    }
    outPitch = pitch;
    outYaw   = yaw;
}

} // namespace Punch
} // namespace Silenzio
