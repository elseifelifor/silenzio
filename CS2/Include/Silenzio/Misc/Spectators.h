#pragma once
// Silenzio — spectator list (external, read-only).
// Who is watching the local pawn: for every player controller, take its observer pawn
// (and its current pawn), read CPlayer_ObserverServices and compare the observed target
// with the local pawn. Offsets live in Config/BuildOffsets.h.

#include <windows.h>
#include <imgui.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "Silenzio/Memory/Memory.h"
#include "Silenzio/ESP/ESP.h"
#include "Silenzio/Gui/Gui.h"
#include "Silenzio/Misc/GameState.h"

namespace Silenzio {
namespace Spectators {

inline std::vector<std::string> g_names;
inline float g_x = -1.f;
inline float g_y = 120.f;

namespace detail {

// True when `pawn` carries observer services that follow `localPawn`.
inline bool PawnObserves(const Memory::Process& proc, uintptr_t entityList,
                         uintptr_t pawn, uintptr_t localPawn)
{
    uintptr_t svc = 0;
    if (!GameState::ReadChecked(proc, pawn + bo::C_BasePlayerPawn_m_pObserverServices, svc) ||
        !GameState::PlausiblePtr(svc))
        return false;

    uint8_t mode = 0;
    if (!GameState::ReadChecked(proc, svc + bo::CPlayer_ObserverServices_m_iObserverMode, mode))
        return false;
    // Roaming / fixed / none do not follow a player; their target field can be stale.
    if (mode != bo::kObsModeInEye && mode != bo::kObsModeChase) return false;

    uint32_t hTarget = 0;
    if (!GameState::ReadChecked(proc, svc + bo::CPlayer_ObserverServices_m_hObserverTarget, hTarget))
        return false;
    return GameState::ResolveHandle(proc, entityList, hTarget) == localPawn;
}

} // namespace detail

// The local player is excluded by comparing pawn pointers. Call at ~10 Hz, not per frame:
// it walks up to 64 controllers.
inline void Update(const Memory::Process& proc,
                   const GameState::Module& cl,
                   uintptr_t localPawn,
                   const Offsets& offs)
{
    g_names.clear();
    if (!proc.IsAttached() || !cl.base) return;
    if (!GameState::PlausiblePtr(localPawn)) return;

    const uintptr_t entityList = GameState::ReadEntityList(proc, cl, offs);
    if (!entityList) return;

    for (uint32_t i = 1; i <= 64; ++i) {
        const uintptr_t controller = GameState::EntityByIndex(proc, entityList, i);
        if (!controller) continue;

        uint32_t hObserver = 0, hPawn = 0;
        GameState::ReadChecked(proc, controller + bo::CCSPlayerController_m_hObserverPawn, hObserver);
        GameState::ReadChecked(proc, controller + bo::CBasePlayerController_m_hPawn, hPawn);

        const uintptr_t candidates[2] = {
            GameState::ResolveHandle(proc, entityList, hObserver),
            GameState::ResolveHandle(proc, entityList, hPawn),
        };

        bool watching = false;
        for (uintptr_t pawn : candidates) {
            if (!pawn || pawn == localPawn) continue;
            if (detail::PawnObserves(proc, entityList, pawn, localPawn)) { watching = true; break; }
        }
        if (!watching) continue;

        char name[128]{};
        if (!proc.Read(controller + off::m_iszPlayerName, name, sizeof(name) - 1)) continue;
        name[sizeof(name) - 1] = '\0';
        if (!name[0]) continue;

        bool dup = false;
        for (const auto& s : g_names)
            if (s == name) { dup = true; break; }
        if (!dup) g_names.emplace_back(name);
    }
}

inline void Draw(int screenW, const OverlayConfig& cfg) {
    if (!cfg.spectatorList) return;

    char title[64];
    snprintf(title, sizeof(title), "Spectators (%d)###sil_spec", static_cast<int>(g_names.size()));

    const float windowW = 240.f;
    float sx = g_x;
    const float sy = g_y;
    if (sx < 0.f) sx = static_cast<float>(screenW) - windowW - 12.f;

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
        ImGui::TextDisabled("-");
    else
        for (const auto& s : g_names)
            ImGui::TextColored({ 1.f, 0.42f, 0.42f, 1.f }, "> %s", s.c_str());
    ImGui::End();
}

} // namespace Spectators
} // namespace Silenzio
