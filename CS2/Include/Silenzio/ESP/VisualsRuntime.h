#pragma once
// Silenzio — VisualsRuntime.h | self-contained runtime for removal / glow features.
//
// Ported from the reference project's Visuals module:
//   - No flash      : C_CSPlayerPawnBase::m_flFlashMaxAlpha (0x150C), configurable 0..255, restored to 255
//   - No smoke      : detonated smoke cloud shifted 1000 s older through the runtime-resolved smoke volume
//   - No scope      : two byte patches in client.dll (scope post-processing check + scope layer compare)
//   - Outline glow  : CGlowProperty direct writes (type 3, colour override, active) for planted C4, dropped
//                     weapons/kits, dropped grenades, dropped C4 and thrown grenades, with original values restored
//   - Old chams     : optional C_BaseModelEntity::SetRenderColor tint (fnSetRenderColor signature) and the
//                     spawn-protection scene-updater shader hook (chams* signatures)
//
// No dependency on the -insecure command line. Missing signatures simply disable the
// affected feature (graceful no-op). Every write is gated on Config.

#include <cstdint>
#include <string>

struct ImDrawList;

namespace Silenzio {

struct Offsets;

namespace Memory {
class Process;
}

namespace VisRuntime {

struct Config {
    // ---- removals -----------------------------------------------------------------
    bool  noFlash = false;              // cap m_flFlashMaxAlpha
    float flashMaxAlpha = 0.f;          // 0..255 (0 = no white at all, 255 = vanilla)

    bool  noSmoke = false;              // age detonated smoke clouds out (game time shifted 1000 s)

    bool  noScopeOverlay = false;       // hide the game scope layer, draw only the cross lines
    bool  noScopeBlur = false;          // hide the game scope layer, draw black rings + cross lines
    int   scopeLineWidth = 1;           // fallback when cl_crosshair_sniper_width cannot be read (1..16)

    // ---- outline glow groups (CGlowProperty direct writes) ------------------------
    bool  glowBomb = false;             // planted C4
    bool  glowItems = false;            // dropped weapons & defuse kits
    bool  glowUtility = false;          // grenades lying on the ground
    bool  glowDroppedBomb = false;      // C4 lying on the ground
    bool  glowThrown = false;           // grenades in flight

    float bombColor[4]        = { 1.00f, 0.84f, 0.00f, 1.00f };
    float itemColor[4]        = { 0.85f, 0.85f, 0.90f, 1.00f };
    float utilityColor[4]     = { 0.45f, 0.85f, 1.00f, 1.00f };
    float droppedBombColor[4] = { 1.00f, 0.60f, 0.10f, 1.00f };

    enum ThrownKind {
        ThrownSmoke = 0,
        ThrownMolotov = 1,              // molotov / incendiary
        ThrownFlash = 2,
        ThrownHE = 3,
        ThrownDecoy = 4,
        ThrownKindCount = 5
    };
    // Indexed by ThrownKind.
    float thrownColor[ThrownKindCount][4] = {
        { 0.35f, 0.90f, 0.45f, 1.00f }, // smoke
        { 1.00f, 0.50f, 0.10f, 1.00f }, // molotov / incendiary
        { 1.00f, 1.00f, 0.60f, 1.00f }, // flashbang
        { 1.00f, 0.25f, 0.25f, 1.00f }, // HE
        { 0.75f, 0.75f, 0.80f, 1.00f }, // decoy
    };

    // ---- optional old chams on player pawns ---------------------------------------
    bool  oldChams = false;             // master switch
    bool  oldChamsEnemies = true;
    bool  oldChamsTeam = false;
    bool  oldChamsTint = true;          // SetRenderColor tint (needs fnSetRenderColor)
    bool  oldChamsGlow = true;          // spawn-protection scene-updater glow (needs chams signatures)
    float oldChamsColor[4] = { 0.20f, 0.90f, 0.45f, 1.00f };
    float oldChamsGlowStrength = 0.5f;  // 0..1 multiplier on the colour alpha
};

// Resolves runtime signatures / offsets in client.dll (once; cheap to call again with
// the same base). Returns true when the module can run (client.dll base valid). Features
// whose signatures are missing stay disabled and are reported by Status().
bool Init(const Memory::Process& proc, uintptr_t clientBase);

// Call once per overlay frame. `entityList` is the pointer read from
// client.dll + dwEntityList (GameState::ReadEntityList); when 0 the module falls back to
// reading it through `offs.dwEntityList`. Applies enabled features and restores disabled
// ones (original code bytes / field values) without blocking.
void Update(const Memory::Process& proc,
            uintptr_t clientBase,
            uintptr_t entityList,
            const Offsets& offs,
            const Config& cfg);

// Restores everything this module changed (flash alpha, smoke start times, scope bytes,
// glow properties, tint colours, updater hooks). Leaves allocated remote pages in place
// while the game may still execute the updater stub (same policy as the reference).
void Shutdown();

// Draws our sniper scope overlay (black ring shading when the game overlay is hidden but
// only the blur removal is on, plus the cross lines). Call after ESP drawing when a
// sniper is scoped; a no-op unless Update() actually hid the game's scope layer.
void DrawScopeOverlay(ImDrawList* dl, int W, int H, bool isScoped, const Config& cfg);

// True after a successful Init() while the runtime is active.
bool Available();

// Human readable state for diagnostics / UI: resolved signatures and live counters.
std::string Status();

// True while Update() has the game's scope layer patched off.
bool ScopeHidden();

// Line width in px used by DrawScopeOverlay (cl_crosshair_sniper_width or fallback 1).
int ScopeLineWidth();

} // namespace VisRuntime
} // namespace Silenzio
