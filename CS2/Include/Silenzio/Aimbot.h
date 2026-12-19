#pragma once
// Silenzio Aimbot — external mouse move with recoil compensation.
//
// Target selection is screen-space (AimMath), converted to real mouse counts through the
// sensitivity convar. Recoil control (RCS) is applied in the same degree-space pass, so
// aim and recoil never fight each other.
//
// Hard rule: with "only visible" on, a target that is not visible (behind a wall) is
// never aimed at. Visibility comes from EspSystem::Player::visible (m_bSpottedByMask).
// The filter is opt-in because the spotted bitmask is not always populated (e.g. in
// local/bot matches), and silently disabling the aimbot is worse than aiming at walls.

#include <Windows.h>
#include <cmath>
#include <algorithm>
#include <chrono>

#include "ESP/ESP.h"
#include "Gui/Gui.h"
#include "AimMath.h"
#include "Misc/GameState.h"

namespace Aimbot {

inline float g_errX = 0.f;
inline float g_errY = 0.f;
inline int   g_lastTarget = -1;
inline double g_lastSwitch = 0.0;

// Recoil state: the punch angle seen on the previous frame, so only the delta is applied.
inline float g_oldPunchX = 0.f;
inline float g_oldPunchY = 0.f;

inline void Reset() {
    g_errX = g_errY = 0.f;
    g_lastTarget = -1;
    g_oldPunchX = g_oldPunchY = 0.f;
}

inline double NowSeconds() {
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
}

// Builds the AimMath bone table from the player record. Slots follow kBoneIndex order.
inline void FillBones(const Silenzio::Player& p, Silenzio::AimMath::BoneSample out[Silenzio::AimMath::kBones],
                      const Silenzio::Matrix4x4& vm) {
    for (int i = 0; i < Silenzio::AimMath::kBones; ++i) {
        Silenzio::AimMath::BoneSample& b = out[i];
        b = {};
        if (!p.hasBones || !p.boneOk[i]) continue;
        if (!std::isfinite(p.boneSx[i]) || !std::isfinite(p.boneSy[i])) continue;
        b.ok = true;
        b.sx = p.boneSx[i];
        b.sy = p.boneSy[i];
        b.w  = Silenzio::AimMath::ClipW(&vm.m[0][0], p.boneW[i].x, p.boneW[i].y, p.boneW[i].z);
    }
}

// sel: 0 = nearest enabled bone, 1 = head only, 2 = body only
inline int PickBoneForMode(const Silenzio::AimMath::BoneSample* bones, int mask, int sel,
                           float cx, float cy, float& dist) {
    using namespace Silenzio::AimMath;
    if (sel == 1) {
        float best = INFINITY;
        int slot = -1;
        ConsiderBones(bones, kHeadAim, cx, cy, best, slot);
        dist = best;
        return slot;
    }
    if (sel == 2) {
        float best = INFINITY;
        int slot = -1;
        ConsiderBones(bones, kBodyAim, cx, cy, best, slot);
        dist = best;
        return slot;
    }
    return PickAimBone(bones, mask, cx, cy, dist);
}

struct RecoilCfg {
    bool  enabled     = false;
    float strengthX   = 0.5f;  // 0..1 horizontal compensation
    float strengthY   = 1.0f;  // 0..1 vertical compensation
    int   startBullet = 2;     // first shot that gets compensated
};

// Punch delta in degrees for this frame; advances the stored previous punch.
inline void RecoilDelta(const Silenzio::Memory::Process& proc,
                        uintptr_t localPawn,
                        const RecoilCfg& rc,
                        float& degX, float& degY)
{
    degX = degY = 0.f;
    if (!localPawn || !rc.enabled) { g_oldPunchX = g_oldPunchY = 0.f; return; }

    const int shots = proc.Read<int>(localPawn + Silenzio::off::m_iShotsFired);
    if (shots < rc.startBullet) { g_oldPunchX = g_oldPunchY = 0.f; return; }

    // Recoil lives on CCSPlayer_AimPunchServices (m_predictableBaseAngle);
    // the old flat C_CSPlayerPawn::m_aimPunchAngle slot is stale on this build.
    const uintptr_t punchSvc = proc.Read<uintptr_t>(localPawn + Silenzio::off::m_pAimPunchServices);
    if (!Silenzio::GameState::PlausiblePtr(punchSvc)) { g_oldPunchX = g_oldPunchY = 0.f; return; }

    const float punchX = proc.Read<float>(punchSvc + Silenzio::off::aimPunchPredictableBaseAngle + 0);
    const float punchY = proc.Read<float>(punchSvc + Silenzio::off::aimPunchPredictableBaseAngle + 4);
    if (!std::isfinite(punchX) || !std::isfinite(punchY)) return;

    // Punch angle is in degrees and already in view space; apply only the frame delta.
    degX = (punchY - g_oldPunchY) * 2.f * rc.strengthX;
    degY = (punchX - g_oldPunchX) * 2.f * rc.strengthY;
    g_oldPunchX = punchX;
    g_oldPunchY = punchY;
}

inline void Run(const Silenzio::EspSystem& esp,
                const Silenzio::OverlayConfig& cfg,
                const Silenzio::Memory::Process& proc,
                int screenW, int screenH,
                float sensitivity,
                float fovAdjust,
                bool localFlashed)
{
    using namespace Silenzio::AimMath;

    if (screenW <= 0 || screenH <= 0) return;

    const bool aimOn = cfg.aimbotEnabled &&
                       (cfg.weaponSelected < 0 || cfg.weaponSelected >= Silenzio::OverlayConfig::kWeaponCount ||
                        cfg.aimWeapons[cfg.weaponSelected]);

    const bool keyHeld = aimOn && (GetAsyncKeyState(cfg.aimbotKey) & 0x8000);
    if (!keyHeld) { g_errX = g_errY = 0.f; g_lastTarget = -1; }
    if (cfg.aimbotFlashCheck && localFlashed) return;

    const float cx = screenW * 0.5f;
    const float cy = screenH * 0.5f;

    const Silenzio::Matrix4x4& vm = esp.ViewMatrix();
    const float focal = FocalPx(&vm.m[0][0], screenW);
    if (focal <= 0.f) return;

    const float fovPx = FovDegToPx(&vm.m[0][0], cfg.aimbotFov, screenW);

    // --- target selection (only while the aim key is held) -----------------------
    float targetX = 0.f, targetY = 0.f;
    int   bestIdx = -1;
    if (keyHeld && fovPx > 0.f) {
        float bestDist = fovPx;
        const auto& players = esp.Players();
        for (int pi = 0; pi < (int)players.size(); ++pi) {
            const auto& p = players[pi];
            if (!p.valid || !p.onScreen || p.health <= 0) continue;
            // Visibility filter is opt-in: only drop targets when the user asked for it.
            if (cfg.aimbotOnlyVisible && !p.visible) continue;

            BoneSample bones[kBones];
            FillBones(p, bones, vm);

            float d = INFINITY;
            const int slot = PickBoneForMode(bones, cfg.aimbotHitboxMask, cfg.aimbotBone, cx, cy, d);
            if (slot >= 0 && d < bestDist) {
                bestDist = d;
                targetX = bones[slot].sx;
                targetY = bones[slot].sy;
                bestIdx = pi;
            }

            // head-dot fallback when bones are unavailable and head zone is enabled
            if (slot < 0 && (cfg.aimbotHitboxMask & ZHead) && p.hx > 0.f) {
                const float dx = p.hx - cx;
                const float dy = p.hy - cy;
                const float dist = std::sqrt(dx * dx + dy * dy);
                if (dist < bestDist) {
                    bestDist = dist;
                    targetX = p.hx;
                    targetY = p.hy;
                    bestIdx = pi;
                }
            }
        }

        // Target switch delay: keep the previous target for a moment before retargeting.
        if (bestIdx >= 0 && cfg.aimbotTargetSwitchDelay > 0.f &&
            g_lastTarget >= 0 && bestIdx != g_lastTarget) {
            const double now = NowSeconds();
            if (g_lastSwitch == 0.0) g_lastSwitch = now;
            if ((now - g_lastSwitch) * 1000.0 < cfg.aimbotTargetSwitchDelay) {
                if (g_lastTarget < (int)players.size()) {
                    const auto& prev = players[g_lastTarget];
                    if (prev.valid && prev.onScreen &&
                        (!cfg.aimbotOnlyVisible || prev.visible)) {
                        float d = INFINITY;
                        BoneSample bones[kBones];
                        FillBones(prev, bones, vm);
                        const int slot = PickBoneForMode(bones, cfg.aimbotHitboxMask,
                                                         cfg.aimbotBone, cx, cy, d);
                        if (slot >= 0 && d < fovPx) {
                            targetX = bones[slot].sx;
                            targetY = bones[slot].sy;
                            bestIdx  = g_lastTarget;
                        }
                    }
                }
            } else {
                g_lastSwitch = now;
            }
        } else if (bestIdx != g_lastTarget) {
            g_lastSwitch = NowSeconds();
        }
        g_lastTarget = bestIdx;
    }

    // --- one degree-space pass: aim + recoil --------------------------------------
    // Mouse counts are degrees / (sensitivity * m_yaw * fovAdjust); doing both offsets in
    // degrees means smoothing and RCS share the same units and never double-convert.
    const float sens = (sensitivity > 0.f) ? sensitivity : 0.f;
    const float yaw  = kDefaultYaw;
    const float fovAdj = (fovAdjust > 0.01f && fovAdjust < 10.f) ? fovAdjust : 1.f;
    const float degPerCount = (sens > 0.f) ? (sens * yaw * fovAdj) : 0.f;

    float degX = 0.f, degY = 0.f;
    if (bestIdx >= 0) {
        float dx = targetX - cx;
        float dy = targetY - cy;
        const float alpha = SmoothAlpha(cfg.aimbotSmooth, ImGui::GetIO().DeltaTime);
        dx *= alpha;
        dy *= alpha;
        degX = PxToDeg(dx, focal);
        degY = PxToDeg(dy, focal);
    }

    RecoilCfg rcs;
    if (cfg.weaponSelected >= 0 && cfg.weaponSelected < Silenzio::OverlayConfig::kRcsWeaponCount) {
        const auto& r = cfg.rcsWeapons[cfg.weaponSelected];
        rcs.enabled     = r.enabled;
        rcs.strengthX   = r.strengthX / 100.f;
        rcs.strengthY   = r.strengthY / 100.f;
        rcs.startBullet = r.startBullet > 0 ? r.startBullet : 1;
    }
    float rcsX = 0.f, rcsY = 0.f;
    RecoilDelta(proc, esp.LocalPawn(), rcs, rcsX, rcsY);
    degX += rcsX;
    degY -= rcsY;

    if (degX == 0.f && degY == 0.f) return;

    // No usable sensitivity: fall back to 1 count per pixel (pre-existing behaviour).
    const float countsX = (degPerCount > 0.f) ? (degX / degPerCount) : (degX * focal * kPi / 180.f);
    const float countsY = (degPerCount > 0.f) ? (degY / degPerCount) : (degY * focal * kPi / 180.f);

    const int mx = TakeWhole(countsX, g_errX);
    const int my = TakeWhole(countsY, g_errY);
    if (mx == 0 && my == 0) return;

    INPUT inp{};
    inp.type = INPUT_MOUSE;
    inp.mi.dx = mx;
    inp.mi.dy = my;
    inp.mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(1, &inp, sizeof(INPUT));
}

} // namespace Aimbot
