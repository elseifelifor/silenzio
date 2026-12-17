// Silenzio — ESP.cpp | C++17 | Windows 11 | external CS2 overlay

#include "ESP.h"

#include <imgui.h>
#include <cstring>
#include <cmath>
#include <cstdio>

#include "Silenzio/Silenzio.h"
#include "Silenzio/Misc/GameState.h"

namespace Silenzio {

namespace {

// last-frame origins for velocity, keyed by entity index
float s_lastOrigin[128][3]{};
bool  s_lastValid[128]{};
float s_stepPhase[128]{};
double s_qpcFreq = 0.0;

// Sound ESP footsteps — a ring pool per slot, so overlapping steps never cut
// each other off. Each entry is the world-time the ring was spawned.
constexpr int kRingPool = 16;
double s_ringStart[128][kRingPool];
Vec3   s_ringPos[128][kRingPool];
int    s_ringHead[128]{};
float  s_stride[128]{};

void SpawnStepRings(int slot, double now, int count, float duration, const Vec3& pos) {
    if (slot < 0 || slot >= 128) return;
    if (count < 1) count = 1;
    if (count > 3) count = 3;
    // Extra rings of the same step are staggered: ring i starts i * spacing later.
    // They all share the footprint position so the burst expands from the same spot.
    for (int i = 0; i < count; ++i) {
        const int idx = s_ringHead[slot];
        s_ringStart[slot][idx] = now + (double)i * (duration * 0.18);
        s_ringPos[slot][idx] = pos;
        s_ringHead[slot] = (s_ringHead[slot] + 1) % kRingPool;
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

// soft black outline — avoids magenta colorkey fringe on AA glyphs
void DrawTextClean(ImDrawList* dl, ImVec2 pos, ImU32 col, const char* text) {
    if (!text || !text[0]) return;
    const ImU32 sh = IM_COL32(0, 0, 0, 200);
    dl->AddText(ImVec2(pos.x - 1.f, pos.y), sh, text);
    dl->AddText(ImVec2(pos.x + 1.f, pos.y), sh, text);
    dl->AddText(ImVec2(pos.x, pos.y - 1.f), sh, text);
    dl->AddText(ImVec2(pos.x, pos.y + 1.f), sh, text);
    dl->AddText(pos, col, text);
}

// bone indices for a standard CS2 humanoid
constexpr int kBoneIndex[16] = {
    6, 5, 4, 2, 0,     // head neck spine2 spine pelvis
    8, 9, 10,          // L arm
    13, 14, 15,        // R arm
    22, 23, 24,        // L leg
    25, 26             // R thigh / calf
};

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
    for (auto& p : players_) {
        if (!p.valid) { p.onScreen = false; continue; }

        Vec3 feet = p.origin;
        Vec3 head = p.head;
        if (p.hasBones && p.boneOk[4]) feet = p.boneW[4];
        if (p.hasBones && p.boneOk[0]) head = p.boneW[0];

        const bool feetOk = WorldToScreen(viewMatrix_, feet, p.sx, p.sy, W, H);
        const bool headOk = WorldToScreen(viewMatrix_, head, p.hx, p.hy, W, H);
        if (!feetOk || !headOk) { p.onScreen = false; continue; }

        float minX, maxX, minY, maxY;
        if (p.hasBones) {
            minX = 1e9f; maxX = -1e9f; minY = 1e9f; maxY = -1e9f;
            int okN = 0;
            for (int bi = 0; bi < Player::kMaxBones; ++bi) {
                if (!p.boneOk[bi]) continue;
                float bx, by;
                if (!WorldToScreen(viewMatrix_, p.boneW[bi], bx, by, W, H)) {
                    p.boneOk[bi] = false;
                    continue;
                }
                p.boneSx[bi] = bx;
                p.boneSy[bi] = by;
                if (bx < minX) minX = bx;
                if (bx > maxX) maxX = bx;
                if (by < minY) minY = by;
                if (by > maxY) maxY = by;
                ++okN;
            }
            if (okN < 3) {
                const float h = p.sy - p.hy;
                minX = p.hx - h * 0.22f;
                maxX = p.hx + h * 0.22f;
                minY = p.hy;
                maxY = p.sy;
            }
        } else {
            const float h = p.sy - p.hy;
            minX = p.hx - h * 0.22f;
            maxX = p.hx + h * 0.22f;
            minY = p.hy;
            maxY = p.sy;
        }

        const float bw = maxX - minX;
        const float bh = maxY - minY;
        minX -= bw * 0.18f + 4.f;
        maxX += bw * 0.18f + 4.f;
        minY -= bh * 0.10f + 4.f;
        maxY += bh * 0.06f + 2.f;

        p.hx = (minX + maxX) * 0.5f;
        p.hy = minY;
        p.sx = p.hx;
        p.sy = maxY;
        p.boxW = maxX - minX;
        p.boxH = maxY - minY;

        if (p.boxH < 8.f || p.boxH > (float)H * 1.4f) { p.onScreen = false; continue; }
        p.onScreen = true;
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
    if (s_soundEspWasOn && !cfg.soundEsp) {
        for (int s = 0; s < 128; ++s)
            for (int e = 0; e < kRingPool; ++e) s_ringStart[s][e] = 0.0;
    }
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

    // The spotted bitmask is indexed by controller slot, so resolve our own slot first.
    int localIndex = -1;
    for (int i = 1; i < 64; ++i) {
        const uintptr_t controller = GameState::EntityByIndex(proc, entityList, i);
        if (!controller) continue;
        uint32_t h = 0;
        if (!proc.Read(controller + bo::m_hPlayerPawn, h)) continue;
        const uintptr_t p = GameState::ResolveHandle(proc, entityList, h);
        if (p && p == localPawn_) { localIndex = i; break; }
    }

    uint64_t localMask = 0;
    if (localIndex >= 0)
        proc.Read(localPawn_ + bo::m_entitySpottedState + bo::m_bSpottedByMask, localMask);

    // Bit N of the enemy mask = "spotted by the player at controller slot N".
    auto SpottedBy = [localIndex](uint64_t enemyMask, uint64_t selfMask, int enemySlot) {
        if (localIndex >= 0 && localIndex < 64 &&
            (enemyMask & (uint64_t(1) << localIndex))) return true;
        if (enemySlot >= 0 && enemySlot < 64 &&
            (selfMask & (uint64_t(1) << enemySlot))) return true;
        return false;
    };

    for (int i = 1; i < 64; ++i) {
        const uintptr_t controller = GameState::EntityByIndex(proc, entityList, i);
        if (!controller) continue;

        uint32_t pawnHandle = 0;
        if (!proc.Read(controller + bo::m_hPlayerPawn, pawnHandle)) continue;
        if (!pawnHandle || pawnHandle == 0xFFFFFFFFu) continue;

        const uintptr_t pawnPtr = GameState::ResolveHandle(proc, entityList, pawnHandle);
        if (!pawnPtr || pawnPtr == localPawn_) continue;

        uint8_t lifeState = 0xFF;
        if (!ReadPlausible<uint8_t>(proc, pawnPtr + bo::m_lifeState, 0, 3, lifeState)) continue;
        if (lifeState != 0) continue;

        int health = 0;
        if (!ReadPlausible<int>(proc, pawnPtr + bo::m_iHealth, 1, 100, health)) continue;

        uint8_t teamByte2 = 0;
        int team = 0;
        if (ReadPlausible<uint8_t>(proc, pawnPtr + bo::m_iTeamNum, 0, 3, teamByte2))
            team = static_cast<int>(teamByte2);

        if (cfg.onlyEnemy && localTeam_ != 0 && team == localTeam_) continue;

        Player pl{};
        pl.valid  = true;
        pl.pawn   = pawnPtr;
        pl.health = health;
        pl.team   = team;

        proc.Read(controller + bo::m_iszPlayerName, pl.name, sizeof(pl.name) - 1);
        pl.name[sizeof(pl.name) - 1] = '\0';

        const int def = GameState::ReadActiveWeaponDefIndex(proc, entityList, pawnPtr);
        const char* wname = WeaponNameForDefIndex(def);
        snprintf(pl.weapon, sizeof(pl.weapon), "%s", wname);

        pl.spotted = proc.Read<bool>(pawnPtr + bo::m_entitySpottedState + bo::m_bSpotted);
        uint64_t enemyMask = 0;
        proc.Read(pawnPtr + bo::m_entitySpottedState + bo::m_bSpottedByMask, enemyMask);
        pl.slot = i;
        pl.visible = SpottedBy(enemyMask, localMask, i);
        // If our own controller slot could not be resolved the bitmask is unusable; fall
        // back to the engine's global spotted flag so visibility still tracks the game.
        if (localIndex < 0) pl.visible = pl.spotted;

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
                pl.speed = dist / dtMove;
                const bool inRange = pl.distance * 39.37f <= cfg.soundEspMaxDist;
                pl.isMoving = pl.speed >= cfg.soundEspMinSpeed && inRange;
                if (pl.isMoving) {
                    s_stepPhase[slot] = 1.f;
                    // spawn a footprint every ~stride units of travel
                    s_stride[slot] += dist;
                    if (cfg.soundEsp && s_stride[slot] >= 58.f && fabsf(dz) < 30.f) {
                        s_stride[slot] = 0.f;
                        Vec3 pos = pl.origin;
                        // use the foot/pelvis bone when available so the ring is on the ground
                        if (pl.hasBones && pl.boneOk[4]) pos = pl.boneW[4];
                        pos.z -= 2.f;
                        SpawnStepRings(slot, nowT, cfg.soundEspRingCount, cfg.soundEspDuration, pos);
                    }
                } else {
                    s_stepPhase[slot] = (s_stepPhase[slot] > 0.f)
                        ? s_stepPhase[slot] - dtMove * 2.2f : 0.f;
                    if (s_stepPhase[slot] < 0.f) s_stepPhase[slot] = 0.f;
                    s_stride[slot] = 0.f;
                }
                pl.stepPhase = s_stepPhase[slot];
            }
            s_lastOrigin[slot][0] = pl.origin.x;
            s_lastOrigin[slot][1] = pl.origin.y;
            s_lastOrigin[slot][2] = pl.origin.z;
            s_lastValid[slot] = true;
        }

        // head + full skeleton, one bone-array resolve per player
        const uintptr_t boneArr = ResolveBoneArray(proc, pawnPtr);
        if (boneArr) {
            int ok = 0;
            for (int bi = 0; bi < Player::kMaxBones; ++bi) {
                Vec3 bp{};
                if (ReadBonePos(proc, boneArr, kBoneIndex[bi], bp)) {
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
// Glow writer — CS2 clears m_iGlowType on its own within ~1 ms, so a per-frame
// write leaves the mesh dark most of the time. This thread re-applies the state
// at ~1 kHz while chams are on, then restores the original values on turn-off.
// ---------------------------------------------------------------------------
namespace {

struct GlowBackup {
    uintptr_t pawn = 0;
    int    type       = 0;
    int    range      = 0;
    int    rangeMin   = 0;
    float  color[3]   = {};
    uint8_t override_[4] = {};
    uint8_t flashing  = 0;
    float  glowTime   = 0.f;
    float  startTime  = 0.f;
    uint8_t eligible  = 0;
    uint8_t active    = 0;
    bool   saved      = false;
};

std::vector<GlowBackup> g_glowBackup;
std::mutex              g_glowBackupMutex;

void SaveGlowBackup(HANDLE h, uintptr_t pawn) {
    {
        // Keep the first snapshot: later passes would otherwise capture our own writes.
        std::lock_guard<std::mutex> lock(g_glowBackupMutex);
        for (const auto& e : g_glowBackup) if (e.pawn == pawn) return;
    }
    GlowBackup b;
    b.pawn = pawn;
    const uintptr_t g = pawn + bo::m_Glow;
    SIZE_T n = 0;
    ReadProcessMemory(h, (LPCVOID)(g + bo::glow_m_iGlowType),    &b.type,      4, &n);
    ReadProcessMemory(h, (LPCVOID)(g + bo::glow_m_nGlowRange),   &b.range,     4, &n);
    ReadProcessMemory(h, (LPCVOID)(g + bo::glow_m_nGlowRangeMin),&b.rangeMin,  4, &n);
    ReadProcessMemory(h, (LPCVOID)(g + bo::glow_m_fGlowColor),   b.color,     12, &n);
    ReadProcessMemory(h, (LPCVOID)(g + bo::glow_m_glowColorOverride), b.override_, 4, &n);
    ReadProcessMemory(h, (LPCVOID)(g + bo::glow_m_bFlashing),    &b.flashing,  1, &n);
    ReadProcessMemory(h, (LPCVOID)(g + bo::glow_m_flGlowTime),   &b.glowTime,  4, &n);
    ReadProcessMemory(h, (LPCVOID)(g + bo::glow_m_flGlowStartTime), &b.startTime, 4, &n);
    ReadProcessMemory(h, (LPCVOID)(g + bo::glow_m_bEligibleForScreenHighlight), &b.eligible, 1, &n);
    ReadProcessMemory(h, (LPCVOID)(g + bo::glow_m_bActive),      &b.active,    1, &n);
    b.saved = true;

    std::lock_guard<std::mutex> lock(g_glowBackupMutex);
    for (auto& e : g_glowBackup) if (e.pawn == pawn) { e = b; return; }
    g_glowBackup.push_back(b);
}

void RestoreAllGlow(HANDLE h) {
    std::lock_guard<std::mutex> lock(g_glowBackupMutex);
    for (const auto& b : g_glowBackup) {
        if (!b.saved) continue;
        const uintptr_t g = b.pawn + bo::m_Glow;
        SIZE_T n = 0;
        WriteProcessMemory(h, (LPVOID)(g + bo::glow_m_iGlowType),     &b.type,      4, &n);
        WriteProcessMemory(h, (LPVOID)(g + bo::glow_m_nGlowRange),    &b.range,     4, &n);
        WriteProcessMemory(h, (LPVOID)(g + bo::glow_m_nGlowRangeMin), &b.rangeMin,  4, &n);
        WriteProcessMemory(h, (LPVOID)(g + bo::glow_m_fGlowColor),    b.color,     12, &n);
        WriteProcessMemory(h, (LPVOID)(g + bo::glow_m_glowColorOverride), b.override_, 4, &n);
        WriteProcessMemory(h, (LPVOID)(g + bo::glow_m_bFlashing),     &b.flashing,  1, &n);
        WriteProcessMemory(h, (LPVOID)(g + bo::glow_m_flGlowTime),    &b.glowTime,  4, &n);
        WriteProcessMemory(h, (LPVOID)(g + bo::glow_m_flGlowStartTime), &b.startTime, 4, &n);
        WriteProcessMemory(h, (LPVOID)(g + bo::glow_m_bEligibleForScreenHighlight), &b.eligible, 1, &n);
        WriteProcessMemory(h, (LPVOID)(g + bo::glow_m_bActive),       &b.active,    1, &n);
    }
    g_glowBackup.clear();
}

// One pass over the active targets: write glow state, keep the backup fresh.
// The struct fields 0x30..0x51 are written as one read-modify-write block so a
// 1 kHz cadence stays cheap even with ten enemies.
void WriteGlowPass(HANDLE h, const std::vector<GlowTarget>& targets) {
    if (!h) return;
    SIZE_T n = 0;
    const int   range    = 99999;
    const int   rangeMin = 0;
    const uint8_t flashing = 0;
    const float glowTime = 99999.f;
    const float startTime = 0.f;
    const uint8_t eligible = 1;
    const uint8_t active   = 1;

    constexpr SIZE_T kBlock = 0x28; // 0x30 .. 0x57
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
        if (!ReadProcessMemory(h, (LPCVOID)(gl + bo::glow_m_iGlowType), block, kBlock, &n))
            continue;

        auto put = [&](uintptr_t fieldOff, const void* src, SIZE_T size) {
            memcpy(block + (fieldOff - bo::glow_m_iGlowType), src, size);
        };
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
        WriteProcessMemory(h, (LPVOID)(gl + bo::glow_m_fGlowColor),    &t.r, 4, &n);
        WriteProcessMemory(h, (LPVOID)(gl + bo::glow_m_fGlowColor + 4), &t.g, 4, &n);
        WriteProcessMemory(h, (LPVOID)(gl + bo::glow_m_fGlowColor + 8), &t.b, 4, &n);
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
                Sleep(15);
                continue;
            }
            {
                std::lock_guard<std::mutex> lock(glowMutex_);
                local = glowTargets_;
            }
            if (!local.empty()) WriteGlowPass(glowHandle_, local);
            // The game resets the type quickly; 1 ms keeps the mesh filled.
            Sleep(1);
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

    for (const auto& p : players_) {
        if (!p.valid || !p.onScreen) continue;
        if (cfg.onlyVisible && !p.visible) continue;

        if (cfg.showBox)      DrawBox(dl, p, colEsp);
        if (cfg.showHealth)   DrawHealthBar(dl, p);
        if (cfg.showName)     DrawName(dl, p);
        if (cfg.showSkeleton) DrawSkeleton(dl, p, colSkel);
        if (cfg.showHead)     DrawHeadDot(dl, p);
        if (cfg.showDistance) DrawDistance(dl, p, colEsp);
        if (cfg.showWeapon)   DrawWeaponTag(dl, p, colWpn);
        if (cfg.showSnapline) DrawSnapline(dl, p, W, H, colEsp);
    }

    if (cfg.showWeaponWorld) {
        const ImU32 colW = toU32(cfg.weaponWorldColor);
        for (const auto& w : worldItems_) {
            if (!w.valid || !w.onScreen) continue;
            const float hw = w.boxW * 0.5f;
            const float hh = w.boxH * 0.5f;
            if (cfg.showWeaponBox) {
                dl->AddRect(ImVec2(w.sx - hw, w.sy - hh), ImVec2(w.sx + hw, w.sy + hh),
                            IM_COL32(0, 0, 0, 200), 0.f, 0, 2.2f);
                dl->AddRect(ImVec2(w.sx - hw, w.sy - hh), ImVec2(w.sx + hw, w.sy + hh),
                            colW, 0.f, 0, 1.6f);
            }
            if (cfg.showWeaponName) {
                const ImVec2 tsz = ImGui::CalcTextSize(w.name);
                DrawTextClean(dl, ImVec2(w.sx - tsz.x * 0.5f, w.sy + hh + 2.f),
                              IM_COL32(255,255,255,255), w.name);
            }
            if (cfg.showWeaponDist) {
                const float m = (w.boxH > 1.f) ? (400.f / w.boxH) : 0.f;
                char buf[24];
                snprintf(buf, sizeof(buf), "%.0fm", m);
                DrawTextClean(dl, ImVec2(w.sx + hw + 4.f, w.sy - hh), colW, buf);
            }
        }
    }

    if (cfg.soundEsp) DrawSoundEsp(dl, W, H, cfg);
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

    const int cr = (int)(cfg.soundEspColor[0] * 255.f);
    const int cg = (int)(cfg.soundEspColor[1] * 255.f);
    const int cb = (int)(cfg.soundEspColor[2] * 255.f);
    const float baseA = cfg.soundEspColor[3];

    ImVec2 ring[kSegs];
    bool   ok[kSegs];

    for (const auto& p : players_) {
        if (!p.valid || p.slot < 0 || p.slot >= 128) continue;
        if (p.distance * 39.37f > maxDistU) continue;

        // Rings expand from the spot where the step happened (not from the moving feet).
        auto drawRing = [&](const Vec3& c, float rad, float a) {
            if (a <= 0.01f) return;
            int okN = 0;
            for (int s = 0; s < kSegs; ++s) {
                const float ang = (float)s * (6.2831853f / kSegs);
                const Vec3 wp = { c.x + cosf(ang) * rad, c.y + sinf(ang) * rad, c.z };
                ok[s] = WorldToScreen(viewMatrix_, wp, ring[s].x, ring[s].y, W, H);
                if (ok[s]) ++okN;
            }
            if (okN < 3) return;

            if (cfg.soundEspFill) {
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
            const double age = now - t0;
            if (age < 0.0) continue;
            const float t = (float)(age / dur);
            if (t >= 1.f) { s_ringStart[p.slot][e] = 0.0; continue; }

            // ease-out expansion + fade: the ring "breathes" out from the footprint
            const float ease = 1.f - (1.f - t) * (1.f - t);
            const float rad  = r * (0.30f + ease * 1.15f);
            const float a    = (1.f - t) * (1.f - t) * baseA;
            drawRing(s_ringPos[p.slot][e], rad, a);
        }
    }
}

void EspSystem::DrawBox(ImDrawList* dl, const Player& p, ImU32 col) const {
    const float x = p.hx;
    const float y = p.hy;
    const float w = p.boxW * 0.5f;
    const float h = p.boxH;
    dl->AddRect({ x - w - 1.f, y - 1.f }, { x + w + 1.f, y + h + 1.f },
                IM_COL32(0, 0, 0, 200), 0.f, 0, 2.5f);
    dl->AddRect({ x - w, y }, { x + w, y + h }, col, 0.f, 0, 1.8f);
}

void EspSystem::DrawHealthBar(ImDrawList* dl, const Player& p) const {
    const float x     = p.hx - p.boxW * 0.5f - 6.f;
    const float y     = p.hy;
    const float h     = p.boxH;
    const float ratio = p.health / 100.f;
    dl->AddRectFilled({ x - 3.f, y }, { x, y + h }, IM_COL32(0, 0, 0, 160));
    const uint8_t r = (uint8_t)((1.f - ratio) * 255.f);
    const uint8_t g = (uint8_t)(ratio * 255.f);
    dl->AddRectFilled({ x - 3.f, y + h * (1.f - ratio) }, { x, y + h }, IM_COL32(r, g, 0, 230));
    char buf[8];
    snprintf(buf, sizeof(buf), "%d", p.health);
    DrawTextClean(dl, { x - 3.f, y + h * (1.f - ratio) - 12.f }, IM_COL32(255, 255, 255, 200), buf);
}

void EspSystem::DrawName(ImDrawList* dl, const Player& p) const {
    if (!p.name[0]) return;
    const ImVec2 tsz = ImGui::CalcTextSize(p.name);
    DrawTextClean(dl, { p.hx - tsz.x * 0.5f, p.hy - tsz.y - 4.f },
                  IM_COL32(255, 255, 255, 255), p.name);
}

void EspSystem::DrawSkeleton(ImDrawList* dl, const Player& p, ImU32 col) const {
    auto line = [&](int a, int b) {
        if (a < 0 || b < 0 || a >= Player::kMaxBones || b >= Player::kMaxBones) return;
        if (!p.boneOk[a] || !p.boneOk[b]) return;
        dl->AddLine(ImVec2(p.boneSx[a], p.boneSy[a]),
                    ImVec2(p.boneSx[b], p.boneSy[b]), col, 1.6f);
    };

    if (p.hasBones) {
        line(0, 1); line(1, 2); line(2, 3); line(3, 4);
        line(1, 5); line(5, 6); line(6, 7);
        line(1, 8); line(8, 9); line(9, 10);
        line(4, 11); line(11, 12); line(12, 13);
        line(4, 14); line(14, 15);
        if (p.boneOk[0])
            dl->AddCircle(ImVec2(p.boneSx[0], p.boneSy[0]), 3.5f, col, 12, 1.5f);
        return;
    }

    const float cx = p.hx;
    const float top = p.hy;
    const float h = p.boxH;
    const float headY = top + h * 0.10f;
    const float neckY = top + h * 0.18f;
    const float chestY = top + h * 0.30f;
    const float hipY = top + h * 0.55f;
    const float footY = top + h * 0.98f;
    const float shoulder = p.boxW * 0.48f;
    const float hipW = p.boxW * 0.28f;
    dl->AddCircle(ImVec2(cx, headY), p.boxW * 0.16f, col, 14, 1.6f);
    dl->AddLine(ImVec2(cx, neckY), ImVec2(cx, hipY), col, 1.6f);
    dl->AddLine(ImVec2(cx - shoulder, chestY), ImVec2(cx + shoulder, chestY), col, 1.6f);
    dl->AddLine(ImVec2(cx, hipY), ImVec2(cx - hipW, footY), col, 1.5f);
    dl->AddLine(ImVec2(cx, hipY), ImVec2(cx + hipW, footY), col, 1.5f);
}

void EspSystem::DrawHeadDot(ImDrawList* dl, const Player& p) const {
    float hx = p.hx, hy = p.hy + 6.f;
    if (p.hasBones && p.boneOk[0]) {
        hx = p.boneSx[0];
        hy = p.boneSy[0] - 8.f;
    }
    const float r = 6.5f;
    dl->AddCircleFilled(ImVec2(hx, hy), r, IM_COL32(80, 200, 255, 255));
    dl->AddCircle(ImVec2(hx, hy), r, IM_COL32(0, 0, 0, 210), 0, 1.8f);
}

void EspSystem::DrawDistance(ImDrawList* dl, const Player& p, ImU32 /*col*/) const {
    char buf[24];
    snprintf(buf, sizeof(buf), "%.0fm", p.distance);
    DrawTextClean(dl, ImVec2(p.hx + p.boxW * 0.5f + 4.f, p.hy),
                  IM_COL32(255, 255, 255, 255), buf);
}

void EspSystem::DrawWeaponTag(ImDrawList* dl, const Player& p, ImU32 /*col*/) const {
    if (!p.weapon[0]) return;
    const ImVec2 tsz = ImGui::CalcTextSize(p.weapon);
    DrawTextClean(dl, ImVec2(p.hx - tsz.x * 0.5f, p.hy + p.boxH + 2.f),
                  IM_COL32(255, 255, 255, 255), p.weapon);
}

void EspSystem::DrawSnapline(ImDrawList* dl, const Player& p,
                             int W, int H, ImU32 col) const {
    dl->AddLine({ W * 0.5f, (float)H }, { p.sx, p.sy }, col, 1.f);
}

} // namespace Silenzio
