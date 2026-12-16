#pragma once
// Silenzio — spectator list (external).
// Reads each controller's pawn; a dead pawn's observer target pointing at the local
// pawn means that player is watching us. Offsets: Config/BuildOffsets.h.

#include <windows.h>
#include <imgui.h>
#include <vector>
#include <string>
#include <cstdio>
#include <cstring>

#include "Silenzio/Memory/Memory.h"
#include "Silenzio/Config/BuildOffsets.h"
#include "Silenzio/Misc/GameState.h"
#include "Silenzio/Gui/Gui.h"

namespace Silenzio {
namespace Spectators {

inline std::vector<std::string> g_names;
inline float g_x = -1.f;
inline float g_y = 120.f;

inline void Update(const Memory::Process& proc,
                   uintptr_t clientBase,
                   uintptr_t localPawn,
                   const Offsets& offs)
{
    g_names.clear();
    if (!proc.IsAttached() || !clientBase || !localPawn) return;

    const uintptr_t entityList = GameState::ReadEntityList(proc, clientBase, offs.dwEntityList);
    if (!entityList) return;

    for (int i = 1; i < 64; ++i) {
        const uintptr_t controller = GameState::EntityByIndex(proc, entityList, i);
        if (!controller) continue;

        char name[128]{};
        proc.Read(controller + off::m_iszPlayerName, name, sizeof(name) - 1);
        if (!name[0]) continue;

        uint32_t pawnHandle = 0;
        if (!proc.Read(controller + off::m_hPlayerPawn, pawnHandle)) continue;
        const uintptr_t pawn = GameState::ResolveHandle(proc, entityList, pawnHandle);
        if (!pawn || pawn == localPawn) continue;

        int health = 0;
        if (proc.Read(pawn + off::m_iHealth, health) && health > 0) continue;

        uintptr_t obsSvc = 0;
        if (!proc.Read(pawn + bo::C_BasePlayerPawn_m_pObserverServices, obsSvc)) continue;
        if (!GameState::PlausiblePtr(obsSvc)) continue;

        uint32_t obsTarget = 0;
        if (!proc.Read(obsSvc + bo::CPlayer_ObserverServices_m_hObserverTarget, obsTarget)) continue;
        if (!obsTarget || obsTarget == 0xFFFFFFFFu) continue;

        const uintptr_t resolved = GameState::ResolveHandle(proc, entityList, obsTarget);
        if (resolved != localPawn) continue;

        bool dup = false;
        for (const auto& s : g_names)
            if (s == name) { dup = true; break; }
        if (!dup) g_names.emplace_back(name);
    }
}

inline void Draw(int screenW, const OverlayConfig& cfg) {
    if (!cfg.spectatorList) return;

    char title[64];
    snprintf(title, sizeof(title), "Spectators (%d)###sil_spec", (int)g_names.size());

    const float windowW = 240.f;
    float sx = g_x;
    float sy = g_y;
    if (sx < 0.f) sx = (float)screenW - windowW - 12.f;

    ImGui::SetNextWindowPos({ sx, sy }, ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints({ windowW, 0 }, { windowW, 600 });
    ImGui::SetNextWindowBgAlpha(0.72f);

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoInputs;

    ImGui::Begin(title, nullptr, flags);
    if (g_names.empty())
        ImGui::TextDisabled("—");
    else
        for (const auto& s : g_names)
            ImGui::TextColored({ 1.f, 0.42f, 0.42f, 1.f }, "> %s", s.c_str());
    ImGui::End();
}

} // namespace Spectators
} // namespace Silenzio
