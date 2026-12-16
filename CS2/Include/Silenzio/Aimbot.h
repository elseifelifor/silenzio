#pragma once
// Silenzio Aimbot — external mouse move
// Combined: residual sub-pixel, multi-hitbox mask, FOV + smooth

#include <Windows.h>
#include <cmath>
#include <algorithm>
#include "ESP/ESP.h"
#include "Gui/Gui.h"

namespace Aimbot {

inline float g_errX = 0.f;
inline float g_errY = 0.f;
inline int   g_lastTarget = -1;

inline void Reset() {
    g_errX = g_errY = 0.f;
    g_lastTarget = -1;
}

inline void Run(const Silenzio::EspSystem& esp,
                const Silenzio::OverlayConfig& cfg,
                int screenW, int screenH)
{
    if (!cfg.aimbotEnabled) { Reset(); return; }
    if (!(GetAsyncKeyState(cfg.aimbotKey) & 0x8000)) { Reset(); return; }
    if (screenW <= 0 || screenH <= 0) return;

    const float cx = screenW * 0.5f;
    const float cy = screenH * 0.5f;

    float fovRadius = cfg.aimbotFov;
    if (fovRadius < 2.f) fovRadius = 2.f;
    if (fovRadius <= 45.f) {
        const float half = fovRadius * 0.5f * 3.14159265f / 180.f;
        fovRadius = std::tan(half) * (float)screenW;
    }

    float bestDist = fovRadius;
    float targetX = 0.f, targetY = 0.f;
    int bestIdx = -1;
    bool found = false;

    const auto& players = esp.Players();
    for (int pi = 0; pi < (int)players.size(); ++pi) {
        const auto& p = players[pi];
        if (!p.valid || !p.onScreen || p.health <= 0) continue;
        if (cfg.aimbotOnlyVisible && !p.spotted) continue;

        auto checkBone = [&](int idx, int maskBit) {
            if (!(cfg.aimbotHitboxMask & maskBit)) return;
            if (!p.hasBones || idx < 0 || idx >= Silenzio::Player::kMaxBones || !p.boneOk[idx])
                return;
            if (!std::isfinite(p.boneSx[idx]) || !std::isfinite(p.boneSy[idx]))
                return;

            float dx = p.boneSx[idx] - cx;
            float dy = p.boneSy[idx] - cy;
            float dist = std::sqrt(dx * dx + dy * dy);
            if (dist >= bestDist) return;

            bestDist = dist;
            targetX = p.boneSx[idx];
            targetY = p.boneSy[idx];
            bestIdx = pi;
            found = true;
        };

        checkBone(0, 1);
        checkBone(2, 2);
        checkBone(1, 2);
        checkBone(12, 4);
        checkBone(13, 4);
        checkBone(8, 8);
        checkBone(10, 8);

        if (!found && (cfg.aimbotHitboxMask & 1) && p.hx > 0.f) {
            float dx = p.hx - cx;
            float dy = p.hy - cy;
            float dist = std::sqrt(dx * dx + dy * dy);
            if (dist < bestDist) {
                bestDist = dist;
                targetX = p.hx;
                targetY = p.hy;
                bestIdx = pi;
                found = true;
            }
        }
    }

    if (!found) { Reset(); return; }

    g_lastTarget = bestIdx;

    float dx = targetX - cx;
    float dy = targetY - cy;

    float smooth = cfg.aimbotSmooth;
    if (smooth < 1.f) smooth = 1.f;
    dx /= smooth;
    dy /= smooth;

    g_errX += dx;
    g_errY += dy;
    LONG mx = (LONG)std::trunc(g_errX);
    LONG my = (LONG)std::trunc(g_errY);
    g_errX -= (float)mx;
    g_errY -= (float)my;

    if (mx == 0 && my == 0) return;

    INPUT inp{};
    inp.type = INPUT_MOUSE;
    inp.mi.dx = mx;
    inp.mi.dy = my;
    inp.mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(1, &inp, sizeof(INPUT));
}

} // namespace Aimbot
