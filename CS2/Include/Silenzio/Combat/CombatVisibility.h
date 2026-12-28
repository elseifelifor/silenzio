#pragma once
// Silenzio - Combat/CombatVisibility.h : single hard visibility predicate for
// Aimbot and Triggerbot. No user flag, memory, fail-open or bind can relax it.

namespace Silenzio {
namespace CombatVisibility {

inline bool CanTarget(bool alive, bool visible, bool hasVisibilityData,
                      bool flashed, bool smokeBlocked,
                      bool checkFlash, bool checkSmoke) {
    if (!alive || !visible || !hasVisibilityData) return false;
    if (checkFlash && flashed) return false;
    if (checkSmoke && smokeBlocked) return false;
    return true;
}

} // namespace CombatVisibility
} // namespace Silenzio
