// Silenzio — ESP.cpp | C++17 | Windows 11 | external CS2 overlay

#include "ESP.h"

#include <imgui.h>
#include <cstring>
#include <cmath>
#include <cstdio>

#include "Silenzio/Silenzio.h"
#include "Silenzio/ESP/EspDraw.h"
#include "Silenzio/ESP/StepAccumulator.h"
#include "Silenzio/ESP/SoundEsp.h"
#include "Silenzio/Combat/TeamFilter.h"
#include "Silenzio/Misc/GameState.h"

namespace Silenzio {

namespace {

// last-frame origins for velocity, keyed by entity index
float s_lastOrigin[128][3]{};
bool  s_lastValid[128]{};
float s_stepPhase[128]{};
double s_qpcFreq = 0.0;

// Sound ESP footsteps — one pool entry per audible step event (overlapping
// steps are preserved). Ripple style derives extra staggered rings from the
// event's ring count instead of spawning hidden extra events.
constexpr int kRingPool = 16;
double s_ringStart[128][kRingPool];
Vec3   s_ringPos[128][kRingPool];
int    s_ringCount[128][kRingPool];
int    s_ringHead[128]{};
double s_lastStepTime[128]{};
StepAccumulator s_stepAcc[128];
constexpr double kSoundEspChamsBurstSec = 0.26;

void SpawnStepEvent(int slot, double now, int rings, const Vec3& pos) {
    if (slot < 0 || slot >= 128) return;
    rings = std::clamp(rings, 1, 3);
    const int idx = s_ringHead[slot];
    s_ringStart[slot][idx] = now;
    s_ringPos[slot][idx] = pos;
    s_ringCount[slot][idx] = rings;
    s_ringHead[slot] = (s_ringHead[slot] + 1) % kRingPool;
    s_lastStepTime[slot] = now;
}

void ResetSoundEspState() {
    for (int s = 0; s < 128; ++s) {
        for (int e = 0; e < kRingPool; ++e) { s_ringStart[s][e] = 0.0; s_ringCount[s][e] = 1; }
        s_stepAcc[s] = {};
        s_lastStepTime[s] = 0.0;
    }
}

double NowSec() {
    if (s_qpcFreq <= 0.0) {
        LARGE_INTEGER f; QueryPerformanceFrequency(&f);
        s_qpcFreq = (double)f.QuadPart;
    }
    LARGE_INTEGER n; QueryPerformanceCounter(&n);
    return (double)n.QuadPart / s_qpcFreq;
}

// Extra flag fields not present in BuildOffsets.h. Values taken from the reference
// project's cs2 schema dump (same 2026-12 generation); every read is plausibility
// checked, so a moved field just fails safe (flag stays off).
constexpr uintptr_t kM_ArmorValue  = 0x1ED0; // int32, C_CSPlayerPawn
constexpr uintptr_t kM_bIsScoped   = 0x1EA0; // bool,  C_CSPlayerPawn
constexpr uintptr_t kM_bIsDefusing = 0x1EA2; // bool,  C_CSPlayerPawn
constexpr uintptr_t kM_bInReload   = 0x1A3C; // bool,  C_CSWeaponBase
constexpr int       kDefIndexC4    = 49;     // weapon_c4

// Default colors used to detect whether the optional occluded colors were changed.
constexpr float kDefaultEspColor[4]  = { 1.f, 0.25f, 0.25f, 1.f };
constexpr float kDefaultSkelColor[4] = { 1.f, 1.f, 1.f, 1.f };

bool ColorDiffers(const float a[4], const float b[4]) {
    for (int i = 0; i < 4; ++i)
        if (std::fabs(a[i] - b[i]) > 0.0005f) return true;
    return false;
}

uintptr_t ResolveBoneArray(const Memory::Process& proc, uintptr_t pawnPtr) {
    const uintptr_t sceneNode = proc.Read<uintptr_t>(pawnPtr + bo::m_pGameSceneNode);
    if (!GameState::PlausiblePtr(sceneNode)) return 0;
    const uintptr_t boneData = proc.Read<uintptr_t>(sceneNode + bo::m_modelState + bo::m_boneArray);
    if (GameState::PlausiblePtr(boneData)) return boneData;
    return 0;
}

bool ReadBonePos(const Memory::Process& proc, uintptr_t boneArray, int index, Vec3& out) {
    struct BoneEntry { float x, y, z; float pad[5]; };
    BoneEntry bone{};
    if (!proc.Read(boneArray + static_cast<uintptr_t>(index) * sizeof(BoneEntry), bone))
        return false;
    if (bone.x < -16000.f || bone.x > 16000.f ||
        bone.y < -16000.f || bone.y > 16000.f ||
        bone.z < -1000.f  || bone.z > 10000.f)
        return false;
    if (bone.x == 0.f && bone.y == 0.f && bone.z == 0.f)
        return false;
    out = { bone.x, bone.y, bone.z };
    return true;
}

const char* WeaponNameForDefIndex(int def) {
    using namespace bo::defidx;
    switch (def) {
    case kDeagle:    return "Desert Eagle";
    case kElite:     return "Dual Berettas";
    case kFiveSeven: return "Five-SeveN";
    case kGlock:     return "Glock-18";
    case kAwp:       return "AWP";
    case kFamas:     return "FAMAS";
    case kGalil:     return "Galil AR";
    case kM249:      return "M249";
    case kM4A4:      return "M4A4";
    case kAk47:      return "AK-47";
    case kNegev:     return "Negev";
    case kTec9:      return "Tec-9";
    case kP2000:     return "P2000";
    case kMp9:       return "MP9";
    case kNova:      return "Nova";
    case kP250:      return "P250";
    case kSsg08:     return "SSG 08";
    case kM4A1S:     return "M4A1-S";
    case kUspS:      return "USP-S";
    case kCz75:      return "CZ75-Auto";
    case kR8:        return "R8 Revolver";
    default:         return "";
    }
}

// Reads a value and checks it is sane before storing it.
template <typename T>
bool ReadPlausible(const Memory::Process& proc, uintptr_t addr, T lo, T hi, T& out) {
    T v{};
    if (!proc.Read(addr, v)) return false;
    if (v < lo || v > hi) return false;
    out = v;
    return true;
}

} // namespace

// ---------------------------------------------------------------------------
// WorldToScreen — CS2 ViewMatrix row-major float[4][4]
// ---------------------------------------------------------------------------
bool EspSystem::WorldToScreen(const Matrix4x4& vm,
                              const Vec3& pos,
                              float& sx, float& sy,
                              int W, int H) const {
    const float cx = vm.m[0][0]*pos.x + vm.m[0][1]*pos.y + vm.m[0][2]*pos.z + vm.m[0][3];
    const float cy = vm.m[1][0]*pos.x + vm.m[1][1]*pos.y + vm.m[1][2]*pos.z + vm.m[1][3];
    const float cw = vm.m[3][0]*pos.x + vm.m[3][1]*pos.y + vm.m[3][2]*pos.z + vm.m[3][3];

    if (!(cw > 0.001f)) return false;

    const float invW = 1.f / cw;
    sx = (W * 0.5f) + cx * invW * (W * 0.5f);
    sy = (H * 0.5f) - cy * invW * (H * 0.5f);
    return std::isfinite(sx) && std::isfinite(sy);
}

// ---------------------------------------------------------------------------
// RefreshViewMatrix — just re-reads the matrix, no entity scan
// ---------------------------------------------------------------------------
void EspSystem::RefreshViewMatrix(const Memory::Process& proc,
                                  uintptr_t clientBase,
                                  const Offsets& offs) {
    if (!proc.IsAttached() || !clientBase) return;
    if (!bo::IsSet(offs.dwViewMatrix)) return;
    proc.Read(clientBase + offs.dwViewMatrix, viewMatrix_);
}

// ---------------------------------------------------------------------------
// ProjectToScreen
// ---------------------------------------------------------------------------
void EspSystem::ProjectToScreen(int W, int H) {
    const float* vm = &viewMatrix_.m[0][0];
    for (auto& p : players_) {
        p.onScreen = false;
        p.projected = false;
        if (!p.valid) continue;

        // Project the skeleton for skeletal rendering, but reject bones that are
        // implausibly far from the pawn origin (stale / partially updated pose).
        const Vec3 origin = p.origin;
        auto farFromOrigin = [&](const Vec3& b) {
            const float dx = b.x - origin.x;
            const float dy = b.y - origin.y;
            const float dz = b.z - origin.z;
            return !(dx * dx + dy * dy + dz * dz <= 160.f * 160.f);
        };

        bool haveSkel = false;
        float skelMinX = 0.f, skelMaxX = 0.f, skelMinY = 0.f, skelMaxY = 0.f;
        int projectedBones = 0;
        if (p.hasBones) {
            for (int bi = 0; bi < Player::kMaxBones; ++bi) {
                if (!p.boneOk[bi]) continue;
                if (farFromOrigin(p.boneW[bi])) {
                    p.boneOk[bi] = false;
                    continue;
                }
                const AimMath::ScreenPoint sp = AimMath::ProjectPoint(
                    vm, p.boneW[bi].x, p.boneW[bi].y, p.boneW[bi].z, W, H);
                if (!sp.ok) {
                    // Keep boneOk as "valid in front of the camera" for this frame.
                    p.boneOk[bi] = false;
                    continue;
                }
                p.boneSx[bi] = sp.x;
                p.boneSy[bi] = sp.y;
                if (!haveSkel) {
                    skelMinX = skelMaxX = sp.x;
                    skelMinY = skelMaxY = sp.y;
                    haveSkel = true;
                } else {
                    if (sp.x < skelMinX) skelMinX = sp.x;
                    if (sp.x > skelMaxX) skelMaxX = sp.x;
                    if (sp.y < skelMinY) skelMinY = sp.y;
                    if (sp.y > skelMaxY) skelMaxY = sp.y;
                }
                ++projectedBones;
            }
            if (projectedBones > 0) p.projected = true;
        }

        // The box is derived from the feet (origin) and the head bone (as in the
        // reference), never from the min/max of every projected limb bone: one
        // stale/outlier bone or an extended arm used to stretch and shift it away
        // from the real enemy position.
        Vec3 feet = p.origin;
        Vec3 head = p.head;
        bool headBoneOk = p.hasBones && p.boneOk[0];
        if (headBoneOk) {
            const float dx = head.x - feet.x;
            const float dy = head.y - feet.y;
            const float dz = head.z - feet.z;
            const float horiz2 = dx * dx + dy * dy;
            // Player standing/crouching: head 35..100 units above the feet and
            // within ~45 units horizontally. Anything else is a stale pose.
            if (horiz2 > 45.f * 45.f || dz < 35.f || dz > 100.f)
                headBoneOk = false;
        }
        if (!headBoneOk) {
            head = { feet.x, feet.y, feet.z + 72.f };
        }

        const AimMath::ScreenPoint fp = AimMath::ProjectPoint(
            vm, feet.x, feet.y, feet.z, W, H);
        const AimMath::ScreenPoint hp = AimMath::ProjectPoint(
            vm, head.x, head.y, head.z, W, H);
        if (fp.ok || hp.ok) p.projected = true;

        float minX = 0.f, maxX = 0.f, minY = 0.f, maxY = 0.f;
        bool haveBox = false;
        if (fp.ok && hp.ok) {
            const float height = std::max(6.f, fp.y - hp.y);
            const float width = std::max(4.f, height / 2.4f);
            const float centerX = (fp.x + hp.x) * 0.5f;
            minX = centerX - width * 0.5f;
            maxX = centerX + width * 0.5f;
            minY = hp.y - width * 0.25f;
            maxY = fp.y;
            haveBox = true;
        } else if (fp.ok || hp.ok) {
            // Partially visible target (one point behind the near plane): build a
            // modest box from the visible anchor instead of a huge rectangle.
            const float height = 80.f;
            const float width = height / 2.4f;
            const float anchorX = fp.ok ? fp.x : hp.x;
            const float anchorY = fp.ok ? fp.y : hp.y;
            minX = anchorX - width * 0.5f;
            maxX = anchorX + width * 0.5f;
            if (fp.ok) {
                maxY = anchorY;
                minY = anchorY - height;
            } else {
                minY = anchorY - width * 0.25f;
                maxY = anchorY + height;
            }
            haveBox = true;
        } else if (haveSkel) {
            // Head/feet behind the camera while some bones projected (very close):
            // fall back to the projected skeleton bounds with a sane aspect.
            minX = skelMinX; maxX = skelMaxX;
            minY = skelMinY; maxY = skelMaxY;
            haveBox = true;
        }
        if (!haveBox) continue;

        if (!(maxX - minX > 0.5f)) {
            const float cx = (minX + maxX) * 0.5f;
            minX = cx - 2.f;
            maxX = cx + 2.f;
        }
        if (!(maxY - minY > 0.5f)) {
            const float cy = (minY + maxY) * 0.5f;
            minY = cy - 2.f;
            maxY = cy + 2.f;
        }

        p.hx = (minX + maxX) * 0.5f;
        p.hy = minY;
        p.sx = p.hx;
        p.sy = maxY;
        p.boxW = maxX - minX;
        p.boxH = maxY - minY;

        // onScreen means the box rectangle intersects the screen; partially visible
        // and very close targets still count. Combat uses projected bones/w instead.
        const bool finite = std::isfinite(p.hx) && std::isfinite(p.hy) &&
                            std::isfinite(p.boxW) && std::isfinite(p.boxH);
        p.onScreen = finite && p.boxW > 0.f && p.boxH > 0.f &&
                     maxX >= 0.f && minX <= static_cast<float>(W) &&
                     maxY >= 0.f && minY <= static_cast<float>(H);

        // Reference tracer endpoint: feet/origin projected when in front, otherwise
        // the view-space direction pushed to the screen edge (margin 10).
        {
            const AimMath::ScreenPoint tp = AimMath::ProjectPoint(
                vm, p.origin.x, p.origin.y, p.origin.z, W, H);
            if (tp.ok) {
                p.tracerSx = tp.x;
                p.tracerSy = tp.y;
                p.tracerOk = true;
            } else {
                const Vec3 dir = { p.origin.x - localOrigin_.x,
                                   p.origin.y - localOrigin_.y,
                                   p.origin.z - localOrigin_.z };
                Vec3 viewDir{};
                viewDir.x = vm[0] * dir.x + vm[1] * dir.y + vm[2] * dir.z;
                viewDir.y = vm[4] * dir.x + vm[5] * dir.y + vm[6] * dir.z;
                viewDir.z = vm[8] * dir.x + vm[9] * dir.y + vm[10] * dir.z;
                if (viewDir.z > 0.f) { viewDir.x = -viewDir.x; viewDir.y = -viewDir.y; }
                const float len = std::sqrt(viewDir.x * viewDir.x + viewDir.y * viewDir.y);
                if (len > 0.001f) { viewDir.x /= len; viewDir.y /= len; }
                else { viewDir.x = 0.f; viewDir.y = -1.f; }
                const float halfW = static_cast<float>(W) * 0.5f;
                const float halfH = static_cast<float>(H) * 0.5f;
                const float margin = 10.f;
                float tx = halfW + viewDir.x * halfW;
                float ty = halfH - viewDir.y * halfH;
                const float maxXc = (halfW * 2.f > margin) ? (static_cast<float>(W) - margin) : tx;
                const float maxYc = (halfH * 2.f > margin) ? (static_cast<float>(H) - margin) : ty;
                tx = std::max(margin, std::min(tx, maxXc));
                ty = std::max(margin, std::min(ty, maxYc));
                p.tracerSx = tx;
                p.tracerSy = ty;
                p.tracerOk = true;
            }
        }
    }

    // dropped weapons
    for (auto& w : worldItems_) {
        if (!w.valid) { w.onScreen = false; continue; }
        float sx, sy;
        if (!WorldToScreen(viewMatrix_, w.origin, sx, sy, W, H)) {
            w.onScreen = false;
            continue;
        }
        w.sx = sx; w.sy = sy;
        float sx2, sy2;
        const Vec3 top = { w.origin.x, w.origin.y, w.origin.z + 12.f };
        if (WorldToScreen(viewMatrix_, top, sx2, sy2, W, H)) {
            w.boxH = fabsf(sy - sy2);
            if (w.boxH < 8.f)  w.boxH = 8.f;
            if (w.boxH > 90.f) w.boxH = 90.f;
        } else {
            w.boxH = 18.f;
        }
        w.boxW = w.boxH * 1.6f;
        w.onScreen = true;
    }
}

// ---------------------------------------------------------------------------
// Update — match players via entity list
// ---------------------------------------------------------------------------
void EspSystem::Update(const Memory::Process& proc,
                       uintptr_t clientBase,
                       const EspConfig& cfg,
                       const Offsets& offs) {
    players_.clear();
    worldItems_.clear();
    localTeam_ = 0;
    localSlot_ = -1;
    if (!proc.IsAttached() || clientBase == 0) return;

    static double s_prevT = 0.0;
    const double nowT = NowSec();
    float dtMove = (s_prevT > 0.0) ? (float)(nowT - s_prevT) : 0.016f;
    if (dtMove < 0.001f) dtMove = 0.001f;
    if (dtMove > 0.2f) dtMove = 0.016f;
    s_prevT = nowT;

    // Turning Sound ESP off must drop pending footprints, otherwise stale rings
    // would pop back in the moment it is re-enabled.
    static bool s_soundEspWasOn = false;
    if (s_soundEspWasOn && !cfg.soundEsp) ResetSoundEspState();
    s_soundEspWasOn = cfg.soundEsp;

    proc.Read(clientBase + offs.dwViewMatrix, viewMatrix_);
    localPawn_ = proc.Read<uintptr_t>(clientBase + offs.dwLocalPlayerPawn);
    if (!GameState::PlausiblePtr(localPawn_)) {
        localPawn_ = 0;
        localOrigin_ = {};
        return;
    }
    localOrigin_ = proc.Read<Vec3>(localPawn_ + bo::m_vOldOrigin);

    if (viewMatrix_.m[0][0] == 0.f && viewMatrix_.m[1][1] == 0.f &&
        viewMatrix_.m[2][2] == 0.f && viewMatrix_.m[3][3] == 0.f) {
        return;
    }

    uint8_t teamByte = 0;
    if (ReadPlausible<uint8_t>(proc, localPawn_ + bo::m_iTeamNum, 0, 3, teamByte))
        localTeam_ = static_cast<int>(teamByte);

    const uintptr_t entityList = proc.Read<uintptr_t>(clientBase + offs.dwEntityList);
    if (!GameState::PlausiblePtr(entityList)) return;

    // The spotted bitmask is indexed by 0-based controller slot, so resolve our own
    // slot first. Entity indices in this loop are 1-based, hence the -1 below
    // (verified live: local entity index 1 -> bit 0 in every spotted enemy's mask).
    int localIndex = -1; // 0-based controller slot
    for (int i = 1; i < 64; ++i) {
        const uintptr_t controller = GameState::EntityByIndex(proc, entityList, i);
        if (!controller) continue;
        uint32_t h = 0;
        if (!proc.Read(controller + bo::m_hPlayerPawn, h)) continue;
        const uintptr_t p = GameState::ResolveHandle(proc, entityList, h);
        if (p && p == localPawn_) { localIndex = i - 1; break; }
    }
    localSlot_ = localIndex;

    // Visibility uses ONLY the local player's bit in the enemy's own mask.
    // The reverse/self mask must never mark an enemy as visible.
    auto LocalSpotted = [localIndex](uint64_t enemyMask) {
        if (localIndex < 0 || localIndex >= 64) return false;
        return (enemyMask & (uint64_t(1) << localIndex)) != 0;
    };
    static bool s_visDiagLogged = false;
    if (cfg.onlyVisible && localIndex < 0) {
        if (!s_visDiagLogged) {
            s_visDiagLogged = true;
            Log("esp: only-visible fail-closed: local controller slot unavailable");
        }
    } else if (localIndex >= 0) {
        s_visDiagLogged = false;
    }

    for (int i = 1; i < 64; ++i) {
        const uintptr_t controller = GameState::EntityByIndex(proc, entityList, i);
        if (!controller) continue;

        uint32_t pawnHandle = 0;
        if (!proc.Read(controller + bo::m_hPlayerPawn, pawnHandle)) continue;
        if (!pawnHandle || pawnHandle == 0xFFFFFFFFu) continue;

        const uintptr_t pawnPtr = GameState::ResolveHandle(proc, entityList, pawnHandle);
        if (!pawnPtr || pawnPtr == localPawn_) continue;

        Player pl{};

        uint8_t lifeState = 0xFF;
        if (!ReadPlausible<uint8_t>(proc, pawnPtr + bo::m_lifeState, 0, 3, lifeState)) continue;
        if (lifeState != 0) continue;

        int health = 0;
        if (!ReadPlausible<int>(proc, pawnPtr + bo::m_iHealth, 1, 100, health)) continue;

        uint8_t teamByte2 = 0;
        int team = 0;
        if (ReadPlausible<uint8_t>(proc, pawnPtr + bo::m_iTeamNum, 0, 3, teamByte2))
            team = static_cast<int>(teamByte2);
        if (!IsEnemyTeam(localTeam_, team)) continue;
        pl.valid  = true;
        pl.pawn   = pawnPtr;
        pl.health = health;
        pl.team   = team;

        proc.Read(controller + bo::m_iszPlayerName, pl.name, sizeof(pl.name) - 1);
        pl.name[sizeof(pl.name) - 1] = '\0';

        const int def = GameState::ReadActiveWeaponDefIndex(proc, entityList, pawnPtr);
        const char* wname = WeaponNameForDefIndex(def);
        snprintf(pl.weapon, sizeof(pl.weapon), "%s", wname);

        // ---- optional player flags (all reads fail-safe to off) ----
        pl.hasC4 = (def == kDefIndexC4);
        {
            int armor = 0;
            if (ReadPlausible<int>(proc, pawnPtr + kM_ArmorValue, 0, 100, armor))
                pl.armor = armor;
            uint8_t b = 0;
            if (ReadPlausible<uint8_t>(proc, pawnPtr + kM_bIsScoped, 0, 1, b))
                pl.scoped = (b != 0);
            b = 0;
            if (ReadPlausible<uint8_t>(proc, pawnPtr + kM_bIsDefusing, 0, 1, b))
                pl.defusing = (b != 0);
            float flash = 0.f;
            if (ReadPlausible<float>(proc, pawnPtr + bo::m_flFlashDuration, 0.f, 20.f, flash))
                pl.flashed = flash > 0.05f;
            const uintptr_t itemServices = proc.Read<uintptr_t>(pawnPtr + bo::C_BasePlayerPawn_m_pItemServices);
            if (GameState::PlausiblePtr(itemServices)) {
                b = 0;
                if (ReadPlausible<uint8_t>(proc, itemServices + bo::CCSPlayer_ItemServices_m_bHasDefuser, 0, 1, b)) {
                    pl.hasDefuser = (b != 0);
                    pl.hasKit = pl.hasDefuser;
                }
            }
            const uintptr_t wsvc = proc.Read<uintptr_t>(pawnPtr + bo::C_BasePlayerPawn_m_pWeaponServices);
            if (GameState::PlausiblePtr(wsvc)) {
                uint32_t hWeapon = 0;
                if (proc.Read(wsvc + bo::CPlayer_WeaponServices_m_hActiveWeapon, hWeapon)) {
                    const uintptr_t weapon = GameState::ResolveHandle(proc, entityList, hWeapon);
                    if (GameState::PlausiblePtr(weapon)) {
                        b = 0;
                        if (ReadPlausible<uint8_t>(proc, weapon + kM_bInReload, 0, 1, b))
                            pl.reloading = (b != 0);
                    }
                }
            }
        }

        pl.spotted = proc.Read<bool>(pawnPtr + bo::m_entitySpottedState + bo::m_bSpotted);
        uint64_t enemyMask = 0;
        const bool maskOk = proc.Read(pawnPtr + bo::m_entitySpottedState + bo::m_bSpottedByMask, enemyMask);
        pl.slot = i;
        pl.visibleDataOk = (localIndex >= 0 && localIndex < 64 && maskOk);
        // Fail closed: missing mask/slot never falls back to global m_bSpotted.
        pl.visible = pl.visibleDataOk && LocalSpotted(enemyMask);

        // feet: m_vOldOrigin is stable while walking; absOrigin can swim if offsets drift
        pl.origin = proc.Read<Vec3>(pawnPtr + bo::m_vOldOrigin);
        {
            const uintptr_t scene = proc.Read<uintptr_t>(pawnPtr + bo::m_pGameSceneNode);
            if (GameState::PlausiblePtr(scene)) {
                const Vec3 absO = proc.Read<Vec3>(scene + bo::m_vecAbsOrigin);
                if (absO.x > -16000.f && absO.x < 16000.f &&
                    absO.y > -16000.f && absO.y < 16000.f) {
                    const float dx = absO.x - pl.origin.x;
                    const float dy = absO.y - pl.origin.y;
                    const float dz = absO.z - pl.origin.z;
                    if (dx*dx + dy*dy + dz*dz < 400.f) // same pose, < 20 units
                        pl.origin = absO;
                }
            }
        }
        if (!(pl.origin.x > -16000.f && pl.origin.x < 16000.f &&
              pl.origin.y > -16000.f && pl.origin.y < 16000.f))
            continue;

        // metres from the local player (1 unit = 1 inch)
        {
            const float dx = pl.origin.x - localOrigin_.x;
            const float dy = pl.origin.y - localOrigin_.y;
            const float dz = pl.origin.z - localOrigin_.z;
            pl.distance = std::sqrt(dx*dx + dy*dy + dz*dz) * 0.0254f;
        }

        // velocity from last frame
        {
            const int slot = i & 127;
            pl.slot = i;
            if (s_lastValid[slot]) {
                const float dx = pl.origin.x - s_lastOrigin[slot][0];
                const float dy = pl.origin.y - s_lastOrigin[slot][1];
                const float dz = pl.origin.z - s_lastOrigin[slot][2];
                const float dist = std::sqrt(dx*dx + dy*dy);
                pl.speed = (dtMove > 0.001f) ? (dist / dtMove) : 0.f;
                const bool inRange = pl.distance * 39.37f <= cfg.soundEspMaxDist;
                pl.isMoving = pl.speed >= cfg.soundEspMinSpeed && inRange;
                if (pl.isMoving && cfg.soundEsp) {
                    s_stepPhase[slot] = 1.f;
                    // A real step event fires only after the accumulated horizontal
                    // travel reaches the stride threshold; teleports/high dz reset it.
                    if (AccumulateStep(s_stepAcc[slot], dx, dy, dz, dtMove, 58.f, 0.14f, 256.f, 30.f)) {
                        Vec3 pos = pl.origin;
                        if (pl.hasBones && pl.boneOk[4]) pos = pl.boneW[4];
                        pos.z -= 2.f;
                        const int style = cfg.soundEspStyle;
                        const int rings = (style == 2) ? cfg.soundEspRingCount : 1;
                        SpawnStepEvent(slot, nowT, rings, pos);
                    }
                } else {
                    s_stepAcc[slot] = {};
                    s_stepPhase[slot] = (s_stepPhase[slot] > 0.f)
                        ? s_stepPhase[slot] - dtMove * 2.2f : 0.f;
                    if (s_stepPhase[slot] < 0.f) s_stepPhase[slot] = 0.f;
                }
                pl.stepPhase = s_stepPhase[slot];
            }
            s_lastOrigin[slot][0] = pl.origin.x;
            s_lastOrigin[slot][1] = pl.origin.y;
            s_lastOrigin[slot][2] = pl.origin.z;
            s_lastValid[slot] = true;
        }
        {
            const int stepSlot = i & 127;
            const double last = s_lastStepTime[stepSlot];
            pl.stepChams = cfg.soundEsp && cfg.soundEspChamsBurst && last > 0.0 &&
                           (nowT - last) <= kSoundEspChamsBurstSec;
        }

        // head + full skeleton (19 slots), one bone-array resolve per player
        const uintptr_t boneArr = ResolveBoneArray(proc, pawnPtr);
        if (boneArr) {
            int ok = 0;
            const int boneSlots = std::min(Player::kMaxBones, bo::boneSlotCount);
            for (int bi = 0; bi < boneSlots; ++bi) {
                Vec3 bp{};
                if (ReadBonePos(proc, boneArr, bo::boneSlotToGame[bi], bp)) {
                    pl.boneW[bi]  = bp;
                    pl.boneOk[bi] = true;
                    ++ok;
                }
            }
            pl.hasBones = ok >= 5;
        }
        if (pl.hasBones && pl.boneOk[0])
            pl.head = pl.boneW[0];
        else
            pl.head = { pl.origin.x, pl.origin.y, pl.origin.z + 72.f };

        players_.push_back(pl);
    }

    // ---- dropped weapons (world) ----
    if (cfg.showWeaponWorld) {
        for (int i = 64; i < 1024; ++i) {
            const uintptr_t ent = GameState::EntityByIndex(proc, entityList, i);
            if (!ent) continue;

            int hp = 0;
            if (proc.Read(ent + bo::m_iHealth, hp) && hp > 0 && hp <= 100) continue;

            const uintptr_t scene = proc.Read<uintptr_t>(ent + bo::m_pGameSceneNode);
            if (!GameState::PlausiblePtr(scene)) continue;

            // owner handle present -> equipped, not dropped
            bool owned = false;
            for (uintptr_t ownOff : bo::weaponOwnerHandleCandidates) {
                uint32_t h = 0;
                if (proc.Read(ent + ownOff, h) && h && h != 0xFFFFFFFFu) {
                    const int idx = (int)(h & 0x7FFF);
                    if (idx > 0 && idx < 64) { owned = true; break; }
                }
            }
            if (owned) continue;

            Vec3 origin = proc.Read<Vec3>(scene + bo::m_vecAbsOrigin);
            if (!(origin.x > -16000.f && origin.x < 16000.f &&
                  origin.y > -16000.f && origin.y < 16000.f))
                continue;
            if (fabsf(origin.x) < 2.f && fabsf(origin.y) < 2.f) continue;

            // class name via CEntityInstance -> identity -> designer name
            char cname[64]{};
            bool nameOk = false;
            const uintptr_t identity = proc.Read<uintptr_t>(ent + bo::CEntityInstance_m_pEntity);
            if (GameState::PlausiblePtr(identity)) {
                for (uintptr_t noff : bo::identityNameCandidates) {
                    const uintptr_t np = proc.Read<uintptr_t>(identity + noff);
                    if (!GameState::PlausiblePtr(np)) continue;
                    proc.Read(np, cname, sizeof(cname) - 1);
                    cname[sizeof(cname) - 1] = '\0';
                    if (cname[0] && (strstr(cname, "weapon_") || strstr(cname, "Weapon"))) {
                        nameOk = true;
                        break;
                    }
                }
            }
            if (!nameOk) continue;

            WorldItem wi{};
            wi.valid = true;
            wi.origin = origin;
            const char* disp = cname;
            if (strncmp(disp, "weapon_", 7) == 0) disp += 7;
            snprintf(wi.name, sizeof(wi.name), "%s", disp);
            worldItems_.push_back(wi);
            if (worldItems_.size() > 32) break;
        }
    }
}

// ---------------------------------------------------------------------------
// Glow writer — CS2 clears m_iGlowType back to 0 on its own every ~190 ms
// (measured live: 160-233 ms). A 8 ms re-apply loop keeps the mesh lit.
//
// Verified live on this build (client.dll 0x2996000):
//   m_nGlowRange = 99999  -> the game rejects the glow immediately (0 ms kept)
//   m_nGlowRange = 0      -> glow survives until the game's own reset (~190 ms)
//   m_bGlowing   (0x51)   -> must be 1, otherwise nothing renders
// ---------------------------------------------------------------------------
namespace {

struct GlowBackup {
    uintptr_t pawn = 0;
    uint8_t   block[0x28]{};   // m_iGlowType .. m_bGlowing (0x30..0x57)
    float     color[3]{};      // m_fGlowColor (0x08..0x13)
    ULONGLONG lastSeen = 0;
    bool      saved    = false;
};

std::vector<GlowBackup> g_glowBackup;
std::mutex              g_glowBackupMutex;

GlowBackup* FindBackupLocked(uintptr_t pawn) {
    for (auto& e : g_glowBackup) if (e.pawn == pawn) return &e;
    return nullptr;
}

void SaveGlowBackup(HANDLE h, uintptr_t pawn) {
    {
        std::lock_guard<std::mutex> lock(g_glowBackupMutex);
        if (GlowBackup* e = FindBackupLocked(pawn)) { e->lastSeen = GetTickCount64(); return; }
    }
    GlowBackup b;
    b.pawn     = pawn;
    b.lastSeen = GetTickCount64();
    const uintptr_t gl = pawn + bo::m_Glow;
    SIZE_T n = 0;
    if (!ReadProcessMemory(h, (LPCVOID)(gl + bo::glow_m_iGlowType), b.block, sizeof(b.block), &n) ||
        n != sizeof(b.block))
        return;
    if (!ReadProcessMemory(h, (LPCVOID)(gl + bo::glow_m_fGlowColor), b.color, sizeof(b.color), &n) ||
        n != sizeof(b.color))
        return;
    b.saved = true;
    std::lock_guard<std::mutex> lock(g_glowBackupMutex);
    g_glowBackup.push_back(b);
}

void RestoreGlow(HANDLE h, const GlowBackup& b) {
    if (!b.saved || !h) return;
    const uintptr_t gl = b.pawn + bo::m_Glow;
    SIZE_T n = 0;
    WriteProcessMemory(h, (LPVOID)(gl + bo::glow_m_iGlowType), b.block, sizeof(b.block), &n);
    WriteProcessMemory(h, (LPVOID)(gl + bo::glow_m_fGlowColor), b.color, sizeof(b.color), &n);
}

void RestoreAllGlow(HANDLE h) {
    std::lock_guard<std::mutex> lock(g_glowBackupMutex);
    for (const auto& b : g_glowBackup) RestoreGlow(h, b);
    g_glowBackup.clear();
}

// A pawn pointer that stops appearing in the target list may have been recycled by
// the engine. Dropping the backup (without writing) is safer than restoring fields
// that may now belong to a different entity.
void PruneStaleBackups(ULONGLONG now, ULONGLONG maxAgeMs) {
    std::lock_guard<std::mutex> lock(g_glowBackupMutex);
    for (auto it = g_glowBackup.begin(); it != g_glowBackup.end(); ) {
        if (now - it->lastSeen > maxAgeMs) it = g_glowBackup.erase(it);
        else ++it;
    }
}

// One pass over the active targets: write the whole CGlowProperty block plus colour.
void WriteGlowPass(HANDLE h, const std::vector<GlowTarget>& targets) {
    if (!h) return;
    SIZE_T n = 0;
    const int   range     = 0;        // 0 = unlimited; 99999 makes CS2 reject the glow
    const int   rangeMin  = 0;
    const float glowTime  = 99999.f;
    const float startTime = 0.f;
    const uint8_t eligible = 1;
    const uint8_t active   = 1;

    constexpr SIZE_T kBlock = 0x28;   // 0x30 .. 0x57
    uint8_t block[kBlock];

    for (const GlowTarget& t : targets) {
        if (!t.pawn) continue;
        uint8_t life = 0xFF;
        if (!ReadProcessMemory(h, (LPCVOID)(t.pawn + bo::m_lifeState), &life, 1, &n) || life != 0)
            continue;
        int hp = 0;
        if (!ReadProcessMemory(h, (LPCVOID)(t.pawn + bo::m_iHealth), &hp, 4, &n) ||
            hp <= 0 || hp > 100) continue;

        SaveGlowBackup(h, t.pawn);

        const uintptr_t gl = t.pawn + bo::m_Glow;
        if (!ReadProcessMemory(h, (LPCVOID)(gl + bo::glow_m_iGlowType), block, kBlock, &n) ||
            n != kBlock)
            continue;

        auto put = [&](uintptr_t fieldOff, const void* src, SIZE_T size) {
            memcpy(block + (fieldOff - bo::glow_m_iGlowType), src, size);
        };
        const uint8_t flashing = t.flashing ? 1 : 0;
        put(bo::glow_m_iGlowType,     &t.type,    4);
        put(bo::glow_m_nGlowRange,    &range,     4);
        put(bo::glow_m_nGlowRangeMin, &rangeMin,  4);
        put(bo::glow_m_bFlashing,     &flashing,  1);
        put(bo::glow_m_flGlowTime,    &glowTime,  4);
        put(bo::glow_m_flGlowStartTime, &startTime, 4);
        put(bo::glow_m_bEligibleForScreenHighlight, &eligible, 1);
        put(bo::glow_m_bActive,       &active,    1);

        const uint8_t aByte = (uint8_t)((t.a > 0.f && t.a <= 1.f) ? t.a * 255.f : 255.f);
        const uint8_t ovr[4] = { (uint8_t)(t.r * 255.f), (uint8_t)(t.g * 255.f),
                                 (uint8_t)(t.b * 255.f), aByte };
        put(bo::glow_m_glowColorOverride, ovr, 4);

        WriteProcessMemory(h, (LPVOID)(gl + bo::glow_m_iGlowType), block, kBlock, &n);
        const float rgb[3] = { t.r, t.g, t.b };
        WriteProcessMemory(h, (LPVOID)(gl + bo::glow_m_fGlowColor), rgb, sizeof(rgb), &n);
    }
}

} // namespace

void EspSystem::StartGlowWriter(const Memory::Process& proc,
                                uintptr_t clientBase,
                                const Offsets& offs) {
    if (glowThread_.joinable()) return;
    if (!proc.IsAttached() || !clientBase) return;

    glowHandle_ = proc.Handle();
    (void)offs;
    glowRun_.store(true);

    glowThread_ = std::thread([this]() {
        std::vector<GlowTarget> local;
        while (glowRun_.load()) {
            if (!glowOn_.load()) {
                if (!g_glowBackup.empty()) RestoreAllGlow(glowHandle_);
                Sleep(10);
                continue;
            }
            {
                std::lock_guard<std::mutex> lock(glowMutex_);
                local = glowTargets_;
            }
            if (!local.empty()) WriteGlowPass(glowHandle_, local);
            PruneStaleBackups(GetTickCount64(), 2000);
            // The game resets the type every ~190 ms; 8 ms leaves a wide margin
            // without burning a core like the old 1 ms loop did.
            Sleep(8);
        }
        RestoreAllGlow(glowHandle_);
    });
}

void EspSystem::SetGlowTargets(const std::vector<GlowTarget>& targets) {
    std::lock_guard<std::mutex> lock(glowMutex_);
    glowTargets_ = targets;
    glowOn_.store(!targets.empty());
}

void EspSystem::StopGlowWriter() {
    glowOn_.store(false);
    glowRun_.store(false);
    if (glowThread_.joinable()) glowThread_.join();
    {
        std::lock_guard<std::mutex> lock(glowMutex_);
        glowTargets_.clear();
    }
    glowHandle_ = nullptr;
}

// ---------------------------------------------------------------------------
// ClearSpotted — reverts the radar write.
// ---------------------------------------------------------------------------
void EspSystem::ClearSpotted(const Memory::Process& proc,
                             uintptr_t clientBase,
                             const Offsets& offs) const {
    if (!proc.IsAttached() || !clientBase) return;
    const uintptr_t entityList = proc.Read<uintptr_t>(clientBase + offs.dwEntityList);
    if (!GameState::PlausiblePtr(entityList)) return;
    for (int i = 1; i < 64; ++i) {
        const uintptr_t controller = GameState::EntityByIndex(proc, entityList, i);
        if (!controller) continue;
        uint32_t pawnHandle = 0;
        if (!proc.Read(controller + bo::m_hPlayerPawn, pawnHandle)) continue;
        if (!pawnHandle || pawnHandle == 0xFFFFFFFFu) continue;
        const uintptr_t pawnPtr = GameState::ResolveHandle(proc, entityList, pawnHandle);
        if (!pawnPtr || pawnPtr == localPawn_) continue;

        uint8_t tb = 0;
        if (ReadPlausible<uint8_t>(proc, pawnPtr + bo::m_iTeamNum, 0, 3, tb)) {
            if (!IsEnemyTeam(localTeam_, static_cast<int>(tb))) continue;
        }
        // Never touch m_bSpottedByMask here: it carries real visibility bits.
        proc.Write<bool>(pawnPtr + bo::m_entitySpottedState + bo::m_bSpotted, false);
    }
}

// ---------------------------------------------------------------------------
// Draw
// ---------------------------------------------------------------------------
void EspSystem::Draw(ImDrawList* dl,
                     int W, int H,
                     const EspConfig& cfg) const {
    if (!dl) return;

    // Sound ESP has its own toggle/bind, so it draws even with the ESP master off.
    if (cfg.soundEsp) DrawSoundEsp(dl, W, H, cfg);

    if (!cfg.enabled) return;

    auto toU32 = [](const float c[4]) -> ImU32 {
        return IM_COL32((int)(c[0]*255.f), (int)(c[1]*255.f),
                        (int)(c[2]*255.f), (int)(c[3]*255.f));
    };

    const ImU32 colEsp  = toU32(cfg.espColor);
    const ImU32 colSkel = toU32(cfg.skelColor);
    const ImU32 colWpn  = toU32(cfg.weaponColor);

    // Optional visible/invisible split: only active when enabled explicitly or when
    // the occluded color was changed from its default (which equals the main one).
    auto colorSet = [](const float c[4]) { return c[3] > 0.0005f; };
    const bool espOccOn  = cfg.useVisColors || ColorDiffers(cfg.espOccColor, kDefaultEspColor);
    const bool skelOccOn = cfg.useVisColors || ColorDiffers(cfg.skelOccColor, kDefaultSkelColor);
    const ImU32 colEspOcc  = espOccOn  ? toU32(cfg.espOccColor)  : 0;
    const ImU32 colSkelOcc = skelOccOn ? toU32(cfg.skelOccColor) : 0;
    const ImU32 colTracker    = colorSet(cfg.trackerColor)    ? toU32(cfg.trackerColor)    : 0;
    const ImU32 colTrackerOcc = colorSet(cfg.trackerOccColor) ? toU32(cfg.trackerOccColor) : 0;
    const ImU32 colTracer     = colorSet(cfg.tracerColor)     ? toU32(cfg.tracerColor)     : 0;
    const ImU32 colTracerOcc  = colorSet(cfg.tracerOccColor)  ? toU32(cfg.tracerOccColor)  : 0;

    for (const auto& p : players_) {
        if (!p.valid || !p.onScreen) continue;
        if (cfg.onlyVisible && !p.visible) continue;

        EspDraw::PlayerView view;
        view.hx = p.hx; view.hy = p.hy;
        view.boxW = p.boxW; view.boxH = p.boxH;
        view.sx = p.sx; view.sy = p.sy;
        view.health = p.health;
        view.healthPlacement = cfg.healthPlacement;
        view.healthStyle = cfg.healthStyle;
        view.name = p.name;
        view.weapon = p.weapon;
        view.distance = p.distance;
        view.boneX = p.boneSx;
        view.boneY = p.boneSy;
        view.boneOk = p.boneOk;
        view.boneCount = Player::kMaxBones;
        view.hasBones = p.hasBones;
        view.visible = p.visible;
        view.tracerX = p.tracerSx;
        view.tracerY = p.tracerSy;
        view.tracerOk = p.tracerOk;
        view.armor = p.armor;
        view.hasDefuser = p.hasDefuser;
        view.hasKit = p.hasKit;
        view.scoped = p.scoped;
        view.defusing = p.defusing;
        view.reloading = p.reloading;
        view.flashed = p.flashed;
        view.hasC4 = p.hasC4;

        EspDraw::PlayerStyle style;
        style.showBox = cfg.showBox;
        style.showSkeleton = cfg.showSkeleton;
        style.showHead = cfg.showHead;
        style.showHealth = cfg.showHealth;
        style.showName = cfg.showName;
        style.showWeapon = cfg.showWeapon;
        style.showDistance = cfg.showDistance;
        style.showSnapline = cfg.showSnapline;
        style.colBox = colEsp;
        style.colSkel = colSkel;
        style.colWeapon = colWpn;
        style.colName = IM_COL32(255, 255, 255, 255);
        style.colDistance = IM_COL32(255, 255, 255, 255);
        style.colHealthText = IM_COL32(255, 255, 255, 200);
        style.boxStyle = cfg.boxStyle;
        style.tracerStyle = cfg.tracerStyle;
        style.showTracers = cfg.showTracers;
        style.trackerDot = cfg.trackerDot;
        style.showArmor = cfg.showArmor;
        style.showFlags = cfg.showFlags;
        style.colBoxOcc = colEspOcc;
        style.colSkelOcc = colSkelOcc;
        style.colTracker = colTracker;
        style.colTrackerOcc = colTrackerOcc;
        style.colTracer = colTracer ? colTracer : colEsp;
        style.colTracerOcc = colTracerOcc ? colTracerOcc : colEspOcc;

        EspDraw::DrawPlayer(dl, view, style, cfg.layout, W, H);
    }

    if (cfg.showWeaponWorld) {
        const ImU32 colW = toU32(cfg.weaponWorldColor);
        for (const auto& w : worldItems_) {
            if (!w.valid || !w.onScreen) continue;
            const float metres = (w.boxH > 1.f) ? (400.f / w.boxH) : 0.f;

            EspDraw::WeaponView view;
            view.name = w.name;
            view.sx = w.sx;
            view.sy = w.sy;
            view.boxW = w.boxW;
            view.boxH = w.boxH;
            view.distanceM = metres;
            view.showBox = cfg.showWeaponBox;
            view.showName = cfg.showWeaponName;
            view.showDistance = cfg.showWeaponDist;
            view.boxColor = colW;
            view.textColor = IM_COL32(255, 255, 255, 255);
            EspDraw::DrawWeapon(dl, view, cfg.weaponLayout);
        }
    }
}
// ---------------------------------------------------------------------------
// DrawSoundEsp — ground ring at the enemy's feet, built in world space so it
// stays flat under the player no matter how the camera turns.
// ---------------------------------------------------------------------------
void EspSystem::DrawSoundEsp(ImDrawList* dl, int W, int H,
                             const EspConfig& cfg) const {
    constexpr int kSegs = 40;
    const float r = (cfg.soundEspRadius > 1.f) ? cfg.soundEspRadius : 26.f;
    const float dur = (cfg.soundEspDuration > 0.05f) ? cfg.soundEspDuration : 0.85f;
    const float thick = (cfg.soundEspThickness > 0.1f) ? cfg.soundEspThickness : 2.f;
    const float maxDistU = cfg.soundEspMaxDist;
    const double now = NowSec();
    const int style = cfg.soundEspStyle;
    const bool fillStyle = (style == 1) || (style == 0 && cfg.soundEspFill);
    const float startScale = (cfg.soundEspStartScale > 0.01f) ? cfg.soundEspStartScale : 0.35f;
    const float endScale = (cfg.soundEspEndScale > startScale) ? cfg.soundEspEndScale : 1.25f;
    const float fadeIn = (cfg.soundEspFadeIn > 0.001f) ? cfg.soundEspFadeIn : 0.12f;
    const float stagger = (cfg.soundEspStagger > 0.001f) ? cfg.soundEspStagger : 0.08f;

    const int cr = (int)(cfg.soundEspColor[0] * 255.f);
    const int cg = (int)(cfg.soundEspColor[1] * 255.f);
    const int cb = (int)(cfg.soundEspColor[2] * 255.f);
    const float baseA = cfg.soundEspColor[3];

    ImVec2 ring[kSegs];
    bool   ok[kSegs];

    for (const auto& p : players_) {
        if (!p.valid || p.slot < 0 || p.slot >= 128) continue;
        if (p.distance * 39.37f > maxDistU) continue;

        auto drawRing = [&](const Vec3& c, float rad, float a, bool fill) {
            if (a <= 0.01f) return;
            int okN = 0;
            for (int s = 0; s < kSegs; ++s) {
                const float ang = (float)s * (6.2831853f / kSegs);
                const Vec3 wp = { c.x + cosf(ang) * rad, c.y + sinf(ang) * rad, c.z };
                ok[s] = WorldToScreen(viewMatrix_, wp, ring[s].x, ring[s].y, W, H);
                if (ok[s]) ++okN;
            }
            if (okN < 3) return;
            if (fill) {
                float csx, csy;
                if (WorldToScreen(viewMatrix_, c, csx, csy, W, H)) {
                    const ImVec2 cs(csx, csy);
                    const ImU32 fillCol = IM_COL32(cr, cg, cb, (int)(a * 90.f));
                    for (int s = 0; s < kSegs; ++s) {
                        const int n = (s + 1) % kSegs;
                        if (!ok[s] || !ok[n]) continue;
                        dl->AddTriangleFilled(cs, ring[s], ring[n], fillCol);
                    }
                }
            }
            const ImU32 col   = IM_COL32(cr, cg, cb, (int)(a * 255.f));
            const ImU32 shade = IM_COL32(0, 0, 0, (int)(a * 120.f));
            for (int s = 0; s < kSegs; ++s) {
                const int n = (s + 1) % kSegs;
                if (!ok[s] || !ok[n]) continue;
                dl->AddLine(ring[s], ring[n], shade, thick + 1.4f);
            }
            for (int s = 0; s < kSegs; ++s) {
                const int n = (s + 1) % kSegs;
                if (!ok[s] || !ok[n]) continue;
                dl->AddLine(ring[s], ring[n], col, thick);
            }
        };

        for (int e = 0; e < kRingPool; ++e) {
            const double t0 = s_ringStart[p.slot][e];
            if (t0 <= 0.0) continue;
            const int rings = (style == 2) ? std::clamp(s_ringCount[p.slot][e], 1, 3) : 1;
            const double totalLife = dur + (double)(rings - 1) * stagger;
            if (now - t0 >= totalLife) { s_ringStart[p.slot][e] = 0.0; continue; }
            for (int k = 0; k < rings; ++k) {
                const double age = now - (t0 + (double)k * stagger);
                if (age < 0.0) continue;
                const SoundEsp::Anim a = SoundEsp::Evaluate((float)age, dur, fadeIn, startScale, endScale);
                if (!a.alive || a.alpha <= 0.002f || a.scale <= 0.001f) continue;
                drawRing(s_ringPos[p.slot][e], r * a.scale, a.alpha * baseA,
                         fillStyle && k == 0);
            }
        }
    }
}

void EspSystem::ResetSoundEsp() { ResetSoundEspState(); }

} // namespace Silenzio
