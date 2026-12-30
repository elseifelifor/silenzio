#pragma once
// Silenzio - Skins/SkinRuntime.h : real CS2 skin changer runtime.
//
// Port of the reference project's Skins apply loop: writes econ attributes
// (paint kit = 6, pattern seed = 7, wear = 8) to weapon/glove C_EconItemViews,
// rebuilds materials on the game's main thread through the CCSGOInput vtable
// hook, handles gloves, knives and optionally agent models.
//
// The old pure Tracker/CommitDecision/Runtime in SkinChanger.h is untouched.
// Integrate this separately:
//
//   Silenzio::Skins::RealRuntime g_realSkins;
//   // on attach:
//   g_realSkins.Init(g_proc, g_clientBase);
//   // every frame (throttled internally to ~100 ms):
//   Settings s = BuildSettingsFromCatalogSelections(rc.skinSelections, kWeaponCount,
//                                                   rc.skinsEnabled);
//   g_realSkins.Tick(g_proc, g_clientBase, s);
//   // on detach/exit:
//   g_realSkins.Shutdown();
//
// Catalog paint kit ids for knife (900-919), gloves (950-965) and Zeus
// (970-972) are synthetic; ResolveCatalogSkin maps them to real CS2 paint kit
// ids and item definition indices from the item schema.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "Silenzio/Memory/Memory.h"
#include "Silenzio/Skins/SkinCatalog.h"
#include "Silenzio/Skins/SkinOffsets.h"

namespace Silenzio {
namespace Skins {

// One skin applied to an item (weapon / knife / gloves). paintKit is the real
// CS2 paint kit id after resolution.
struct ItemSkin {
    int   paintKit = 0;
    float wear = 0.15f;
    int   seed = 0;
};

// Explicit per-weapon selection. defIndex is the real CS2 item definition index
// from WeaponInfo::defindex; paintKit is the catalog value (real for normal
// weapons, synthetic for knife/gloves/Zeus).
struct WeaponSelection {
    int   defIndex = 0;
    int   paintKit = 0;
    float wear = 0.15f;
    int   seed = 0;
};

struct Settings {
    bool enabled = false;

    // Single/active selection convenience fields (optional when `weapons` is used).
    int   defIndex = 0;
    int   paintKit = 0;
    float wear = 0.15f;
    int   seed = 0;

    // All weapon selections (combined with the single fields above).
    std::vector<WeaponSelection> weapons;

    // Gloves: synthetic catalog id (950-965) or real glove paint kit (100xx).
    int   glovePaintKit = 0;
    int   gloveDefIndex = 0;   // optional override for a real glove paint kit
    float gloveWear = 0.15f;
    int   gloveSeed = 0;

    // Knife (legacy single selection; used as fallback for both teams).
    int   knifePaintKit = 0;
    int   knifeDefIndex = 0;   // optional model override; 0 = mapping default (Bayonet 500)
    float knifeWear = 0.15f;
    int   knifeSeed = 0;

    // Per-team knife: CT and T can each have their own model + finish + wear/seed.
    // When a team's fields are all zero the legacy single knife fields are used.
    int   knifePaintKitCT = 0;
    int   knifeDefIndexCT = 0;
    float knifeWearCT = 0.15f;
    int   knifeSeedCT = 0;
    int   knifePaintKitT = 0;
    int   knifeDefIndexT = 0;
    float knifeWearT = 0.15f;
    int   knifeSeedT = 0;

    // Optional agent model (full vmdl path, e.g. from a real agent list).
    std::string agentModel;

    // Hide our gloves on the third-person player model.
    bool hideThirdPersonGloves = false;
};

// Synthetic catalog mapping entry (knife / gloves / Zeus). All values come from
// the CS2 item schema (items_game.txt); nothing here is invented.
struct RuntimeMappingEntry {
    int         syntheticId = 0;
    int         defIndex = 0;     // real CS2 item definition index
    int         paintKit = 0;     // real CS2 paint kit id (0 = default/vanilla)
    const char* name = "";
};

// Returns the static mapping table (never null). count receives its size.
const RuntimeMappingEntry* RuntimeMappingTable(size_t* count = nullptr);

// Looks up a synthetic id (900-919, 950-965, 970-972). Returns false when the
// id is not synthetic. Also matches real glove paint kits by their synthetic
// entry's paintKit for convenience.
bool LookupRuntimeMapping(int syntheticId, RuntimeMappingEntry& out);

// Converts one catalog selection (defIndex + catalog paintKit) to real ids.
// normal weapons pass through unchanged; knife/gloves/Zeus synthetic ids map to
// their real paint kit + defindex. Returns false for an unsupported pair.
bool ResolveCatalogSkin(int defIndex, int paintKit, int& realDefIndex, int& realPaintKit);

// Knife / glove type selectors (real CS2 item definition indices). Kept here so
// the GUI, config sanitizer and runtime share one source of truth.
struct KnifeTypeInfo {
    int         defIndex = 0;
    const char* key = "";
    const char* nameEn = "";
    const char* nameRu = "";
};
struct GloveTypeInfo {
    int         defIndex = 0;
    const char* key = "";
    const char* nameEn = "";
    const char* nameRu = "";
};
const KnifeTypeInfo* KnifeTypes(size_t* count = nullptr);
const GloveTypeInfo* GloveTypes(size_t* count = nullptr);
// IsSupportedKnifeType / IsSupportedGloveType / GloveTypeForSynthetic are
// shared with the GUI/config sanitizer in SkinCatalog.h.
// All catalog knife knife-defindex model names supported by the runtime.
const char* KnifeModelNameByDefIndex(int index);

// Builds Settings from the existing per-catalog-weapon selection array (the
// `skinSelections` used by Config/Gui). Knife/gloves entries go to their
// dedicated fields; normal weapons become WeaponSelection entries.
Settings BuildSettingsFromCatalogSelections(const int* selections,
                                            int count,
                                            bool enabled,
                                            float wear = 0.15f,
                                            int seed = 0);

class RealRuntime {
public:
    RealRuntime() = default;
    ~RealRuntime() = default; // call Shutdown() before detaching/closing the process
    RealRuntime(const RealRuntime&) = delete;
    RealRuntime(RealRuntime&&) = delete;
    RealRuntime& operator=(const RealRuntime&) = delete;
    RealRuntime& operator=(RealRuntime&&) = delete;

    // Resolves signatures/offsets and installs the main-thread call hook.
    // Returns false when the required skin functions are unavailable; Tick()
    // then does nothing and Status() explains why.
    bool Init(const Memory::Process& proc, uintptr_t clientBase);

    // Applies the wanted skins. Safe to call every frame from the overlay
    // thread; internally throttled to ~100 ms like the reference loop.
    void Tick(const Memory::Process& proc, uintptr_t clientBase, const Settings& settings);

    // Restores attributes/item ids/gloves and patches best-effort, puts the
    // input vtable back and frees our code pages.
    void Shutdown();

    bool Available() const;
    std::string Status() const;
    const SkinOffsets& Offsets() const;

private:
    struct Applied {
        uintptr_t item = 0;
        uintptr_t block = 0;            // attribute array allocated in the game
        ItemSkin skin{};
        uint32_t original_id_high = 0;
        int original_index = 0;         // gloves only
        bool built = false;             // skin material exists
        int attempts = 0;
        std::chrono::steady_clock::time_point next_try{};
    };

    struct Knife {
        int original_index = 0;
        int applied_index = 0;
        int fixes = 0;
        std::chrono::steady_clock::time_point next_try{};
        std::chrono::steady_clock::time_point rebuild_at{};
    };

    struct MeshMask {
        uintptr_t node = 0;
        uint64_t mask = 0;
    };

    struct MaskFix {
        std::chrono::steady_clock::time_point last{};
        uint64_t mask = 0;
        int count = 0;
    };

    struct ResolvedKnife {
        int defIndex = 0;               // target knife model, 0 = no knife change
        bool hasSkin = false;
        ItemSkin skin{};
    };

    struct Resolved {
        bool enabled = false;
        std::map<int, ItemSkin> wanted; // by real defindex (weapons, knife, gloves)
        int gloveDefIndex = 0;
        int knifeDefIndex = 0;          // legacy/global target knife model
        ResolvedKnife knifeCT;
        ResolvedKnife knifeT;
        std::string agentModel;
        bool hideThirdPersonGloves = false;
    };

    bool InitLocked(const Memory::Process& proc, uintptr_t clientBase);
    void ShutdownLocked();
    void BuildResolved(const Settings& settings, Resolved& out) const;
    void Apply(const Memory::Process& p, const Resolved& res);
    void ApplyGloves(const Memory::Process& p, uintptr_t pawn, uint32_t account_id, int glove,
                     const std::map<int, ItemSkin>& wanted);
    void TrackSpawn(const Memory::Process& p, uintptr_t pawn, bool alive);
    void ApplyAgent(const Memory::Process& p, uintptr_t pawn, const std::string& model);
    bool ApplyKnife(const Memory::Process& p, uintptr_t pawn, uintptr_t weapon, uintptr_t item,
                    int& index, int knife, bool& model_changed);
    uintptr_t GetHudModel(const Memory::Process& p, uintptr_t pawn, uintptr_t weapon);
    bool SetModel(const Memory::Process& p, uintptr_t entity, const std::string& model);
    void ReapplyGloves(const Memory::Process& p, uintptr_t pawn);
    void SetGlovePreload(const Memory::Process& p, bool enabled);
    void PatchGloveRemoval(const Memory::Process& p, bool patched);
    void ShowDefaultGloves(const Memory::Process& p, uintptr_t pawn, bool show);
    void HideThirdPersonGloves(const Memory::Process& p, uintptr_t pawn, bool hide);
    uintptr_t GetGloveEntity(const Memory::Process& p, uintptr_t pawn);
    void Rebuild(const Memory::Process& p, const std::vector<uintptr_t>& weapons,
                 const std::vector<MeshMask>& masks);
    void CollectMeshMasks(const Memory::Process& p, uintptr_t pawn, uintptr_t weapon,
                          uint64_t mask, bool force, std::vector<MeshMask>& out);
    bool CallInGame(const Memory::Process& p, uintptr_t function, uintptr_t first, uintptr_t second);

    uintptr_t GetEntityFromHandle(const Memory::Process& p, uint32_t handle) const;
    uintptr_t GetLocalPawn(const Memory::Process& p) const;
    uintptr_t GetLocalController(const Memory::Process& p) const;
    std::string GetModelName(const Memory::Process& p, uintptr_t entity) const;

    bool Attach(const Memory::Process& p, Applied& applied);
    void Detach(const Memory::Process& p, Applied& applied);
    bool IsAttached(const Memory::Process& p, const Applied& applied) const;
    void WriteAttributes(const Memory::Process& p, const Applied& applied) const;
    int CountMaterials(const Memory::Process& p, uintptr_t entity) const;
    void CleanupInstancesLocked(const Memory::Process& p);
    std::string BuildStatusLocked() const;

    mutable std::mutex mtx_;
    const Memory::Process* proc_ = nullptr;
    uint32_t procPid_ = 0;
    uintptr_t clientBase_ = 0;
    size_t clientSize_ = 0;
    bool initialized_ = false;
    bool available_ = false;
    bool hook_ok_ = false;
    SkinOffsets offsets_;
    std::string status_;

    std::map<uintptr_t, Applied> weapons_; // by weapon entity
    Applied gloves_{};
    uintptr_t gloves_pawn_ = 0;
    int gloves_retries_ = 0;
    std::chrono::steady_clock::time_point gloves_next_try_{};
    bool glove_preload_ = false;
    bool glove_patched_ = false;
    uintptr_t glove_hidden_ = 0;

    uintptr_t code_ = 0;     // executable page in the game for Rebuild/CallInGame
    uintptr_t strings_ = 0;  // page in the game for model name strings

    std::map<uintptr_t, Knife> knives_; // by weapon entity
    std::map<uintptr_t, std::chrono::steady_clock::time_point> knife_seen_;
    std::chrono::steady_clock::time_point skins_started_{};
    bool knife_waiting_ = false;
    std::map<uintptr_t, MaskFix> mask_fixed_; // by scene node

    // Spawn tracking
    uintptr_t agent_pawn_ = 0;
    bool agent_alive_ = false;
    std::chrono::steady_clock::time_point agent_spawned_{};
    std::chrono::steady_clock::time_point respawned_{};
    uintptr_t round_rules_ = 0;
    uint8_t round_starts_ = 0;
    std::chrono::steady_clock::time_point selection_spawn_{};
    std::string spawn_selection_;
    bool agent_waiting_ = false;
    std::chrono::steady_clock::time_point agent_next_try_{};
    std::string model_original_;
    std::string model_applied_;
    std::string agent_applied_;

    uintptr_t last_pawn_ = 0;
    uint32_t last_account_id_ = 0;
    int last_team_ = 0;
    std::chrono::steady_clock::time_point last_apply_{};
    uint64_t settings_hash_ = 0;
    bool has_settings_hash_ = false;
    uint64_t ticks_ = 0;
    uint64_t rebuilds_ = 0;
    std::string last_note_;
};

} // namespace Skins
} // namespace Silenzio
