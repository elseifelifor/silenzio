// Silenzio — ESP.cpp | C++17 | Windows 11 | external CS2 overlay

#include "ESP.h"

#include <imgui.h>
#include <cstring>
#include <cmath>
#include <cstdio>

#include "Silenzio/Silenzio.h"

namespace Silenzio {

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
// ProjectToScreen
// ---------------------------------------------------------------------------
void EspSystem::ProjectToScreen(int W, int H) {
    for (auto& p : players_) {
        if (!p.valid) { p.onScreen = false; continue; }

        bool feetOk = WorldToScreen(viewMatrix_, p.origin, p.sx, p.sy, W, H);
        bool headOk = WorldToScreen(viewMatrix_, p.head,   p.hx, p.hy, W, H);
        if (!feetOk || !headOk) { p.onScreen = false; continue; }

        p.boxH = p.sy - p.hy;
        p.boxW = p.boxH * 0.45f;

        if (p.boxH < 5.f || p.boxH > (float)H * 1.2f) { p.onScreen = false; continue; }

        p.onScreen = true;
    }
}

// ---------------------------------------------------------------------------
// ReadBoneHead — пробует несколько вариантов bone chain, возвращает true если нашёл
// Пишет результат в out. Если ничего не прочиталось — возвращает false.
// ---------------------------------------------------------------------------
static bool ReadBoneHead(const Memory::Process& proc,
                          uintptr_t pawnPtr,
                          Vec3& out) {
    // Вариант A (текущий CS2 ~2024-2025):
    // pawn + 0x330 → sceneNode ptr
    // sceneNode + 0x160 → skelInstPtr
    // skelInstPtr + 0x80 → modelStatePtr
    // modelStatePtr + 0x20 → pBoneData
    // bone[6] stride 32 bytes = head
    {
        const uintptr_t sceneNode = proc.Read<uintptr_t>(pawnPtr + 0x330);
        if (sceneNode) {
            const uintptr_t skelInstPtr = proc.Read<uintptr_t>(sceneNode + 0x160);
            if (skelInstPtr) {
                const uintptr_t modelStatePtr = proc.Read<uintptr_t>(skelInstPtr + 0x80);
                if (modelStatePtr) {
                    const uintptr_t boneData = proc.Read<uintptr_t>(modelStatePtr + 0x20);
                    if (boneData) {
                        struct BoneEntry { float x, y, z; float pad[5]; };
                        BoneEntry bone{};
                        if (proc.Read(boneData + 6 * sizeof(BoneEntry), bone)) {
                            // валидируем: координаты должны быть в разумном диапазоне CS2 карты
                            if (bone.x > -16000.f && bone.x < 16000.f &&
                                bone.y > -16000.f && bone.y < 16000.f &&
                                bone.z > -1000.f  && bone.z < 10000.f &&
                                (bone.x != 0.f || bone.y != 0.f || bone.z != 0.f)) {
                                out = { bone.x, bone.y, bone.z };
                                return true;
                            }
                        }
                    }
                }
            }

            // Вариант B: старый layout — sceneNode + 0x80 → skelInst, skelInst + 0x80 → boneData напрямую
            {
                const uintptr_t skelInstB = proc.Read<uintptr_t>(sceneNode + 0x80);
                if (skelInstB) {
                    const uintptr_t boneDataB = proc.Read<uintptr_t>(skelInstB + 0x80);
                    if (boneDataB) {
                        struct BoneEntry { float x, y, z; float pad[5]; };
                        BoneEntry bone{};
                        if (proc.Read(boneDataB + 6 * sizeof(BoneEntry), bone)) {
                            if (bone.x > -16000.f && bone.x < 16000.f &&
                                bone.y > -16000.f && bone.y < 16000.f &&
                                bone.z > -1000.f  && bone.z < 10000.f &&
                                (bone.x != 0.f || bone.y != 0.f || bone.z != 0.f)) {
                                out = { bone.x, bone.y, bone.z };
                                return true;
                            }
                        }
                    }
                }
            }
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Update — читает entity list, заполняет players_
//
// IEntityList layout (CS2):
//   entityList ptr → массив chunk ptr-ов по 8 байт
//   chunk ptr → массив entity entries, stride 0x18
//   entry + 0x08 = entity ptr (не 0x10!)
//   entry + 0x10 = тоже используется в некоторых версиях
//
// Используем оба варианта: читаем +0x08 и +0x10, берём тот что даёт
// разумный адрес (не нулевой и попадает в допустимый диапазон).
// ---------------------------------------------------------------------------
void EspSystem::Update(const Memory::Process& proc,
                        uintptr_t clientBase,
                        const EspConfig&,
                        const Offsets& offs) {
    players_.clear();
    if (!proc.IsAttached() || clientBase == 0) return;

    proc.Read(clientBase + offs.dwViewMatrix, viewMatrix_);
    localPawn_ = proc.Read<uintptr_t>(clientBase + offs.dwLocalPlayerPawn);

    // валидируем viewMatrix — если нули, CS2 не инициализирована
    if (viewMatrix_.m[0][0] == 0.f && viewMatrix_.m[1][1] == 0.f &&
        viewMatrix_.m[2][2] == 0.f && viewMatrix_.m[3][3] == 0.f) {
        Log("viewMatrix all zeros — CS2 not in game yet");
        return;
    }

    const uintptr_t entityList = proc.Read<uintptr_t>(clientBase + offs.dwEntityList);
    Log("entityList=0x%llX localPawn=0x%llX vm[0][0]=%.3f vm[3][3]=%.3f",
        static_cast<unsigned long long>(entityList),
        static_cast<unsigned long long>(localPawn_),
        viewMatrix_.m[0][0], viewMatrix_.m[3][3]);
    if (!entityList) return;

    // читаем первый chunk ptr для диагностики stride
    const uintptr_t chunk0 = proc.Read<uintptr_t>(entityList);
    Log("chunk0=0x%llX", static_cast<unsigned long long>(chunk0));

    int found = 0;

    for (int i = 1; i < 64; ++i) {
        const int chunkIdx = i / 512;
        const int chunkOff = i % 512;

        const uintptr_t chunkPtr = proc.Read<uintptr_t>(entityList + chunkIdx * 8);
        if (!chunkPtr) continue;

        // пробуем оба варианта смещения внутри entry
        uintptr_t controller = 0;
        for (uintptr_t entryOff : { (uintptr_t)0x08, (uintptr_t)0x10 }) {
            const uintptr_t candidate = proc.Read<uintptr_t>(chunkPtr + chunkOff * 0x18 + entryOff);
            // разумный диапазон user-mode адресов Windows (0x10000 .. 0x7FFFFFFFFFFF)
            if (candidate > 0x10000ULL && candidate < 0x7FFFFFFFFFFFULL) {
                controller = candidate;
                break;
            }
        }
        if (!controller) continue;

        const uint32_t pawnHandle = proc.Read<uint32_t>(controller + off::m_hPlayerPawn);
        if (!pawnHandle || pawnHandle == 0xFFFFFFFF) continue;

        const int pawnIdx   = static_cast<int>(pawnHandle & 0x7FFF);
        const int pawnChunk = pawnIdx / 512;
        const int pawnLocal = pawnIdx % 512;

        const uintptr_t pawnChunkPtr = proc.Read<uintptr_t>(entityList + pawnChunk * 8);
        if (!pawnChunkPtr) continue;

        uintptr_t pawnPtr = 0;
        for (uintptr_t entryOff : { (uintptr_t)0x08, (uintptr_t)0x10 }) {
            const uintptr_t candidate = proc.Read<uintptr_t>(pawnChunkPtr + pawnLocal * 0x18 + entryOff);
            if (candidate > 0x10000ULL && candidate < 0x7FFFFFFFFFFFULL) {
                pawnPtr = candidate;
                break;
            }
        }
        if (!pawnPtr || pawnPtr == localPawn_) continue;

        const uint8_t lifeState = proc.Read<uint8_t>(pawnPtr + off::m_lifeState);
        if (lifeState != 0) continue;

        Player pl{};
        pl.valid  = true;
        pl.health = proc.Read<int>(pawnPtr + off::m_iHealth);
        pl.team   = proc.Read<int>(pawnPtr + off::m_iTeamNum);
        if (pl.health <= 0 || pl.health > 100) continue;

        proc.Read(controller + off::m_iszPlayerName, pl.name, sizeof(pl.name) - 1);
        pl.name[sizeof(pl.name) - 1] = '\0';

        pl.origin = proc.Read<Vec3>(pawnPtr + off::m_vOldOrigin);

        // bone head — пробуем оба варианта chain
        if (!ReadBoneHead(proc, pawnPtr, pl.head)) {
            // fallback: origin + ~70 юнитов вверх (Z в CS2 — вертикаль)
            pl.head = { pl.origin.x, pl.origin.y, pl.origin.z + 70.f };
        }

        Log("player[%d] hp=%d team=%d origin=(%.0f,%.0f,%.0f) head=(%.0f,%.0f,%.0f) ctrl=0x%llX pawn=0x%llX",
            i, pl.health, pl.team,
            pl.origin.x, pl.origin.y, pl.origin.z,
            pl.head.x,   pl.head.y,   pl.head.z,
            static_cast<unsigned long long>(controller),
            static_cast<unsigned long long>(pawnPtr));

        players_.push_back(pl);
        ++found;
    }

    Log("Update done: found=%d", found);
}

// ---------------------------------------------------------------------------
// ApplyChams — glow через GlowServices
// ---------------------------------------------------------------------------
void EspSystem::ApplyChams(const Memory::Process& proc,
                             uintptr_t clientBase,
                             const EspConfig& cfg,
                             const Offsets& offs) const {
    if (!cfg.showChams || !proc.IsAttached()) return;

    const uintptr_t entityList = proc.Read<uintptr_t>(clientBase + offs.dwEntityList);
    if (!entityList) return;

    // 0=glow(type1), 1=flat/outline(type3), 2=wire(type2)
    const int glowType = (cfg.chamsMode == 1) ? 3
                       : (cfg.chamsMode == 2) ? 2
                       : 1;

    for (int i = 1; i < 64; ++i) {
        const int chunkIdx = i / 512;
        const int chunkOff = i % 512;

        const uintptr_t chunkPtr = proc.Read<uintptr_t>(entityList + chunkIdx * 8);
        if (!chunkPtr) continue;

        uintptr_t controller = 0;
        for (uintptr_t entryOff : { (uintptr_t)0x08, (uintptr_t)0x10 }) {
            const uintptr_t c = proc.Read<uintptr_t>(chunkPtr + chunkOff * 0x18 + entryOff);
            if (c > 0x10000ULL && c < 0x7FFFFFFFFFFFULL) { controller = c; break; }
        }
        if (!controller) continue;

        const uint32_t pawnHandle = proc.Read<uint32_t>(controller + off::m_hPlayerPawn);
        if (!pawnHandle || pawnHandle == 0xFFFFFFFF) continue;

        const int pawnIdx   = static_cast<int>(pawnHandle & 0x7FFF);
        const int pawnChunk = pawnIdx / 512;
        const int pawnLocal = pawnIdx % 512;

        const uintptr_t pawnChunkPtr = proc.Read<uintptr_t>(entityList + pawnChunk * 8);
        if (!pawnChunkPtr) continue;

        uintptr_t pawnPtr = 0;
        for (uintptr_t entryOff : { (uintptr_t)0x08, (uintptr_t)0x10 }) {
            const uintptr_t c = proc.Read<uintptr_t>(pawnChunkPtr + pawnLocal * 0x18 + entryOff);
            if (c > 0x10000ULL && c < 0x7FFFFFFFFFFFULL) { pawnPtr = c; break; }
        }
        if (!pawnPtr || pawnPtr == localPawn_) continue;

        const uint8_t life = proc.Read<uint8_t>(pawnPtr + off::m_lifeState);
        if (life != 0) continue;

        const uintptr_t glowServices = proc.Read<uintptr_t>(pawnPtr + off::m_pGlowServices);
        if (!glowServices) continue;

        const uintptr_t glowProp = glowServices + off::m_Glow;

        proc.Write<int> (glowProp + off::glow_m_iGlowType, glowType);
        proc.Write<bool>(glowProp + off::glow_m_bGlowing,  true);
        proc.Write<uint8_t>(glowProp + off::glow_m_glowColor + 0, (uint8_t)(cfg.chamsColor[0] * 255.f));
        proc.Write<uint8_t>(glowProp + off::glow_m_glowColor + 1, (uint8_t)(cfg.chamsColor[1] * 255.f));
        proc.Write<uint8_t>(glowProp + off::glow_m_glowColor + 2, (uint8_t)(cfg.chamsColor[2] * 255.f));
        proc.Write<uint8_t>(glowProp + off::glow_m_glowColor + 3, (uint8_t)(cfg.chamsColor[3] * 255.f));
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
                      IM_COL32(255, 255, 255, 80), 64, 1.5f);
    }

    for (const auto& p : players_) {
        if (!p.valid || !p.onScreen) continue;
        if (cfg.onlyEnemy && cfg.localTeam != 0 && p.team == cfg.localTeam) continue;

        if (cfg.showBox)      DrawBox(dl, p, colEsp, colBg);
        if (cfg.showHealth)   DrawHealthBar(dl, p);
        if (cfg.showName)     DrawName(dl, p, colName);
        if (cfg.showSkeleton) DrawSkeleton(dl, p, colSkel);
        if (cfg.showHead)     DrawHeadDot(dl, p);
        if (cfg.showDistance) DrawDistance(dl, p, colEsp);
        if (cfg.showWeapon)   DrawWeaponTag(dl, p, colWpn);
        if (cfg.showSnapline) DrawSnapline(dl, p, W, H, colEsp);
    }
}

void EspSystem::DrawBox(ImDrawList* dl, const Player& p,
                         ImU32 col, ImU32 colBg) const {
    const float x = p.hx;
    const float y = p.hy;
    const float w = p.boxW * 0.5f;
    const float h = p.boxH;
    dl->AddRectFilled({ x - w,     y     }, { x + w,     y + h     }, colBg);
    dl->AddRect      ({ x - w - 1, y - 1 }, { x + w + 1, y + h + 1 }, IM_COL32(0, 0, 0, 180), 2.f);
    dl->AddRect      ({ x - w,     y     }, { x + w,     y + h     }, col, 2.f);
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
    dl->AddText({ x - 3.f, y + h * (1.f - ratio) - 12.f }, IM_COL32(255, 255, 255, 200), buf);
}

void EspSystem::DrawName(ImDrawList* dl, const Player& p, ImU32 col) const {
    if (!p.name[0]) return;
    const ImVec2 tsz = ImGui::CalcTextSize(p.name);
    const float tx = p.hx - tsz.x * 0.5f;
    const float ty = p.hy - tsz.y - 4.f;
    dl->AddText({ tx + 1.f, ty + 1.f }, IM_COL32(0, 0, 0, 200), p.name);
    dl->AddText({ tx, ty }, col, p.name);
}

void EspSystem::DrawSkeleton(ImDrawList* dl, const Player& p, ImU32 col) const {
    // approximate skeleton from box (no full bone array in external path yet)
    const float cx = p.hx;
    const float headY = p.hy + p.boxH * 0.08f;
    const float neckY = p.hy + p.boxH * 0.16f;
    const float chestY = p.hy + p.boxH * 0.32f;
    const float hipY = p.hy + p.boxH * 0.55f;
    const float footY = p.hy + p.boxH * 0.95f;
    const float shoulder = p.boxW * 0.55f;
    const float hipW = p.boxW * 0.35f;

    dl->AddCircle(ImVec2(cx, headY), p.boxW * 0.18f, col, 12, 1.5f);
    dl->AddLine(ImVec2(cx, neckY), ImVec2(cx, hipY), col, 1.5f);
    dl->AddLine(ImVec2(cx - shoulder, chestY), ImVec2(cx + shoulder, chestY), col, 1.5f);
    dl->AddLine(ImVec2(cx - shoulder, chestY), ImVec2(cx - shoulder * 1.15f, chestY + p.boxH * 0.22f), col, 1.4f);
    dl->AddLine(ImVec2(cx + shoulder, chestY), ImVec2(cx + shoulder * 1.15f, chestY + p.boxH * 0.22f), col, 1.4f);
    dl->AddLine(ImVec2(cx, hipY), ImVec2(cx - hipW, footY), col, 1.5f);
    dl->AddLine(ImVec2(cx, hipY), ImVec2(cx + hipW, footY), col, 1.5f);
}

void EspSystem::DrawHeadDot(ImDrawList* dl, const Player& p) const {
    dl->AddCircleFilled(ImVec2(p.hx, p.hy + p.boxH * 0.08f), 3.5f, IM_COL32(80, 200, 255, 255));
    dl->AddCircle(ImVec2(p.hx, p.hy + p.boxH * 0.08f), 3.5f, IM_COL32(0, 0, 0, 180), 0, 1.2f);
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
    dl->AddText(ImVec2(tx + 1.f, ty + 1.f), IM_COL32(0, 0, 0, 200), buf);
    dl->AddText(ImVec2(tx, ty), col, buf);
    (void)tsz;
}

void EspSystem::DrawWeaponTag(ImDrawList* dl, const Player& p, ImU32 col) const {
    const char* tag = "weapon";
    const ImVec2 tsz = ImGui::CalcTextSize(tag);
    const float tx = p.hx - tsz.x * 0.5f;
    const float ty = p.hy + p.boxH + 2.f;
    dl->AddText(ImVec2(tx + 1.f, ty + 1.f), IM_COL32(0, 0, 0, 200), tag);
    dl->AddText(ImVec2(tx, ty), col, tag);
}

void EspSystem::DrawSnapline(ImDrawList* dl, const Player& p,
                              int W, int H, ImU32 col) const {
    dl->AddLine({ W * 0.5f, (float)H }, { p.sx, p.sy }, col, 1.f);
}

} // namespace Silenzio
