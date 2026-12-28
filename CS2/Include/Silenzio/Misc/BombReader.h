#pragma once
// Silenzio - Misc/BombReader.h : runtime bridge between CS2 memory and the pure
// bomb timer logic. Reads curtime from CGlobalVarsBase and the planted C4 entity
// through dwPlantedC4; every field read is guarded by plausibility checks so a
// moved offset fails closed (no timer shown) instead of drawing garbage.

#include <cmath>

#include "Silenzio/Misc/BombTimer.h"
#include "Silenzio/Config/BuildOffsets.h"
#include "Silenzio/Misc/GameState.h"

namespace Silenzio {
namespace BombTimerRuntime {

// Last readable state, shared with the GUI HUD (written from the main loop).
inline BombTimer::Input g_input{};
inline bool g_hasData = false;

inline bool OffsetsConfirmed() {
    using namespace bo;
    return kPlantedC4LayoutVerified &&
           IsSet(dwPlantedC4) &&
           IsSet(dwGlobalVars_curtime) &&
           IsSet(C_PlantedC4_m_flC4Blow) &&
           IsSet(C_PlantedC4_m_flDefuseCountDown) &&
           IsSet(C_PlantedC4_m_flDefuseLength) &&
           IsSet(C_PlantedC4_m_bBeingDefused) &&
           IsSet(C_PlantedC4_m_bBombTicking) &&
           IsSet(C_PlantedC4_m_nBombSite) &&
           IsSet(C_PlantedC4_m_bBombDefused) &&
           IsSet(C_PlantedC4_m_hBombDefuser) &&
           IsSet(C_BasePlayerPawn_m_pItemServices) &&
           IsSet(CCSPlayer_ItemServices_m_bHasDefuser);
}

// Fills `out` (and the shared HUD input) from the game. Returns false when no
// planted / finished C4 could be read or the layout is unavailable.
template <typename Proc>
inline bool Read(const Proc& proc, uintptr_t clientBase, uintptr_t entityList,
                 uintptr_t localPawn, BombTimer::Input& out) {
    using namespace bo;
    out = BombTimer::Input{};
    g_input = out;
    g_hasData = false;
    if (!OffsetsConfirmed() || !clientBase || !GameState::PlausiblePtr(clientBase)) return false;

    // Game clock through CGlobalVarsBase::curtime (no local PC timer drift).
    uintptr_t gv = 0;
    if (!GameState::ReadChecked(proc, clientBase + dwGlobalVars, gv) ||
        !GameState::PlausiblePtr(gv))
        return false;
    float curtime = 0.f;
    if (!GameState::ReadChecked(proc, gv + dwGlobalVars_curtime, curtime) ||
        !std::isfinite(curtime))
        return false;

    uintptr_t c4 = 0;
    if (!GameState::ReadChecked(proc, clientBase + dwPlantedC4, c4) ||
        !GameState::PlausiblePtr(c4))
        return false;

    bool  ticking = false;
    float blow = 0.f;
    bool  being = false;
    float dlen = 0.f;
    float dcd = 0.f;
    bool  defused = false;
    bool  exploded = false;
    if (!GameState::ReadChecked(proc, c4 + C_PlantedC4_m_bBombTicking, ticking)) return false;
    GameState::ReadChecked(proc, c4 + C_PlantedC4_m_flC4Blow, blow);
    GameState::ReadChecked(proc, c4 + C_PlantedC4_m_bBeingDefused, being);
    GameState::ReadChecked(proc, c4 + C_PlantedC4_m_flDefuseLength, dlen);
    GameState::ReadChecked(proc, c4 + C_PlantedC4_m_flDefuseCountDown, dcd);
    GameState::ReadChecked(proc, c4 + C_PlantedC4_m_bBombDefused, defused);
    GameState::ReadChecked(proc, c4 + C_PlantedC4_m_bHasExploded, exploded);

    if (!ticking && !being && !defused && !exploded) return false;
    if (ticking && !(std::isfinite(blow) && blow > curtime - 1.5f && blow < curtime + 90.f))
        return false;

    out.curtime = static_cast<double>(curtime);
    out.planted = (ticking || being) && !defused && !exploded;
    out.blowTime = static_cast<double>(blow);
    out.beingDefused = being;
    out.defuseCountDown = static_cast<double>(dcd);
    out.defuseLength = static_cast<double>(dlen);
    out.defused = defused;
    out.exploded = exploded;
    // Bomb site (0 = A, 1 = B) from C_PlantedC4::m_nBombSite ([DUMP]).
    int site = -1;
    if (GameState::ReadChecked(proc, c4 + C_PlantedC4_m_nBombSite, site) &&
        (site == 0 || site == 1))
        out.bombSite = site;
    else
        out.bombSite = -1;

    // Defuser kit flag lives on the defusing player's item services.
    auto ReadKit = [&](uintptr_t pawn, bool& kitOut) -> bool {
        if (!GameState::PlausiblePtr(pawn)) return false;
        uintptr_t svc = 0;
        if (!GameState::ReadChecked(proc, pawn + C_BasePlayerPawn_m_pItemServices, svc) ||
            !GameState::PlausiblePtr(svc))
            return false;
        bool kit = false;
        if (!GameState::ReadChecked(proc, svc + CCSPlayer_ItemServices_m_bHasDefuser, kit))
            return false;
        kitOut = kit;
        return true;
    };
    if (being) {
        uint32_t hDefuser = 0;
        if (entityList && GameState::ReadChecked(proc, c4 + C_PlantedC4_m_hBombDefuser, hDefuser)) {
            const uintptr_t defuser = GameState::ResolveHandle(proc, entityList, hDefuser);
            bool kit = false;
            if (ReadKit(defuser, kit)) out.hasDefuser = kit;
        }
        if (!out.hasDefuser) {
            bool kit = false;
            if (ReadKit(localPawn, kit)) out.hasDefuser = kit;
        }
    }

    g_input = out;
    g_hasData = true;
    return true;
}

} // namespace BombTimerRuntime
} // namespace Silenzio
