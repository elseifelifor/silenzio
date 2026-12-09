#pragma once
#include <Windows.h>
#include <cmath>
#include "ESP/ESP.h"
#include "Gui/Gui.h"

namespace Aimbot {
    inline void Run(const Silenzio::EspSystem& esp, const Silenzio::OverlayConfig& cfg, int screenW, int screenH) {
        if (!cfg.aimbotEnabled) return;
        if (!(GetAsyncKeyState(cfg.aimbotKey) & 0x8000)) return;

        float cx = screenW * 0.5f;
        float cy = screenH * 0.5f;
        const float fovRadius = std::tan(cfg.aimbotFov * 3.1415926535f / 360.0f) * screenW;
        float bestDist = fovRadius;
        float targetX = 0, targetY = 0;
        bool found = false;

        for (const auto& p : esp.Players()) {
            if (!p.valid || !p.onScreen) continue;
            if (cfg.aimbotOnlyVisible && !p.spotted) continue;
            
            // Если в ESP есть фильтр "только враги", он должен применяться внутри ESP::Update. 
            // Здесь мы просто ищем ближайшую кость из выбранных.

            // Проверяем выбранные хитбоксы (Голова = 0, Тело = 1-4, Ноги = 11-15)
            auto checkBone = [&](int idx, int maskBit) {
                if (!(cfg.aimbotHitboxMask & maskBit)) return;
                if (!p.hasBones || idx < 0 || idx >= Silenzio::Player::kMaxBones || !p.boneOk[idx]) return;
                if (!std::isfinite(p.boneSx[idx]) || !std::isfinite(p.boneSy[idx])) return;
                
                float dx = p.boneSx[idx] - cx;
                float dy = p.boneSy[idx] - cy;
                float dist = std::sqrt(dx*dx + dy*dy);
                
                if (dist < bestDist) {
                    bestDist = dist;
                    targetX = p.boneSx[idx];
                    targetY = p.boneSy[idx];
                    found = true;
                }
            };

            checkBone(0, 1); // Head
            checkBone(2, 2); // Body (chest)
            checkBone(12, 4); // Legs (left calf)
            checkBone(14, 8); // Arms (left forearm)
        }

        if (found) {
            float dx = targetX - cx;
            float dy = targetY - cy;
            
            // Плавность (чем больше smooth, тем медленнее)
            float smooth = (cfg.aimbotSmooth <= 1.f) ? 1.f : cfg.aimbotSmooth;
            dx /= smooth;
            dy /= smooth;

            INPUT inp{};
            inp.type = INPUT_MOUSE;
            inp.mi.dx = (LONG)dx;
            inp.mi.dy = (LONG)dy;
            inp.mi.dwFlags = MOUSEEVENTF_MOVE;
            SendInput(1, &inp, sizeof(INPUT));
        }
    }
}
