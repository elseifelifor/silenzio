#pragma once
// Silenzio - Combat/AimAssist.h : gentle "aim assistance / smoothing" variant
// of the aimbot. Unlike the classic aim it never snaps to the target: it only
// nudges the crosshair when the target is already close, with reduced gain and
// a hard angular-speed cap, so the player still does the aiming.

#include <algorithm>
#include <cmath>

namespace Silenzio {
namespace AimAssist {

struct Params {
    float radiusDeg      = 2.5f;  // only helps inside this cone around crosshair
    float gain           = 0.30f; // fraction of the classic smoothing step
    float maxDegPerSec   = 18.f;  // gentle hard speed cap
    float deadzoneDeg    = 0.20f; // stops helping when already on target
    float minSmooth      = 4.0f;  // never faster than this even if user smooth is lower
};

inline float ErrorDeg(float yawDeg, float pitchDeg) {
    if (!std::isfinite(yawDeg) || !std::isfinite(pitchDeg)) return 0.f;
    return std::hypot(yawDeg, pitchDeg);
}

inline bool InCone(float angleDeg, const Params& p = Params{}) {
    return std::isfinite(angleDeg) && angleDeg >= 0.f && angleDeg <= p.radiusDeg;
}

// Writes the gentle yaw/pitch degree step towards the target. Returns the step
// magnitude in degrees (0 = no help).
inline float Compute(float yawDeg, float pitchDeg, float smooth, float dt,
                     float& outYawDeg, float& outPitchDeg,
                     const Params& p = Params{}) {
    outYawDeg = 0.f;
    outPitchDeg = 0.f;
    if (!std::isfinite(yawDeg) || !std::isfinite(pitchDeg)) return 0.f;
    const float err = std::hypot(yawDeg, pitchDeg);
    if (!(err > p.deadzoneDeg) || err > p.radiusDeg) return 0.f;

    const float s = std::max(std::isfinite(smooth) ? smooth : 4.f, p.minSmooth);
    const float d = std::clamp(std::isfinite(dt) ? dt : 0.016f, 0.0005f, 0.05f);
    const float alpha = (1.f - std::exp(-(60.f / s) * d)) * std::clamp(p.gain, 0.f, 1.f);
    float sx = yawDeg * alpha;
    float sy = pitchDeg * alpha;
    const float maxStep = std::max(0.f, p.maxDegPerSec) * d;
    const float mag = std::hypot(sx, sy);
    if (mag > maxStep && mag > 1e-9f) {
        const float k = maxStep / mag;
        sx *= k;
        sy *= k;
    }
    // Taper softly near the deadzone so assistance fades out instead of sticking.
    const float fade = std::clamp((err - p.deadzoneDeg) / std::max(1e-4f, p.deadzoneDeg), 0.f, 1.f);
    const float taper = 0.35f + 0.65f * fade;
    outYawDeg = sx * taper;
    outPitchDeg = sy * taper;
    return std::hypot(outYawDeg, outPitchDeg);
}

} // namespace AimAssist
} // namespace Silenzio
