// Silenzio — ESP.cpp | C++17 | Windows 11 | external CS2 overlay

#include "ESP.h"

#include <imgui.h>
#include <cstring>
#include <cmath>
#include <cstdio>

#include "Silenzio/Silenzio.h"

namespace Silenzio {

// last-frame origins for velocity (controller handle as key)
static float s_lastOriginX[128]{};
static float s_lastOriginY[128]{};
static float s_lastOriginZ[128]{};
static bool  s_lastValid[128]{};
static float s_stepPhase[128]{};
static LARGE_INTEGER s_lastQpc{};
static double s_qpcFreq = 0.0;

static double NowSec() {
    if (s_qpcFreq <= 0.0) {
        LARGE_INTEGER f; QueryPerformanceFrequency(&f);
        s_qpcFreq = (double)f.QuadPart;
    }
    LARGE_INTEGER n; QueryPerformanceCounter(&n);
    return (double)n.QuadPart / s_qpcFreq;
}

// soft black outline — avoids magenta colorkey fringe on AA glyphs
static void DrawTextClean(ImDrawList* dl, ImVec2 pos, ImU32 col, const char* text) {
    if (!text || !text[0]) return;
    const ImU32 sh = IM_COL32(0, 0, 0, 200);
    dl->AddText(ImVec2(pos.x - 1.f, pos.y), sh, text);
    dl->AddText(ImVec2(pos.x + 1.f, pos.y), sh, text);
    dl->AddText(ImVec2(pos.x, pos.y - 1.f), sh, text);
    dl->AddText(ImVec2(pos.x, pos.y + 1.f), sh, text);
    dl->AddText(pos, col, text);
}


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

    if (cw < 0.001f) return false;

    const float invW = 1.f / cw;
    sx = (W * 0.5f) + cx * invW * (W * 0.5f);
    sy = (H * 0.5f) - cy * invW * (H * 0.5f);
    return true;
}

// ---------------------------------------------------------------------------
// RefreshViewMatrix — just re-reads matrix, no entity scan
// Call right before rendering to eliminate one-frame visual lag
// ---------------------------------------------------------------------------
void EspSystem::RefreshViewMatrix(const Memory::Process& proc,
                                   uintptr_t clientBase,
                                   const Offsets& offs) {
    if (!proc.IsAttached() || !clientBase) return;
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

        bool feetOk = WorldToScreen(viewMatrix_, feet, p.sx, p.sy, W, H);
        bool headOk = WorldToScreen(viewMatrix_, head, p.hx, p.hy, W, H);
        if (!feetOk || !headOk) { p.onScreen = false; continue; }

        // project bones first
        float minX = p.hx, maxX = p.hx, minY = p.hy, maxY = p.sy;
        if (p.hasBones) {
            minX = 1e9f; maxX = -1e9f; minY = 1e9f; maxY = -1e9f;
            int okN = 0;
            for (int bi = 0; bi < Player::kMaxBones; ++bi) {
                if (!p.boneOk[bi]) continue;
                float sx, sy;
                if (!WorldToScreen(viewMatrix_, p.boneW[bi], sx, sy, W, H)) {
                    p.boneOk[bi] = false;
                    continue;
                }
                p.boneSx[bi] = sx;
                p.boneSy[bi] = sy;
                if (sx < minX) minX = sx;
                if (sx > maxX) maxX = sx;
                if (sy < minY) minY = sy;
                if (sy > maxY) maxY = sy;
                ++okN;
            }
            if (okN < 3) {
                // fallback head-feet
                minX = p.hx - (p.sy - p.hy) * 0.22f;
                maxX = p.hx + (p.sy - p.hy) * 0.22f;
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

        // pad so box fully covers model (shoulders/boots)
        const float bw = maxX - minX;
        const float bh = maxY - minY;
        const float padX = bw * 0.18f + 4.f;
        const float padTop = bh * 0.10f + 4.f;
        const float padBot = bh * 0.06f + 2.f;
        minX -= padX; maxX += padX;
        minY -= padTop; maxY += padBot;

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
        // size scales with distance proxy via a fixed world half-extent projected roughly
        // use height proxy from a vertical offset
        float sx2, sy2;
        Vec3 top = { w.origin.x, w.origin.y, w.origin.z + 12.f };
        if (WorldToScreen(viewMatrix_, top, sx2, sy2, W, H)) {
            w.boxH = fabsf(sy - sy2);
            if (w.boxH < 8.f) w.boxH = 8.f;
            if (w.boxH > 90.f) w.boxH = 90.f;
        } else {
            w.boxH = 18.f;
        }
        w.boxW = w.boxH * 1.6f; // rifle-ish aspect; short guns still readable
        w.onScreen = true;
    }
}

// ---------------------------------------------------------------------------
// helpers — entity list (stride 0x70) + bones
// ---------------------------------------------------------------------------
static bool IsUserPtr(uintptr_t p) {
    return p > 0x10000ULL && p < 0x7FFFFFFFFFFFULL;
}

// Resolve entity by index from GameEntitySystem list
// listBase = *(client + dwEntityList)
// chunk = *(listBase + 0x10 + 8*(index>>9))
// entry = chunk + 0x70*(index & 0x1FF)
// entity = *entry
static uintptr_t EntityByIndex(const Memory::Process& proc, uintptr_t listBase, int index) {
    if (!listBase || index < 0) return 0;
    const int chunkIdx = index >> 9;
    const int within   = index & 0x1FF;
    const uintptr_t chunk = proc.Read<uintptr_t>(listBase + off::entityList_listOffset + static_cast<uintptr_t>(chunkIdx) * 8);
    if (!IsUserPtr(chunk)) return 0;
    const uintptr_t entry = chunk + static_cast<uintptr_t>(within) * off::entityList_entryStride;
    // try direct entity ptr at +0, then +0x8 / +0x10 for older layouts
    for (uintptr_t add : { (uintptr_t)0x0, (uintptr_t)0x8, (uintptr_t)0x10 }) {
        const uintptr_t ent = proc.Read<uintptr_t>(entry + add);
        if (IsUserPtr(ent)) return ent;
    }
    return 0;
}

// bone indices for a standard CS2 humanoid
static constexpr int kBoneIndex[16] = {
    6, 5, 4, 2, 0,     // head neck spine2 spine pelvis
    8, 9, 10,          // L arm
    13, 14, 15,        // R arm
    22, 23, 24,        // L leg
    25, 26             // R thigh / calf
};

static uintptr_t ResolveBoneArray(const Memory::Process& proc, uintptr_t pawnPtr) {
    const uintptr_t sceneNode = proc.Read<uintptr_t>(pawnPtr + off::m_pGameSceneNode);
    if (!IsUserPtr(sceneNode)) return 0;
    uintptr_t boneData = proc.Read<uintptr_t>(sceneNode + off::m_modelState + off::m_boneArray);
    if (IsUserPtr(boneData)) return boneData;
    const uintptr_t skel = proc.Read<uintptr_t>(sceneNode + 0x160);
    if (IsUserPtr(skel)) {
        const uintptr_t ms = proc.Read<uintptr_t>(skel + 0x80);
        if (IsUserPtr(ms)) {
            boneData = proc.Read<uintptr_t>(ms + 0x20);
            if (IsUserPtr(boneData)) return boneData;
        }
        boneData = proc.Read<uintptr_t>(skel + 0x80);
        if (IsUserPtr(boneData)) return boneData;
    }
    return 0;
}

static bool ReadBonePos(const Memory::Process& proc, uintptr_t boneArray, int index, Vec3& out) {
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

static bool ReadBoneHead(const Memory::Process& proc, uintptr_t pawnPtr, Vec3& out) {
    const uintptr_t bones = ResolveBoneArray(proc, pawnPtr);
    if (!bones) return false;
    return ReadBonePos(proc, bones, 6, out);
}

void EspSystem::RefreshTransforms(const Memory::Process& proc) {
    if (!proc.IsAttached()) return;
    for (auto& pl : players_) {
        if (!pl.valid || !pl.pawn || !IsUserPtr(pl.pawn)) continue;
        // prefer scene abs origin (current pose); fall back to vOldOrigin
        Vec3 o = proc.Read<Vec3>(pl.pawn + off::m_vOldOrigin);
        const uintptr_t scene = proc.Read<uintptr_t>(pl.pawn + off::m_pGameSceneNode);
        if (IsUserPtr(scene)) {
            const Vec3 absO = proc.Read<Vec3>(scene + off::m_vecAbsOrigin);
            if (absO.x > -16000.f && absO.x < 16000.f &&
                absO.y > -16000.f && absO.y < 16000.f)
                o = absO;
        }
        if (o.x > -16000.f && o.x < 16000.f && o.y > -16000.f && o.y < 16000.f)
            pl.origin = o;

        if (!ReadBoneHead(proc, pl.pawn, pl.head))
            pl.head = { pl.origin.x, pl.origin.y, pl.origin.z + 72.f };

        const uintptr_t boneArr = ResolveBoneArray(proc, pl.pawn);
        if (boneArr) {
            int ok = 0;
            for (int bi = 0; bi < Player::kMaxBones; ++bi) {
                Vec3 bp{};
                if (ReadBonePos(proc, boneArr, kBoneIndex[bi], bp)) {
                    pl.boneW[bi] = bp;
                    pl.boneOk[bi] = true;
                    ++ok;
                } else {
                    pl.boneOk[bi] = false;
                }
            }
            pl.hasBones = ok >= 5;
        }
        // health for hitmarker / validity
        const int hp = proc.Read<int>(pl.pawn + off::m_iHealth);
        if (hp <= 0 || hp > 100) pl.valid = false;
        else pl.health = hp;
    }
}



// ---------------------------------------------------------------------------
// Update — real match players via entity list
// ---------------------------------------------------------------------------
void EspSystem::Update(const Memory::Process& proc,
                        uintptr_t clientBase,
                        const EspConfig& cfg,
                        const Offsets& offs) {
    players_.clear();
    static double s_prevT = 0.0;
    const double nowT = NowSec();
    float dtMove = (s_prevT > 0.0) ? (float)(nowT - s_prevT) : 0.016f;
    if (dtMove < 0.001f) dtMove = 0.001f;
    if (dtMove > 0.2f) dtMove = 0.016f;
    s_prevT = nowT;
    worldItems_.clear();
    if (!proc.IsAttached() || clientBase == 0) return;

    proc.Read(clientBase + offs.dwViewMatrix, viewMatrix_);
    localPawn_ = proc.Read<uintptr_t>(clientBase + offs.dwLocalPlayerPawn);
    if (IsUserPtr(localPawn_))
        localOrigin_ = proc.Read<Vec3>(localPawn_ + off::m_vOldOrigin);
    else
        localOrigin_ = {};

    if (viewMatrix_.m[0][0] == 0.f && viewMatrix_.m[1][1] == 0.f &&
        viewMatrix_.m[2][2] == 0.f && viewMatrix_.m[3][3] == 0.f) {
        return;
    }

    const uintptr_t entityList = proc.Read<uintptr_t>(clientBase + offs.dwEntityList);
    if (!IsUserPtr(entityList)) return;

    int localTeam = 0;
    if (IsUserPtr(localPawn_))
        localTeam = static_cast<int>(proc.Read<uint8_t>(localPawn_ + off::m_iTeamNum));

    int found = 0;
    // controllers live in low indices; scan a wider range for safety
    for (int i = 1; i < 64; ++i) {
        const uintptr_t controller = EntityByIndex(proc, entityList, i);
        if (!IsUserPtr(controller)) continue;

        const uint32_t pawnHandle = proc.Read<uint32_t>(controller + off::m_hPlayerPawn);
        if (!pawnHandle || pawnHandle == 0xFFFFFFFFu) continue;

        const int pawnIdx = static_cast<int>(pawnHandle & 0x7FFF);
        const uintptr_t pawnPtr = EntityByIndex(proc, entityList, pawnIdx);
        if (!IsUserPtr(pawnPtr) || pawnPtr == localPawn_) continue;

        const uint8_t lifeState = proc.Read<uint8_t>(pawnPtr + off::m_lifeState);
        if (lifeState != 0) continue;

        Player pl{};
        pl.valid  = true;
        pl.pawn   = pawnPtr;
        pl.health = proc.Read<int>(pawnPtr + off::m_iHealth);
        pl.team   = static_cast<int>(proc.Read<uint8_t>(pawnPtr + off::m_iTeamNum));
        if (pl.health <= 0 || pl.health > 100) continue;

        pl.spotted = proc.Read<bool>(pawnPtr + off::m_entitySpottedState + off::m_bSpotted);
        // if onlyVisible requested, still collect but mark — filter in Draw

        if (cfg.onlyEnemy && localTeam != 0 && pl.team == localTeam) continue;

        proc.Read(controller + off::m_iszPlayerName, pl.name, sizeof(pl.name) - 1);
        pl.name[sizeof(pl.name) - 1] = '\0';

        // feet: m_vOldOrigin is stable while walking; absOrigin can swim if offset drifts
        pl.origin = proc.Read<Vec3>(pawnPtr + off::m_vOldOrigin);
        {
            const uintptr_t scene = proc.Read<uintptr_t>(pawnPtr + off::m_pGameSceneNode);
            if (IsUserPtr(scene)) {
                const Vec3 absO = proc.Read<Vec3>(scene + off::m_vecAbsOrigin);
                if (absO.x > -16000.f && absO.x < 16000.f &&
                    absO.y > -16000.f && absO.y < 16000.f) {
                    const float dx = absO.x - pl.origin.x;
                    const float dy = absO.y - pl.origin.y;
                    const float dz = absO.z - pl.origin.z;
                    // only adopt abs if it's near vOldOrigin (same pose), cuts swimming
                    if (dx*dx + dy*dy + dz*dz < 400.f) // < 20 units
                        pl.origin = absO;
                }
            }
        }
        if (!(pl.origin.x > -16000.f && pl.origin.x < 16000.f &&
              pl.origin.y > -16000.f && pl.origin.y < 16000.f))
            continue;

        // velocity from last frame (slot by controller index low bits)
        {
            const int slot = (int)((controller >> 4) & 127);
            if (s_lastValid[slot]) {
                const float dx = pl.origin.x - s_lastOriginX[slot];
                const float dy = pl.origin.y - s_lastOriginY[slot];
                const float dist = sqrtf(dx*dx + dy*dy);
                pl.speed = dist / dtMove;
                pl.isMoving = pl.speed >= cfg.soundEspMinSpeed;
                if (pl.isMoving) {
                    s_stepPhase[slot] = 1.f;
                } else {
                    s_stepPhase[slot] = (s_stepPhase[slot] > 0.f)
                        ? s_stepPhase[slot] - dtMove * 2.2f : 0.f;
                    if (s_stepPhase[slot] < 0.f) s_stepPhase[slot] = 0.f;
                }
                pl.stepPhase = s_stepPhase[slot];
            } else {
                pl.speed = 0.f; pl.isMoving = false; pl.stepPhase = 0.f;
            }
            s_lastOriginX[slot] = pl.origin.x;
            s_lastOriginY[slot] = pl.origin.y;
            s_lastOriginZ[slot] = pl.origin.z;
            s_lastValid[slot] = true;
        }

        if (!ReadBoneHead(proc, pawnPtr, pl.head))
            pl.head = { pl.origin.x, pl.origin.y, pl.origin.z + 72.f };

        {
            const uintptr_t boneArr = ResolveBoneArray(proc, pawnPtr);
            if (boneArr) {
                int ok = 0;
                for (int bi = 0; bi < Player::kMaxBones; ++bi) {
                    Vec3 bp{};
                    if (ReadBonePos(proc, boneArr, kBoneIndex[bi], bp)) {
                        pl.boneW[bi] = bp;
                        pl.boneOk[bi] = true;
                        ++ok;
                    } else {
                        pl.boneOk[bi] = false;
                    }
                }
                pl.hasBones = ok >= 5;
            }
        }

        players_.push_back(pl);
        ++found;
    }

    if (found > 0)
        Log("ESP players=%d localTeam=%d", found, localTeam);

    // ---- dropped weapons (world) ----
    worldItems_.clear();
    if (cfg.showWeaponWorld) {
        // dropped weapons only: require owner handle invalid + weapon-like class name
        for (int i = 64; i < 1024; ++i) {
            const uintptr_t ent = EntityByIndex(proc, entityList, i);
            if (!IsUserPtr(ent)) continue;

            // living pawns out
            const int hp = proc.Read<int>(ent + off::m_iHealth);
            if (hp > 0 && hp <= 100) {
                const uint8_t life = proc.Read<uint8_t>(ent + off::m_lifeState);
                if (life == 0) continue;
            }

            const uintptr_t scene = proc.Read<uintptr_t>(ent + off::m_pGameSceneNode);
            if (!IsUserPtr(scene)) continue;

            // owner handle: C_BaseEntity::m_hOwnerEntity common ~0x4E0 — if valid, equipped not dropped
            // try a few known slots; if any resolves to a pawn-like ptr, skip
            bool owned = false;
            for (uintptr_t ownOff : { (uintptr_t)0x4E0, (uintptr_t)0x4F0, (uintptr_t)0x508 }) {
                const uint32_t h = proc.Read<uint32_t>(ent + ownOff);
                if (h && h != 0xFFFFFFFFu) {
                    const int idx = (int)(h & 0x7FFF);
                    if (idx > 0 && idx < 64) { owned = true; break; }
                }
            }
            if (owned) continue;

            Vec3 origin = proc.Read<Vec3>(scene + off::m_vecAbsOrigin);
            if (!(origin.x > -16000.f && origin.x < 16000.f &&
                  origin.y > -16000.f && origin.y < 16000.f))
                continue;
            if (fabsf(origin.x) < 2.f && fabsf(origin.y) < 2.f) continue;
            // must be near ground-ish (not player head height cluster alone)
            // class name via identity
            char cname[64]{};
            bool nameOk = false;
            // CEntityInstance → identity @ +0x10, designer name often identity+0x18/0x20 as char*
            const uintptr_t identity = proc.Read<uintptr_t>(ent + 0x10);
            if (IsUserPtr(identity)) {
                for (uintptr_t noff : { (uintptr_t)0x18, (uintptr_t)0x20, (uintptr_t)0x8 }) {
                    const uintptr_t np = proc.Read<uintptr_t>(identity + noff);
                    if (!IsUserPtr(np)) continue;
                    proc.Read(np, cname, sizeof(cname) - 1);
                    cname[sizeof(cname)-1] = 0;
                    if (cname[0] && (strstr(cname, "weapon_") || strstr(cname, "Weapon"))) {
                        nameOk = true;
                        break;
                    }
                }
            }
            if (!nameOk) continue; // reject unknown clutter

            WorldItem wi{};
            wi.valid = true;
            wi.origin = origin;
            // strip weapon_ prefix for display
            const char* disp = cname;
            if (strncmp(disp, "weapon_", 7) == 0) disp += 7;
            snprintf(wi.name, sizeof(wi.name), "%s", disp);
            worldItems_.push_back(wi);
            if (worldItems_.size() > 32) break;
        }
    }
}

// ---------------------------------------------------------------------------
// ApplyChams — solid mesh fill via CGlowProperty (type 3). Fail-closed.
// Styles: 0 flat / 1 shaded / 2 wire(outline) / 3 glow / 4 metallic
// Visible path uses chamsColor + chamsMode; occluded uses chamsOccColor.
// External glow is one layer: we pick color by spotted (vis) vs not (occ).
// ---------------------------------------------------------------------------
void EspSystem::ApplyChams(const Memory::Process& proc,
                             uintptr_t clientBase,
                             const EspConfig& cfg,
                             const Offsets& offs) const {
    if (!cfg.showChams || !proc.IsAttached()) return;

    const uintptr_t entityList = proc.Read<uintptr_t>(clientBase + offs.dwEntityList);
    if (!IsUserPtr(entityList)) return;

    int localTeam = 0;
    if (IsUserPtr(localPawn_))
        localTeam = static_cast<int>(proc.Read<uint8_t>(localPawn_ + off::m_iTeamNum));

    // Map UI style → CS2 glow type
    // 0 flat, 1 shaded, 4 metallic → full mesh fill (3)
    // 2 wire → outline (1)
    // 3 glow → soft edge fill (still type 3, brighter)
    auto styleToType = [](int style) -> int {
        if (style == 2) return 1; // wire / outline
        return 3;                 // solid fill for everything else
    };

    for (int i = 1; i < 64; ++i) {
        const uintptr_t controller = EntityByIndex(proc, entityList, i);
        if (!IsUserPtr(controller)) continue;

        const uint32_t pawnHandle = proc.Read<uint32_t>(controller + off::m_hPlayerPawn);
        if (!pawnHandle || pawnHandle == 0xFFFFFFFFu) continue;

        const int pawnIdx = static_cast<int>(pawnHandle & 0x7FFF);
        const uintptr_t pawnPtr = EntityByIndex(proc, entityList, pawnIdx);
        if (!IsUserPtr(pawnPtr) || pawnPtr == localPawn_) continue;

        const uint8_t life = proc.Read<uint8_t>(pawnPtr + off::m_lifeState);
        if (life != 0) continue;
        const int hp = proc.Read<int>(pawnPtr + off::m_iHealth);
        if (hp <= 0 || hp > 100) continue;

        const int team = static_cast<int>(proc.Read<uint8_t>(pawnPtr + off::m_iTeamNum));
        if (localTeam != 0 && team == localTeam) continue;

        const bool spotted = proc.Read<bool>(
            pawnPtr + off::m_entitySpottedState + off::m_bSpotted);

        // Visible style/color when spotted, occluded otherwise
        const int   style    = spotted ? cfg.chamsMode : cfg.chamsOccMode;
        const float* col     = spotted ? cfg.chamsColor : cfg.chamsOccColor;
        const int   glowType = styleToType(style);

        // Brightness boost so fill reads solid (not edge outline)
        float boost = 1.f;
        if (style == 3) boost = 1.15f;      // glow
        else if (style == 4) boost = 1.05f; // metallic
        else if (style == 1) boost = 0.92f; // shaded slightly darker
        else if (style == 0) boost = 1.0f;  // flat full fill

        float cr = col[0] * boost;
        float cg = col[1] * boost;
        float cb = col[2] * boost;
        if (cr > 1.f) cr = 1.f;
        if (cg > 1.f) cg = 1.f;
        if (cb > 1.f) cb = 1.f;

        const uintptr_t glow = pawnPtr + off::m_Glow;

        // Kill flash / strobe every frame — this is what caused the blink
        proc.Write<bool>(glow + off::glow_m_bFlashing,         false);
        proc.Write<float>(glow + off::glow_m_flGlowTime,       99999.f);
        proc.Write<float>(glow + off::glow_m_flGlowStartTime,  0.f);

        proc.Write<int>(glow + off::glow_m_iGlowType,  glowType);
        proc.Write<int>(glow + off::glow_m_iGlowTeam,  0);
        proc.Write<int>(glow + off::glow_m_nGlowRange,    99999);
        proc.Write<int>(glow + off::glow_m_nGlowRangeMin, 0);
        proc.Write<bool>(glow + off::glow_m_bEligibleForScreenHighlight, true);
        proc.Write<uint8_t>(glow + 0x51, 1); // force active

        // fGlowColor = mesh fill (type 3)
        proc.Write<float>(glow + off::glow_m_fGlowColor + 0, cr);
        proc.Write<float>(glow + off::glow_m_fGlowColor + 4, cg);
        proc.Write<float>(glow + off::glow_m_fGlowColor + 8, cb);

        // override path some builds prefer
        const uint8_t a = static_cast<uint8_t>(
            (col[3] > 0.f && col[3] <= 1.f) ? (col[3] * 255.f) : 255.f);
        proc.Write<uint8_t>(glow + off::glow_m_glowColorOverride + 0, (uint8_t)(cr * 255.f));
        proc.Write<uint8_t>(glow + off::glow_m_glowColorOverride + 1, (uint8_t)(cg * 255.f));
        proc.Write<uint8_t>(glow + off::glow_m_glowColorOverride + 2, (uint8_t)(cb * 255.f));
        proc.Write<uint8_t>(glow + off::glow_m_glowColorOverride + 3, a);
    }
}




// ---------------------------------------------------------------------------
// Draw — full overlay: box / hp / name / skeleton / head / distance / weapon
// Master gate: cfg.enabled (maps from OverlayConfig::espEnabled)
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
    const ImU32 colName = toU32(cfg.nameColor);
    const ImU32 colWpn  = toU32(cfg.weaponColor);
    const ImU32 colBg   = IM_COL32(0, 0, 0, 100);

    if (cfg.showFovCircle) {
        const float pixR = (cfg.fovRadius / 90.f) * (H * 0.5f);
        dl->AddCircle({ W * 0.5f, H * 0.5f }, pixR,
                      ImGui::ColorConvertFloat4ToU32(ImVec4(cfg.fovColor[0], cfg.fovColor[1], cfg.fovColor[2], cfg.fovColor[3])), 64, 1.5f);
    }

    for (const auto& p : players_) {
        if (!p.valid || !p.onScreen) continue;
        if (cfg.onlyEnemy && cfg.localTeam != 0 && p.team == cfg.localTeam) continue;
        if (cfg.onlyVisible && !p.spotted) continue;

        if (cfg.showBox)      DrawBox(dl, p, colEsp, colBg);
        if (cfg.showHealth)   DrawHealthBar(dl, p);
        if (cfg.showName)     DrawName(dl, p, colName);
        if (cfg.showSkeleton) DrawSkeleton(dl, p, colSkel);
        if (cfg.showHead)     DrawHeadDot(dl, p);
        if (cfg.showDistance) DrawDistance(dl, p, colEsp);
        if (cfg.showWeapon)   DrawWeaponTag(dl, p, colWpn);
        if (cfg.showSnapline) DrawSnapline(dl, p, W, H, colEsp);
    }

    // dropped weapons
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
                DrawTextClean(dl, ImVec2(w.sx - tsz.x * 0.5f, w.sy + hh + 2.f), IM_COL32(255,255,255,255), w.name);
            }
            if (cfg.showWeaponDist) {
                // rough meters from box size
                const float m = (w.boxH > 1.f) ? (400.f / w.boxH) : 0.f;
                char buf[24];
                snprintf(buf, sizeof(buf), "%.0fm", m);
                DrawTextClean(dl, ImVec2(w.sx + hw + 4.f, w.sy - hh), colW, buf);
            }
        }
    }

    // Sound ESP — expanding rings under moving enemies
    if (cfg.soundEsp) {
        const ImU32 base = IM_COL32(
            (int)(cfg.soundEspColor[0]*255),
            (int)(cfg.soundEspColor[1]*255),
            (int)(cfg.soundEspColor[2]*255),
            (int)(cfg.soundEspColor[3]*255));
        for (const auto& p : players_) {
            if (!p.valid || !p.onScreen) continue;
            if (p.stepPhase <= 0.01f && !p.isMoving) continue;
            // feet screen pos
            float fx = p.hx;
            float fy = p.hy + p.boxH;
            if (p.hasBones && p.boneOk[13]) { // Lfoot approx
                fx = p.boneSx[13]; fy = p.boneSy[13];
            } else if (p.hasBones && p.boneOk[15]) {
                fx = p.boneSx[15]; fy = p.boneSy[15];
            }
            const float phase = p.isMoving ? 1.f : p.stepPhase;
            // multi-ring pulse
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
            // soft fill core
            dl->AddCircleFilled(ImVec2(fx, fy), 4.f + phase * 3.f,
                IM_COL32(
                    (int)(cfg.soundEspColor[0]*255),
                    (int)(cfg.soundEspColor[1]*255),
                    (int)(cfg.soundEspColor[2]*255),
                    (int)(phase * 120.f)), 16);
        }
    }
}

void EspSystem::DrawBox(ImDrawList* dl, const Player& p,
                         ImU32 col, ImU32 /*colBg*/) const {
    // outline only — no interior fill (was painting solid pink/magenta)
    const float x = p.hx;
    const float y = p.hy;
    const float w = p.boxW * 0.5f;
    const float h = p.boxH;
    dl->AddRect({ x - w - 1.f, y - 1.f }, { x + w + 1.f, y + h + 1.f }, IM_COL32(0, 0, 0, 200), 0.f, 0, 2.5f);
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

void EspSystem::DrawName(ImDrawList* dl, const Player& p, ImU32 /*col*/) const {
    if (!p.name[0]) return;
    const ImVec2 tsz = ImGui::CalcTextSize(p.name);
    const float tx = p.hx - tsz.x * 0.5f;
    const float ty = p.hy - tsz.y - 4.f;
    DrawTextClean(dl, { tx, ty }, IM_COL32(255, 255, 255, 255), p.name);
}

void EspSystem::DrawSkeleton(ImDrawList* dl, const Player& p, ImU32 col) const {
    auto line = [&](int a, int b) {
        if (a < 0 || b < 0 || a >= Player::kMaxBones || b >= Player::kMaxBones) return;
        if (!p.boneOk[a] || !p.boneOk[b]) return;
        dl->AddLine(ImVec2(p.boneSx[a], p.boneSy[a]), ImVec2(p.boneSx[b], p.boneSy[b]), col, 1.6f);
    };

    if (p.hasBones) {
        // indices into kBoneIndex order: 0 head,1 neck,2 spine2,3 spine,4 pelvis,
        // 5 Lupper,6 Lfore,7 Lhand, 8 Rupper,9 Rfore,10 Rhand,
        // 11 Lthigh,12 Lcalf,13 Lfoot, 14 Rthigh,15 Rcalf
        line(0, 1); line(1, 2); line(2, 3); line(3, 4);
        line(1, 5); line(5, 6); line(6, 7);
        line(1, 8); line(8, 9); line(9, 10);
        line(4, 11); line(11, 12); line(12, 13);
        line(4, 14); line(14, 15);
        if (p.boneOk[0])
            dl->AddCircle(ImVec2(p.boneSx[0], p.boneSy[0]), 3.5f, col, 12, 1.5f);
        return;
    }

    // fallback approximate if bones missing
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
        hy = p.boneSy[0] - 8.f; // clearly above skull
    }
    const float r = 6.5f;
    dl->AddCircleFilled(ImVec2(hx, hy), r, IM_COL32(80, 200, 255, 255));
    dl->AddCircle(ImVec2(hx, hy), r, IM_COL32(0, 0, 0, 210), 0, 1.8f);
}

void EspSystem::DrawDistance(ImDrawList* dl, const Player& p, ImU32 col) const {
    // distance from local origin is not stored; approximate via box height inverse
    // when real origin available, replace with actual meters
    const float approxM = (p.boxH > 1.f) ? (1800.f / p.boxH) : 0.f;
    char buf[24];
    snprintf(buf, sizeof(buf), "%.0fm", approxM);
    const ImVec2 tsz = ImGui::CalcTextSize(buf);
    const float tx = p.hx + p.boxW * 0.5f + 4.f;
    const float ty = p.hy;
    DrawTextClean(dl, ImVec2(tx, ty), IM_COL32(255, 255, 255, 255), buf);
    (void)tsz;
}

void EspSystem::DrawWeaponTag(ImDrawList* dl, const Player& p, ImU32 col) const {
    const char* tag = "weapon";
    const ImVec2 tsz = ImGui::CalcTextSize(tag);
    const float tx = p.hx - tsz.x * 0.5f;
    const float ty = p.hy + p.boxH + 2.f;
    DrawTextClean(dl, ImVec2(tx, ty), IM_COL32(255, 255, 255, 255), tag);
}

void EspSystem::DrawSnapline(ImDrawList* dl, const Player& p,
                              int W, int H, ImU32 col) const {
    dl->AddLine({ W * 0.5f, (float)H }, { p.sx, p.sy }, col, 1.f);
}

} // namespace Silenzio
