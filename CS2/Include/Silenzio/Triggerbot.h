#pragma once
// Silenzio Triggerbot — external pulse fire.
//
// Target detection has two paths:
//   1. m_iIDEntIndex: the pawn the game itself has under the crosshair (authoritative,
//      used when the offset is known for this build).
//   2. Crosshair hit volumes from AimMath, evaluated per player (fallback).
//
// Hard rule (Phase 0): both paths go through VisibilityGate (spotted now or within
// gateMemoryMs, fail-open only when the spotted mask is detected empty) and the smoke
// test. A flashed local player does not fire while the gate is on. The legacy
// "only visible" flags still apply when the gate is switched off.

#include <Windows.h>
#include <cmath>
#include <cstdlib>
#include <algorithm>
#include <chrono>
#include <random>

#include "ESP/ESP.h"
#include "Gui/Gui.h"
#include "AimMath.h"
#include "Misc/GameState.h"
#include "Combat/VisibilityGate.h"
#include "Combat/SmokeOcclusion.h"

namespace Triggerbot {

inline bool g_enabled = false;

struct State {
    bool  firing     = false;
    float delayTimer = 0.f;
    float cooldown   = 0.f;
    float stickyLeft = 0.f;
};

inline State g_state;

inline std::mt19937& Rng() {
    static std::mt19937 gen{ std::random_device{}() };
    return gen;
}

inline void Fire(bool down) {
    INPUT inp{};
    inp.type = INPUT_MOUSE;
    inp.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    SendInput(1, &inp, sizeof(INPUT));
}

// True when the crosshair is inside one of the enabled hit volumes of a gated enemy.
// `allowed(p)` is the visibility gate; `smokeBlocked(p, slot)` drops targets inside smoke.
template <typename AllowedFn, typename SmokeBoneFn>
inline bool CrosshairOnTarget(const Silenzio::EspSystem& esp,
                              int hitboxMask,
                              int W, int H,
                              AllowedFn&& allowed,
                              SmokeBoneFn&& smokeBlocked) {
    using namespace Silenzio::AimMath;
    const float cx = W * 0.5f;
    const float cy = H * 0.5f;

    const Silenzio::Matrix4x4& vm = esp.ViewMatrix();
    const float focal = FocalPx(&vm.m[0][0], W);
    if (focal <= 0.f) return false;

    for (const auto& p : esp.Players()) {
        if (!p.valid || !p.onScreen || p.health <= 0) continue;
        if (!allowed(p)) continue;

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
        if (norm <= 1.f) {
            float d = INFINITY;
            const int slot = PickAimBone(bones, hitboxMask, cx, cy, d);
            if (slot < 0 || !smokeBlocked(p, slot)) return true;
        }

        // head-dot fallback when bones are unavailable
        if (!p.hasBones && (hitboxMask & ZHead) && p.hx > 0.f) {
            const float dx = p.hx - cx;
            const float dy = p.hy - cy;
            if (dx * dx + dy * dy <= 12.f * 12.f && !smokeBlocked(p, -1)) return true;
        }
    }
    return false;
}

// Resolves the pawn the game reports under the crosshair and checks the gate.
// Returns false when the offset is unknown for this build (caller then uses geometry).
template <typename AllowedFn, typename SmokePointFn>
inline bool GameTargetValid(const Silenzio::Memory::Process& proc,
                            const Silenzio::EspSystem& esp,
                            uintptr_t entityList,
                            uintptr_t localPawn,
                            int localTeam,
                            AllowedFn&& allowed,
                            SmokePointFn&& smokeBlocked) {
    if constexpr (!Silenzio::bo::IsSet(Silenzio::bo::m_iIDEntIndex)) {
        (void)proc; (void)esp; (void)entityList; (void)localPawn; (void)localTeam;
        (void)allowed; (void)smokeBlocked;
        return false;
    } else {
        uint32_t handle = 0;
        if (!proc.Read(localPawn + Silenzio::bo::m_iIDEntIndex, handle)) return false;
        if (!handle || handle == 0xFFFFFFFFu) return false;

        const uintptr_t target = Silenzio::GameState::ResolveHandle(proc, entityList, handle);
        if (!target) return false;

        int health = 0;
        if (!proc.Read(target + Silenzio::bo::m_iHealth, health) || health <= 0) return false;

        uint8_t team = 0;
        if (proc.Read(target + Silenzio::bo::m_iTeamNum, team) &&
            localTeam != 0 && static_cast<int>(team) == localTeam)
            return false;

        for (const auto& p : esp.Players()) {
            if (p.pawn == target)
                return p.valid && p.health > 0 && allowed(p) && !smokeBlocked(p.head);
        }
        return false;
    }
}

inline void Update(const Silenzio::OverlayConfig& cfg,
                   const Silenzio::EspSystem& esp,
                   const Silenzio::Memory::Process& proc,
                   uintptr_t clientBase,
                   int W, int H, float dt)
{
    g_enabled = cfg.triggerMaster;

    if (!cfg.triggerMaster) {
        if (g_state.firing) { Fire(false); g_state.firing = false; }
        g_state.delayTimer = g_state.cooldown = g_state.stickyLeft = 0.f;
        return;
    }

    if (!(GetAsyncKeyState(cfg.triggerKey) & 0x8000)) {
        if (g_state.firing) { Fire(false); g_state.firing = false; }
        g_state.delayTimer = g_state.stickyLeft = 0.f;
        return;
    }

    g_state.cooldown = (std::max)(0.f, g_state.cooldown - dt);
    if (g_state.cooldown > 0.f) {
        if (g_state.firing) { Fire(false); g_state.firing = false; }
        return;
    }

    // --- hard gate state for this frame ---------------------------------------------
    const double nowMs = Silenzio::VisibilityGate::SteadyMs();
    Silenzio::VisibilityGate::Cfg vcfg;
    vcfg.enabled  = cfg.gateVisibility;
    vcfg.memoryMs = cfg.gateMemoryMs;
    vcfg.failOpen = cfg.gateFailOpen;

    static Silenzio::VisibilityGate::Gate s_gate;
    Silenzio::VisibilityGate::Sample gs[Silenzio::VisibilityGate::Gate::kMaxEntries];
    int gn = 0;
    for (const auto& p : esp.Players()) {
        if (!p.valid || p.health <= 0 || !p.pawn) continue;
        if (gn >= Silenzio::VisibilityGate::Gate::kMaxEntries) break;
        gs[gn++] = { p.pawn, p.visible, p.boxH };
    }
    s_gate.Observe(gs, gn, nowMs, vcfg);

    // Flash: the gate silences the trigger while the local player is flashed.
    if (cfg.gateVisibility && Silenzio::GameState::ReadLocalFlashed(proc, esp.LocalPawn())) {
        if (g_state.firing) { Fire(false); g_state.firing = false; }
        g_state.delayTimer = 0.f;
        return;
    }

    auto allowed = [&](const Silenzio::Player& p) {
        if (vcfg.enabled) {
            const Silenzio::VisibilityGate::Sample s{ p.pawn, p.visible, p.boxH };
            return s_gate.Allowed(s, nowMs, vcfg);
        }
        return !cfg.triggerOnlyVisible || p.visible; // legacy opt-in filter
    };

    uintptr_t entityList = 0;
    if (clientBase && Silenzio::bo::IsSet(Silenzio::bo::dwEntityList))
        entityList = proc.Read<uintptr_t>(clientBase + Silenzio::bo::dwEntityList);

    Silenzio::SmokeOcclusion::List smokes;
    static double s_smokeLastMs = -1.0;
    Silenzio::SmokeOcclusion::UpdateCached(proc, entityList, cfg.smokeRadius,
                                           nowMs, s_smokeLastMs, smokes);
    const Silenzio::Vec3 lo = esp.LocalOrigin();
    const Silenzio::SmokeOcclusion::Vec3f eye{ lo.x, lo.y, lo.z + 64.f }; // [MINE] eye height

    auto smokePoint = [&](const Silenzio::Vec3& tp) {
        if (!cfg.gateSmoke || smokes.count <= 0) return false;
        return Silenzio::SmokeOcclusion::Occluded(eye, { tp.x, tp.y, tp.z }, smokes);
    };
    auto smokeBone = [&](const Silenzio::Player& p, int slot) {
        if (!cfg.gateSmoke || smokes.count <= 0) return false;
        if (!p.hasBones) return smokePoint(p.head);
        if (slot < 0) return smokePoint(p.head);
        if (slot >= Silenzio::Player::kMaxBones || !p.boneOk[slot]) return smokePoint(p.head);
        return smokePoint(p.boneW[slot]);
    };

    float delayBefore = 30.f;
    float delayAfter  = 50.f;
    bool  useAim      = false;
    bool  sticky      = false;
    if (cfg.weaponSelected >= 0 && cfg.weaponSelected < Silenzio::OverlayConfig::kTrigWeaponCount) {
        const auto& w = cfg.triggerWeapons[cfg.weaponSelected];
        if (w.delayBeforeMs > 0.f) delayBefore = w.delayBeforeMs;
        if (w.delayAfterMs > 0.f) delayAfter = w.delayAfterMs;
        useAim = w.useAim;
        sticky = w.sticky;
    }
    if (delayAfter < 40.f) delayAfter = 40.f;

    const int mask = useAim ? cfg.aimbotHitboxMask : cfg.triggerHitboxMask;

    // If the player is already holding LMB the weapon is firing; injecting our own
    // LEFTUP would cut the spray short. Only pulse when we are not the ones holding.
    if (!g_state.firing && (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
        g_state.delayTimer = 0.f;
        g_state.stickyLeft = 0.f;
        return;
    }

    // Engine crosshair target first, geometry as fallback.
    bool onTarget = false;
    if (entityList && esp.LocalPawn())
        onTarget = GameTargetValid(proc, esp, entityList, esp.LocalPawn(),
                                   esp.LocalTeam(), allowed, smokePoint);
    if (!onTarget)
        onTarget = CrosshairOnTarget(esp, mask, W, H, allowed, smokeBone);

    // Sticky keeps the last confirmed target alive briefly so micro-jitter under the
    // crosshair does not break a spray.
    if (onTarget) g_state.stickyLeft = sticky ? 0.09f : 0.f;
    else if (g_state.stickyLeft > 0.f) {
        g_state.stickyLeft = (std::max)(0.f, g_state.stickyLeft - dt);
        if (g_state.stickyLeft > 0.f) onTarget = true;
    }

    if (onTarget) {
        if (!g_state.firing) {
            if (g_state.delayTimer <= 0.f)
                g_state.delayTimer = delayBefore / 1000.f;
            g_state.delayTimer -= dt;
            if (g_state.delayTimer > 0.f) return;

            Fire(true);
            g_state.firing = true;
            std::uniform_int_distribution<int> spread(18, 42);
            g_state.delayTimer = spread(Rng()) * 0.001f;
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
