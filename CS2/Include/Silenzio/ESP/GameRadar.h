#pragma once
// Silenzio - ESP/GameRadar.h : makes enemies appear on the in-game radar.
//
// The game clears EntitySpottedState_t::m_bSpotted on its own (the server resets
// it when nobody sees the player), so the overlay frame rate (~60 Hz) is too
// slow: a background worker re-applies m_bSpotted = true every 5 ms while the
// radar feature is active.
//
// Only the m_bSpotted bool is written. m_bSpottedByMask is never touched: the
// local player's bit in an enemy's mask is the authoritative visibility signal
// for ESP only-visible / Aimbot / Triggerbot, and setting it would make every
// enemy look visible through walls.

#include <cstdint>
#include <vector>

namespace Silenzio {
namespace Memory { class Process; }
class EspSystem;
struct OverlayConfig;
struct Offsets;

namespace GameRadar {

// Called every overlay frame. `enabled` is already gated by the feature toggle
// and its key bind. Starts/stops the internal 5 ms worker as needed and writes
// the current enemy pawns once immediately.
void Update(const Memory::Process& proc, bool enabled,
            const std::vector<uintptr_t>& enemyPawns);

// Stops the worker without touching the game (used when CS2 detaches/closes).
void Reset();

// Convenience alias used on shutdown.
void Shutdown();

bool Active();

} // namespace GameRadar
} // namespace Silenzio
