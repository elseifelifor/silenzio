#pragma once
// Silenzio Triggerbot — external pulse fire (SendInput).
//   * per weapon      : delayBefore / delayAfter come from the profile of the weapon the
//                       local player is HOLDING (see GameState::TriggerSlotForDefIndex)
//   * hold            : 25..45 ms left-button pulse, then a cooldown of at least 40 ms
//   * bone crosshair  : the crosshair must be inside a bone capsule / sphere of an enabled
//                       zone (AimMath::CrosshairNorm), radii scale with distance
// Not implemented here: TriggerWeaponCfg::useAim and ::sticky (no behaviour specified).

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <random>
#include "AimMath.h"
#include "ESP/ESP.h"
#include "Gui/Gui.h"

namespace Triggerbot {

// weaponSlot: >= 0 profile slot of the held weapon, -1 held weapon has no profile,
//             kWeaponUnknown = could not be read (fall back to the UI-selected profile).
constexpr int kWeaponUnknown = -2;

constexpr float kHoldMinMs     = 25.f;
constexpr float kHoldMaxMs     = 45.f;
constexpr float kMinCooldownMs = 40.f;

enum class Phase { Idle, Arming, Holding, Cooldown };

struct State {
    Phase phase = Phase::Idle;
    float timer = 0.f;     // seconds left in the current phase
    bool  lmbDown = false; // button state WE emitted
};

inline State g_state;

inline std::mt19937& Rng() {
    static std::mt19937 rng{ std::random_device{}() };
    return rng;
}

inline void SetButton(bool down) {
    if (g_state.lmbDown == down) return;
    g_state.lmbDown = down;
    INPUT inp{};
    inp.type = INPUT_MOUSE;
    inp.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    SendInput(1, &inp, sizeof(INPUT));
}

inline void Release() {
    SetButton(false);
    g_state.phase = Phase::Idle;
    g_state.timer = 0.f;
}

inline bool CrosshairOnTarget(const Silenzio::EspSystem& esp, int mask, int W, int H) {
    using namespace Silenzio;
    using namespace Silenzio::AimMath;
    const float* vm = &esp.ViewMatrix().m[0][0];
    const float focal = FocalPx(vm, W);
    if (focal <= 0.f || mask == 0) return false;

    const float cx = W * 0.5f, cy = H * 0.5f;
    for (const auto& p : esp.Players()) {
        if (!p.valid || !p.onScreen || p.health <= 0 || !p.hasBones) continue;
        BoneSample bs[kBones];
        for (int i = 0; i < kBones; ++i) {
            bs[i].ok = p.boneOk[i] && std::isfinite(p.boneSx[i]) && std::isfinite(p.boneSy[i]);
            bs[i].sx = p.boneSx[i];
            bs[i].sy = p.boneSy[i];
            bs[i].w  = ClipW(vm, p.boneW[i].x, p.boneW[i].y, p.boneW[i].z);
        }
        if (CrosshairNorm(bs, mask, cx, cy, focal) <= 1.f) return true;
    }
    return false;
}

// gameFocused must be true only while cs2.exe owns the foreground window.
inline void Update(const Silenzio::OverlayConfig& cfg,
                   const Silenzio::EspSystem& esp,
                   int W, int H, float dt,
                   int weaponSlot,
                   bool gameFocused)
{
    using Silenzio::OverlayConfig;

    int profile = cfg.triggerSelected;
    bool enabled = cfg.triggerMaster;
    if (weaponSlot >= 0 && weaponSlot < OverlayConfig::kTrigWeaponCount) {
        profile = weaponSlot;
        enabled = cfg.triggerWeapons[weaponSlot].enabled;
    } else if (weaponSlot == -1) {
        enabled = false; // knife, grenade, bomb, ...
    }
    if (profile < 0 || profile >= OverlayConfig::kTrigWeaponCount) enabled = false;

    if (!enabled || !gameFocused || W <= 0 || H <= 0 ||
        !(GetAsyncKeyState(cfg.triggerKey) & 0x8000)) {
        Release();
        return;
    }

    const auto& w = cfg.triggerWeapons[profile];
    const float delayBefore = (std::max)(0.f, w.delayBeforeMs) / 1000.f; // 0 is honoured
    const float delayAfter  = (std::max)(kMinCooldownMs, w.delayAfterMs) / 1000.f;
    const bool onTarget = CrosshairOnTarget(esp, cfg.triggerHitboxMask, W, H);

    switch (g_state.phase) {
    case Phase::Idle:
        if (!onTarget) break;
        g_state.phase = Phase::Arming;
        g_state.timer = delayBefore;
        [[fallthrough]];
    case Phase::Arming:
        if (!onTarget) { g_state.phase = Phase::Idle; break; } // lost it before the delay ran out
        g_state.timer -= dt;
        if (g_state.timer > 0.f) break;
        SetButton(true);
        g_state.phase = Phase::Holding;
        g_state.timer = std::uniform_real_distribution<float>(kHoldMinMs, kHoldMaxMs)(Rng()) / 1000.f;
        break;
    case Phase::Holding:
        g_state.timer -= dt;
        if (g_state.timer > 0.f && onTarget) break;
        SetButton(false);
        g_state.phase = Phase::Cooldown;
        g_state.timer = delayAfter;
        break;
    case Phase::Cooldown:
        g_state.timer -= dt;
        if (g_state.timer <= 0.f) g_state.phase = Phase::Idle;
        break;
    }
}

inline void Shutdown() {
    Release();
    g_state = State{};
}

} // namespace Triggerbot
