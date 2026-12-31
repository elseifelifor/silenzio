#pragma once
// Silenzio - Combat/TriggerMachine.h : pure trigger state machine with injected
// clock/mouse callback so delay/cooldown/spray timing is unit-testable.
//
// Idle -> Acquiring -> WaitingBefore -> Firing -> Cooldown -> Idle

#include <algorithm>
#include <cstdint>

#include "Silenzio/Combat/HitChance.h"

namespace Silenzio {
namespace TriggerMachine {

// Set while Triggerbot itself holds the injected fire button. Letting the
// aimbot's recoil control know about it keeps RCS working for Triggerbot
// sprays without depending on GetAsyncKeyState seeing injected mouse input.
inline bool g_mouseDownInjected = false;

enum class MachineState : int {
    Idle = 0,
    Acquiring,
    WaitingBefore,
    Firing,
    Cooldown
};

struct MachineCfg {
    float delayBeforeMs = 30.f;
    float delayAfterMs  = 50.f;
    float sprayHoldMs   = 400.f;
    float pulseMs       = 25.f;
    bool  automatic     = false;
};

struct Machine {
    MachineState state = MachineState::Idle;
    uint64_t target = 0;
    double clock = 0.0;
    double acquireStart = 0.0;
    double fireStart = 0.0;
    double cooldownStart = 0.0;
    bool   mouseDown = false;
    bool   hasTarget = false;
    int    fireCount = 0;

    void Reset() {
        state = MachineState::Idle;
        target = 0;
        acquireStart = fireStart = cooldownStart = 0.0;
        hasTarget = false;
        // mouseDown is released by the caller via SetMouseDown(false) in release().
    }

    template <typename SetDownFn>
    void Release(SetDownFn&& setDown, const MachineCfg& cfg) {
        if (mouseDown) {
            setDown(false);
            mouseDown = false;
        }
        state = MachineState::Cooldown;
        cooldownStart = clock;
        target = 0;
        hasTarget = false;
        (void)cfg;
    }

    template <typename SetDownFn>
    void Shutdown(SetDownFn&& setDown) {
        if (mouseDown) { setDown(false); mouseDown = false; }
        Reset();
        clock = 0.0;
    }

    template <typename SetDownFn>
    void Tick(float rawDt, bool valid, uint64_t pawn, bool chanceOk,
              const MachineCfg& cfg, SetDownFn&& setDown) {
        const double dt = std::clamp(static_cast<double>(rawDt), 0.0, 0.1);
        clock += dt;
        // In 100% mode the caller folds chanceOk into `valid`, but keep the guard.
        if (valid && !chanceOk) valid = false;

        const float before = std::clamp(cfg.delayBeforeMs, 0.f, 5000.f) * 0.001f;
        const float after  = std::clamp(cfg.delayAfterMs, 0.f, 5000.f) * 0.001f;
        const float hold   = std::clamp((cfg.automatic ? cfg.sprayHoldMs : cfg.pulseMs) * 0.001f, 0.001f, 5.f);

        if (state == MachineState::Cooldown) {
            if (mouseDown) { setDown(false); mouseDown = false; }
            if (clock - cooldownStart >= after) {
                state = MachineState::Idle;
                target = 0;
                hasTarget = false;
            }
            return;
        }

        if (!valid || !pawn) {
            if (mouseDown) { setDown(false); mouseDown = false; }
            state = MachineState::Idle;
            target = 0;
            hasTarget = false;
            return;
        }

        if (state == MachineState::Firing) {
            // Hold an automatic spray for sprayHoldMs; pulse for other weapons.
            if (!cfg.automatic) {
                if (clock - fireStart >= hold) {
                    if (mouseDown) { setDown(false); mouseDown = false; }
                    state = MachineState::Cooldown;
                    cooldownStart = clock;
                    target = 0;
                    hasTarget = false;
                } else if (target != pawn) {
                    // Target changed while firing: release immediately, new delay later.
                    if (mouseDown) { setDown(false); mouseDown = false; }
                    state = MachineState::Idle;
                    target = 0;
                    hasTarget = false;
                }
                return;
            }
            if (target != pawn || clock - fireStart >= hold) {
                if (mouseDown) { setDown(false); mouseDown = false; }
                state = MachineState::Cooldown;
                cooldownStart = clock;
                target = 0;
                hasTarget = false;
            }
            return;
        }

        // New / changed target restarts Acquiring even from WaitingBefore.
        if (!hasTarget || target != pawn) {
            target = pawn;
            hasTarget = true;
            acquireStart = clock;
            state = MachineState::Acquiring;
            if (before <= 0.f) {
                // delayBefore = 0 fires on the first valid frame.
                state = MachineState::Firing;
                fireStart = clock;
                ++fireCount;
                if (!mouseDown) { setDown(true); mouseDown = true; }
            }
            return;
        }

        if (state == MachineState::Acquiring || state == MachineState::WaitingBefore) {
            if (clock - acquireStart < before) {
                state = MachineState::WaitingBefore;
                return;
            }
            state = MachineState::Firing;
            fireStart = clock;
            ++fireCount;
            if (!mouseDown) { setDown(true); mouseDown = true; }
        }
    }
};

} // namespace TriggerMachine
} // namespace Silenzio
