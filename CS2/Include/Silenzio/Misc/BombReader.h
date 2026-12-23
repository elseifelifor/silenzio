#pragma once
// Silenzio - Misc/BombReader.h : runtime bridge between CS2 memory and the pure
// bomb timer logic. The C_PlantedC4 layout in Config/BuildOffsets.h has not been
// confirmed against a real dump yet, so every read is gated off and the HUD shows
// the "unavailable" state instead of guessing field offsets.

#include "Silenzio/Misc/BombTimer.h"
#include "Silenzio/Config/BuildOffsets.h"

namespace Silenzio {
namespace BombTimerRuntime {

inline bool OffsetsConfirmed() {
    using namespace bo;
    return kPlantedC4LayoutVerified &&
           IsSet(C_PlantedC4_m_flC4Blow) &&
           IsSet(C_PlantedC4_m_flDefuseCountDown) &&
           IsSet(C_PlantedC4_m_flDefuseLength) &&
           IsSet(C_PlantedC4_m_bBeingDefused) &&
           IsSet(C_PlantedC4_m_bBombTicking) &&
           IsSet(dwGlobalVars_curtime);
}

// Fills `out` from the game when the layout is confirmed. Returns false while
// unverified (or when no planted bomb could be read); `out` is reset to empty.
template <typename Proc>
inline bool Read(const Proc& proc, uintptr_t clientBase, BombTimer::Input& out) {
    out = BombTimer::Input{};
    (void)proc;
    (void)clientBase;
    if (!OffsetsConfirmed()) return false;
    // Layout confirmed: implement the planted-C4 scan here using the constants
    // above. Until then the bomb timer stays visibly disabled in the GUI.
    return false;
}

} // namespace BombTimerRuntime
} // namespace Silenzio
