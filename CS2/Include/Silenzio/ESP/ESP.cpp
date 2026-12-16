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
            if (s_lastValid[slot]) {
                const float dx = pl.origin.x - s_lastOrigin[slot][0];
                const float dy = pl.origin.y - s_lastOrigin[slot][1];
                const float dist = std::sqrt(dx*dx + dy*dy);
                pl.speed = dist / dtMove;
                pl.isMoving = pl.speed >= cfg.soundEspMinSpeed &&
                              pl.distance * 39.37f <= cfg.soundEspMaxDist;
                if (pl.isMoving) {
                    s_stepPhase[slot] = 1.f;
                } else {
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
// ApplyChams — solid mesh fill via CGlowProperty (type 3).
// Styles: 0 flat / 1 shaded / 2 wire(outline) / 3 glow / 4 metallic
// ---------------------------------------------------------------------------
void EspSystem::ApplyChams(const Memory::Process& proc,
                           uintptr_t clientBase,
                           const EspConfig& cfg,
                           const Offsets& offs) const {
    if (!cfg.showChams || !proc.IsAttached()) return;

    const uintptr_t entityList = proc.Read<uintptr_t>(clientBase + offs.dwEntityList);
    if (!GameState::PlausiblePtr(entityList)) return;

    auto styleToType = [](int style) -> int {
        if (style == 2) return 1; // wire / outline
        return 3;                 // solid fill
    };

    for (int i = 1; i < 64; ++i) {
        const uintptr_t controller = GameState::EntityByIndex(proc, entityList, i);
        if (!controller) continue;

        uint32_t pawnHandle = 0;
        if (!proc.Read(controller + bo::m_hPlayerPawn, pawnHandle)) continue;
        if (!pawnHandle || pawnHandle == 0xFFFFFFFFu) continue;

        const uintptr_t pawnPtr = GameState::ResolveHandle(proc, entityList, pawnHandle);
        if (!pawnPtr || pawnPtr == localPawn_) continue;

        uint8_t life = 0xFF;
        if (!ReadPlausible<uint8_t>(proc, pawnPtr + bo::m_lifeState, 0, 3, life)) continue;
        if (life != 0) continue;

        int hp = 0;
        if (!ReadPlausible<int>(proc, pawnPtr + bo::m_iHealth, 1, 100, hp)) continue;

        uint8_t teamByte = 0;
        if (ReadPlausible<uint8_t>(proc, pawnPtr + bo::m_iTeamNum, 0, 3, teamByte) &&
            localTeam_ != 0 && static_cast<int>(teamByte) == localTeam_)
            continue;

        const bool spotted = proc.Read<bool>(
            pawnPtr + bo::m_entitySpottedState + bo::m_bSpotted);

        const int   style    = spotted ? cfg.chamsMode : cfg.chamsOccMode;
        const float* col     = spotted ? cfg.chamsColor : cfg.chamsOccColor;
        const int   glowType = styleToType(style);

        float boost = 1.f;
        if (style == 3)      boost = 1.15f;
        else if (style == 4) boost = 1.05f;
        else if (style == 1) boost = 0.92f;

        float cr = (std::min)(1.f, col[0] * boost);
        float cg = (std::min)(1.f, col[1] * boost);
        float cb = (std::min)(1.f, col[2] * boost);

        const uintptr_t glow = pawnPtr + bo::m_Glow;

        proc.Write<bool>(glow + bo::glow_m_bFlashing,        false);
        proc.Write<float>(glow + bo::glow_m_flGlowTime,      99999.f);
        proc.Write<float>(glow + bo::glow_m_flGlowStartTime, 0.f);
        proc.Write<int>(glow + bo::glow_m_iGlowType,     glowType);
        proc.Write<int>(glow + bo::glow_m_iGlowTeam,     0);
        proc.Write<int>(glow + bo::glow_m_nGlowRange,    99999);
        proc.Write<int>(glow + bo::glow_m_nGlowRangeMin, 0);
        proc.Write<bool>(glow + bo::glow_m_bEligibleForScreenHighlight, true);
        proc.Write<uint8_t>(glow + bo::glow_m_bActive, 1);

        proc.Write<float>(glow + bo::glow_m_fGlowColor + 0, cr);
        proc.Write<float>(glow + bo::glow_m_fGlowColor + 4, cg);
        proc.Write<float>(glow + bo::glow_m_fGlowColor + 8, cb);

        const uint8_t a = static_cast<uint8_t>(
            (col[3] > 0.f && col[3] <= 1.f) ? (col[3] * 255.f) : 255.f);
        proc.Write<uint8_t>(glow + bo::glow_m_glowColorOverride + 0, (uint8_t)(cr * 255.f));
        proc.Write<uint8_t>(glow + bo::glow_m_glowColorOverride + 1, (uint8_t)(cg * 255.f));
        proc.Write<uint8_t>(glow + bo::glow_m_glowColorOverride + 2, (uint8_t)(cb * 255.f));
        proc.Write<uint8_t>(glow + bo::glow_m_glowColorOverride + 3, a);
    }
}

// ---------------------------------------------------------------------------
// ClearGlow — reverts ApplyChams. Call once when chams turns off / on detach.
// ---------------------------------------------------------------------------
void EspSystem::ClearGlow(const Memory::Process& proc,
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

        const uintptr_t glow = pawnPtr + bo::m_Glow;
        proc.Write<int>(glow + bo::glow_m_iGlowType, 0);
        proc.Write<int>(glow + bo::glow_m_nGlowRange, 0);
        proc.Write<int>(glow + bo::glow_m_nGlowRangeMin, 0);
        proc.Write<bool>(glow + bo::glow_m_bEligibleForScreenHighlight, false);
        proc.Write<uint8_t>(glow + bo::glow_m_bActive, 0);
        proc.Write<uint8_t>(glow + bo::glow_m_glowColorOverride + 3, 0);
    }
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
    if (!cfg.enabled || !dl) return;

    auto toU32 = [](const float c[4]) -> ImU32 {
        return IM_COL32((int)(c[0]*255.f), (int)(c[1]*255.f),
                        (int)(c[2]*255.f), (int)(c[3]*255.f));
    };

    const ImU32 colEsp  = toU32(cfg.espColor);
    const ImU32 colSkel = toU32(cfg.skelColor);
    const ImU32 colWpn  = toU32(cfg.weaponColor);

    for (const auto& p : players_) {
        if (!p.valid || !p.onScreen) continue;
        if (cfg.onlyVisible && !p.spotted) continue;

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

    if (cfg.soundEsp) {
        for (const auto& p : players_) {
            if (!p.valid || !p.onScreen) continue;
            if (p.stepPhase <= 0.01f && !p.isMoving) continue;
            float fx = p.hx;
            float fy = p.hy + p.boxH;
            if (p.hasBones && p.boneOk[13]) { fx = p.boneSx[13]; fy = p.boneSy[13]; }
            else if (p.hasBones && p.boneOk[15]) { fx = p.boneSx[15]; fy = p.boneSy[15]; }
            const float phase = p.isMoving ? 1.f : p.stepPhase;
            for (int r = 0; r < 3; ++r) {
                const float t = fmodf(phase + r * 0.33f, 1.f);
                const float rad = cfg.soundEspRadius * (0.35f + t * 1.6f);
                const float a = (1.f - t) * phase * cfg.soundEspColor[3];
                const ImU32 col = IM_COL32(
                    (int)(cfg.soundEspColor[0]*255),
                    (int)(cfg.soundEspColor[1]*255),
                    (int)(cfg.soundEspColor[2]*255),
                    (int)(a * 220.f));
                dl->AddCircle(ImVec2(fx, fy), rad, col, 48, 2.0f + (1.f-t));
            }
            dl->AddCircleFilled(ImVec2(fx, fy), 4.f + phase * 3.f,
                IM_COL32(
                    (int)(cfg.soundEspColor[0]*255),
                    (int)(cfg.soundEspColor[1]*255),
                    (int)(cfg.soundEspColor[2]*255),
                    (int)(phase * 120.f)), 16);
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
