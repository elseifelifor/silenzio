#pragma once
// Silenzio - Skins/SkinChanger.h : skin application gating + change tracker.
//
// Runtime paint-kit writes are blocked until verified C_EconEntity/attribute
// offsets exist for the current CS2 build. No offsets are guessed here.
// The pure tracker is unit-tested and the commit path only calls a write
// handler when verification is explicitly true.

#include <cstdint>

#include "Silenzio/Skins/SkinCatalog.h"

namespace Silenzio {
namespace Skins {

// Verified paint-kit write layout: intentionally false until a dump proves
// C_EconEntity attribute paint-kit offsets. Never flip without a real dump.
inline constexpr bool kPaintKitOffsetsVerified = false;

inline constexpr const char* kStatusNoOffsetsRu =
    "Применение недоступно: нет подтверждённых оффсетов";
inline constexpr const char* kStatusNoOffsetsEn =
    "Application unavailable: no verified offsets";

struct MatchInput {
    bool      skinsEnabled = false;
    bool      cs2Active = false;    // CS2/overlay active, game foreground
    bool      connected = false;    // local player/team readable
    uintptr_t localPawn = 0;
    int       team = 0;             // 1=CT 2=T
    int       health = 0;
    int       defindex = 0;         // active weapon defindex
    int       round = 0;            // round/generation marker
    int       selectedPaintKit = 0; // resolved for current weapon/team (0 default)
    bool      teamAllowed = true;
};

enum class Action {
    None = 0,
    Apply,    // set selected paint kit
    Restore   // restore original/default paint kit (0)
};

struct Decision {
    Action action = Action::None;
    bool   restoreOld = false; // restore previous weapon's paint kit first
    int    paintKit = 0;
    bool   changed = false;    // weapon/skin/round/death/state change observed
};

// Pure state machine. Emits an action only when the identity or selection
// changes (or on disable/death/disconnect), so nothing is written per frame.
class Tracker {
public:
    Decision Update(const MatchInput& in);
    void Reset();

    bool  HasTracked() const { return tracked_; }
    int   TrackedPaintKit() const { return paintKit_; }
    int   ActionsRequested() const { return actionsRequested_; }

private:
    bool      tracked_ = false;
    uintptr_t pawn_ = 0;
    int       round_ = -1;
    int       defindex_ = 0;
    int       paintKit_ = 0;
    int       actionsRequested_ = 0;
};

// Callback used for tests / future verified writer. `paintKit == 0` means the
// original/default paint kit is being restored.
using WriteHandler = bool (*)(void* ctx, int paintKit);

// Gated commit: only calls the handler when verifiedOffsets is true AND skins
// are enabled AND CS2 is active AND the local player is alive. Returns true
// only when the handler ran. Production always passes kPaintKitOffsetsVerified
// (false) so the process is never written.
bool CommitDecision(const Decision& d, const MatchInput& in, bool verifiedOffsets,
                    void* ctx, WriteHandler handler);

struct RuntimeStatus {
    bool      offsetsVerified = kPaintKitOffsetsVerified;
    bool      enabled = false;
    bool      active = false;
    bool      canApply = false;
    uintptr_t localPawn = 0;
    int       team = 0;
    int       defindex = 0;
    int       selectedPaintKit = 0;
    int       resolvedPaintKit = 0;
    bool      teamCompatible = true;
    Decision  lastDecision{};
};

class Runtime {
public:
    void Update(bool skinsEnabled, bool cs2Active, bool connected, uintptr_t localPawn,
                int team, int health, int defindex, int round,
                int selectedPaintKit, void* ctx = nullptr,
                WriteHandler handler = nullptr);
    void Reset();
    const RuntimeStatus& Status() const { return status_; }
    const Tracker& GetTracker() const { return tracker_; }

private:
    Tracker       tracker_;
    RuntimeStatus status_;
};

} // namespace Skins
} // namespace Silenzio
