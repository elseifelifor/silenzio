#pragma once
// Silenzio — MaterialChams.h | C++17 | external CS2 material chams.
//
// Port of Keydak/cs2-external-esp's MaterialChams:
//   * hooks CAnimatableSceneObjectDesc::DrawArray (scenesystem.dll vtable entry) with a
//     remote x64 stub, so meshes of selected entities are drawn twice: first with a
//     behind-walls material (no depth test), then with the visible one;
//   * builds CS2 materials from KeyValues3 text (csgo_unlitgeneric / csgo_effects /
//     csgo_complex) via CMaterialSystem2::CreateMaterial on the game's main thread
//     (CCSGOInput vtable hook, falls back to a remote thread if that hook is missing);
//   * resolves every function / field by the reference project's signatures, and the
//     DrawArray-entry owner field by majority vote of the stub itself.
//
// API (namespace Silenzio::MatChams):
//   Init(proc, clientBase)          Resolve signatures/modules. Starts the internal worker
//                                   thread. The DrawArray hook itself is installed by the
//                                   worker the first time a group is enabled (like the
//                                   reference). Returns false + Status() on missing pieces.
//   Update(proc, clientBase, targets, cfg)
//                                   Call from the overlay loop (any thread, ~every frame).
//                                   Copies the snapshot; the worker writes the scene-object
//                                   table and enables the stub within ~16 ms. If Update is
//                                   not called for >1.5 s the worker turns chams off.
//   Available()                     true when initialized AND the DrawArray hook is live.
//   Active()                        true when the hook is enabled and the mesh owner field
//                                   is calibrated (safe to skip the glow-chams fallback).
//   Status()                        Human-readable state ("active" when everything works,
//                                   otherwise the reason / missing signature).
//   SetHiddenBodies(pawns)          Pawns not drawn at all (SKIP entry in the table).
//   SetEntityList(list)             Optional validated entity-list pointer (main's
//                                   dwEntityList). Without it the module tries the
//                                   BuildOffsets candidates once (for held-weapon and
//                                   first-person arms/weapon model expansion).
//   Shutdown()                      Stops the worker, writes DATA_ENABLED=0 and restores
//                                   both vtable entries. Call before closing Memory::Process.
//
// Integration sketch (C++17):
//   MatChams::Init(g_proc, g_clientBase);
//   MatChams::SetEntityList(entityList);
//   // each frame after EspSystem::Update:
//   MatChams::Config mc;
//   mc.master = wantMatChams;
//   mc.enemy.visibleMaterial = MatChams::kMaterialFlat;
//   mc.enemy.hiddenMaterial  = MatChams::kMaterialFlat;
//   mc.enemy.visible = { true, { 1.f, 0.3f, 0.45f, 1.f } };
//   mc.enemy.hidden  = { true, { 0.65f, 0.3f, 1.f, 1.f } };
//   std::vector<MatChams::Target> targets;
//   for (const auto& p : esp.Players())
//       if (p.valid && p.health > 0 && p.pawn)
//           targets.push_back({ p.pawn, p.team == localTeam ? MatChams::kClassTeam
//                                                           : MatChams::kClassEnemy, p.visible });
//   targets.push_back({ plantedBomb, MatChams::kClassBomb });
//   MatChams::Update(g_proc, g_clientBase, targets, mc);
//   bool glowFallback = !MatChams::Active();
//   // on exit: MatChams::Shutdown();
//
// Notes / omissions vs. the reference:
//   * No -insecure gate: the module does not read the game's command line. Material
//     creation failures are reported through Status() instead.
//   * No dancer / Freecam hidden-player / KillEffect "-" report helpers; hidden bodies
//     (SetHiddenBodies) are supported.
//   * Behind-walls layers exist for enemy, team, bomb and items (classes 1..4),
//     for every material style. Local/hands/weapon only render the visible layer.

#include <cstdint>
#include <string>
#include <vector>

namespace Silenzio {
namespace Memory { class Process; }

namespace MatChams {

// Styles of the reference config (cfg::visuals::material_chams::material_t).
enum MaterialStyle : int {
    kMaterialFlat     = 0,
    kMaterialGlow     = 1,
    kMaterialHologram = 2,
    kMaterialMetallic = 3,
    kMaterialCeramic  = 4,
    kMaterialGlass    = 5,
    kMaterialCount    = 6,
};

inline constexpr const char* kMaterialNamesRU[] = {
    "Плоский", "Свечение", "Голограмма", "Металл", "Керамика", "Стекло"
};
inline constexpr const char* kMaterialNamesEN[] = {
    "Flat", "Glow", "Hologram", "Metallic", "Ceramic", "Glass"
};

// Classes of a table entry (low bits) — same numbering as the reference.
enum GroupClass : int {
    kClassEnemy  = 1,
    kClassTeam   = 2,
    kClassBomb   = 3,
    kClassItems  = 4,
    kClassLocal  = 5,
    kClassWeapon = 6,
    kClassHands  = 7,
};

struct Layer {
    bool  enabled   = false;
    float color[4]  = { 1.f, 1.f, 1.f, 1.f }; // r, g, b, a in [0, 1]
};

struct Group {
    int   visibleMaterial = kMaterialFlat; // MaterialStyle for the in-sight layer
    int   hiddenMaterial  = kMaterialFlat; // MaterialStyle behind walls (separate style)
    Layer visible;                         // in sight
    Layer hidden;                          // behind walls (enemy/team/bomb/items only)
};

// Field order follows the requested API: six groups, then master.
struct Config {
    Group enemy;
    Group team;
    Group bomb;
    Group items;
    Group local;   // local agent, third-person weapons and first-person hands
    Group weapon;  // first-person weapon model
    bool  master = false;
    // Transient Sound ESP "chams on step" behind-walls material. Independent of
    // master: Target::soundBurst entries are rendered with this layer/colour.
    bool  soundBurst = false;
    int   soundBurstMaterial = kMaterialFlat;
    float soundBurstColor[4] = { 0.25f, 0.85f, 1.00f, 0.95f };
};

struct Target {
    uintptr_t entity    = 0;            // C_BaseEntity / CGameSceneNode owner pointer
    int       groupClass = kClassEnemy; // GroupClass (1..7)
    // Optional: currently spotted/visible. For non-layered groups (hidden off or
    // Hologram/Metallic) a visible target skips the behind-walls pass, like the reference.
    bool      visible   = false;
    // Transient Sound ESP step highlight: draw the soundBurst layer through walls.
    bool      soundBurst = false;
};

// True for styles that have a working behind-walls pass (Flat, Glow).
bool HasBehindWalls(int material);

// Resolve signatures/modules and start the worker. Returns false when a required
// signature, interface or export is missing; Status() then says which one.
bool Init(const Memory::Process& proc, uintptr_t clientBase);

// Hand the current targets and config to the worker. Safe to call every frame.
void Update(const Memory::Process& proc, uintptr_t clientBase,
            const std::vector<Target>& targets, const Config& cfg);

// Hook installed and DrawArray is being routed through our stub page.
bool Available();

// Hook enabled and the mesh scene-object field is calibrated (chams actually draw).
bool Active();

// Human-readable status; "active" when everything works, otherwise what is missing.
std::string Status();

// Pawns that should not be drawn at all (hidden bodies are added before targets).
void SetHiddenBodies(const std::vector<uintptr_t>& pawns);

// Optional entity-list pointer (validated by main). Enables held-weapon and first-person
// arms/weapon-model expansion for Target entries; without it only plain targets are used.
void SetEntityList(uintptr_t entityList);

// Restore vtables and stop the worker. Pages allocated in the game are intentionally
// leaked (the game might still be inside the stub), exactly like the reference.
void Shutdown();

} // namespace MatChams
} // namespace Silenzio
