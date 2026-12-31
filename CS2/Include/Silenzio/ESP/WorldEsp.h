#pragma once
// Silenzio - ESP/WorldEsp.h : read-only world ESP for grenades and dropped items.
//
// Ported from the reference cs2-external-esp project (Grenades.cpp, Items.cpp,
// Esp.cpp RenderGrenades / RenderArea / RenderGroundCircle / RenderItems /
// RenderBombBox) and adapted to Silenzio's validated read layer and row-major
// view matrix. Self-contained: no memory writes, no external assets, no
// std::format, C++17 only.
//
// Features
//   * Grenade projectiles (smoke / molotov / incendiary / flash / HE / decoy)
//     and C_Inferno fire areas scanned from the entity list.
//   * Flight trails, per-type colours, short type badges, optional names,
//     timers + timer bars for popped smokes and burning infernos.
//   * Popped smoke area (radius 144) and fire area (per-fire circles sized by
//     m_maxFireHalfWidth, clamped 10..80, default 30) as translucent ground
//     circles with optional glow.
//   * Landing prediction for thrown grenades from m_vInitialPosition /
//     m_vInitialVelocity (ballistic gravity 320, elasticity 0.45). Dashed
//     predicted path, landing marker and smoke/fire footprint at the end.
//     There is no map-collision trace in this module: the ground plane is
//     estimated from the thrower's / local pawn's last grounded origin and is
//     therefore approximate on multi-level terrain (see limitations below).
//   * Dropped weapons / utility / C4 / defuse kits (designer names weapon_*,
//     item_defuser, item_cutters), filtered by category, with icon glyphs,
//     labels, distance, ammo, small boxes and a 3D wireframe C4 box (dropped
//     and planted).
//
// Required offsets (used from Config/BuildOffsets.h unless marked local)
//   [BuildOffsets.h]
//     bo::entityList_listOffset (0x10), bo::entityList_entryStride (0x70)
//     bo::m_pGameSceneNode (0x330), bo::m_vecAbsOrigin (0xC8)
//     bo::m_iTeamNum (0x3E7), bo::m_fFlags (0x3F4)
//     bo::m_bDidSmokeEffect (0x1364), bo::m_vSmokeDetonationPos (0x1378)
//     bo::C_EconEntity_m_AttributeManager (0x1290),
//     bo::C_AttributeContainer_m_Item (0x50),
//     bo::C_EconItemView_m_iItemDefinitionIndex (0x1BA)
//     bo::dwPlantedC4, bo::C_PlantedC4_m_bBombTicking,
//     bo::C_PlantedC4_m_bBombDefused, bo::C_PlantedC4_m_bHasExploded
//   [local constants in WorldEsp.cpp - reference schema 2026-12-08]
//     CEntityIdentity: entity ptr = +0x00, class info ptr = +0x08,
//                      designer name ptr = +0x20
//     CEntityClassInfo -> binding +0x08 -> name ptr +0x08
//     C_BaseEntity m_hOwnerEntity = 0x520 (uint32 CHandle, 0xFFFFFFFF = none)
//     C_BasePlayerWeapon m_iClip1 = 0x1928 (int32)
//     C_Inferno m_firePositions = 0x1108 (Vector[64]),
//               m_fireCount = 0x1A48 (int32), m_nFireLifetime = 0x1A50 (float),
//               m_maxFireHalfWidth = 0x866C (float)
//     C_BaseCSGrenadeProjectile m_bExplodeEffectBegan = 0x12FC (bool),
//               m_nExplodeEffectTickBegin = 0x12D8 (int32),
//               m_vInitialPosition = 0x12B0 (Vector),
//               m_vInitialVelocity = 0x12BC (Vector)
//
// Every read is range-checked and every scan is capped (8 chunks x 512
// identities, 128 grenades, 192 items); a failed read simply hides that
// entity until the next frame. No process writes are performed anywhere.
//
// Integration
//   Silenzio::WorldEsp::System g_worldEsp;
//   g_worldEsp.Update(g_proc, g_clientBase, entityList, g_offs, localPawn, dt);
//   g_worldEsp.Draw(draw, g_renderer.Width(), g_renderer.Height(),
//                   g_esp.ViewMatrix(), cfg);
//   (or call the free Silenzio::WorldEsp::Update / Draw functions, which use a
//    shared Process-wide instance).
//
// Limitations
//   * Landing prediction has no map-collision trace (see above); smokes and
//     fires are drawn as circles, not voxel-shaped areas.
//   * Offsets marked local are taken from the reference project and fail
//     closed if the schema moves.
//   * No external icon font: grenades use short text badges and items use
//     ImDrawList vector glyphs.

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "Silenzio/ESP/ESP.h"

namespace Silenzio {
namespace WorldEsp {

enum class GrenadeType : uint8_t {
    Smoke = 0,
    Molotov = 1,
    Flash = 2,
    HE = 3,
    Decoy = 4,
    Fire = 5
};

enum class ItemCategory : uint8_t {
    Weapon = 0,
    Utility = 1,
    Bomb = 2,
    Kit = 3
};

struct Config {
    // ---- Grenades -----------------------------------------------------------
    bool  grenadesEnabled   = true;
    bool  grenadeTrails     = true;
    bool  grenadeTimers     = true;
    bool  grenadeLanding    = true;
    bool  grenadeSmokeArea  = true;
    bool  grenadeFireArea   = true;
    bool  grenadeIconsNames = true;   // per-type badge (short label) at the grenade
    bool  grenadeNames      = false;  // also print the full type name next to the timer
    bool  grenadeTimerBars  = true;
    bool  grenadeGlow       = true;   // soft halo around popped smoke / fire areas
    bool  grenadeTrailTypeColor = true;  // trails use the per-type colour
    bool  grenadeLandingSolid   = false; // false = dashed path (default)
    bool  grenadeLandingAreas   = true;  // smoke / fire footprint at the predicted end
    float grenadeTextSize   = 13.f;
    float grenadeMaxDistance = 0.f;   // metres from local pawn, 0 = use maxDistance
    // Per-type RGBA (0..1): 0 Smoke, 1 Molotov/Fire, 2 Flash, 3 HE, 4 Decoy.
    float grenadeColors[5][4] = {
        { 0.78f, 0.80f, 0.84f, 1.00f },
        { 1.00f, 0.55f, 0.16f, 1.00f },
        { 1.00f, 0.94f, 0.59f, 1.00f },
        { 1.00f, 0.31f, 0.31f, 1.00f },
        { 0.67f, 0.67f, 0.67f, 1.00f },
    };
    float grenadeTrailColor[4] = { 0.14f, 0.56f, 1.00f, 1.00f };

    // ---- Shared distance (metres; 0 = unlimited) ----------------------------
    float maxDistance = 0.f;

    // ---- Dropped items / utility / bomb / kits ------------------------------
    bool  itemsEnabled  = false;
    bool  showWeapons   = true;
    bool  showUtility   = true;
    bool  showBomb      = true;
    bool  showKits      = true;
    bool  itemIcons     = true;
    bool  itemNames     = true;
    bool  itemDistance  = true;
    bool  itemAmmo      = true;
    bool  itemBox       = true;   // small box at the item's projected position
    bool  bombBox       = true;   // 3D wireframe box for C4 (dropped + planted)
    float itemMaxDistance = 40.f; // metres, 0 = use maxDistance
    float itemTextSize  = 11.f;
    float itemIconSize  = 14.f;
    float itemColor[4]  = { 0.93f, 0.95f, 0.98f, 1.00f }; // label colour
    // Per-category RGBA (0..1): 0 Weapon, 1 Utility, 2 Bomb, 3 Kit.
    float itemCategoryColors[4][4] = {
        { 0.85f, 0.85f, 0.90f, 1.00f },
        { 0.45f, 0.85f, 1.00f, 1.00f },
        { 1.00f, 0.84f, 0.00f, 1.00f },
        { 0.40f, 0.80f, 1.00f, 1.00f },
    };
    float bombColor[4] = { 1.00f, 0.84f, 0.00f, 1.00f }; // planted C4 box + "C4"

    // Opaque handle of the overlay D3D11 device (IUnknown*), used to load the
    // per-weapon PNG icons; null keeps the vector-glyph fallback.
    void* device = nullptr;
};

struct LandingInfo {
    bool  valid = false;
    bool  onGround = false;
    Vec3  end{};
    float time = 0.f;
    float timeLeft = -1.f;
    size_t from = 0;              // index of the prediction point the grenade is at
    std::vector<Vec3> points;
};

struct GrenadeInfo {
    GrenadeType type = GrenadeType::HE;
    uintptr_t entity = 0;
    Vec3  pos{};
    bool  hasPos = false;
    int   team = 0;
    bool  flying = false;         // in the air (trail is recorded only while flying)
    bool  detonated = false;      // smoke popped / inferno burning
    float timeLeft = -1.f;        // seconds, -1 when no timer applies
    float duration = 0.f;
    float distanceM = 0.f;        // metres from local pawn (0 when unknown)
    std::vector<Vec3> trail;      // recorded flight path
    std::vector<Vec3> fires;      // burning fire positions (Fire only)
    float fireRadius = 30.f;      // half width used for each fire circle
    bool  smokePopped = false;
    bool  hasLanding = false;
    LandingInfo landing;
};

struct ItemInfo {
    ItemCategory category = ItemCategory::Weapon;
    int   defIndex = 0;
    char  name[48]{};             // display name
    Vec3  pos{};
    int   ammo = -1;              // weapons only, -1 when unknown
    uintptr_t entity = 0;
    float distanceM = 0.f;        // metres from local pawn (0 when unknown)
};

class System {
public:
    // Scans the entity list (read-only) and refreshes the grenade / item lists.
    // dt is the frame time in seconds; it only drives timers and decoy-rest
    // detection. Any invalid input clears the snapshot and fails closed.
    void Update(const Memory::Process& proc, uintptr_t clientBase, uintptr_t entityList,
                const Silenzio::Offsets& offs, uintptr_t localPawn, float dt);

    // Draws all enabled world ESP elements with ImGui's background draw list.
    void Draw(ImDrawList* dl, int W, int H, const Matrix4x4& view, const Config& cfg) const;

    // Clears all tracked state (call on detach / map change if desired).
    void Reset();

    const std::vector<GrenadeInfo>& Grenades() const { return grenades_; }
    const std::vector<ItemInfo>& Items() const { return items_; }
    bool PlantedBombValid() const { return plantedBombValid_; }
    Vec3 PlantedBombPos() const { return plantedBombPos_; }
    float Now() const { return static_cast<float>(now_); }

private:
    struct TrackedGrenade {
        GrenadeType type = GrenadeType::HE;
        bool   seen = false;
        double firstSeen = 0.0;
        bool   detonated = false;
        double detonatedAt = 0.0;
        Vec3   lastPos{};
        bool   rested = false;
        double stillSince = 0.0;
        std::vector<Vec3> trail;

        // Landing prediction from the real throw.
        bool   landingSimulated = false;
        bool   landingOver = false;
        bool   landingValid = false;
        bool   landingOnGround = false;
        std::vector<Vec3> landingPoints;
        float  landingTime = 0.f;
        Vec3   landingEnd{};
        size_t landingFrom = 0;
        float  landingOffset = -1.f;
    };

    uint8_t ClassifyEntity(const Memory::Process& proc, uintptr_t namePtr, uintptr_t classInfo);
    void ReadGrenade(const Memory::Process& proc, uintptr_t entityList, uintptr_t ent,
                     GrenadeType type, double now);
    void ReadItem(const Memory::Process& proc, uintptr_t ent, bool kit);
    float EstimateGroundZ(const Memory::Process& proc, uintptr_t entityList, uintptr_t ent,
                          const Vec3& start) const;
    void UpdatePlantedBomb(const Memory::Process& proc, uintptr_t clientBase);

    std::vector<GrenadeInfo> grenades_;
    std::vector<ItemInfo> items_;
    std::unordered_map<uintptr_t, TrackedGrenade> tracked_;
    std::unordered_map<uintptr_t, uint8_t> nameKinds_;
    std::vector<uint8_t> chunkBuf_;

    uintptr_t lastEntityList_ = 0;
    double now_ = 0.0;
    double kindsCleared_ = -1.0;
    Vec3   localOrigin_{};
    bool   localOriginValid_ = false;
    bool   localGrounded_ = false;
    float  lastGroundZ_ = 0.f;
    bool   lastGroundValid_ = false;
    bool   plantedBombValid_ = false;
    Vec3   plantedBombPos_{};
};

// Shared instance for the free-function style API.
inline System& Instance() {
    static System instance;
    return instance;
}

inline void Update(const Memory::Process& proc, uintptr_t clientBase, uintptr_t entityList,
                   const Silenzio::Offsets& offs, uintptr_t localPawn, float dt) {
    Instance().Update(proc, clientBase, entityList, offs, localPawn, dt);
}

inline void Draw(ImDrawList* dl, int W, int H, const Matrix4x4& view, const Config& cfg) {
    Instance().Draw(dl, W, H, view, cfg);
}

} // namespace WorldEsp
} // namespace Silenzio
