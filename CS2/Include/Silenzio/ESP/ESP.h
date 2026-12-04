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
    // -----------------------------------------------------------------------
    // client.dll — global pointers
    // FILL: если ESP не видит игроков — сначала проверь эти три через cs2-dumper
    // -----------------------------------------------------------------------
    constexpr uintptr_t dwEntityList      = 0x1D0FBE8;  // cs2-dumper: dwEntityList
    constexpr uintptr_t dwViewMatrix      = 0x1E2E0F0;  // cs2-dumper: dwViewMatrix
    constexpr uintptr_t dwLocalPlayerPawn = 0x1BEAEB8;  // cs2-dumper: dwLocalPlayerPawn

    // -----------------------------------------------------------------------
    // C_BaseEntity / C_BasePlayerPawn
    // -----------------------------------------------------------------------
    constexpr uintptr_t m_iHealth        = 0x334;   // int32   — CBaseEntity::m_iHealth
    constexpr uintptr_t m_iTeamNum       = 0x3CB;   // int32   — CBaseEntity::m_iTeamNum
    constexpr uintptr_t m_lifeState      = 0x33C;   // uint8   — 0=alive
    constexpr uintptr_t m_pGameSceneNode = 0x318;   // ptr     — CGameSceneNode*
    constexpr uintptr_t m_vOldOrigin     = 0x1324;  // Vec3    — C_BasePlayerPawn::m_vOldOrigin

    // -----------------------------------------------------------------------
    // CCSPlayerController
    // -----------------------------------------------------------------------
    constexpr uintptr_t m_iszPlayerName  = 0x700;   // char[128] — m_iszPlayerName
    constexpr uintptr_t m_hPlayerPawn    = 0x90C;   // uint32  — handle to pawn

    // -----------------------------------------------------------------------
    // Bone chain (от pawnPtr):
    //   pawnPtr + m_pGameSceneNode (0x318) → CGameSceneNode*
    //   sceneNode + 0x160                  → CBodyComponentSkeletonInstance*
    //   skelInstPtr + 0x80                 → CSkeletonInstance* (modelState)
    //   modelStatePtr + 0x20              → pBoneData float*
    //   BoneEntry: float x,y,z + float[5] pad = 32 bytes
    //   bone index 6 = голова
    // Fallback chain B:
    //   sceneNode + 0x80                   → skelInstB
    //   skelInstB + 0x80                   → pBoneData напрямую
    // -----------------------------------------------------------------------

    // -----------------------------------------------------------------------
    // Glow — C_CSPlayerPawn::m_pGlowServices
    // -----------------------------------------------------------------------
    constexpr uintptr_t m_pGlowServices  = 0x1098;  // ptr GlowServices
    constexpr uintptr_t m_Glow           = 0x0;     // CGlowProperty внутри GlowServices (начало)
    constexpr uintptr_t glow_m_iGlowType = 0x38;    // int32
    constexpr uintptr_t glow_m_glowColor = 0x48;    // 4x uint8 RGBA
    constexpr uintptr_t glow_m_bGlowing  = 0x59;    // bool
}

struct Vec3     { float x, y, z; };
struct Matrix4x4 { float m[4][4]; };  // row-major, row3 = projection row (W)

struct Player {
    bool  valid    = false;
    int   health   = 0;
    int   team     = 0;
    Vec3  origin   {};
    Vec3  head     {};
    char  name[128]{};
    // screen-space: feet=(sx,sy), head=(hx,hy)
    float sx = 0.f, sy = 0.f;
    float hx = 0.f, hy = 0.f;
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
    float espColor[4]   = { 1.f, 0.25f, 0.25f, 1.f };
    float skelColor[4]  = { 1.f, 1.f, 1.f, 1.f };
    float nameColor[4]  = { 1.f, 1.f, 1.f, 1.f };
    float weaponColor[4]= { 0.85f, 0.85f, 0.90f, 1.f };
    bool  showChams     = false;
    float chamsColor[4] = { 0.2f, 0.9f, 0.45f, 1.f };
    float chamsOccColor[4] = { 0.90f, 0.20f, 0.25f, 1.f };
    int   chamsMode     = 0;  // 0=glow, 1=flat/outline, 2=wire
    int   localTeam     = 0;
};

class EspSystem {
public:
    void Update(const Memory::Process& proc,
                uintptr_t clientBase,
                const EspConfig& cfg,
                const Offsets& offs);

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

    std::vector<Player> players_;
    Matrix4x4           viewMatrix_ {};
    uintptr_t           localPawn_  = 0;
};

} // namespace Silenzio
