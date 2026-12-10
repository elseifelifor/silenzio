#pragma once
// Silenzio Aimbot — external relative mouse move (SendInput).
//   * sub-pixel error  : the fractional part of every move is carried to the next frame
//   * FOV deg -> px    : derived from the live view matrix, so zoom / scope is followed
//   * sticky target    : the locked player stays locked until lost; aimbotTargetSwitchDelay
//                        (ms) is the hold-off before a NEW target may be acquired
//   * multi-bone mask  : aimbotHitboxMask bits 1 head, 2 body, 4 legs, 8 arms; the enabled
//                        bone nearest to the crosshair is the aim point
// Pure math lives in AimMath.h.

#include <windows.h>
#include <cmath>
#include <algorithm>
#include "AimMath.h"
#include "ESP/ESP.h"
#include "Gui/Gui.h"

namespace Aimbot {

struct State {
    float resX = 0.f, resY = 0.f; // sub-pixel residual, in mouse counts
    int   lockedSlot = -1;        // Player::slot of the sticky target
    float holdoff = 0.f;          // seconds left before a new target may be acquired
    int   lastBone = -1;          // AimMath::Slot of the last aim point, -1 none
};

inline State g_state;

inline void Reset() { g_state = State{}; }

inline int LockedSlot() { return g_state.lockedSlot; }

inline void Run(const Silenzio::EspSystem& esp,
                const Silenzio::OverlayConfig& cfg,
                int screenW, int screenH,
                float dt,
                float sensitivity /* 0 = unknown -> 1 count per pixel */)
{
    using namespace Silenzio;
    using namespace Silenzio::AimMath;

    if (!cfg.aimbotEnabled || cfg.aimbotHitboxMask == 0) { Reset(); return; }
    if (!(GetAsyncKeyState(cfg.aimbotKey) & 0x8000)) { Reset(); return; }
    if (screenW <= 0 || screenH <= 0) return;

    const float* vm = &esp.ViewMatrix().m[0][0];
    const float focal = FocalPx(vm, screenW);
    if (focal <= 0.f) { Reset(); return; } // matrix not valid -> no input

    const float cx = screenW * 0.5f;
    const float cy = screenH * 0.5f;
    const float fovPx = (std::max)(FovDegToPx(vm, cfg.aimbotFov, screenW), 2.f);

    g_state.holdoff = (std::max)(0.f, g_state.holdoff - dt);

    struct Cand { int slot; float dist; float tx, ty; int bone; };
    Cand best{ -1, INFINITY, 0.f, 0.f, -1 };
    Cand locked{ -1, INFINITY, 0.f, 0.f, -1 };

    for (const auto& p : esp.Players()) {
        if (!p.valid || !p.onScreen || p.health <= 0 || !p.hasBones || p.slot < 0) continue;
        if (cfg.aimbotOnlyVisible && !p.spotted) continue;

        BoneSample bs[kBones];
        for (int i = 0; i < kBones; ++i) {
            bs[i].ok = p.boneOk[i] && std::isfinite(p.boneSx[i]) && std::isfinite(p.boneSy[i]);
            bs[i].sx = p.boneSx[i];
            bs[i].sy = p.boneSy[i];
            bs[i].w  = ClipW(vm, p.boneW[i].x, p.boneW[i].y, p.boneW[i].z);
        }

        float dist = INFINITY;
        const int bone = PickAimBone(bs, cfg.aimbotHitboxMask, cx, cy, dist);
        if (bone < 0 || dist > fovPx) continue;

        const Cand c{ p.slot, dist, bs[bone].sx, bs[bone].sy, bone };
        if (c.slot == g_state.lockedSlot) locked = c;
        if (c.dist < best.dist) best = c;
    }

    Cand target{ -1, INFINITY, 0.f, 0.f, -1 };
    if (g_state.lockedSlot >= 0) {
        if (locked.slot >= 0) {
            target = locked; // sticky: keep the locked player while it stays in FOV
        } else {
            // lost (dead, off screen, left the FOV): release and start the hold-off
            g_state.lockedSlot = -1;
            g_state.holdoff = (std::max)(0.f, cfg.aimbotTargetSwitchDelay) / 1000.f;
        }
    }
    if (target.slot < 0 && g_state.holdoff <= 0.f && best.slot >= 0) {
        target = best;
        g_state.lockedSlot = target.slot;
    }
    if (target.slot < 0) { g_state.lastBone = -1; return; }
    g_state.lastBone = target.bone;

    // Pixel error -> smoothed step -> mouse counts -> whole counts + residual.
    const float alpha = SmoothAlpha(cfg.aimbotSmooth, dt);
    const float stepX = (target.tx - cx) * alpha;
    const float stepY = (target.ty - cy) * alpha;
    const float cntX = PxToCounts(stepX, focal, sensitivity);
    const float cntY = PxToCounts(stepY, focal, sensitivity);

    const int mx = TakeWhole(cntX, g_state.resX);
    const int my = TakeWhole(cntY, g_state.resY);
    if (mx == 0 && my == 0) return;

    INPUT inp{};
    inp.type = INPUT_MOUSE;
    inp.mi.dx = mx;
    inp.mi.dy = my;
    inp.mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(1, &inp, sizeof(INPUT));
}

} // namespace Aimbot
