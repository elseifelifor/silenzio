#pragma once

// Silenzio — ESP.h | CS2 external overlay: entity model + EspSystem.
// Every build-dependent value lives in Config/BuildOffsets.h (`off` is an alias of it).

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cmath>
#include <mutex>
#include <thread>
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
    int   slot     = -1;    // controller index 1..64, stable while connected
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
    // Visibility: true when the local player can actually see this pawn.
    // Derived from EntitySpottedState_t::m_bSpottedByMask (per-player bitmask), which is
    // the only visibility signal CS2 exposes externally. Combat features gate on this.
    bool  visible  = false;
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

// One enemy pawn the glow writer keeps lit. Colour and glow type are resolved by
// the main thread per frame from spotted state (visible / through-walls style).
struct GlowTarget {
    uintptr_t pawn = 0;
    int   type = 3;   // 1 = outline, 3 = solid mesh fill
    bool  flashing = false;
    float r = 1.f, g = 0.2f, b = 0.2f, a = 1.f;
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

    // Sound ESP — ground ring at the enemy's feet, built in world space.
    bool  soundEsp           = false;
    bool  soundEspChamsBurst = true;
    float soundEspColor[4]   = { 0.25f, 0.85f, 1.00f, 0.85f };
    float soundEspMaxDist    = 1200.f; // game units
    float soundEspMinSpeed   = 40.f;   // units/s to count as a step
    float soundEspRadius     = 26.f;   // ring radius, game units
    float soundEspDuration   = 0.85f;  // ring lifetime, seconds
    float soundEspThickness  = 2.0f;   // ring line width, px
    int   soundEspRingCount  = 2;      // rings per footstep (1..3)
    bool  soundEspFill       = false;  // soft disc under the ring
};

class EspSystem {
public:
    EspSystem() = default;
    ~EspSystem() { StopGlowWriter(); }

    EspSystem(const EspSystem&)            = delete;
    EspSystem& operator=(const EspSystem&) = delete;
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

    // Glow writer thread: the game resets m_iGlowType within ~1 ms, so writing once
    // per frame leaves the mesh dark. This thread re-applies the current targets at
    // ~1 kHz while chams are on and restores the original values when they turn off.
    void StartGlowWriter(const Memory::Process& proc,
                         uintptr_t clientBase,
                         const Offsets& offs);
    void SetGlowTargets(const std::vector<GlowTarget>& targets);
    void StopGlowWriter();

    // Clears the radar write. Call when the radar turns off.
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
    void DrawSoundEsp (ImDrawList* dl, int W, int H, const EspConfig& cfg) const;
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

    // glow writer state (targets owned by the main thread, writer copies under lock)
    std::thread        glowThread_;
    std::atomic<bool>  glowRun_{ false };
    std::atomic<bool>  glowOn_{ false };
    std::mutex         glowMutex_;
    std::vector<GlowTarget> glowTargets_;
    HANDLE             glowHandle_    = nullptr; // borrowed from Memory::Process
};

} // namespace Silenzio
