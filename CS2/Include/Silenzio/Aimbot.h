#pragma once
// Silenzio Aimbot — external mouse move.
// Screen-space target selection (AimMath), real mouse counts via sensitivity, sub-pixel
// residual, hitbox mask, FOV circle shared with ESP, optional flash check.

#include <Windows.h>
#include <cmath>
#include <algorithm>
#include <chrono>

#include "ESP/ESP.h"
#include "Gui/Gui.h"
#include "AimMath.h"

namespace Aimbot {

inline float g_errX = 0.f;
inline float g_errY = 0.f;
inline int   g_lastTarget = -1;
inline double g_lastSwitch = 0.0;

inline void Reset() {
    g_errX = g_errY = 0.f;
    g_lastTarget = -1;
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

inline void Run(const Silenzio::EspSystem& esp,
                const Silenzio::OverlayConfig& cfg,
                int screenW, int screenH,
                float sensitivity,
                bool localFlashed)
{
    using namespace Silenzio::AimMath;

    if (!cfg.aimbotEnabled) { Reset(); return; }
    if (!(GetAsyncKeyState(cfg.aimbotKey) & 0x8000)) { Reset(); return; }
    if (screenW <= 0 || screenH <= 0) return;
    if (cfg.aimbotFlashCheck && localFlashed) { Reset(); return; }

    const float cx = screenW * 0.5f;
    const float cy = screenH * 0.5f;

    const Silenzio::Matrix4x4& vm = esp.ViewMatrix();
    const float focal = FocalPx(&vm.m[0][0], screenW);
    if (focal <= 0.f) return;

    // One FOV definition: degrees from the crosshair, converted through the real matrix.
    const float fovPx = FovDegToPx(&vm.m[0][0], cfg.aimbotFov, screenW);
    if (fovPx <= 0.f) return;

    float bestDist = fovPx;
    float targetX = 0.f, targetY = 0.f;
    int   bestIdx = -1;

    const auto& players = esp.Players();
    for (int pi = 0; pi < (int)players.size(); ++pi) {
        const auto& p = players[pi];
        if (!p.valid || !p.onScreen || p.health <= 0) continue;
        if (cfg.aimbotOnlyVisible && !p.spotted) continue;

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

    if (bestIdx < 0) { Reset(); return; }

    // Target switch delay: keep the previous target for a moment before retargeting.
    if (cfg.aimbotTargetSwitchDelay > 0.f && g_lastTarget >= 0 && bestIdx != g_lastTarget) {
        const double now = NowSeconds();
        if (g_lastSwitch == 0.0) g_lastSwitch = now;
        if ((now - g_lastSwitch) * 1000.0 < cfg.aimbotTargetSwitchDelay) {
            if (g_lastTarget >= (int)players.size()) { g_lastTarget = bestIdx; }
            else {
                const auto& prev = players[g_lastTarget];
                if (prev.valid && prev.onScreen) {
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

    float dx = targetX - cx;
    float dy = targetY - cy;

    // Frame-rate independent smoothing; smooth <= 1 snaps.
    const float alpha = SmoothAlpha(cfg.aimbotSmooth, ImGui::GetIO().DeltaTime);
    dx *= alpha;
    dy *= alpha;

    // Pixels -> mouse counts, using the real sensitivity when we could read it.
    const float countsX = PxToCounts(dx, focal, sensitivity);
    const float countsY = PxToCounts(dy, focal, sensitivity);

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
