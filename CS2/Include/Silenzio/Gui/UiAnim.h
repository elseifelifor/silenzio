#pragma once
// Silenzio - Gui/UiAnim.h : single set of motion tokens shared by GUI widgets.
// Durations are in the plan's 120-220 ms range; values update immediately while
// visuals catch up through these helpers.

#include <cmath>
#include <algorithm>

namespace Silenzio {
namespace UiMotion {

constexpr float kFastMs = 120.f;
constexpr float kBaseMs = 160.f;
constexpr float kSlowMs = 220.f;
constexpr float kPulseSec = 1.5f;
constexpr float kCardStaggerMs = 35.f;

inline float ClampDt(float dt) {
    if (!std::isfinite(dt) || dt <= 0.f) return 0.f;
    return dt > 0.05f ? 0.05f : dt;
}

inline float Approach(float cur, float target, float dt, float durationSec) {
    dt = ClampDt(dt);
    if (dt <= 0.f || durationSec <= 0.f) return cur;
    const float k = 1.f - std::exp(-dt / (durationSec * 0.32f));
    cur += (target - cur) * k;
    if (std::fabs(target - cur) < 0.0012f) cur = target;
    return cur;
}

inline float EaseOutCubic(float t) {
    t = std::clamp(t, 0.f, 1.f);
    const float inv = 1.f - t;
    return 1.f - inv * inv * inv;
}

inline float EaseOutBack(float t) {
    t = std::clamp(t, 0.f, 1.f);
    constexpr float c1 = 1.70158f;
    constexpr float c3 = c1 + 1.f;
    const float u = t - 1.f;
    return 1.f + c3 * u * u * u + c1 * u * u;
}

inline float EaseOut(float from, float to, float progress, float durationSec = kBaseMs / 1000.f) {
    if (durationSec <= 0.f) return to;
    return from + (to - from) * EaseOutCubic(progress / durationSec);
}

inline float Spring(float cur, float target, float& velocity, float dt,
                    float stiffness = 180.f, float damping = 22.f) {
    dt = ClampDt(dt);
    if (dt <= 0.f) return cur;
    const float force = (target - cur) * stiffness;
    velocity += (force - velocity * damping) * dt;
    cur += velocity * dt;
    if (std::fabs(target - cur) < 0.001f && std::fabs(velocity) < 0.01f) {
        cur = target;
        velocity = 0.f;
    }
    return cur;
}

inline float Seconds(float ms) { return ms / 1000.f; }

} // namespace UiMotion
} // namespace Silenzio
