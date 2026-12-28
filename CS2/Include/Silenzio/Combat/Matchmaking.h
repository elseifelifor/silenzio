#pragma once
// Silenzio - Combat/Matchmaking.h : pure matchmaking auto-accept / cancel logic
// (Misc -> General). Detection of the CS2 matchmaking prompt is supplied by the
// caller; no unverified CS2 offsets are guessed here. The controller emits at
// most one click action per cooldown and only while CS2 is active.

#include <cmath>

namespace Silenzio {
namespace Matchmaking {

inline bool ShouldAutoAccept(bool enabled, bool cs2Active, bool promptVisible) {
    return enabled && cs2Active && promptVisible;
}

// Cancel is allowed only while searching and before the match has started.
inline bool ShouldCancelMatch(bool enabled, bool cs2Active, bool inQueue,
                              bool matchStarted) {
    return enabled && cs2Active && inQueue && !matchStarted;
}

struct Controller {
    double lastAccept = -1e9;
    double lastCancel = -1e9;
    double cooldownSec = 1.0;

    // Returns true when a click should be emitted this tick.
    bool PollAccept(double nowSec, bool enabled, bool cs2Active, bool promptVisible) {
        if (!ShouldAutoAccept(enabled, cs2Active, promptVisible)) return false;
        if (!(nowSec >= lastAccept + cooldownSec)) return false;
        lastAccept = nowSec;
        return true;
    }
    bool PollCancel(double nowSec, bool enabled, bool cs2Active, bool inQueue,
                    bool matchStarted) {
        if (!ShouldCancelMatch(enabled, cs2Active, inQueue, matchStarted)) return false;
        if (!(nowSec >= lastCancel + cooldownSec)) return false;
        lastCancel = nowSec;
        return true;
    }
};

} // namespace Matchmaking
} // namespace Silenzio
