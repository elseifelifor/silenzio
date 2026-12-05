#pragma once
#include "ESP/ESP.h"
#include "../../imgui/imgui.h"
#include <cmath>
#include <Windows.h>

namespace Aimbot {
    inline bool g_enabled = false;
    inline float g_fov = 50.0f;

    inline void DrawFOV(ImDrawList* drawList) {
        if (!g_enabled) return;
        ImVec2 center = ImGui::GetIO().DisplaySize;
        center.x /= 2.0f;
        center.y /= 2.0f;
        drawList->AddCircle(center, g_fov, IM_COL32(255, 255, 255, 150), 64, 1.0f);
    }

    inline void Run(const Silenzio::EspSystem& esp, int screenW, int screenH) {
        if (!g_enabled) return;

        const float cx = screenW * 0.5f;
        const float cy = screenH * 0.5f;

        float bestDist = g_fov;
        float targetScreenX = 0.f;
        float targetScreenY = 0.f;
        bool found = false;

        for (const auto& p : esp.Players()) {
            if (!p.valid || !p.onScreen) continue;
            if (!p.hasBones || !p.boneOk[0]) continue;

            float dx = cx - p.boneSx[0];
            float dy = cy - p.boneSy[0];
            float dist = sqrtf(dx * dx + dy * dy);

            if (dist < bestDist) {
                bestDist = dist;
                targetScreenX = p.boneSx[0];
                targetScreenY = p.boneSy[0];
                found = true;
            }
        }

        if (found && GetAsyncKeyState(VK_XBUTTON1) & 0x8000) {
            float moveX = targetScreenX - cx;
            float moveY = targetScreenY - cy;
            
            INPUT inp{};
            inp.type = INPUT_MOUSE;
            inp.mi.dx = static_cast<LONG>(moveX);
            inp.mi.dy = static_cast<LONG>(moveY);
            inp.mi.dwFlags = MOUSEEVENTF_MOVE;
            SendInput(1, &inp, sizeof(INPUT));
        }
    }
}