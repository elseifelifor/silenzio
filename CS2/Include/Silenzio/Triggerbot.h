#pragma once
// Silenzio Triggerbot — external pulse fire.
// Uses the same hit volumes as the aimbot (AimMath), the weapon profile selected in the
// UI (cfg.triggerSelected), and a per-weapon before/after delay.

#include <Windows.h>
#include <cmath>
#include <cstdlib>
#include <algorithm>

#include "ESP/ESP.h"
#include "Gui/Gui.h"
#include "AimMath.h"

namespace Triggerbot {

inline bool g_enabled = false;

struct State {
    bool  firing     = false;
    float delayTimer = 0.f;
    float cooldown   = 0.f;
};

inline State g_state;

inline void Fire(bool down) {
    INPUT inp{};
    inp.type = INPUT_MOUSE;
    inp.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    SendInput(1, &inp, sizeof(INPUT));
}

// True when the crosshair is inside one of the enabled hit volumes of any enemy.
inline bool CrosshairOnTarget(const Silenzio::EspSystem& esp,
                              int hitboxMask,
                              int W, int H) {
    using namespace Silenzio::AimMath;
    const float cx = W * 0.5f;
    const float cy = H * 0.5f;

    const Silenzio::Matrix4x4& vm = esp.ViewMatrix();
    const float focal = FocalPx(&vm.m[0][0], W);
    if (focal <= 0.f) return false;

    for (const auto& p : esp.Players()) {
        if (!p.valid || !p.onScreen || p.health <= 0) continue;

        BoneSample bones[kBones];
        for (int i = 0; i < kBones; ++i) {
            BoneSample& b = bones[i];
            b = {};
            if (!p.hasBones || !p.boneOk[i]) continue;
            if (!std::isfinite(p.boneSx[i]) || !std::isfinite(p.boneSy[i])) continue;
            b.ok = true;
            b.sx = p.boneSx[i];
            b.sy = p.boneSy[i];
            b.w  = ClipW(&vm.m[0][0], p.boneW[i].x, p.boneW[i].y, p.boneW[i].z);
        }

        const float norm = CrosshairNorm(bones, hitboxMask, cx, cy, focal);
        if (norm <= 1.f) return true;

        // head-dot fallback when bones are unavailable
        if (!p.hasBones && (hitboxMask & ZHead) && p.hx > 0.f) {
            const float dx = p.hx - cx;
            const float dy = p.hy - cy;
            if (dx * dx + dy * dy <= 12.f * 12.f) return true;
        }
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

    g_state.cooldown = (std::max)(0.f, g_state.cooldown - dt);
    if (g_state.cooldown > 0.f) {
        if (g_state.firing) { Fire(false); g_state.firing = false; }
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
            // Do not re-fire the instant the target comes back under the crosshair.
            g_state.cooldown = delayAfter / 1000.f;
        }
        g_state.delayTimer = 0.f;
    }
}

inline void Shutdown() {
    if (g_state.firing) Fire(false);
    g_state = {};
}

} // namespace Triggerbot
