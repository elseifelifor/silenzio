#pragma once
// Silenzio — spectator list (external)

#include <windows.h>
#include <imgui.h>
#include <vector>
#include <string>
#include <cstdio>
#include <cstring>

#include "Silenzio/Memory/Memory.h"
#include "Silenzio/ESP/ESP.h"
#include "Silenzio/Gui/Gui.h"

namespace Silenzio {
namespace Spectators {

namespace so {
    constexpr uintptr_t m_pObserverServices = 0x13F0;
    constexpr uintptr_t m_hObserverTarget   = 0x44;
}

inline std::vector<std::string> g_names;
inline float g_x = -1.f;
inline float g_y = 120.f;

inline uintptr_t ResolveHandle(const Memory::Process& proc, uintptr_t entityList, uint32_t handle) {
    if (!handle || handle == 0xFFFFFFFF || !entityList) return 0;
    uint32_t index = handle & 0x7FFF;
    uintptr_t listEntry = 0;
    if (!proc.Read(entityList + 0x10 + 8 * (index >> 9), listEntry) || !listEntry)
        return 0;
    uintptr_t ent = 0;
    proc.Read(listEntry + 0x70 * (index & 0x1FF), ent);
    return ent;
}

inline void Update(const Memory::Process& proc,
                   uintptr_t clientBase,
                   uintptr_t localPawn,
                   uintptr_t /*localController*/,
                   const Offsets& offs)
{
    g_names.clear();
    if (!proc.IsAttached() || !clientBase || !localPawn) return;

    uintptr_t entityList = 0;
    uintptr_t elOff = offs.dwEntityList ? offs.dwEntityList : off::dwEntityList;
    if (!proc.Read(clientBase + elOff, entityList) || !entityList) return;

    uint32_t localHandlePawn = 0;
    // reverse-resolve local handle is optional; match by resolved pawn ptr

    for (int i = 1; i < 64; ++i) {
        uintptr_t listEntry = 0;
        if (!proc.Read(entityList + 0x10 + 8 * (i >> 9), listEntry) || !listEntry)
            continue;
        uintptr_t controller = 0;
        if (!proc.Read(listEntry + 0x70 * (i & 0x1FF), controller) || !controller)
            continue;

        char name[128]{};
        proc.Read(controller + off::m_iszPlayerName, name, sizeof(name) - 1);
        if (!name[0]) continue;

        uint32_t pawnHandle = 0;
        if (!proc.Read(controller + off::m_hPlayerPawn, pawnHandle) || !pawnHandle)
            continue;
        uintptr_t pawn = ResolveHandle(proc, entityList, pawnHandle);
        if (!pawn || pawn == localPawn) continue;

        int health = 0;
        proc.Read(pawn + off::m_iHealth, health);
        if (health > 0) continue;

        uintptr_t obsSvc = 0;
        if (!proc.Read(pawn + so::m_pObserverServices, obsSvc) || !obsSvc)
            continue;
        uint32_t obsTarget = 0;
        if (!proc.Read(obsSvc + so::m_hObserverTarget, obsTarget) || !obsTarget || obsTarget == 0xFFFFFFFF)
            continue;

        uintptr_t resolved = ResolveHandle(proc, entityList, obsTarget);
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

    float windowW = 240.f;
    float sx = g_x;
    float sy = g_y;
    if (sx < 0.f) sx = (float)screenW - windowW - 12.f;

    ImGui::SetNextWindowPos({ sx, sy }, ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints({ windowW, 0 }, { windowW, 600 });
    ImGui::SetNextWindowBgAlpha(0.72f);

    ImGuiWindowFlags flags =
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
