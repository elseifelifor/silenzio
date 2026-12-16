#pragma once

// Silenzio — ESP.h | CS2 external overlay offsets + EspSystem
// Offsets: cs2-dumper ~2025-11-05, verify with https://github.com/a2x/cs2-dumper

#include <windows.h>
#include <cstdint>
#include <vector>
#include <imgui.h>
#include "Silenzio/Memory/Memory.h"
#include "OffsetDumper.h"

namespace Silenzio {

namespace off {
    constexpr uintptr_t dwEntityList      = 0x27145B0;
    constexpr uintptr_t dwViewMatrix      = 0x25643D0;
    constexpr uintptr_t dwLocalPlayerPawn = 0x255EAB8;

    // C_BaseEntity / C_BasePlayerPawn — schema 2026-11-24
    constexpr uintptr_t m_iHealth        = 0x34C;   // int32
    // combat — verify vs cs2-dumper for your build
    constexpr uintptr_t m_aimPunchAngle = 0x16E4; // QAngle
    constexpr uintptr_t m_iShotsFired   = 0x270C; // int
    constexpr uintptr_t m_iTeamNum       = 0x3E7;   // uint8
    constexpr uintptr_t m_lifeState      = 0x354;   // uint8  0=alive
    constexpr uintptr_t m_pGameSceneNode = 0x330;   // CGameSceneNode*
    constexpr uintptr_t m_vOldOrigin     = 0x14A4;  // Vector
    // C_CSPlayerPawn spotted (EntitySpottedState_t + m_bSpotted)
    constexpr uintptr_t m_entitySpottedState = 0x26E0;
    constexpr uintptr_t m_bSpotted = 0x8; // within state

    // CCSPlayerController
    constexpr uintptr_t m_iszPlayerName  = 0x6FC;   // char[128]
    constexpr uintptr_t m_hPlayerPawn    = 0x92C;   // CHandle<C_CSPlayerPawn>

    // scene / bones
    // sceneNode + m_modelState (0x140) → CModelState
    // modelState + 0x80 → bone array (float x,y,z + pad = 32)
    constexpr uintptr_t m_modelState     = 0x140;
    constexpr uintptr_t m_boneArray      = 0x80;
    constexpr uintptr_t m_nodeToWorld    = 0x10;
    constexpr uintptr_t m_vecAbsOrigin   = 0xC8;

    // Glow — prefer C_BaseModelEntity::m_Glow on pawn (safer than services write)
    // Glow — C_BaseModelEntity::m_Glow → CGlowProperty (schema 2026-11-24)
    constexpr uintptr_t m_Glow                = 0xDE8;
    constexpr uintptr_t m_pGlowServices       = 0x1588;
    constexpr uintptr_t glow_m_fGlowColor     = 0x08;  // Vector RGB 0..1 — fills mesh
    constexpr uintptr_t glow_m_iGlowType      = 0x30;  // int32
    constexpr uintptr_t glow_m_iGlowTeam      = 0x34;
    constexpr uintptr_t glow_m_nGlowRange     = 0x38;  // int32
    constexpr uintptr_t glow_m_nGlowRangeMin  = 0x3C;
    constexpr uintptr_t glow_m_glowColorOverride = 0x40; // Color RGBA bytes
    constexpr uintptr_t glow_m_bFlashing      = 0x44;  // bool — false or strobes
    constexpr uintptr_t glow_m_flGlowTime     = 0x48;
    constexpr uintptr_t glow_m_flGlowStartTime= 0x4C;
    constexpr uintptr_t glow_m_bEligibleForScreenHighlight = 0x50;

    // entity list layout (current):
    //   list = *(client + dwEntityList)
    //   chunk = *(list + 0x10 + 8 * (index >> 9))
    //   entry = chunk + 0x70 * (index & 0x1FF)
    //   entity = *(entry + 0x00)  or identity path
    constexpr uintptr_t entityList_listOffset = 0x10;
    constexpr uintptr_t entityList_entryStride = 0x70;
}

struct Vec3     { float x, y, z; };
struct Matrix4x4 { float m[4][4]; };  // row-major, row3 = projection row (W)

struct Player {
    bool  valid    = false;
    int   health   = 0;
    int   team     = 0;
    uintptr_t pawn = 0; // live pawn for zero-lag transform refresh
    Vec3  origin   {};
    Vec3  head     {};
    char  name[128]{};
    float sx = 0.f, sy = 0.f;
    float hx = 0.f, hy = 0.f;
    float boxW = 0.f, boxH = 0.f;
    bool  onScreen = false;
    // real skeleton
    static constexpr int kMaxBones = 16;
    Vec3  boneW[kMaxBones]{};   // world
    float boneSx[kMaxBones]{};  // screen
    float boneSy[kMaxBones]{};
    bool  boneOk[kMaxBones]{};
    bool  hasBones = false;
    bool  spotted  = true;
    // movement (Sound ESP)
    float speed     = 0.f;
    bool  isMoving  = false;
    float stepPhase = 0.f;
};

struct WorldItem {
    bool  valid = false;
    Vec3  origin{};
    char  name[64]{};
    float sx = 0.f, sy = 0.f;
    float boxW = 0.f, boxH = 0.f;
    bool  onScreen = false;
};

struct EspConfig {
    bool  enabled       = false;
    bool  onlyEnemy     = true;
    bool  onlyVisible   = false;
    bool  showBox       = true;
    bool  showSkeleton  = false;
    bool  showHead      = false;
    bool  showHealth    = true;
    bool  showName      = true;
    bool  showWeapon    = false;
    bool  showDistance  = false;
    bool  showArmor     = false;
    bool  showSnapline  = false;
    bool  showFovCircle = false;
    float fovRadius     = 90.f;
    float fovColor[4]   = { 0.30f, 0.80f, 1.00f, 1.00f };
    float espColor[4]   = { 1.f, 0.25f, 0.25f, 1.f };
    float skelColor[4]  = { 1.f, 1.f, 1.f, 1.f };
    float nameColor[4]  = { 1.f, 1.f, 1.f, 1.f };
    float weaponColor[4]= { 0.85f, 0.85f, 0.90f, 1.f };
    bool  showChams     = false;
    float chamsColor[4] = { 0.2f, 0.9f, 0.45f, 1.f };
    float chamsOccColor[4] = { 0.90f, 0.20f, 0.25f, 1.f };
    int   chamsMode     = 0;  // vis style: 0 flat 1 shaded 2 wire 3 glow 4 metallic
    int   chamsOccMode  = 0;  // occ style, same enum
    int   localTeam     = 0;
    // dropped weapons
    bool  showWeaponWorld = false;
    bool  showWeaponBox   = true;
    bool  showWeaponDist  = true;
    bool  showWeaponName  = true;
    float weaponWorldColor[4] = { 0.95f, 0.75f, 0.20f, 1.f };

    // Sound ESP (filled from OverlayConfig)
    bool  soundEsp           = false;
    bool  soundEspChamsBurst = true;
    float soundEspColor[4]   = { 0.25f, 0.85f, 1.00f, 0.85f };
    float soundEspMaxDist    = 1200.f;
    float soundEspMinSpeed   = 40.f;
    float soundEspRadius     = 28.f;
};

class EspSystem {
public:
    void Update(const Memory::Process& proc,
                uintptr_t clientBase,
                const EspConfig& cfg,
                const Offsets& offs);

    // Reads only the view matrix — call just before rendering for zero-lag projection
    void RefreshViewMatrix(const Memory::Process& proc,
                           uintptr_t clientBase,
                           const Offsets& offs);

    // Re-read origin + bones for already-tracked pawns (cheap, every frame)
    void RefreshTransforms(const Memory::Process& proc);

    void ProjectToScreen(int screenW, int screenH);

    void Draw(ImDrawList* dl,
              int screenW, int screenH,
              const EspConfig& cfg) const;

    void ApplyChams(const Memory::Process& proc,
                    uintptr_t clientBase,
                    const EspConfig& cfg,
                    const Offsets& offs) const;

    std::vector<Player>&       Players()       { return players_; }
    const std::vector<Player>& Players() const { return players_; }
    uintptr_t LocalPawn() const { return localPawn_; }
    const Matrix4x4& ViewMatrix() const { return viewMatrix_; }
    Vec3 LocalOrigin() const { return localOrigin_; }
    std::vector<WorldItem>&       WorldItems()       { return worldItems_; }
    const std::vector<WorldItem>& WorldItems() const { return worldItems_; }

private:
    bool WorldToScreen(const Matrix4x4& vm,
                       const Vec3& pos,
                       float& sx, float& sy,
                       int W, int H) const;

    void DrawBox      (ImDrawList* dl, const Player& p, ImU32 col, ImU32 colBg) const;
    void DrawHealthBar(ImDrawList* dl, const Player& p) const;
    void DrawName     (ImDrawList* dl, const Player& p, ImU32 col) const;
    void DrawSnapline (ImDrawList* dl, const Player& p, int W, int H, ImU32 col) const;
    void DrawSkeleton (ImDrawList* dl, const Player& p, ImU32 col) const;
    void DrawHeadDot  (ImDrawList* dl, const Player& p) const;
    void DrawDistance (ImDrawList* dl, const Player& p, ImU32 col) const;
    void DrawWeaponTag(ImDrawList* dl, const Player& p, ImU32 col) const;

    std::vector<Player>    players_;
    std::vector<WorldItem> worldItems_;
    Matrix4x4              viewMatrix_ {};
    uintptr_t              localPawn_  = 0;
    Vec3                   localOrigin_{};
};

} // namespace Silenzio
