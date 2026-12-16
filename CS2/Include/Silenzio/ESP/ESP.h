#pragma once

// Silenzio — ESP.h | CS2 external overlay: entity model + EspSystem.
// Every build-dependent value lives in Config/BuildOffsets.h (`off` is an alias of it).

#include <windows.h>
#include <cstdint>
#include <cmath>
#include <vector>
#include <imgui.h>
#include "Silenzio/Memory/Memory.h"
#include "Silenzio/Config/BuildOffsets.h"
#include "Silenzio/AimMath.h"
#include "OffsetDumper.h"

namespace Silenzio {

namespace off = bo;

struct Vec3       { float x, y, z; };
struct Matrix4x4  { float m[4][4]; };  // row-major, row3 = projection row (W)

struct Player {
    bool  valid    = false;
    int   health   = 0;
    int   team     = 0;
    uintptr_t pawn = 0;
    Vec3  origin   {};
    Vec3  head     {};
    char  name[128]{};
    char  weapon[32]{};
    float distance = 0.f;   // metres from the local player
    float sx = 0.f, sy = 0.f;
    float hx = 0.f, hy = 0.f;
    float boxW = 0.f, boxH = 0.f;
    bool  onScreen = false;
    // real skeleton
    static constexpr int kMaxBones = 16;
    Vec3  boneW[kMaxBones]{};
    float boneSx[kMaxBones]{};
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
    bool  showSnapline  = false;
    bool  showFovCircle = false;
    float fovRadiusPx   = 0.f;   // computed from the real view matrix (AimMath::FovDegToPx)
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

    void ProjectToScreen(int screenW, int screenH);

    void Draw(ImDrawList* dl,
              int screenW, int screenH,
              const EspConfig& cfg) const;

    void ApplyChams(const Memory::Process& proc,
                    uintptr_t clientBase,
                    const EspConfig& cfg,
                    const Offsets& offs) const;

    // Reverts what ApplyChams / the radar wrote. Call when a feature turns off.
    void ClearGlow(const Memory::Process& proc,
                   uintptr_t clientBase,
                   const Offsets& offs) const;
    void ClearSpotted(const Memory::Process& proc,
                      uintptr_t clientBase,
                      const Offsets& offs) const;

    std::vector<Player>&       Players()       { return players_; }
    const std::vector<Player>& Players() const { return players_; }
    uintptr_t LocalPawn() const { return localPawn_; }
    int       LocalTeam() const { return localTeam_; }
    const Matrix4x4& ViewMatrix() const { return viewMatrix_; }
    Vec3 LocalOrigin() const { return localOrigin_; }
    std::vector<WorldItem>&       WorldItems()       { return worldItems_; }
    const std::vector<WorldItem>& WorldItems() const { return worldItems_; }

private:
    bool WorldToScreen(const Matrix4x4& vm,
                       const Vec3& pos,
                       float& sx, float& sy,
                       int W, int H) const;

    void DrawBox      (ImDrawList* dl, const Player& p, ImU32 col) const;
    void DrawHealthBar(ImDrawList* dl, const Player& p) const;
    void DrawName     (ImDrawList* dl, const Player& p) const;
    void DrawSnapline (ImDrawList* dl, const Player& p, int W, int H, ImU32 col) const;
    void DrawSkeleton (ImDrawList* dl, const Player& p, ImU32 col) const;
    void DrawHeadDot  (ImDrawList* dl, const Player& p) const;
    void DrawDistance (ImDrawList* dl, const Player& p, ImU32 col) const;
    void DrawWeaponTag(ImDrawList* dl, const Player& p, ImU32 col) const;

    std::vector<Player>    players_;
    std::vector<WorldItem> worldItems_;
    Matrix4x4              viewMatrix_ {};
    uintptr_t              localPawn_  = 0;
    int                    localTeam_  = 0;
    Vec3                   localOrigin_{};
};

} // namespace Silenzio
