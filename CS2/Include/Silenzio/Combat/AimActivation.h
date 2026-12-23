#pragma once
// Silenzio - Combat/AimActivation.h : pure aimbot activation rules.
//
// Always   - aims while the master switch is enabled.
// OnKey    - aims while the unified aim bind is active (unbound = always).
// OnAttack - aims only while LMB is held in the CS2 window and m_iShotsFired
//            has reached a random threshold drawn once per click (2..4).

#include <random>
#include <utility>

namespace Silenzio {

enum class AimActivation : int {
    Always   = 0,
    OnKey    = 1,
    OnAttack = 2
};

inline constexpr int kAimAttackMinShots = 2;
inline constexpr int kAimAttackMaxShots = 4;

struct AimAttackState {
    bool lmbWasDown = false;
    int  threshold  = 0; // valid only while lmbWasDown
};

inline void ResetAimAttackState(AimAttackState& st) {
    st.lmbWasDown = false;
    st.threshold = 0;
}

template <typename Rng>
inline int DrawAimAttackThreshold(Rng&& rng) {
    std::uniform_int_distribution<int> dist(kAimAttackMinShots, kAimAttackMaxShots);
    return dist(std::forward<Rng>(rng));
}

// Updates the per-click threshold and returns true when aim should run.
// - Only LMB presses in the CS2 foreground window count.
// - The threshold is drawn once on the press edge and kept until release.
// - Releasing LMB (or losing CS2 foreground) resets the state and threshold.
template <typename Rng>
inline bool UpdateAimAttack(bool lmbDown, bool cs2Foreground, int shotsFired,
                            AimAttackState& st, Rng&& rng) {
    if (!cs2Foreground || !lmbDown) {
        ResetAimAttackState(st);
        return false;
    }
    if (!st.lmbWasDown) {
        st.lmbWasDown = true;
        st.threshold = DrawAimAttackThreshold(std::forward<Rng>(rng));
    }
    return st.threshold > 0 && shotsFired >= st.threshold;
}

} // namespace Silenzio
