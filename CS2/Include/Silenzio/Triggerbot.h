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
#include "Config/TrustedMode.h"
#include "Config/WeaponProfiles.h"
#include "Combat/TeamFilter.h"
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

inline Silenzio::Vec3 LerpWorld(const Silenzio::Vec3& a, const Silenzio::Vec3& b, float t) {
    return { a.x + (b.x - a.x) * t,
             a.y + (b.y - a.y) * t,
             a.z + (b.z - a.z) * t };
}

// World point of the actual bone/segment the crosshair hit (or the nearest valid
// segment when nothing is inside the bullet radius yet). Used for smoke checks.
inline Silenzio::Vec3 HitWorldPoint(const Silenzio::Player& p, const Silenzio::AimMath::HitResult& h) {
    if (p.hasBones && h.a >= 0 && h.a < Silenzio::Player::kMaxBones && p.boneOk[h.a]) {
        const Silenzio::Vec3 a = p.boneW[h.a];
        if (h.b >= 0 && h.b != h.a && h.b < Silenzio::Player::kMaxBones && p.boneOk[h.b]) {
            const float t = std::clamp(h.t, 0.f, 1.f);
            return LerpWorld(a, p.boneW[h.b], t);
        }
        return a;
    }
    return p.head;
}

inline void FillBoneSamples(const Silenzio::Player& p, const Silenzio::Matrix4x4& vm,
                            Silenzio::AimMath::BoneSample bones[Silenzio::AimMath::kBones]) {
    using namespace Silenzio::AimMath;
    for (int i = 0; i < kBones; ++i) {
        BoneSample& b = bones[i];
        b = {};
        if (!p.hasBones || !p.boneOk[i]) continue;
        if (!std::isfinite(p.boneSx[i]) || !std::isfinite(p.boneSy[i])) continue;
        const float w = ClipW(&vm.m[0][0], p.boneW[i].x, p.boneW[i].y, p.boneW[i].z);
        if (!(w > 0.f) || !std::isfinite(w)) continue;
        b.ok = true;
        b.sx = p.boneSx[i];
        b.sy = p.boneSy[i];
        b.w  = w;
    }
}

// True when the crosshair is inside one of the enabled hit volumes of a gated enemy.
// `allowed(p)` is the visibility gate; `smokeBlocked(point)` drops the actual hit
// point (head, bone or interpolated capsule point) when it is occluded by smoke.
template <typename AllowedFn, typename SmokePointFn>
inline bool CrosshairOnTarget(const Silenzio::EspSystem& esp,
                              int hitboxMask,
                              int W, int H,
                              AllowedFn&& allowed,
                              SmokePointFn&& smokeBlocked,
                              const Silenzio::AimMath::Radii& radii = Silenzio::AimMath::Radii{}) {
    using namespace Silenzio::AimMath;
    const float cx = W * 0.5f;
    const float cy = H * 0.5f;

    const Silenzio::Matrix4x4& vm = esp.ViewMatrix();
    const float focal = FocalPx(&vm.m[0][0], W);
    if (focal <= 0.f) return false;

    for (const auto& p : esp.Players()) {
        if (!p.valid || p.health <= 0) continue;
        if (!allowed(p)) continue;

        BoneSample bones[kBones];
        FillBoneSamples(p, vm, bones);

        const HitResult hit = CrosshairHit(bones, hitboxMask, cx, cy, focal, radii);
        if (hit.hit) {
            // Smoke is checked on the exact segment/bone that produced the hit.
            const Silenzio::Vec3 wp = HitWorldPoint(p, hit);
            if (!smokeBlocked(wp)) return true;
        }

        // head-dot fallback when bones are unavailable
        if (!p.hasBones && (hitboxMask & ZHead)) {
            const ScreenPoint hp = ProjectPoint(&vm.m[0][0], p.head.x, p.head.y, p.head.z, W, H);
            if (!hp.ok) continue;
            const float dx = hp.x - cx;
            const float dy = hp.y - cy;
            if (dx * dx + dy * dy <= 12.f * 12.f && !smokeBlocked(p.head)) return true;
        }
    }
    return false;
}

// World point under the engine-reported crosshair target, derived from that
// player's actual projected geometry (never a stale/always-head offset).
inline bool CrosshairWorldPoint(const Silenzio::Player& p, int hitboxMask,
                                int W, int H, const Silenzio::Matrix4x4& vm,
                                const Silenzio::AimMath::Radii& radii,
                                Silenzio::Vec3& out) {
    using namespace Silenzio::AimMath;
    const float focal = FocalPx(&vm.m[0][0], W);
    if (focal <= 0.f) return false;
    BoneSample bones[kBones];
    FillBoneSamples(p, vm, bones);
    const HitResult hit = CrosshairHit(bones, hitboxMask, W * 0.5f, H * 0.5f, focal, radii);
    if (hit.a < 0 || hit.b < 0) return false;
    out = HitWorldPoint(p, hit);
    return true;
}

// Resolves the pawn the game reports under the crosshair and checks the gate.
// Returns false when the offset is unknown for this build (caller then uses geometry).
template <typename AllowedFn, typename SmokePlayerFn>
inline bool GameTargetValid(const Silenzio::Memory::Process& proc,
                            const Silenzio::EspSystem& esp,
                            uintptr_t entityList,
                            uintptr_t localPawn,
                            int localTeam,
                            AllowedFn&& allowed,
                            SmokePlayerFn&& smokeBlocked) {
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
        if (!Silenzio::IsEnemyTeam(localTeam, static_cast<int>(team))) return false;

        for (const auto& p : esp.Players()) {
            if (p.pawn == target)
                return p.valid && p.health > 0 && allowed(p) && !smokeBlocked(p);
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
        Silenzio::ResetKeyBindState(Silenzio::KeyBindStateFor(Silenzio::BindSlot::Triggerbot));
        if (g_state.firing) { Fire(false); g_state.firing = false; }
        g_state.delayTimer = g_state.cooldown = g_state.stickyLeft = 0.f;
        return;
    }

    if (!Silenzio::EvalKeyBind(Silenzio::BindSlot::Triggerbot, cfg.triggerBind)) {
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
        const bool onlyVisible = Silenzio::TrustedMode::EffectiveEspOnlyVisible(cfg.triggerOnlyVisible, cfg.trustedMode);
        return !onlyVisible || p.visible;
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

    float delayBefore = 30.f;
    float delayAfter  = 50.f;
    bool  useAim      = false;
    bool  sticky      = false;
    {
        // Triggerbot parameters follow the weapon actually held in game.
        int def = 0;
        if (entityList && esp.LocalPawn())
            def = Silenzio::GameState::ReadActiveWeaponDefIndex(proc, entityList, esp.LocalPawn());
        const int pid = Silenzio::WeaponProfiles::ProfileForDefIndex(def);
        if (pid >= 0) {
            const auto& w = cfg.triggerWeapons[pid];
            if (w.delayBeforeMs > 0.f) delayBefore = w.delayBeforeMs;
            if (w.delayAfterMs > 0.f) delayAfter = w.delayAfterMs;
            useAim = w.useAim;
            sticky = w.sticky;
        }
    }
    if (delayAfter < 40.f) delayAfter = 40.f;
    // Trusted Mode adds fixed margins on top of the user values without editing them.
    {
        const auto td = Silenzio::TrustedMode::EffectiveTriggerDelays(delayBefore, delayAfter, cfg.trustedMode);
        delayBefore = td.beforeMs;
        delayAfter = td.afterMs;
    }

    const int mask = useAim ? cfg.aimbotHitboxMask : cfg.triggerHitboxMask;
    const Silenzio::AimMath::Radii hitRadii{
        cfg.hitHeadRadius, cfg.hitBodyRadius, cfg.hitLegsRadius, cfg.hitArmsRadius
    };
    auto smokeOnPlayer = [&](const Silenzio::Player& p) {
        Silenzio::Vec3 pt{};
        if (!CrosshairWorldPoint(p, mask, W, H, esp.ViewMatrix(), hitRadii, pt))
            return cfg.gateSmoke; // fail closed if smoke is enabled and exact geometry is unavailable
        return smokePoint(pt);
    };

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
                                   esp.LocalTeam(), allowed, smokeOnPlayer);
    if (!onTarget)
        onTarget = CrosshairOnTarget(esp, mask, W, H, allowed, smokePoint, hitRadii);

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
    Silenzio::ResetKeyBindState(Silenzio::KeyBindStateFor(Silenzio::BindSlot::Triggerbot));
}

} // namespace Triggerbot
