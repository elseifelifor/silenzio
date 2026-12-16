#pragma once
// Silenzio Triggerbot — external pulse fire

#include <Windows.h>
#include <cmath>
#include <cstdlib>
#include "ESP/ESP.h"
#include "Gui/Gui.h"

namespace Triggerbot {

inline bool g_enabled = false;

struct State {
    bool  firing = false;
    float delayTimer = 0.f;
    float cooldown = 0.f;
};

inline State g_state;

inline void Fire(bool down) {
    INPUT inp{};
    inp.type = INPUT_MOUSE;
    inp.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    SendInput(1, &inp, sizeof(INPUT));
}

inline bool CrosshairOnBone(const Silenzio::Player& p, int mask, float cx, float cy, float maxPx) {
    auto hit = [&](int idx, int bit) -> bool {
        if (!(mask & bit)) return false;
        if (!p.hasBones || idx < 0 || idx >= Silenzio::Player::kMaxBones || !p.boneOk[idx])
            return false;
        float dx = p.boneSx[idx] - cx;
        float dy = p.boneSy[idx] - cy;
        return (dx * dx + dy * dy) <= maxPx * maxPx;
    };

    if (hit(0, 1)) return true;
    if (hit(2, 2) || hit(1, 2)) return true;
    if (hit(12, 4) || hit(13, 4)) return true;
    if (hit(8, 8) || hit(10, 8)) return true;

    if ((mask & 1) && p.hx > 0.f) {
        float dx = p.hx - cx, dy = p.hy - cy;
        if (dx * dx + dy * dy <= maxPx * maxPx) return true;
    }
    return false;
}

inline bool CrosshairOnTarget(const Silenzio::EspSystem& esp, int hitboxMask, int W, int H) {
    const float cx = W * 0.5f;
    const float cy = H * 0.5f;
    const float maxPx = 12.f;

    for (const auto& p : esp.Players()) {
        if (!p.valid || !p.onScreen || p.health <= 0) continue;
        if (CrosshairOnBone(p, hitboxMask, cx, cy, maxPx))
            return true;
    }
    return false;
}

inline void Update(const Silenzio::OverlayConfig& cfg,
                   const Silenzio::EspSystem& esp,
                   int W, int H, float dt)
{
    g_enabled = cfg.triggerMaster;

    if (!cfg.triggerMaster) {
        if (g_state.firing) { Fire(false); g_state.firing = false; }
        g_state.delayTimer = g_state.cooldown = 0.f;
        return;
    }

    if (!(GetAsyncKeyState(cfg.triggerKey) & 0x8000)) {
        if (g_state.firing) { Fire(false); g_state.firing = false; }
        g_state.delayTimer = 0.f;
        return;
    }

    if (g_state.cooldown > 0.f) {
        g_state.cooldown -= dt;
        return;
    }

    float delayBefore = 30.f;
    float delayAfter  = 50.f;
    if (cfg.triggerSelected >= 0 && cfg.triggerSelected < Silenzio::OverlayConfig::kTrigWeaponCount) {
        const auto& w = cfg.triggerWeapons[cfg.triggerSelected];
        if (w.delayBeforeMs > 0.f) delayBefore = w.delayBeforeMs;
        if (w.delayAfterMs > 0.f) delayAfter = w.delayAfterMs;
    }
    if (delayAfter < 40.f) delayAfter = 40.f;

    const bool onTarget = CrosshairOnTarget(esp, cfg.triggerHitboxMask, W, H);

    if (onTarget) {
        if (!g_state.firing) {
            if (g_state.delayTimer <= 0.f)
                g_state.delayTimer = delayBefore / 1000.f;
            g_state.delayTimer -= dt;
            if (g_state.delayTimer > 0.f) return;

            Fire(true);
            g_state.firing = true;
            g_state.delayTimer = 0.025f + (rand() % 21) * 0.001f;
        } else {
            g_state.delayTimer -= dt;
            if (g_state.delayTimer <= 0.f) {
                Fire(false);
                g_state.firing = false;
                g_state.cooldown = delayAfter / 1000.f;
            }
        }
    } else {
        if (g_state.firing) {
            Fire(false);
            g_state.firing = false;
        }
        g_state.delayTimer = 0.f;
    }
}

inline void Shutdown() {
    if (g_state.firing) Fire(false);
    g_state = {};
}

inline void Run() {}

} // namespace Triggerbot
