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
#include "ESP/ViewRuntime.h"
#include "Gui/Gui.h"
#include "AimMath.h"
#include "Misc/GameState.h"
#include "Config/TrustedMode.h"
#include "Config/WeaponProfiles.h"
#include "Combat/TeamFilter.h"
#include "Combat/SmokeOcclusion.h"
#include "Combat/CombatVisibility.h"
#include "Combat/HitChance.h"
#include "Combat/TriggerMachine.h"
#include "Combat/AiSafety.h"
#include "Combat/MeleeBot.h"
#include "Nn/PolicyRuntime.h"

namespace Triggerbot {

using Silenzio::TriggerMachine::Machine;
using Silenzio::TriggerMachine::MachineCfg;
using Silenzio::TriggerMachine::MachineState;

inline bool g_enabled = false;
inline Machine g_machine;
inline float g_lastChance = 0.f;
inline bool  g_chanceKnown = false;
inline uintptr_t g_lastTarget = 0;
inline int g_lastWeaponDef = 0;
inline Silenzio::Nn::CachedPolicy g_aiTrigger;

inline std::mt19937& Rng() {
    static std::mt19937 gen{ std::random_device{}() };
    return gen;
}

inline void Fire(bool down) {
    Silenzio::TriggerMachine::g_mouseDownInjected = down;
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
                              const Silenzio::AimMath::Radii& radii = Silenzio::AimMath::Radii{},
                              uintptr_t* outPawn = nullptr) {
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
            if (!smokeBlocked(wp)) { if (outPawn) *outPawn = p.pawn; return true; }
        }

        // head-dot fallback when bones are unavailable
        if (!p.hasBones && (hitboxMask & ZHead)) {
            const ScreenPoint hp = ProjectPoint(&vm.m[0][0], p.head.x, p.head.y, p.head.z, W, H);
            if (!hp.ok) continue;
            const float dx = hp.x - cx;
            const float dy = hp.y - cy;
            if (dx * dx + dy * dy <= 12.f * 12.f && !smokeBlocked(p.head)) {
                if (outPawn) *outPawn = p.pawn;
                return true;
            }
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
                            SmokePlayerFn&& smokeBlocked,
                            uintptr_t* outPawn = nullptr) {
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
        if (!proc.Read(target + Silenzio::bo::m_iTeamNum, team)) return false;
        if (!Silenzio::IsEnemyTeam(localTeam, static_cast<int>(team))) return false;

        for (const auto& p : esp.Players()) {
            if (p.pawn == target) {
                if (p.valid && p.health > 0 && allowed(p) && !smokeBlocked(p)) {
                    if (outPawn) *outPawn = p.pawn;
                    return true;
                }
                return false;
            }
        }
        return false;
    }
}

// 100% hit-chance mode: finds the visible target/bone with the highest chance
// and reports whether the whole spread cone is guaranteed inside the hitbox.
template <typename AllowedFn, typename SmokePointFn>
inline bool BestHitChanceTarget(const Silenzio::EspSystem& esp, int hitboxMask,
                                int W, int H, AllowedFn&& allowed, SmokePointFn&& smokePoint,
                                const Silenzio::Combat::WeaponStats& stats,
                                float spread,
                                const Silenzio::AimMath::Radii& radii,
                                uintptr_t& outPawn, float& outChance) {
    using namespace Silenzio::AimMath;
    outPawn = 0;
    outChance = 0.f;
    if (!stats.valid) return false;
    const Silenzio::Matrix4x4& vm = esp.ViewMatrix();
    const float focal = FocalPx(&vm.m[0][0], W);
    if (focal <= 0.f) return false;
    const float cx = W * 0.5f, cy = H * 0.5f;
    bool any = false;
    for (const auto& p : esp.Players()) {
        if (!p.valid || p.health <= 0 || !allowed(p)) continue;
        BoneSample bones[kBones];
        FillBoneSamples(p, vm, bones);
        for (int s = 0; s < kBones; ++s) {
            if (!bones[s].ok) continue;
            // Respect the selected hitbox zones.
            if (s == Head && !(hitboxMask & ZHead)) continue;
            if ((s == Spine2 || s == Spine || s == Pelvis) && !(hitboxMask & ZBody)) continue;
            if ((s == LThigh || s == LCalf || s == RThigh || s == RCalf) && !(hitboxMask & ZLegs)) continue;
            if ((s == LUpper || s == LFore || s == RUpper || s == RFore) && !(hitboxMask & ZArms)) continue;
            const float distPx = std::hypot(bones[s].sx - cx, bones[s].sy - cy);
            const float angDist = std::atan2(distPx, focal) * 180.f / 3.14159265f;
            float radiusW = radii.body;
            if (s == Head) radiusW = radii.head;
            else if (s == LThigh || s == LCalf || s == RThigh || s == RCalf) radiusW = radii.legs;
            else if (s == LUpper || s == LFore || s == RUpper || s == RFore) radiusW = radii.arms;
            const float depth = std::max(0.1f, bones[s].w);
            const float hitRad = std::atan2(radiusW, depth) * 180.f / 3.14159265f;
            if (smokePoint(p.boneW[s])) continue;
            Silenzio::Combat::HitChanceInput in{};
            in.angularDistDeg = angDist;
            in.hitRadiusDeg = hitRad;
            in.spreadDeg = spread;
            in.pellets = stats.pellets;
            const float ch = Silenzio::Combat::HitChance(in);
            if (!any || ch > outChance) {
                any = true;
                outChance = ch;
                outPawn = p.pawn;
            }
        }
    }
    return any;
}

inline void Update(const Silenzio::OverlayConfig& cfg,
                   const Silenzio::EspSystem& esp,
                   const Silenzio::Memory::Process& proc,
                   uintptr_t clientBase,
                   int W, int H, float dt, bool activeCs2 = true)
{
    auto fireCb = [](bool down) { Fire(down); };
    g_enabled = cfg.triggerMaster;

    if (!cfg.triggerMaster) {
        Silenzio::ResetKeyBindState(Silenzio::KeyBindStateFor(Silenzio::BindSlot::Triggerbot));
        g_machine.Shutdown(fireCb);
        g_lastChance = 0.f;
        g_chanceKnown = false;
        g_lastTarget = 0;
        return;
    }

    if (!Silenzio::EvalKeyBind(Silenzio::BindSlot::Triggerbot, cfg.triggerBind)) {
        g_machine.Shutdown(fireCb);
        g_lastChance = 0.f;
        g_chanceKnown = false;
        return;
    }

    const double nowMs = Silenzio::VisibilityGate::SteadyMs();
    uintptr_t entityList = 0;
    if (clientBase && Silenzio::bo::IsSet(Silenzio::bo::dwEntityList))
        entityList = proc.Read<uintptr_t>(clientBase + Silenzio::bo::dwEntityList);

    Silenzio::SmokeOcclusion::List smokes;
    static double s_smokeLastMs = -1.0;
    Silenzio::SmokeOcclusion::UpdateCached(proc, entityList, cfg.smokeRadius,
                                           nowMs, s_smokeLastMs, smokes);
    const Silenzio::Vec3 lo = esp.LocalOrigin();
    const Silenzio::SmokeOcclusion::Vec3f eye{ lo.x, lo.y, lo.z + 64.f };
    auto smokePoint = [&](const Silenzio::Vec3& tp) {
        if (!cfg.gateSmoke || smokes.count <= 0) return false;
        return Silenzio::SmokeOcclusion::Occluded(eye, { tp.x, tp.y, tp.z }, smokes);
    };

    const bool flashed = Silenzio::GameState::ReadLocalFlashed(proc, esp.LocalPawn());

    // Per-weapon profile from the actually held weapon.
    float delayBefore = 30.f;
    float delayAfter  = 50.f;
    float sprayHoldMs = 400.f;
    bool  useAim      = false;
    int   aimMask     = cfg.aimbotHitboxMask;
    int   def = 0;
    if (entityList && esp.LocalPawn())
        def = Silenzio::GameState::ReadActiveWeaponDefIndex(proc, entityList, esp.LocalPawn());
    if (g_lastWeaponDef != def) {
        g_lastWeaponDef = def;
        g_machine.Shutdown(fireCb);
    }
    const bool meleeClaim =
        (cfg.knifeBot && Silenzio::Melee::IsKnifeDef(def)) ||
        (cfg.zeusBot && Silenzio::Melee::IsZeusDef(def));
    const int pid = Silenzio::WeaponProfiles::ProfileForDefIndex(def);
    if (pid >= 0) {
        const auto& w = cfg.triggerWeapons[pid];
        if (!w.enabled) {
            // Per-weapon Triggerbot switch: this weapon never fires.
            g_machine.Shutdown(fireCb);
            g_lastChance = 0.f;
            g_chanceKnown = false;
            g_lastTarget = 0;
            return;
        }
        delayBefore = w.delayBeforeMs;
        if (w.delayAfterMs > 0.f) delayAfter = w.delayAfterMs;
        sprayHoldMs = w.sprayHoldMs;
        useAim = w.useAim;
        aimMask = cfg.aimWeapons[pid].hitboxMask;
    }
    if (delayAfter < 40.f) delayAfter = 40.f;
    {
        const auto td = Silenzio::TrustedMode::EffectiveTriggerDelays(delayBefore, delayAfter, cfg.trustedMode);
        delayBefore = td.beforeMs;
        delayAfter = td.afterMs;
    }
    const Silenzio::Combat::WeaponStats stats = Silenzio::Combat::StatsForDefIndex(def);
    Silenzio::Vec3 velocity{};
    uint32_t flags = 0;
    const bool motionKnown = stats.valid && esp.LocalPawn() &&
        proc.Read(esp.LocalPawn() + Silenzio::bo::m_vecVelocity, velocity) &&
        proc.Read(esp.LocalPawn() + Silenzio::bo::m_fFlags, flags) &&
        std::isfinite(velocity.x) && std::isfinite(velocity.y);
    const float speed = std::hypot(velocity.x, velocity.y);
    const bool walking = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool movingTooFast = def == Silenzio::bo::defidx::kAwp
        ? speed > (walking ? 85.f : 35.f) : speed > 135.f;
    if (!motionKnown || (flags & 1u) == 0 || movingTooFast || meleeClaim) {
        g_machine.Shutdown(fireCb);
        g_lastChance = 0.f;
        g_chanceKnown = false;
        g_lastTarget = 0;
        return;
    }
    const int mask = useAim ? aimMask : cfg.triggerHitboxMask;
    const Silenzio::AimMath::Radii hitRadii{
        cfg.hitHeadRadius, cfg.hitBodyRadius, cfg.hitLegsRadius, cfg.hitArmsRadius
    };

    auto allowed = [&](const Silenzio::Player& p) {
        return Silenzio::IsEnemyTeam(esp.LocalTeam(), p.team) && Silenzio::CombatVisibility::CanTarget(
            p.valid && p.health > 0, p.visible, p.visibleDataOk,
            flashed, false, cfg.aimbotFlashCheck, false);
    };
    auto smokeOnPlayer = [&](const Silenzio::Player& p) {
        Silenzio::Vec3 pt{};
        if (!CrosshairWorldPoint(p, mask, W, H, esp.ViewMatrix(), hitRadii, pt))
            return cfg.gateSmoke;
        return smokePoint(pt);
    };

    // Never interfere when the user is holding LMB themselves.
    if (!g_machine.mouseDown && (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
        g_machine.Reset();
        return;
    }

    static int s_lastFireMode = -1;
    if (s_lastFireMode != cfg.triggerFireMode) {
        s_lastFireMode = cfg.triggerFireMode;
        g_machine.Shutdown(fireCb);
    }

    const int mode = (cfg.triggerFireMode == 1) ? 1 : 0;
    bool valid = false;
    uintptr_t targetPawn = 0;
    bool chanceOk = (mode == 0);
    g_chanceKnown = false;
    g_lastChance = 0.f;

    if (mode == 0) {
        if (entityList && esp.LocalPawn())
            valid = GameTargetValid(proc, esp, entityList, esp.LocalPawn(), esp.LocalTeam(),
                                    allowed, smokeOnPlayer, &targetPawn);
        if (!valid)
            valid = CrosshairOnTarget(esp, mask, W, H, allowed, smokePoint, hitRadii, &targetPawn);
    } else {
        const bool sniper = stats.fireClass == Silenzio::Combat::FireClass::Sniper;
        const bool scoped = sniper && Silenzio::ViewRuntime::IsScoped(proc, esp.LocalPawn());
        const int shots = proc.Read<int>(esp.LocalPawn() + Silenzio::bo::m_iShotsFired);
        const float spread = stats.baseSpreadDeg +
            stats.moveSpreadDeg * std::clamp((speed - 35.f) / 180.f, 0.f, 1.f) +
            (sniper && !scoped ? stats.moveSpreadDeg : 0.f) +
            stats.recoilSpreadDeg * std::clamp(shots - 1, 0, 4);
        float chance = 0.f;
        const bool any = BestHitChanceTarget(esp, mask, W, H, allowed, smokePoint,
                                             stats, spread, hitRadii, targetPawn, chance);
        g_chanceKnown = stats.valid && any;
        g_lastChance = chance;
        chanceOk = any && Silenzio::Combat::GuaranteedHit(chance);
        valid = g_chanceKnown && chanceOk;
    }
    g_lastTarget = valid ? targetPawn : 0;

    // ---- neural trigger policy (section 10) -------------------------------------
    // The head only modulates the existing decision; it can never bypass the
    // visibility/flash/smoke gates above or the TriggerMachine delays/hold/cooldown
    // below. Invalid/missing/uncalibrated models fall back to the analytic trigger;
    // shadow mode computes a candidate without sending any input and without
    // changing the analytic trigger decision.
    if (cfg.aiTriggerEnabled && cfg.aiTriggerMode != 0) {
        const bool loaded = g_aiTrigger.Ensure(cfg.aiTriggerModelId, cfg.aiTriggerModelHash);
        if (!cfg.aiCalibrated) {
            Silenzio::Nn::LastMessage() = Silenzio::Nn::PolicyModelStatusMessage(
                cfg.aiTriggerModelId, cfg.aiTriggerModelHash, loaded, g_aiTrigger.message, false);
        }
        if (loaded) {
            Silenzio::Nn::PolicyInput pin{};
            pin.targetVisible = valid ? 1.f : 0.f;
            pin.crosshairOnTarget = valid ? 1.f : 0.f;
            pin.shots = static_cast<float>(g_machine.fireCount);
            pin.dt = std::isfinite(dt) ? std::clamp(dt, 0.001f, 0.1f) : 0.016f;
            Silenzio::Nn::PolicyLimits lim{};
            lim.gameActive = activeCs2;
            lim.calibrated = cfg.aiCalibrated;
            lim.shadowMode = cfg.aiShadowMode;
            lim.dt = pin.dt;
            lim.triggerThreshold = cfg.aiTriggerThreshold;
            const Silenzio::Nn::PolicyOutput out =
                g_aiTrigger.runtime.Evaluate(pin, lim, cfg.aiStyleId);
            if (out.fallback) {
                Silenzio::Nn::LastMessage() =
                    "Модель ИИ-триггера недоступна — используется аналитика";
            } else if (out.valid && out.applied && cfg.aiCalibrated && !cfg.aiShadowMode) {
                const bool nnFire = Silenzio::AiSafety::NnTriggerMayFire(
                    activeCs2, valid, out.valid, cfg.aiCalibrated, cfg.aiShadowMode,
                    out.triggerProb, cfg.aiTriggerThreshold);
                valid = valid && nnFire;
            }
        } else if (!g_aiTrigger.message.empty()) {
            Silenzio::Nn::LastMessage() = g_aiTrigger.message;
        }
    }

    MachineCfg mc{};
    mc.delayBeforeMs = delayBefore;
    mc.delayAfterMs = delayAfter;
    mc.sprayHoldMs = sprayHoldMs;
    mc.automatic = stats.valid && Silenzio::Combat::IsAutomaticClass(stats.fireClass);
    g_machine.Tick(dt, valid, static_cast<uint64_t>(targetPawn), chanceOk, mc, fireCb);
}

inline void Shutdown() {
    g_machine.Shutdown([](bool down) { Fire(down); });
    g_lastChance = 0.f;
    g_chanceKnown = false;
    g_lastTarget = 0;
    Silenzio::ResetKeyBindState(Silenzio::KeyBindStateFor(Silenzio::BindSlot::Triggerbot));
}

} // namespace Triggerbot
