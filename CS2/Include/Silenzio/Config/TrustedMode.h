#pragma once
// Silenzio - Config/TrustedMode.h : pure effective-value helpers shared by GUI
// and runtime. User settings are never modified; only the computed effective
// values change while Trusted Mode is enabled.

namespace Silenzio {
namespace TrustedMode {

constexpr float kAimSmoothMultiplier       = 1.75f;
constexpr float kTriggerDelayBeforeExtraMs = 150.f;
constexpr float kTriggerDelayAfterExtraMs  = 200.f;
constexpr float kEspLowTimeSec             = 5.f;

struct TriggerDelays {
    float beforeMs = 0.f;
    float afterMs  = 0.f;
};

inline bool EffectiveEspOnlyVisible(bool userOnlyVisible, bool trusted) {
    return userOnlyVisible || trusted;
}

inline float EffectiveAimSmooth(float userSmooth, bool trusted) {
    return trusted ? userSmooth * kAimSmoothMultiplier : userSmooth;
}

inline TriggerDelays EffectiveTriggerDelays(float userBeforeMs, float userAfterMs, bool trusted) {
    TriggerDelays d;
    d.beforeMs = userBeforeMs + (trusted ? kTriggerDelayBeforeExtraMs : 0.f);
    d.afterMs  = userAfterMs  + (trusted ? kTriggerDelayAfterExtraMs  : 0.f);
    return d;
}

} // namespace TrustedMode
} // namespace Silenzio
