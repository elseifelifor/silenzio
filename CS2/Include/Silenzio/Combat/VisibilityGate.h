#pragma once
// Silenzio — VisibilityGate.h : pure logic, no Windows / ImGui / memory access.
//
// Hard gate in front of aim and trigger: an enemy may be targeted only while the game
// reports it spotted now, or it was spotted within `memoryMs`. Invisible enemies are
// dropped before any bone selection happens, so nothing can pre-fire through a wall.
//
// Fail-open: on builds where the spotted mask stays empty for every enemy, the gate
// would silently disable combat. If all enemies are hidden while at least one of them is
// clearly on screen (boxH > 40 px) for > 5 s, the gate latches `maskUnavailable`, stops
// cutting targets and raises one log event for the UI.

#include <chrono>
#include <cstdint>

namespace Silenzio {
namespace VisibilityGate {

inline double SteadyMs() {
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double, std::milli>(clock::now().time_since_epoch()).count();
}

struct Cfg {
    bool enabled  = true;
    int  memoryMs = 200;
    bool failOpen = true;
};

// What the gate needs to know about one enemy this frame.
struct Sample {
    uintptr_t pawn = 0;
    bool      visible = false;
    float     boxH = 0.f; // screen-space box height in px
};

class Gate {
public:
    static constexpr int    kMaxEntries   = 64;
    static constexpr double kFailOpenMs   = 5000.0;
    static constexpr float  kFailOpenBoxH = 40.f;

    void Reset() { *this = Gate{}; }

    // Feed one frame of live enemies. Keeps the last-visible time per pawn and runs the
    // fail-open detector. Returns true on the frame the latch trips (caller logs once).
    bool Observe(const Sample* s, int n, double nowMs, const Cfg& cfg) {
        if (!s) n = 0;
        for (int i = 0; i < n; ++i) {
            const Sample& v = s[i];
            if (!v.pawn) continue;
            Mem* m = Find(v.pawn);
            if (!m) {
                if (count_ >= kMaxEntries) continue; // bounded, never allocates
                m = &mem_[count_++];
                m->pawn = v.pawn;
                m->lastSeenMs = -1.0;
            }
            if (v.visible) m->lastSeenMs = nowMs;
        }

        bool anyVisible = false;
        bool anyBig = false;
        for (int i = 0; i < n; ++i) {
            if (!s[i].pawn) continue;
            if (s[i].visible) anyVisible = true;
            if (s[i].boxH > kFailOpenBoxH) anyBig = true;
        }

        if (!cfg.failOpen) {
            allHiddenSinceMs_ = -1.0;
            return false;
        }
        if (anyVisible) {
            // The mask reports something again: recover even if we had latched open.
            maskUnavailable_ = false;
            allHiddenSinceMs_ = -1.0;
            return false;
        }
        if (n <= 0 || !anyBig) {
            allHiddenSinceMs_ = -1.0;
            return false;
        }
        if (maskUnavailable_) return false; // already latched, do not repeat the event
        if (allHiddenSinceMs_ < 0.0) allHiddenSinceMs_ = nowMs;
        if (nowMs - allHiddenSinceMs_ >= kFailOpenMs) {
            maskUnavailable_ = true;
            return true;
        }
        return false;
    }

    // spotted now OR spotted within memoryMs; fail-open lets everything through.
    bool Allowed(const Sample& p, double nowMs, const Cfg& cfg) const {
        if (!cfg.enabled) return true;
        if (p.visible) return true;
        if (maskUnavailable_ && cfg.failOpen) return true;
        const Mem* m = Find(p.pawn);
        if (!m || m->lastSeenMs < 0.0) return false;
        const double age = nowMs - m->lastSeenMs;
        return age >= 0.0 && age <= static_cast<double>(cfg.memoryMs);
    }

    // Time since the pawn was last visible, or a large value when never seen.
    double AgeMs(uintptr_t pawn, double nowMs) const {
        const Mem* m = Find(pawn);
        if (!m || m->lastSeenMs < 0.0) return 60000.0;
        const double age = nowMs - m->lastSeenMs;
        return age >= 0.0 ? age : 0.0;
    }

    bool MaskUnavailable() const { return maskUnavailable_; }

private:
    struct Mem { uintptr_t pawn = 0; double lastSeenMs = -1.0; };
    Mem* Find(uintptr_t pawn) {
        for (int i = 0; i < count_; ++i) if (mem_[i].pawn == pawn) return &mem_[i];
        return nullptr;
    }
    const Mem* Find(uintptr_t pawn) const {
        for (int i = 0; i < count_; ++i) if (mem_[i].pawn == pawn) return &mem_[i];
        return nullptr;
    }

    Mem    mem_[kMaxEntries]{};
    int    count_ = 0;
    double allHiddenSinceMs_ = -1.0;
    bool   maskUnavailable_ = false;
};

} // namespace VisibilityGate
} // namespace Silenzio
