#pragma once
// Silenzio - Combat/MeleeBot.h : knife bot and zeus/taser bot (Misc -> General).
//
// Pure decision/controller logic is separated from the Windows input pass so
// the timing, target gating and stab/slash choice are unit-testable. The runtime
// uses only existing verified game state (active weapon defindex, ESP player
// positions/visibility) and never invents new CS2 offsets.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Silenzio {
namespace Melee {

// Item definition indices (game data, not memory offsets). Knives span the
// standard knife defindex range; the Zeus/taser is defindex 31.
constexpr int kZeusDefIndex = 31;
constexpr int kKnifeDefaultCT = 42;
constexpr int kKnifeDefaultT = 59;
constexpr int kKnifeDefMin = 500;
constexpr int kKnifeDefMax = 526;
constexpr float kKnifeRange = 72.f;   // game units (heuristic, no offset)
constexpr float kZeusRange = 160.f;   // game units
constexpr float kKnifeMaxAngleDeg = 60.f;
constexpr float kZeusMaxAngleDeg = 25.f;
constexpr float kStabLethalHealth = 65.f; // stab kills at/below this health

inline bool IsKnifeDef(int defindex) {
    return defindex == kKnifeDefaultCT || defindex == kKnifeDefaultT ||
           (defindex >= kKnifeDefMin && defindex <= kKnifeDefMax);
}
inline bool IsZeusDef(int defindex) {
    return defindex == kZeusDefIndex;
}

enum class Action : int {
    None = 0,
    Slash,  // LMB
    Stab,   // RMB
    Zeus    // LMB (taser)
};

struct MeleeOutput {
    bool lmbDown = false;
    bool lmbUp = false;
    bool rmbDown = false;
    bool rmbUp = false;
    bool Any() const { return lmbDown || lmbUp || rmbDown || rmbUp; }
};

// "Укол, если он убивает, иначе удар": stab when the target health is within
// lethal stab damage, slash otherwise. Requires a visible target inside range.
inline Action ChooseKnifeAction(bool knifeEquipped, bool visible, float distance,
                                float angleDeg, float targetHealth,
                                float range = kKnifeRange,
                                float maxAngleDeg = kKnifeMaxAngleDeg) {
    if (!knifeEquipped || !visible) return Action::None;
    if (!std::isfinite(distance) || !std::isfinite(angleDeg) || !std::isfinite(targetHealth))
        return Action::None;
    if (distance < 0.f || distance > range) return Action::None;
    if (std::fabs(angleDeg) > maxAngleDeg) return Action::None;
    if (targetHealth <= 0.f) return Action::None;
    return (targetHealth <= kStabLethalHealth) ? Action::Stab : Action::Slash;
}

// Zeus fires at a visible enemy in range and within the field of view.
inline Action ChooseZeusAction(bool zeusEquipped, bool visible, float distance,
                               float angleDeg, float targetHealth,
                               float range = kZeusRange,
                               float maxAngleDeg = kZeusMaxAngleDeg) {
    if (!zeusEquipped || !visible) return Action::None;
    if (!std::isfinite(distance) || !std::isfinite(angleDeg) || !std::isfinite(targetHealth))
        return Action::None;
    if (distance < 0.f || distance > range) return Action::None;
    if (std::fabs(angleDeg) > maxAngleDeg) return Action::None;
    if (targetHealth <= 0.f) return Action::None;
    return Action::Zeus;
}

struct Timing {
    float pressSec = 0.06f;
    float cooldownSec = 0.30f;
};

inline Timing TimingFor(Action a) {
    switch (a) {
    case Action::Slash: return { 0.06f, 0.30f };
    case Action::Stab:  return { 0.08f, 0.55f };
    case Action::Zeus:  return { 0.06f, 1.10f };
    default:            return { 0.06f, 0.30f };
    }
}

// Deterministic press/release state machine with per-action cooldown. It only
// outputs button edges; the caller sends them through SendInput under the
// active-CS2/visibility gates.
class Controller {
public:
    MeleeOutput Step(double nowSec, Action wanted) {
        if (!std::isfinite(nowSec)) return {};
        if (active_ != Action::None) {
            const Timing t = TimingFor(active_);
            if (nowSec - pressStart_ >= t.pressSec) {
                MeleeOutput out = ReleaseActive();
                readyAt_ = nowSec + t.cooldownSec;
                active_ = Action::None;
                return out;
            }
            return {};
        }
        if (wanted != Action::None && nowSec >= readyAt_) {
            active_ = wanted;
            pressStart_ = nowSec;
            MeleeOutput out{};
            if (wanted == Action::Stab) out.rmbDown = true;
            else out.lmbDown = true;
            return out;
        }
        return {};
    }

    MeleeOutput ForceRelease() {
        MeleeOutput out = ReleaseActive();
        active_ = Action::None;
        readyAt_ = 0.0;
        return out;
    }

    bool Active() const { return active_ != Action::None; }
    Action Current() const { return active_; }

private:
    MeleeOutput ReleaseActive() {
        MeleeOutput out{};
        if (active_ == Action::Stab) out.rmbUp = true;
        else if (active_ == Action::Slash || active_ == Action::Zeus) out.lmbUp = true;
        return out;
    }

    Action active_ = Action::None;
    double pressStart_ = 0.0;
    double readyAt_ = 0.0;
};

} // namespace Melee
} // namespace Silenzio
