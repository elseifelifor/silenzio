#pragma once

// Silenzio — ESP.h | CS2 external overlay offsets + EspSystem

#include <windows.h>
#include <cstdint>
#include <vector>
#include <imgui.h>
#include "Silenzio/Memory/Memory.h"

namespace Silenzio {

namespace off {
    // client.dll — global pointers (dumped 2025-11-05, verify per build)
    constexpr uintptr_t dwEntityList      = 0x1D0FBE8;
    constexpr uintptr_t dwViewMatrix      = 0x1E2E0F0;
    constexpr uintptr_t dwLocalPlayerPawn = 0x1BEAEB8;

    // C_BaseEntity / C_BasePlayerPawn
    constexpr uintptr_t m_iHealth         = 0x34C;
    constexpr uintptr_t m_iTeamNum        = 0x3EB;
    constexpr uintptr_t m_lifeState       = 0x354;
    constexpr uintptr_t m_pGameSceneNode  = 0x330;
    constexpr uintptr_t m_vOldOrigin      = 0x15A0;

    // CCSPlayerController
    constexpr uintptr_t m_iszPlayerName   = 0x6E8;
    constexpr uintptr_t m_hPlayerPawn     = 0x8FC;

    // Bone chain from pawnPtr:
    //   pawnPtr + m_pGameSceneNode        → CGameSceneNode* (0x330)
    //   sceneNode + 0x160                 → CBodyComponentSkeletonInstance*
    //   skelInstPtr + 0x80               → CSkeletonInstance* (modelState)
    //   modelStatePtr + 0x20             → pBoneData (float* array, stride 32 bytes)
    //   bone 6 = head
    // (all in ESP.cpp — no named offsets needed here)

    // Glow
    constexpr uintptr_t m_pGlowServices   = 0x1690;
    constexpr uintptr_t m_Glow            = 0xCB0;   // CGlowProperty inside GlowServices
    constexpr uintptr_t glow_m_iGlowType  = 0x30;    // int32  — 0=off,1=default,2=outline,3=plastic
    constexpr uintptr_t glow_m_glowColor  = 0x40;    // 4x uint8 RGBA
    constexpr uintptr_t glow_m_bGlowing   = 0x51;    // bool
}

struct Vec3     { float x, y, z; };
struct Matrix4x4 { float m[4][4]; }; // row-major, row3 = projection row

struct Player {
    bool  valid    = false;
    int   health   = 0;
    int   team     = 0;
    Vec3  origin   {};
    Vec3  head     {};
    char  name[128]{};
    // screen-space: feet = (sx,sy), head = (hx,hy)
    float sx = 0.f, sy = 0.f;
    float hx = 0.f, hy = 0.f;
    float boxW = 0.f, boxH = 0.f;
    bool  onScreen = false;
};

struct EspConfig {
    bool  enabled       = false;
    bool  showBox       = true;
    bool  showHealth    = true;
    bool  showName      = true;
    bool  showSnapline  = false;
    bool  showFovCircle = false;
    float fovRadius     = 90.f;
    float espColor[4]   = { 1.f, 0.25f, 0.25f, 1.f };
    bool  showChams     = false;
    float chamsColor[4] = { 0.2f, 0.9f, 0.45f, 1.f };
    int   chamsMode     = 0; // 0=glow(type1), 1=flat/outline(type3), 2=wire(type2)
};

class EspSystem {
public:
    void Update(const Memory::Process& proc,
                uintptr_t clientBase,
                const EspConfig& cfg);

    void ProjectToScreen(int screenW, int screenH);

    void Draw(ImDrawList* dl,
              int screenW, int screenH,
              const EspConfig& cfg) const;

    void ApplyChams(const Memory::Process& proc,
                    uintptr_t clientBase,
                    const EspConfig& cfg) const;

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

    std::vector<Player> players_;
    Matrix4x4           viewMatrix_ {};
    uintptr_t           localPawn_  = 0;
};

} // namespace Silenzio
