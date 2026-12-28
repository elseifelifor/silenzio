#pragma once
// Silenzio - ESP/SoundEsp.h : pure Sound ESP step accumulator and animation.
// One audible footstep -> one ring event. Ring count/stagger is only used by
// the explicit Ripple style.

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "Silenzio/ESP/StepAccumulator.h"

namespace Silenzio {
namespace SoundEsp {

enum class Style : int {
    Contour = 0,
    Fill,
    Ripple
};

struct Anim {
    float alpha = 0.f;
    float scale = 0.f;
    bool  alive = false;
};

// t = age/duration. At age=0 alpha and scale are 0; they rise to peak at
// fadeIn, hold, then fade out and expand to endScale; dead at t>=1.
inline Anim Evaluate(float age, float duration, float fadeIn,
                     float startScale, float endScale) {
    Anim out{};
    if (!(duration > 1e-4f) || !std::isfinite(age)) return out;
    if (age < 0.f) age = 0.f;
    const float t = age / duration;
    if (t >= 1.f) return out; // dead
    out.alive = true;
    if (fadeIn < 0.001f) fadeIn = 0.001f;
    if (fadeIn > duration * 0.8f) fadeIn = duration * 0.8f;
    const float u = std::clamp(t, 0.f, 1.f);
    const float ease = 1.f - (1.f - u) * (1.f - u);
    out.scale = startScale + (endScale - startScale) * ease;
    const float tin = std::clamp(age / fadeIn, 0.f, 1.f);
    const float fadeInEase = tin * tin * (3.f - 2.f * tin);
    const float tout = 1.f - u;
    out.alpha = fadeInEase * tout * tout;
    if (age <= 0.0001f) { out.alpha = 0.f; out.scale = 0.f; }
    return out;
}

} // namespace SoundEsp
} // namespace Silenzio
