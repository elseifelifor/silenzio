#pragma once
// Silenzio - Combat/AiSafety.h : pure merge/gating rules for the neural policy
// runtime (section 10.5). Kept separate from the Windows hot path so the
// constraints (zero without target, no double application, no input outside an
// active CS2 window, shadow never sends input) are unit-testable.

#include <algorithm>
#include <cmath>

namespace Silenzio {
namespace AiSafety {

// Mode values match OverlayConfig::aiAimMode / aiRecoilMode:
//   0 analytic, 1 NN, 2 blend (NN weight = blend 0..1).
inline float MergeComponent(float analytic, float nn, int mode, float blend,
                            bool nnUsable) {
    if (!std::isfinite(analytic)) analytic = 0.f;
    if (!std::isfinite(nn)) nn = 0.f;
    const float w = std::isfinite(blend) ? std::clamp(blend, 0.f, 1.f) : 0.f;
    if (mode <= 0 || !nnUsable) return analytic;      // analytic / fallback
    if (mode == 1) return nn;                          // pure NN
    // Blend: one merged value, never analytic + NN stacked (no double apply).
    return analytic * (1.f - w) + nn * w;
}

inline float ClampDegrees(float v, float maxAbsDeg) {
    if (!std::isfinite(v)) return 0.f;
    const float m = std::isfinite(maxAbsDeg) ? std::max(0.f, maxAbsDeg) : 0.f;
    return std::clamp(v, -m, m);
}

// True when the NN trigger head is allowed to take part in the decision.
// The caller still passes the result through the existing TriggerMachine
// (delayBefore / cooldown / sprayHold) and visibility gates; this helper only
// encodes the NN-specific hard constraints: active CS2, visible target, a valid
// calibrated non-shadow model and a probability above threshold.
inline bool NnTriggerMayFire(bool activeCs2, bool targetVisible, bool modelValid,
                             bool calibrated, bool shadowMode, float prob,
                             float threshold) {
    if (!activeCs2 || !targetVisible || !modelValid || !calibrated || shadowMode)
        return false;
    if (!std::isfinite(prob) || !std::isfinite(threshold)) return false;
    return prob >= threshold;
}

// NN aim/recoil may only be merged while CS2 is active, a visible target
// exists, the model is valid/calibrated and shadow mode is off.
inline bool NnOutputUsable(bool activeCs2, bool targetVisible, bool modelValid,
                           bool calibrated, bool shadowMode) {
    return activeCs2 && targetVisible && modelValid && calibrated && !shadowMode;
}

} // namespace AiSafety
} // namespace Silenzio
