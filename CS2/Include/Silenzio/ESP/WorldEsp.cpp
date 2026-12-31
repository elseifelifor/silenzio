// Silenzio - ESP/WorldEsp.cpp : read-only world ESP for grenades and dropped items.
//
// Ported from the reference cs2-external-esp project (Grenades.cpp/.hpp,
// Items.cpp/.hpp, Esp.cpp RenderGrenades / RenderArea / RenderGroundCircle /
// RenderItems / RenderBombBox) and adapted to Silenzio's validated read layer
// and row-major view matrix. No process writes are performed anywhere.

#include "Silenzio/ESP/WorldEsp.h"
#include "Silenzio/Gui/UiIcons.h"
#include "Silenzio/Misc/GameState.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace Silenzio {
namespace WorldEsp {
namespace {

// ---------------------------------------------------------------------------
// Local offsets (reference schema 2026-12-08; see WorldEsp.h)
// ---------------------------------------------------------------------------
constexpr size_t kIdentityEntity       = 0x00;
constexpr size_t kIdentityClassInfo    = 0x08;
constexpr size_t kIdentityDesignerName = 0x20;
constexpr size_t kClassInfoBinding     = 0x08;
constexpr size_t kBindingName          = 0x08;

constexpr uintptr_t kM_hOwnerEntity                  = 0x520; // uint32 CHandle
constexpr uintptr_t kM_iClip1                        = 0x1928; // int32
constexpr uintptr_t kM_firePositions                 = 0x1108; // Vector[64]
constexpr uintptr_t kM_fireCount                     = 0x1A48; // int32
constexpr uintptr_t kM_nFireLifetime                 = 0x1A50; // float
constexpr uintptr_t kM_maxFireHalfWidth              = 0x866C; // float
constexpr uintptr_t kM_bExplodeEffectBegan           = 0x12FC; // bool
constexpr uintptr_t kM_nExplodeEffectTickBegin       = 0x12D8; // int32
constexpr uintptr_t kM_vInitialPosition              = 0x12B0; // Vector
constexpr uintptr_t kM_vInitialVelocity              = 0x12BC; // Vector

// ---------------------------------------------------------------------------
// Scan caps / gameplay constants
// ---------------------------------------------------------------------------
constexpr int kChunkCount = 8;
constexpr int kChunkSize = 512;
constexpr size_t kIdentitySize = bo::entityList_entryStride;
constexpr size_t kMaxGrenades = 128;
constexpr size_t kMaxItems = 192;
constexpr int kMaxFires = 64;
constexpr int kMaxFireCount = 64;

constexpr uint32_t kInvalidHandle = 0xFFFFFFFFu;
constexpr double kNameCacheLifetime = 5.0;

constexpr float kSmokeRadius = 144.f;
constexpr float kSmokeDuration = 18.f;
constexpr float kFireDuration = 7.f;
constexpr float kFireHalfWidth = 30.f;
constexpr float kTrailMinDistance = 4.f;
constexpr size_t kTrailMaxPoints = 512;
constexpr float kDecoyStillDistance = 1.f;
constexpr double kDecoyRestSeconds = 0.3;
constexpr float kLandingMaxError = 64.f;
constexpr float kLandingRestDistance = 32.f;

constexpr float kLandingTickInterval = 1.f / 64.f;
constexpr int kLandingMaxTicks = 1024;
constexpr float kLandingGravity = 320.f;
constexpr float kLandingElasticity = 0.45f;
constexpr float kLandingMinBounceSpeed = 20.f;
constexpr float kLandingDampSpeedSqr = 96000.f;
constexpr float kLandingDampAlong = 0.5f;
constexpr int kDetonateCheckTicks = static_cast<int>(0.2f / kLandingTickInterval);
constexpr float kFuseHeFlash = 1.5f;
constexpr float kFuseMolotov = 2.f;

constexpr int kDefIndexC4 = 49;

// ClassifyEntity result codes. Grenades are stored as GrenadeType + 1.
constexpr uint8_t kKindNone    = 0;
constexpr uint8_t kKindSmoke   = 1;
constexpr uint8_t kKindMolotov = 2;
constexpr uint8_t kKindFlash   = 3;
constexpr uint8_t kKindHE      = 4;
constexpr uint8_t kKindDecoy   = 5;
constexpr uint8_t kKindFire    = 6;
constexpr uint8_t kKindWeapon  = 7;
constexpr uint8_t kKindKit     = 8;

// ---------------------------------------------------------------------------
// Vec helpers
// ---------------------------------------------------------------------------
inline bool Finite(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline bool IsZero(const Vec3& v) {
    return v.x == 0.f && v.y == 0.f && v.z == 0.f;
}

inline bool ValidWorldPos(const Vec3& v) {
    if (!Finite(v) || IsZero(v)) return false;
    return v.x > -32768.f && v.x < 32768.f &&
           v.y > -32768.f && v.y < 32768.f &&
           v.z > -4096.f && v.z < 16384.f;
}

inline Vec3 Add(const Vec3& a, const Vec3& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline Vec3 Sub(const Vec3& a, const Vec3& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline Vec3 Mul(const Vec3& a, float s) { return { a.x * s, a.y * s, a.z * s }; }
inline float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float Dist3(const Vec3& a, const Vec3& b) {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool ReadVec3(const Memory::Process& proc, uintptr_t addr, Vec3& out) {
    Vec3 v{};
    if (!GameState::ReadChecked(proc, addr, v)) return false;
    if (!Finite(v)) return false;
    out = v;
    return true;
}

bool ReadSceneOrigin(const Memory::Process& proc, uintptr_t ent, Vec3& out) {
    if (!GameState::PlausiblePtr(ent)) return false;
    uintptr_t node = 0;
    if (!GameState::ReadChecked(proc, ent + bo::m_pGameSceneNode, node) ||
        !GameState::PlausiblePtr(node))
        return false;
    Vec3 p{};
    if (!GameState::ReadChecked(proc, node + bo::m_vecAbsOrigin, p)) return false;
    if (!ValidWorldPos(p)) return false;
    out = p;
    return true;
}

// ---------------------------------------------------------------------------
// Classification
// ---------------------------------------------------------------------------
uint8_t ClassifyName(const char* name) {
    if (!name || !name[0]) return kKindNone;
    if (std::strcmp(name, "smokegrenade_projectile") == 0 || std::strcmp(name, "C_SmokeGrenadeProjectile") == 0)
        return kKindSmoke;
    if (std::strcmp(name, "molotov_projectile") == 0 || std::strcmp(name, "C_MolotovProjectile") == 0)
        return kKindMolotov;
    if (std::strcmp(name, "flashbang_projectile") == 0 || std::strcmp(name, "C_FlashbangProjectile") == 0)
        return kKindFlash;
    if (std::strcmp(name, "hegrenade_projectile") == 0 || std::strcmp(name, "C_HEGrenadeProjectile") == 0)
        return kKindHE;
    if (std::strcmp(name, "decoy_projectile") == 0 || std::strcmp(name, "C_DecoyProjectile") == 0)
        return kKindDecoy;
    if (std::strcmp(name, "inferno") == 0 || std::strcmp(name, "C_Inferno") == 0)
        return kKindFire;
    if (std::strncmp(name, "weapon_", 7) == 0)
        return kKindWeapon;
    if (std::strcmp(name, "item_defuser") == 0 || std::strcmp(name, "item_cutters") == 0)
        return kKindKit;
    return kKindNone;
}

bool IsUtilityDefIndex(int def) {
    switch (def) {
    case 43: // flashbang
    case 44: // he grenade
    case 45: // smoke grenade
    case 46: // molotov
    case 47: // decoy
    case 48: // incendiary
        return true;
    default:
        return false;
    }
}

const char* ItemNameForDefIndex(int def) {
    switch (def) {
    case 1: return "Desert Eagle";
    case 2: return "Dual Berettas";
    case 3: return "Five-SeveN";
    case 4: return "Glock-18";
    case 7: return "AK-47";
    case 8: return "AUG";
    case 9: return "AWP";
    case 10: return "FAMAS";
    case 11: return "G3SG1";
    case 13: return "Galil AR";
    case 14: return "M249";
    case 16: return "M4A4";
    case 17: return "MAC-10";
    case 19: return "P90";
    case 23: return "MP5-SD";
    case 24: return "UMP-45";
    case 25: return "XM1014";
    case 26: return "PP-Bizon";
    case 27: return "MAG-7";
    case 28: return "Negev";
    case 29: return "Sawed-Off";
    case 30: return "Tec-9";
    case 31: return "Zeus x27";
    case 32: return "P2000";
    case 33: return "MP7";
    case 34: return "MP9";
    case 35: return "Nova";
    case 36: return "P250";
    case 38: return "SCAR-20";
    case 39: return "SG 553";
    case 40: return "SSG 08";
    case 42: return "Knife";
    case 43: return "Flashbang";
    case 44: return "HE Grenade";
    case 45: return "Smoke Grenade";
    case 46: return "Molotov";
    case 47: return "Decoy";
    case 48: return "Incendiary";
    case 49: return "C4";
    case 59: return "Knife";
    case 60: return "M4A1-S";
    case 61: return "USP-S";
    case 63: return "CZ75-Auto";
    case 64: return "R8 Revolver";
    case 500: return "Bayonet";
    case 501: return "Flip Knife";
    case 502: return "Gut Knife";
    case 503: return "Karambit";
    case 504: return "M9 Bayonet";
    case 505: return "Huntsman Knife";
    case 506: return "Falchion Knife";
    case 507: return "Bowie Knife";
    case 508: return "Butterfly Knife";
    case 509: return "Shadow Daggers";
    case 510: return "Paracord Knife";
    case 511: return "Survival Knife";
    case 512: return "Ursus Knife";
    case 513: return "Navaja Knife";
    case 514: return "Nomad Knife";
    case 515: return "Stiletto Knife";
    case 516: return "Talon Knife";
    case 517: return "Skeleton Knife";
    case 518: return "Kukri Knife";
    default: return "";
    }
}

// ---------------------------------------------------------------------------
// Ballistic landing prediction (gravity 320, elasticity 0.45, ground plane)
// ---------------------------------------------------------------------------
struct BallisticResult {
    bool valid = false;
    bool onGround = false;
    Vec3 end{};
    float time = 0.f;
    std::vector<Vec3> points;
};

BallisticResult SimulateBallistic(GrenadeType type, Vec3 position, Vec3 velocity, float groundZ) {
    BallisticResult res;
    if (!Finite(position) || !Finite(velocity) || !std::isfinite(groundZ)) return res;

    res.points.reserve(static_cast<size_t>(kLandingMaxTicks) + 1);
    res.points.push_back(position);

    Vec3 pos = position;
    Vec3 vel = velocity;
    bool detonated = false;
    bool touchedGround = false;
    float time = 0.f;

    for (int tick = 0; tick < kLandingMaxTicks; ++tick) {
        const float newZ = vel.z - kLandingGravity * kLandingTickInterval;
        const Vec3 delta{ vel.x * kLandingTickInterval,
                          vel.y * kLandingTickInterval,
                          (vel.z + newZ) * 0.5f * kLandingTickInterval };
        vel.z = newZ;

        bool hitGround = false;
        const Vec3 end = Add(pos, delta);

        if (end.z <= groundZ) {
            hitGround = true;
            touchedGround = true;

            float frac = 1.f;
            const float dz = pos.z - end.z;
            if (pos.z > groundZ && dz > 1e-6f)
                frac = (pos.z - groundZ) / dz;
            frac = std::clamp(frac, 0.f, 1.f);

            Vec3 hitPos = Add(pos, Mul(delta, frac));
            hitPos.z = groundZ;

            // Ground normal is straight up: reflect z, keep xy, then apply elasticity.
            Vec3 bounced{ vel.x * kLandingElasticity,
                          vel.y * kLandingElasticity,
                          -vel.z * kLandingElasticity };
            float speedSqr = Dot(bounced, bounced);
            if (speedSqr < kLandingMinBounceSpeed * kLandingMinBounceSpeed) {
                bounced = { 0.f, 0.f, 0.f };
            } else if (speedSqr > kLandingDampSpeedSqr && bounced.z > 0.f) {
                const float along = bounced.z / std::sqrt(speedSqr);
                if (along > kLandingDampAlong) {
                    const float scale = 1.f - along + kLandingDampAlong;
                    bounced.x *= scale;
                    bounced.y *= scale;
                    bounced.z *= scale;
                }
            }
            vel = bounced;

            const float rest = (1.f - frac) * kLandingTickInterval;
            pos = Add(hitPos, Mul(bounced, rest));
            if (pos.z < groundZ) pos.z = groundZ;
        } else {
            pos = end;
        }

        const bool checkTick = (tick % kDetonateCheckTicks) == 0;
        const float t = static_cast<float>(tick + 1) * kLandingTickInterval;
        bool det = false;

        switch (type) {
        case GrenadeType::Smoke:
        case GrenadeType::Decoy: {
            const float horizontalSqr = vel.x * vel.x + vel.y * vel.y;
            det = horizontalSqr < 0.01f && checkTick;
            break;
        }
        case GrenadeType::Molotov:
            det = hitGround || (t > kFuseMolotov && checkTick);
            break;
        default:
            det = t > kFuseHeFlash && checkTick;
            break;
        }

        res.points.push_back(pos);
        if (det) {
            detonated = true;
            time = t;
            break;
        }
    }

    if (!detonated)
        time = static_cast<float>(kLandingMaxTicks) * kLandingTickInterval;

    res.end = res.points.back();
    res.time = time;
    res.onGround = touchedGround && res.end.z <= groundZ + 0.5f;
    res.valid = res.points.size() >= 2;
    return res;
}

// ---------------------------------------------------------------------------
// Draw helpers
// ---------------------------------------------------------------------------
constexpr float kTwoPi = 6.28318530718f;

inline float Clamp01(float v) {
    return v < 0.f ? 0.f : (v > 1.f ? 1.f : v);
}

ImU32 ColorFromFloats(const float c[4], float alphaMul = 1.f) {
    const float r = Clamp01(c[0]);
    const float g = Clamp01(c[1]);
    const float b = Clamp01(c[2]);
    const float a = Clamp01(c[3] * Clamp01(alphaMul));
    return IM_COL32(static_cast<int>(r * 255.f + 0.5f),
                    static_cast<int>(g * 255.f + 0.5f),
                    static_cast<int>(b * 255.f + 0.5f),
                    static_cast<int>(a * 255.f + 0.5f));
}

ImU32 WithAlpha(ImU32 color, float alpha) {
    const int oldA = static_cast<int>((color >> IM_COL32_A_SHIFT) & 0xFF);
    int a = static_cast<int>(static_cast<float>(oldA) * Clamp01(alpha) + 0.5f);
    if (a < 0) a = 0;
    if (a > 255) a = 255;
    return (color & ~static_cast<ImU32>(IM_COL32_A_MASK)) |
           (static_cast<ImU32>(a) << IM_COL32_A_SHIFT);
}

bool ProjectPoint(const Matrix4x4& vm, const Vec3& p, int W, int H, ImVec2& out) {
    if (W <= 0 || H <= 0) return false;
    const float cx = vm.m[0][0] * p.x + vm.m[0][1] * p.y + vm.m[0][2] * p.z + vm.m[0][3];
    const float cy = vm.m[1][0] * p.x + vm.m[1][1] * p.y + vm.m[1][2] * p.z + vm.m[1][3];
    const float cw = vm.m[3][0] * p.x + vm.m[3][1] * p.y + vm.m[3][2] * p.z + vm.m[3][3];
    if (!(cw > 0.05f)) return false;
    const float inv = 1.f / cw;
    const float hw = static_cast<float>(W) * 0.5f;
    const float hh = static_cast<float>(H) * 0.5f;
    out.x = hw + cx * inv * hw;
    out.y = hh - cy * inv * hh;
    return std::isfinite(out.x) && std::isfinite(out.y);
}

ImVec2 MeasureText(ImFont* font, float size, const char* text) {
    if (!text || !text[0] || !(size > 0.f)) return ImVec2(0.f, 0.f);
    if (font) return font->CalcTextSizeA(size, FLT_MAX, 0.f, text);
    ImVec2 s = ImGui::CalcTextSize(text);
    if (s.y > 0.001f) {
        const float k = size / s.y;
        s.x *= k;
        s.y = size;
    }
    return s;
}

void AddTextShadow(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* text,
                   ImU32 shadow = IM_COL32(0, 0, 0, 200)) {
    if (!dl || !text || !text[0]) return;
    const ImVec2 sp(pos.x + 1.f, pos.y + 1.f);
    if (font) {
        dl->AddText(font, size, sp, shadow, text);
        dl->AddText(font, size, pos, col, text);
    } else {
        dl->AddText(sp, shadow, text);
        dl->AddText(pos, col, text);
    }
}

void AppendPart(char* buf, size_t cap, size_t& len, const char* part) {
    if (!buf || cap == 0 || !part || !part[0]) return;
    if (len > 0 && len + 1 < cap) buf[len++] = ' ';
    const int n = std::snprintf(buf + len, cap - len, "%s", part);
    if (n > 0) {
        len += static_cast<size_t>(n);
        if (len >= cap) len = cap - 1;
    }
    buf[len] = '\0';
}

int GrenadeColorSlot(GrenadeType type) {
    switch (type) {
    case GrenadeType::Smoke: return 0;
    case GrenadeType::Molotov:
    case GrenadeType::Fire: return 1;
    case GrenadeType::Flash: return 2;
    case GrenadeType::HE: return 3;
    case GrenadeType::Decoy: return 4;
    default: return 3;
    }
}

const char* GrenadeFullName(GrenadeType type) {
    switch (type) {
    case GrenadeType::Smoke: return "Smoke";
    case GrenadeType::Molotov: return "Molotov";
    case GrenadeType::Flash: return "Flashbang";
    case GrenadeType::HE: return "HE Grenade";
    case GrenadeType::Decoy: return "Decoy";
    case GrenadeType::Fire: return "Fire";
    default: return "Grenade";
    }
}

const char* GrenadeBadge(GrenadeType type) {
    switch (type) {
    case GrenadeType::Smoke: return "SMK";
    case GrenadeType::Molotov: return "MOL";
    case GrenadeType::Flash: return "FLS";
    case GrenadeType::HE: return "HE";
    case GrenadeType::Decoy: return "DEC";
    case GrenadeType::Fire: return "FIR";
    default: return "GRN";
    }
}

bool DrawGroundCircle(ImDrawList* dl, const Matrix4x4& view, int W, int H,
                      const Vec3& center, float radius, ImU32 color, int segments,
                      bool filled, bool glow) {
    if (!dl || !(radius > 0.f)) return false;
    segments = std::clamp(segments, 6, 96);

    std::vector<ImVec2> points;
    points.reserve(static_cast<size_t>(segments));

    auto project = [&](float r) {
        points.clear();
        bool complete = true;
        for (int i = 0; i < segments; ++i) {
            const float angle = kTwoPi * static_cast<float>(i) / static_cast<float>(segments);
            const Vec3 point{ center.x + std::cos(angle) * r,
                              center.y + std::sin(angle) * r,
                              center.z };
            ImVec2 screen{};
            if (!ProjectPoint(view, point, W, H, screen)) {
                complete = false;
                continue;
            }
            points.push_back(screen);
        }
        return complete && points.size() >= 3;
    };

    if (!project(radius)) return false;

    if (glow) {
        const ImDrawFlags saved = dl->Flags;
        dl->Flags &= ~static_cast<ImDrawFlags>(ImDrawListFlags_AntiAliasedFill);
        for (int ring = 1; ring <= 5; ++ring) {
            if (project(radius * (1.f - static_cast<float>(ring) * 0.17f))) {
                dl->AddConvexPolyFilled(points.data(), static_cast<int>(points.size()),
                                        WithAlpha(color, 0.07f));
            }
        }
        dl->Flags = saved;
        project(radius);
        const int n = static_cast<int>(points.size());
        dl->AddPolyline(points.data(), n, WithAlpha(color, 0.08f), 9.f, ImDrawFlags_Closed);
        dl->AddPolyline(points.data(), n, WithAlpha(color, 0.18f), 4.5f, ImDrawFlags_Closed);
    }

    if (points.size() < 3) return false;
    const int n = static_cast<int>(points.size());
    if (filled) {
        dl->AddConvexPolyFilled(points.data(), n, WithAlpha(color, glow ? 0.10f : 0.12f));
    }
    dl->AddPolyline(points.data(), n, WithAlpha(color, glow ? 0.95f : 0.80f), 1.5f, ImDrawFlags_Closed);
    return true;
}

void DrawBombBox3D(ImDrawList* dl, const Matrix4x4& view, int W, int H, const Vec3& pos, ImU32 color) {
    if (!dl || !ValidWorldPos(pos)) return;

    constexpr float hx = 5.f, hy = 5.f, hz = 2.5f;
    const Vec3 corners[8] = {
        { pos.x - hx, pos.y - hy, pos.z - hz },
        { pos.x + hx, pos.y - hy, pos.z - hz },
        { pos.x + hx, pos.y + hy, pos.z - hz },
        { pos.x - hx, pos.y + hy, pos.z - hz },
        { pos.x - hx, pos.y - hy, pos.z + hz },
        { pos.x + hx, pos.y - hy, pos.z + hz },
        { pos.x + hx, pos.y + hy, pos.z + hz },
        { pos.x - hx, pos.y + hy, pos.z + hz },
    };

    ImVec2 projected[8]{};
    bool visible[8]{};
    int visibleCount = 0;
    for (int i = 0; i < 8; ++i) {
        visible[i] = ProjectPoint(view, corners[i], W, H, projected[i]);
        if (visible[i]) ++visibleCount;
    }
    if (visibleCount == 0) return;

    static constexpr int edges[12][2] = {
        { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 },
        { 4, 5 }, { 5, 6 }, { 6, 7 }, { 7, 4 },
        { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 },
    };
    const ImU32 shadow = IM_COL32(0, 0, 0, 170);
    for (const auto& edge : edges) {
        const int a = edge[0];
        const int b = edge[1];
        if (!visible[a] || !visible[b]) continue;
        dl->AddLine(projected[a], projected[b], shadow, 2.8f);
        dl->AddLine(projected[a], projected[b], color, 1.4f);
    }
}

// Icon slug for a dropped item, matching the PNG assets in Resources/weapons.
// Weapons get their own icon; other categories share one asset each.
const char* ItemIconSlug(int category, int defIndex) {
    if (category == 0) { // Weapon
        static const struct { int def; const char* slug; } kTable[] = {
            { 1, "deagle" }, { 2, "elite" }, { 3, "fiveseven" }, { 4, "glock" },
            { 7, "ak47" }, { 8, "aug" }, { 9, "awp" }, { 10, "famas" },
            { 11, "g3sg1" }, { 13, "galilar" }, { 14, "m249" }, { 16, "m4a1" },
            { 17, "mac10" }, { 19, "p90" }, { 23, "mp5sd" }, { 24, "ump45" },
            { 25, "xm1014" }, { 26, "bizon" }, { 27, "mag7" }, { 28, "negev" },
            { 29, "sawedoff" }, { 30, "tec9" }, { 31, "zeus" }, { 32, "p2000" },
            { 33, "mp7" }, { 34, "mp9" }, { 35, "nova" }, { 36, "p250" },
            { 38, "scar20" }, { 39, "sg556" }, { 40, "ssg08" }, { 61, "usp_silencer" },
            { 63, "cz75a" }, { 64, "revolver" }, { 60, "m4a1_silencer" },
        };
        for (const auto& e : kTable)
            if (e.def == defIndex) return e.slug;
        // Knives: knife_<def>.png, generic knife.png otherwise.
        if ((defIndex >= 500 && defIndex < 600) || defIndex == 42 || defIndex == 59)
            return nullptr; // resolved as knife_<def> by the caller
        return "knife";
    }
    if (category == 2) return "c4";
    if (category == 3) return "defuser";
    return "flashbang"; // utility placeholder
}

// Loads (and caches) a weapon PNG for the item ESP. Keyed by slug, same WIC
// pipeline as the GUI icons but with an independent cache that never touches
// the menu loader (WorldEsp lives longer than the GUI device).
UiIcons::Texture* ItemIconTexture(ID3D11Device* device, const char* slug) {
    if (!device || !slug || !slug[0]) return nullptr;
    static std::unordered_map<std::string, UiIcons::Texture> s_cache;
    auto it = s_cache.find(slug);
    if (it != s_cache.end()) return it->second.srv ? &it->second : nullptr;
    char rel[MAX_PATH];
    std::snprintf(rel, sizeof(rel), "weapons\\%s.png", slug);
    auto resolve = [&](char* out, size_t outSz) -> bool {
        static const char* const kRels[] = {
            "Resources\\%s", "..\\Resources\\%s", "CS2\\Resources\\%s",
            "..\\CS2\\Resources\\%s", "%s"
        };
        char mod[MAX_PATH];
        if (!GetModuleFileNameA(nullptr, mod, MAX_PATH)) return false;
        char* slash = strrchr(mod, '\\');
        if (!slash) slash = strrchr(mod, '/');
        if (slash) *slash = 0;
        for (const char* r : kRels) {
            char relBuf[MAX_PATH];
            std::snprintf(relBuf, sizeof(relBuf), r, rel);
            std::snprintf(out, outSz, "%s\\%s", mod, relBuf);
            FILE* f = fopen(out, "rb");
            if (f) { fclose(f); return true; }
        }
        return false;
    };
    char path[MAX_PATH];
    if (!resolve(path, sizeof(path))) {
        s_cache.emplace(slug, UiIcons::Texture{});
        return nullptr;
    }
    wchar_t wpath[MAX_PATH];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, MAX_PATH)) return nullptr;
    auto res = s_cache.emplace(slug, UiIcons::Texture{});
    if (!UiIcons::LoadPngWic(device, wpath, res.first->second)) {
        res.first->second = UiIcons::Texture{};
        return nullptr;
    }
    return &res.first->second;
}

void DrawItemGlyph(ImDrawList* dl, ImVec2 c, float s, ItemCategory cat, int defIndex, ImU32 col) {
    if (!dl) return;
    const float r = std::max(3.f, s * 0.5f);
    const float th = std::max(1.4f, s * 0.11f);
    auto P = [&](float nx, float ny) { return ImVec2(c.x + nx * r, c.y + ny * r); };
    auto line = [&](float x1, float y1, float x2, float y2) {
        dl->AddLine(P(x1, y1), P(x2, y2), col, th);
    };
    auto rect = [&](float x1, float y1, float x2, float y2) {
        dl->AddRectFilled(P(x1, y1), P(x2, y2), col);
    };

    switch (cat) {
    case ItemCategory::Weapon: {
        const bool knife = (defIndex >= 500 && defIndex < 600) || defIndex == 42 || defIndex == 59;
        const bool pistol = defIndex == 1 || defIndex == 2 || defIndex == 3 || defIndex == 4 ||
                            defIndex == 30 || defIndex == 31 || defIndex == 32 || defIndex == 36 ||
                            defIndex == 61 || defIndex == 63 || defIndex == 64;
        const bool sniper = defIndex == 9 || defIndex == 11 || defIndex == 38 || defIndex == 40;
        const bool smg = defIndex == 17 || defIndex == 19 || defIndex == 23 || defIndex == 24 ||
                         defIndex == 33 || defIndex == 34;
        const bool shotgun = defIndex == 25 || defIndex == 27 || defIndex == 29 || defIndex == 35;
        const bool lmg = defIndex == 14 || defIndex == 28;

        if (knife) {
            line(-0.82f, 0.62f, -0.22f, 0.02f);
            dl->AddTriangleFilled(P(-0.28f, 0.08f), P(0.85f, -0.55f), P(0.55f, 0.38f), col);
        } else if (pistol) {
            rect(-0.85f, -0.45f, 0.85f, -0.05f);
            rect(-0.60f, -0.05f, -0.20f, 0.80f);
            line(-0.20f, 0.08f, 0.45f, 0.08f);
        } else if (sniper) {
            line(-0.95f, 0.15f, 0.95f, -0.15f);
            rect(-0.28f, -0.58f, 0.45f, -0.30f);
            rect(-0.95f, 0.02f, -0.52f, 0.50f);
            line(0.15f, -0.15f, 0.35f, 0.35f);
        } else if (smg) {
            rect(-0.62f, -0.35f, 0.45f, 0.05f);
            line(0.45f, -0.15f, 0.92f, -0.15f);
            rect(-0.38f, 0.05f, -0.12f, 0.68f);
            rect(0.00f, 0.05f, 0.25f, 0.55f);
        } else if (shotgun) {
            line(-0.92f, -0.05f, 0.95f, -0.22f);
            line(-0.92f, 0.15f, 0.95f, -0.02f);
            rect(-0.35f, 0.08f, 0.28f, 0.38f);
            rect(-0.92f, 0.00f, -0.55f, 0.48f);
        } else if (lmg) {
            rect(-0.68f, -0.38f, 0.42f, 0.08f);
            line(-0.25f, 0.08f, 0.95f, -0.10f);
            dl->AddCircleFilled(P(0.05f, 0.38f), r * 0.36f, col, 12);
            line(-0.45f, 0.08f, -0.72f, 0.75f);
            line(0.30f, 0.08f, 0.62f, 0.72f);
        } else {
            // Default rifle silhouette (AK / M4 / Galil / FAMAS / AUG / SG).
            rect(-0.70f, -0.26f, 0.36f, 0.08f);
            line(0.36f, -0.09f, 0.95f, -0.09f);
            line(-0.70f, 0.00f, -0.95f, 0.45f);
            line(-0.95f, 0.45f, -0.70f, 0.32f);
            rect(-0.06f, 0.08f, 0.22f, 0.68f);
            rect(0.22f, 0.08f, 0.40f, 0.48f);
        }
        break;
    }
    case ItemCategory::Utility:
        dl->AddCircle(c, r * 0.55f, col, 12, th);
        rect(-0.20f, -0.95f, 0.22f, -0.58f);
        line(0.20f, -0.82f, 0.72f, -0.92f);
        line(0.05f, -0.55f, 0.05f, -0.35f);
        break;
    case ItemCategory::Bomb:
        dl->AddRect(P(-0.82f, -0.55f), P(0.82f, 0.55f), col, r * 0.12f, th, 0);
        rect(-0.58f, -0.36f, 0.14f, -0.06f);
        dl->AddCircleFilled(P(0.44f, -0.20f), r * 0.12f, col, 8);
        dl->AddCircleFilled(P(0.44f, 0.14f), r * 0.12f, col, 8);
        line(-0.55f, 0.26f, 0.14f, 0.26f);
        break;
    case ItemCategory::Kit:
        line(-0.78f, -0.65f, 0.15f, -0.05f);
        line(-0.78f, 0.65f, 0.15f, 0.05f);
        dl->AddCircle(P(0.14f, 0.f), r * 0.17f, col, 10, th);
        line(0.26f, -0.08f, 0.86f, -0.50f);
        line(0.26f, 0.08f, 0.86f, 0.50f);
        break;
    }
}

} // namespace

// ---------------------------------------------------------------------------
// System
// ---------------------------------------------------------------------------
void System::Reset() {
    grenades_.clear();
    items_.clear();
    tracked_.clear();
    nameKinds_.clear();
    chunkBuf_.clear();
    lastEntityList_ = 0;
    now_ = 0.0;
    kindsCleared_ = -1.0;
    localOrigin_ = {};
    localOriginValid_ = false;
    localGrounded_ = false;
    lastGroundZ_ = 0.f;
    lastGroundValid_ = false;
    plantedBombValid_ = false;
    plantedBombPos_ = {};
}

uint8_t System::ClassifyEntity(const Memory::Process& proc, uintptr_t namePtr, uintptr_t classInfo) {
    const uintptr_t key = namePtr ? namePtr : classInfo;
    if (!key) return kKindNone;

    auto it = nameKinds_.find(key);
    if (it != nameKinds_.end()) return it->second;

    uint8_t result = kKindNone;
    char name[64]{};

    if (namePtr && GameState::PlausibleAddr(namePtr) && proc.Read(namePtr, name, sizeof(name) - 1)) {
        name[sizeof(name) - 1] = '\0';
        result = ClassifyName(name);
    }

    if (result == kKindNone && classInfo && GameState::PlausiblePtr(classInfo)) {
        uintptr_t binding = 0;
        uintptr_t classNamePtr = 0;
        if (GameState::ReadChecked(proc, classInfo + kClassInfoBinding, binding) &&
            GameState::PlausiblePtr(binding) &&
            GameState::ReadChecked(proc, binding + kBindingName, classNamePtr) &&
            GameState::PlausibleAddr(classNamePtr)) {
            char className[64]{};
            if (proc.Read(classNamePtr, className, sizeof(className) - 1)) {
                className[sizeof(className) - 1] = '\0';
                result = ClassifyName(className);
            }
        }
    }

    if (nameKinds_.size() > 4096)
        nameKinds_.clear();
    nameKinds_.emplace(key, result);
    return result;
}

float System::EstimateGroundZ(const Memory::Process& proc, uintptr_t entityList, uintptr_t ent,
                              const Vec3& start) const {
    // 1) The thrower, when they are still standing on the ground.
    if (ent && entityList) {
        uint32_t owner = 0;
        if (GameState::ReadChecked(proc, ent + kM_hOwnerEntity, owner) &&
            owner != 0 && owner != kInvalidHandle) {
            const uintptr_t pawn = GameState::ResolveHandle(proc, entityList, owner);
            if (GameState::PlausiblePtr(pawn)) {
                Vec3 origin{};
                if (ReadSceneOrigin(proc, pawn, origin)) {
                    uint32_t flags = 0;
                    if (GameState::ReadChecked(proc, pawn + bo::m_fFlags, flags) && (flags & 1u))
                        return origin.z;
                }
            }
        }
    }

    // 2) The local pawn's last grounded origin.
    if (localGrounded_ && lastGroundValid_)
        return lastGroundZ_;
    if (lastGroundValid_)
        return lastGroundZ_;
    if (localOriginValid_)
        return localOrigin_.z;

    // 3) Last resort: assume the throw started about eye height above the floor.
    if (std::isfinite(start.z))
        return start.z - 64.f;
    return 0.f;
}

void System::UpdatePlantedBomb(const Memory::Process& proc, uintptr_t clientBase) {
    plantedBombValid_ = false;
    plantedBombPos_ = {};

    if (!clientBase || !bo::IsSet(bo::dwPlantedC4)) return;

    uintptr_t c4 = 0;
    if (!GameState::ReadChecked(proc, clientBase + bo::dwPlantedC4, c4) ||
        !GameState::PlausiblePtr(c4))
        return;

    uint8_t ticking = 0;
    uint8_t defused = 0;
    uint8_t exploded = 0;
    if (!GameState::ReadChecked(proc, c4 + bo::C_PlantedC4_m_bBombTicking, ticking) ||
        !GameState::ReadChecked(proc, c4 + bo::C_PlantedC4_m_bBombDefused, defused) ||
        !GameState::ReadChecked(proc, c4 + bo::C_PlantedC4_m_bHasExploded, exploded))
        return;
    if (!ticking || defused || exploded) return;

    Vec3 pos{};
    if (!ReadSceneOrigin(proc, c4, pos)) return;

    plantedBombPos_ = pos;
    plantedBombValid_ = true;
}

void System::ReadGrenade(const Memory::Process& proc, uintptr_t entityList, uintptr_t ent,
                         GrenadeType type, double now) {
    if (grenades_.size() >= kMaxGrenades) return;
    if (!GameState::PlausiblePtr(ent)) return;

    auto [it, inserted] = tracked_.try_emplace(ent);
    TrackedGrenade& st = it->second;
    if (inserted) {
        st.type = type;
        st.firstSeen = now;
    } else if (st.type != type) {
        st = TrackedGrenade{};
        st.type = type;
        st.firstSeen = now;
    }
    st.seen = true;

    GrenadeInfo g;
    g.type = type;
    g.entity = ent;

    uint8_t team = 0;
    if (GameState::ReadChecked(proc, ent + bo::m_iTeamNum, team))
        g.team = static_cast<int>(team);

    Vec3 pos{};
    bool hasPos = ReadSceneOrigin(proc, ent, pos);

    if (type == GrenadeType::Smoke) {
        uint8_t didSmoke = 0;
        if (GameState::ReadChecked(proc, ent + bo::m_bDidSmokeEffect, didSmoke) && didSmoke != 0) {
            Vec3 det{};
            if (ReadVec3(proc, ent + bo::m_vSmokeDetonationPos, det) && ValidWorldPos(det)) {
                pos = det;
                hasPos = true;
            }
            if (!st.detonated) {
                st.detonated = true;
                st.detonatedAt = now;
            }
            g.smokePopped = true;
            g.detonated = true;
            g.duration = kSmokeDuration;
            float elapsed = static_cast<float>(now - st.detonatedAt);
            if (!std::isfinite(elapsed) || elapsed < 0.f) elapsed = 0.f;
            g.timeLeft = std::max(0.f, kSmokeDuration - elapsed);
        }
    } else if (type == GrenadeType::Fire) {
        float lifetime = 0.f;
        if (!GameState::ReadChecked(proc, ent + kM_nFireLifetime, lifetime) ||
            !(lifetime > 1.f && lifetime < 30.f))
            lifetime = kFireDuration;

        float elapsed = static_cast<float>(now - st.firstSeen);
        if (!std::isfinite(elapsed) || elapsed < 0.f) elapsed = 0.f;
        const float timeLeft = lifetime - elapsed;
        if (timeLeft <= 0.f) return;

        int count = 0;
        if (GameState::ReadChecked(proc, ent + kM_fireCount, count)) {
            count = std::clamp(count, 0, kMaxFireCount);
        } else {
            count = 0;
        }

        Vec3 center{};
        if (count > 0) {
            Vec3 positions[kMaxFires]{};
            if (proc.Read(ent + kM_firePositions, positions,
                          sizeof(Vec3) * static_cast<size_t>(count))) {
                for (int i = 0; i < count; ++i) {
                    const Vec3& fire = positions[i];
                    if (!ValidWorldPos(fire)) continue;
                    g.fires.push_back(fire);
                    center = Add(center, fire);
                }
            }
        }

        if (!g.fires.empty()) {
            const float inv = 1.f / static_cast<float>(g.fires.size());
            pos = Mul(center, inv);
            hasPos = ValidWorldPos(pos);
        }

        float halfWidth = 0.f;
        if (GameState::ReadChecked(proc, ent + kM_maxFireHalfWidth, halfWidth) &&
            halfWidth > 10.f && halfWidth < 80.f) {
            g.fireRadius = halfWidth;
        } else {
            g.fireRadius = kFireHalfWidth;
        }

        st.detonated = true;
        g.detonated = true;
        g.duration = lifetime;
        g.timeLeft = std::max(0.f, timeLeft);
    } else {
        uint8_t effectBegan = 0;
        int32_t tickBegin = 0;
        if ((GameState::ReadChecked(proc, ent + kM_bExplodeEffectBegan, effectBegan) && effectBegan != 0) ||
            (GameState::ReadChecked(proc, ent + kM_nExplodeEffectTickBegin, tickBegin) && tickBegin > 0))
            return;
    }

    if (!hasPos || !ValidWorldPos(pos))
        return;

    g.pos = pos;
    g.hasPos = true;

    // A decoy lies where it landed until it goes off: once it stays still its flight is over.
    if (type == GrenadeType::Decoy && !st.rested) {
        const bool hasLast = ValidWorldPos(st.lastPos);
        if (!hasLast || Dist3(pos, st.lastPos) > kDecoyStillDistance) {
            st.stillSince = now;
        } else if (now - st.stillSince > kDecoyRestSeconds) {
            st.rested = true;
            st.landingOver = true;
            st.trail.clear();
        }
    }

    const bool flying = !g.detonated && !st.rested;
    g.flying = flying;

    // Landing prediction: simulated once from the real throw.
    if (flying && type != GrenadeType::Fire && !st.landingSimulated) {
        Vec3 start{};
        Vec3 velocity{};
        if (ReadVec3(proc, ent + kM_vInitialPosition, start) && ValidWorldPos(start) &&
            ReadVec3(proc, ent + kM_vInitialVelocity, velocity) && !IsZero(velocity)) {
            const float groundZ = EstimateGroundZ(proc, entityList, ent, start);
            BallisticResult sim = SimulateBallistic(type, start, velocity, groundZ);
            st.landingSimulated = true;
            st.landingOver = false;
            st.landingValid = sim.valid;
            st.landingOnGround = sim.onGround;
            st.landingPoints = std::move(sim.points);
            st.landingTime = sim.time;
            st.landingEnd = sim.end;
            st.landingFrom = 0;
            st.landingOffset = -1.f;
        }
    }

    if (flying && st.landingValid && !st.landingOver) {
        const auto& points = st.landingPoints;
        if (points.size() >= 2) {
            size_t closest = st.landingFrom < points.size() ? st.landingFrom : points.size() - 1;
            float closestDistance = FLT_MAX;
            for (size_t i = closest; i < points.size(); ++i) {
                const float d = Dist3(points[i], pos);
                if (d < closestDistance) {
                    closestDistance = d;
                    closest = i;
                }
            }

            const float tickTime = st.landingTime / static_cast<float>(points.size() - 1);
            const float sinceFirst = static_cast<float>(now - st.firstSeen);
            if (st.landingOffset < 0.f)
                st.landingOffset = static_cast<float>(closest) * tickTime - sinceFirst;

            const float timeLeft = st.landingTime - (st.landingOffset + sinceFirst);
            const bool wasValidLast = ValidWorldPos(st.lastPos);
            const bool resting = wasValidLast && Dist3(pos, st.lastPos) < 0.5f &&
                                 Dist3(pos, st.landingEnd) < kLandingRestDistance;
            const bool outOfTime = st.landingTime > 0.f && timeLeft <= 0.f;

            if (resting || outOfTime || closestDistance > kLandingMaxError) {
                st.landingOver = true;
            } else {
                st.landingFrom = closest;
                g.hasLanding = true;
                g.landing.valid = true;
                g.landing.onGround = st.landingOnGround;
                g.landing.end = st.landingEnd;
                g.landing.time = st.landingTime;
                g.landing.timeLeft = std::max(0.f, timeLeft);
                g.landing.from = closest;
                g.landing.points = points;
            }
        }
    }

    // Flight path, recorded only while still in the air.
    if (flying) {
        const bool moved = st.trail.empty() || Dist3(st.trail.back(), pos) > kTrailMinDistance;
        if (moved && st.trail.size() < kTrailMaxPoints)
            st.trail.push_back(pos);
    }

    st.lastPos = pos;
    g.trail = st.trail;
    g.distanceM = localOriginValid_ ? Dist3(pos, localOrigin_) * 0.0254f : 0.f;

    grenades_.push_back(std::move(g));
}

void System::ReadItem(const Memory::Process& proc, uintptr_t ent, bool kit) {
    if (items_.size() >= kMaxItems) return;
    if (!GameState::PlausiblePtr(ent)) return;

    // Held / equipped items keep an owner handle; only unowned drops have INVALID_HANDLE.
    uint32_t owner = 0;
    if (!GameState::ReadChecked(proc, ent + kM_hOwnerEntity, owner)) return;
    if (owner != kInvalidHandle) return;

    Vec3 pos{};
    if (!ReadSceneOrigin(proc, ent, pos)) return;

    ItemInfo item;
    item.entity = ent;
    item.pos = pos;
    item.ammo = -1;
    item.distanceM = localOriginValid_ ? Dist3(pos, localOrigin_) * 0.0254f : 0.f;

    if (kit) {
        item.category = ItemCategory::Kit;
        item.defIndex = 0;
        std::snprintf(item.name, sizeof(item.name), "%s", "Defuse Kit");
    } else {
        uint16_t defIndex = 0;
        const uintptr_t addr = ent + bo::C_EconEntity_m_AttributeManager +
                               bo::C_AttributeContainer_m_Item +
                               bo::C_EconItemView_m_iItemDefinitionIndex;
        if (!GameState::ReadChecked(proc, addr, defIndex)) return;
        if (defIndex == 0 || defIndex > 5000) return;

        item.defIndex = static_cast<int>(defIndex);
        if (item.defIndex == kDefIndexC4)
            item.category = ItemCategory::Bomb;
        else if (IsUtilityDefIndex(item.defIndex))
            item.category = ItemCategory::Utility;
        else
            item.category = ItemCategory::Weapon;

        const char* displayName = ItemNameForDefIndex(item.defIndex);
        if (displayName && displayName[0]) {
            std::snprintf(item.name, sizeof(item.name), "%s", displayName);
        } else {
            std::snprintf(item.name, sizeof(item.name), "Weapon %d", item.defIndex);
        }

        if (item.category == ItemCategory::Weapon) {
            int32_t ammo = -1;
            if (GameState::ReadChecked(proc, ent + kM_iClip1, ammo) && ammo >= 0 && ammo <= 999)
                item.ammo = ammo;
        }
    }

    items_.push_back(item);
}

void System::Update(const Memory::Process& proc, uintptr_t clientBase, uintptr_t entityList,
                    const Silenzio::Offsets& offs, uintptr_t localPawn, float dt) {
    (void)offs;
    grenades_.clear();
    items_.clear();

    if (!proc.IsAttached() || !clientBase || !GameState::PlausibleAddr(clientBase) ||
        !GameState::PlausiblePtr(entityList) || !std::isfinite(dt) || dt < 0.f || dt > 5.f) {
        Reset();
        return;
    }

    now_ += static_cast<double>(dt);

    if (lastEntityList_ != entityList) {
        tracked_.clear();
        grenades_.clear();
        items_.clear();
        nameKinds_.clear();
        plantedBombValid_ = false;
        plantedBombPos_ = {};
        localOrigin_ = {};
        localOriginValid_ = false;
        localGrounded_ = false;
        lastGroundZ_ = 0.f;
        lastGroundValid_ = false;
        lastEntityList_ = entityList;
        kindsCleared_ = now_;
    }

    if (kindsCleared_ < 0.0 || now_ - kindsCleared_ >= kNameCacheLifetime) {
        nameKinds_.clear();
        kindsCleared_ = now_;
    }

    // Local pawn origin / grounded state (distance + approximate ground plane).
    localOriginValid_ = false;
    localGrounded_ = false;
    if (GameState::PlausiblePtr(localPawn)) {
        Vec3 origin{};
        if (ReadSceneOrigin(proc, localPawn, origin)) {
            localOrigin_ = origin;
            localOriginValid_ = true;
            uint32_t flags = 0;
            if (GameState::ReadChecked(proc, localPawn + bo::m_fFlags, flags) && (flags & 1u)) {
                localGrounded_ = true;
                lastGroundZ_ = origin.z;
                lastGroundValid_ = true;
            }
        }
    }

    for (auto& entry : tracked_)
        entry.second.seen = false;

    chunkBuf_.resize(kIdentitySize * static_cast<size_t>(kChunkSize));

    for (int chunk = 0; chunk < kChunkCount; ++chunk) {
        uintptr_t chunkAddress = 0;
        const uintptr_t chunkSlot = entityList + bo::entityList_listOffset +
                                    8u * static_cast<uintptr_t>(chunk);
        if (!GameState::ReadChecked(proc, chunkSlot, chunkAddress) ||
            !GameState::PlausiblePtr(chunkAddress))
            continue;
        if (!proc.Read(chunkAddress, chunkBuf_.data(), chunkBuf_.size()))
            continue;

        for (int i = 0; i < kChunkSize; ++i) {
            const uint8_t* identity = chunkBuf_.data() +
                                      kIdentitySize * static_cast<size_t>(i);
            uintptr_t ent = 0;
            uintptr_t classInfo = 0;
            uintptr_t namePtr = 0;
            std::memcpy(&ent, identity + kIdentityEntity, sizeof(ent));
            std::memcpy(&classInfo, identity + kIdentityClassInfo, sizeof(classInfo));
            std::memcpy(&namePtr, identity + kIdentityDesignerName, sizeof(namePtr));

            if (!GameState::PlausiblePtr(ent)) continue;
            if (!classInfo && !namePtr) continue;

            const uint8_t kind = ClassifyEntity(proc, namePtr, classInfo);
            if (kind >= kKindSmoke && kind <= kKindFire) {
                if (grenades_.size() < kMaxGrenades) {
                    ReadGrenade(proc, entityList, ent,
                                static_cast<GrenadeType>(static_cast<uint8_t>(kind - 1)), now_);
                }
            } else if (kind == kKindWeapon || kind == kKindKit) {
                if (items_.size() < kMaxItems)
                    ReadItem(proc, ent, kind == kKindKit);
            }
        }
    }

    for (auto it = tracked_.begin(); it != tracked_.end(); ) {
        if (!it->second.seen)
            it = tracked_.erase(it);
        else
            ++it;
    }

    UpdatePlantedBomb(proc, clientBase);
}

void System::Draw(ImDrawList* dl, int W, int H, const Matrix4x4& view, const Config& cfg) const {
    if (!dl || W <= 0 || H <= 0) return;
    ImFont* font = ImGui::GetFont();

    // ---- Dropped items / utility / C4 / kits ----
    if (cfg.itemsEnabled) {
        for (const auto& item : items_) {
            switch (item.category) {
            case ItemCategory::Weapon:  if (!cfg.showWeapons) continue; break;
            case ItemCategory::Utility: if (!cfg.showUtility) continue; break;
            case ItemCategory::Bomb:    if (!cfg.showBomb)    continue; break;
            case ItemCategory::Kit:     if (!cfg.showKits)    continue; break;
            default: continue;
            }

            const float maxDist = cfg.itemMaxDistance > 0.f ? cfg.itemMaxDistance : cfg.maxDistance;
            if (maxDist > 0.f && item.distanceM > maxDist) continue;

            ImVec2 screen{};
            if (!ProjectPoint(view, item.pos, W, H, screen)) continue;

            const int catIndex = std::clamp(static_cast<int>(item.category), 0, 3);
            float alpha = 1.f;
            if (maxDist > 0.f && item.distanceM > 0.f)
                alpha = 1.f - 0.55f * Clamp01(item.distanceM / maxDist);
            alpha = Clamp01(alpha);

            const ImU32 catCol = ColorFromFloats(cfg.itemCategoryColors[catIndex], alpha);
            const ImU32 labelCol = ColorFromFloats(cfg.itemColor, alpha);
            const ImU32 bombCol = ColorFromFloats(cfg.bombColor, alpha);

            const bool isBomb = item.category == ItemCategory::Bomb;
            const bool isWeapon = item.category == ItemCategory::Weapon;
            if (isBomb && cfg.bombBox) {
                DrawBombBox3D(dl, view, W, H, item.pos, bombCol);
            } else if (cfg.itemBox) {
                // Box framing the icon itself (like the enemy ESP box): the
                // weapon PNG inside a rounded rectangle, scaled by distance.
                const float iconSize = cfg.itemIcons
                    ? std::clamp(cfg.itemIconSize, 8.f, 48.f) : 0.f;
                const float boxH = std::max(14.f, iconSize + 8.f);
                const float boxW = boxH * (isWeapon ? 2.2f : 1.4f);
                const float scale = maxDist > 0.f && item.distanceM > 0.f
                    ? std::clamp(1.25f - item.distanceM / maxDist, 0.65f, 1.15f) : 1.f;
                const ImVec2 a(std::floor(screen.x - boxW * 0.5f * scale),
                               std::floor(screen.y - boxH * 0.5f * scale - 6.f));
                const ImVec2 b(std::floor(screen.x + boxW * 0.5f * scale),
                               std::floor(screen.y + boxH * 0.5f * scale - 6.f));
                dl->AddRectFilled(a, b, IM_COL32(6, 8, 12, static_cast<int>(60.f * alpha + 0.5f)),
                                  3.f * scale);
                dl->AddRect(a, b, catCol, 3.f * scale, 0, 1.5f);
            }

            if (cfg.itemIcons) {
                const float iconSize = std::clamp(cfg.itemIconSize, 8.f, 48.f);
                ID3D11Device* dev = reinterpret_cast<ID3D11Device*>(cfg.device);
                const char* slug = ItemIconSlug(static_cast<int>(item.category), item.defIndex);
                char knifeSlug[24]{};
                if (!slug && isWeapon) { // knife_<def>.png
                    std::snprintf(knifeSlug, sizeof(knifeSlug), "knife_%d", item.defIndex);
                    slug = knifeSlug;
                }
                UiIcons::Texture* tex = ItemIconTexture(dev, slug ? slug : "knife");
                const ImVec2 ic(screen.x, screen.y - 8.f - iconSize * 0.5f);
                if (tex && tex->srv) {
                    // Fit the wide weapon sheet inside the icon box, tinted
                    // towards white so the silhouette reads on any background.
                    const float aspect = tex->aspect();
                    const float ih = iconSize;
                    const float iw = ih * aspect;
                    const float tintAlpha = 0.88f * alpha;
                    const ImU32 tint = IM_COL32(235, 238, 245,
                        static_cast<int>(255.f * tintAlpha + 0.5f));
                    dl->AddImage(reinterpret_cast<ImTextureID>(tex->srv),
                                 ImVec2(ic.x - iw * 0.5f, ic.y - ih * 0.5f),
                                 ImVec2(ic.x + iw * 0.5f, ic.y + ih * 0.5f),
                                 ImVec2(0.f, 0.f), ImVec2(1.f, 1.f), tint);
                } else {
                    DrawItemGlyph(dl, ImVec2(ic.x + 1.f, ic.y + 1.f), iconSize, item.category,
                                  item.defIndex, IM_COL32(0, 0, 0, static_cast<int>(170.f * alpha + 0.5f)));
                    DrawItemGlyph(dl, ic, iconSize, item.category, item.defIndex, catCol);
                }
            }

            char label[160]{};
            size_t len = 0;
            if (cfg.itemNames || !cfg.itemIcons)
                AppendPart(label, sizeof(label), len, item.name);
            if (cfg.itemAmmo && item.category == ItemCategory::Weapon && item.ammo >= 0) {
                char tmp[32]{};
                std::snprintf(tmp, sizeof(tmp), "[%d]", item.ammo);
                AppendPart(label, sizeof(label), len, tmp);
            }
            if (cfg.itemDistance && item.distanceM > 0.f) {
                char tmp[32]{};
                std::snprintf(tmp, sizeof(tmp), "%.0fm", item.distanceM);
                AppendPart(label, sizeof(label), len, tmp);
            }
            if (len > 0) {
                const float fontSize = std::clamp(cfg.itemTextSize, 7.f, 40.f);
                const ImVec2 ts = MeasureText(font, fontSize, label);
                const float labelY = screen.y + (cfg.itemBox ? 8.f : 2.f);
                const ImVec2 lp(std::floor(screen.x - ts.x * 0.5f), std::floor(labelY));
                AddTextShadow(dl, font, fontSize, lp, labelCol, label,
                              IM_COL32(0, 0, 0, static_cast<int>(200.f * alpha + 0.5f)));
            }
        }

        // Planted C4 3D box + "C4" label.
        if (cfg.showBomb && cfg.bombBox && plantedBombValid_) {
            const ImU32 bombCol = ColorFromFloats(cfg.bombColor, 1.f);
            DrawBombBox3D(dl, view, W, H, plantedBombPos_, bombCol);

            ImVec2 top{};
            if (ProjectPoint(view, Vec3{ plantedBombPos_.x, plantedBombPos_.y, plantedBombPos_.z + 8.f },
                             W, H, top)) {
                const char* txt = "C4";
                const float fontSize = std::clamp(cfg.itemTextSize + 2.f, 10.f, 32.f);
                const ImVec2 ts = MeasureText(font, fontSize, txt);
                AddTextShadow(dl, font, fontSize,
                              ImVec2(std::floor(top.x - ts.x * 0.5f), std::floor(top.y - ts.y)),
                              bombCol, txt);
            }
        }
    }

    // ---- Grenades & inferno ----
    if (cfg.grenadesEnabled) {
        for (const auto& g : grenades_) {
            const float maxDist = cfg.grenadeMaxDistance > 0.f ? cfg.grenadeMaxDistance : cfg.maxDistance;
            if (maxDist > 0.f && g.distanceM > maxDist) continue;
            if (!g.hasPos || !ValidWorldPos(g.pos)) continue;

            const int colorSlot = std::clamp(GrenadeColorSlot(g.type), 0, 4);
            const ImU32 typeCol = ColorFromFloats(cfg.grenadeColors[colorSlot], 1.f);

            // Flight trail, fading in towards the grenade.
            if (cfg.grenadeTrails && !g.detonated && g.trail.size() > 1) {
                const ImU32 trailCol = cfg.grenadeTrailTypeColor
                    ? typeCol
                    : ColorFromFloats(cfg.grenadeTrailColor, 1.f);
                const size_t count = g.trail.size();
                for (size_t i = 1; i < count; ++i) {
                    ImVec2 from{}, to{};
                    if (!ProjectPoint(view, g.trail[i - 1], W, H, from) ||
                        !ProjectPoint(view, g.trail[i], W, H, to))
                        continue;
                    const float t = static_cast<float>(i) / static_cast<float>(count);
                    dl->AddLine(from, to, WithAlpha(trailCol, 0.2f + 0.8f * t), 1.5f);
                }
            }

            // Landing prediction: dashed/solid path, footprint and marker.
            if (cfg.grenadeLanding && g.hasLanding && g.landing.valid &&
                g.landing.points.size() >= 2) {
                const auto& points = g.landing.points;
                const ImU32 faded = WithAlpha(typeCol, 0.6f);
                size_t startIndex = g.landing.from;
                if (startIndex >= points.size() - 1) startIndex = points.size() - 2;
                for (size_t i = startIndex + 1; i < points.size(); ++i) {
                    if (!cfg.grenadeLandingSolid && ((i / 3) % 2) != 0) continue;
                    ImVec2 from{}, to{};
                    if (!ProjectPoint(view, points[i - 1], W, H, from) ||
                        !ProjectPoint(view, points[i], W, H, to))
                        continue;
                    dl->AddLine(from, to, faded, 1.5f);
                }

                if (cfg.grenadeLandingAreas && g.landing.onGround) {
                    bool showFootprint = true;
                    float footprintRadius = 16.f;
                    int segments = 18;
                    if (g.type == GrenadeType::Smoke) {
                        showFootprint = cfg.grenadeSmokeArea;
                        footprintRadius = kSmokeRadius;
                        segments = 36;
                    } else if (g.type == GrenadeType::Molotov) {
                        showFootprint = cfg.grenadeFireArea;
                        footprintRadius = kFireHalfWidth;
                        segments = 24;
                    }
                    if (showFootprint) {
                        DrawGroundCircle(dl, view, W, H, g.landing.end, footprintRadius,
                                         typeCol, segments, true, false);
                    }
                }

                ImVec2 marker{};
                if (ProjectPoint(view, g.landing.end, W, H, marker)) {
                    dl->AddCircle(marker, 7.f, IM_COL32(0, 0, 0, 160), 20, 3.5f);
                    dl->AddCircle(marker, 7.f, WithAlpha(typeCol, 0.9f), 20, 1.6f);
                    dl->AddCircleFilled(marker, 2.2f, IM_COL32(255, 255, 255, 235), 10);
                    if (cfg.grenadeTimers && g.landing.timeLeft >= 0.f) {
                        char tmp[32]{};
                        std::snprintf(tmp, sizeof(tmp), "%.1fs", g.landing.timeLeft);
                        const float fs = std::clamp(cfg.grenadeTextSize, 8.f, 32.f) * 0.85f;
                        const ImVec2 ts = MeasureText(font, fs, tmp);
                        AddTextShadow(dl, font, fs,
                                      ImVec2(std::floor(marker.x - ts.x * 0.5f),
                                             std::floor(marker.y + 9.f)),
                                      WithAlpha(typeCol, 0.9f), tmp);
                    }
                }
            }

            // Area of effect for popped smoke / burning inferno.
            const bool glow = cfg.grenadeGlow && g.detonated;
            if (g.type == GrenadeType::Smoke && g.detonated && cfg.grenadeSmokeArea) {
                DrawGroundCircle(dl, view, W, H, g.pos, kSmokeRadius, typeCol, 40, true, glow);
            } else if (g.type == GrenadeType::Fire && cfg.grenadeFireArea && !g.fires.empty()) {
                const float radius = std::clamp(g.fireRadius, 10.f, 80.f);
                for (const Vec3& fire : g.fires) {
                    if (!ValidWorldPos(fire)) continue;
                    DrawGroundCircle(dl, view, W, H, fire, radius, typeCol, 24, true, glow);
                }
            }

            // Badge, name/timer label and timer bar at the grenade.
            ImVec2 screen{};
            if (!ProjectPoint(view, g.pos, W, H, screen)) continue;

            const float fs = std::clamp(cfg.grenadeTextSize, 8.f, 40.f);
            float below = screen.y + 2.f;

            if (cfg.grenadeIconsNames) {
                const char* badge = GrenadeBadge(g.type);
                const float bfs = std::clamp(fs * 0.85f, 8.f, 28.f);
                const ImVec2 ts = MeasureText(font, bfs, badge);
                const float padX = 4.f;
                const float padY = 2.f;
                const ImVec2 bmin(std::floor(screen.x - ts.x * 0.5f - padX),
                                  std::floor(screen.y - ts.y - padY * 2.f - 8.f));
                const ImVec2 bmax(std::floor(bmin.x + ts.x + padX * 2.f),
                                  std::floor(bmin.y + ts.y + padY * 2.f));
                dl->AddRectFilled(bmin, bmax, IM_COL32(8, 10, 14, 175), 3.f);
                dl->AddRect(bmin, bmax, WithAlpha(typeCol, 0.9f), 3.f, 1.2f);
                AddTextShadow(dl, font, bfs,
                              ImVec2(std::floor(bmin.x + padX), std::floor(bmin.y + padY)),
                              typeCol, badge, IM_COL32(0, 0, 0, 160));
            }

            const bool hasTimer = cfg.grenadeTimers && g.timeLeft >= 0.f && g.duration > 0.f;
            char label[96]{};
            size_t len = 0;
            if (cfg.grenadeNames)
                AppendPart(label, sizeof(label), len, GrenadeFullName(g.type));
            if (hasTimer) {
                char tmp[32]{};
                std::snprintf(tmp, sizeof(tmp), "%.1fs", g.timeLeft);
                AppendPart(label, sizeof(label), len, tmp);
            }
            if (len > 0) {
                const ImVec2 ts = MeasureText(font, fs, label);
                const ImVec2 lp(std::floor(screen.x - ts.x * 0.5f), std::floor(below));
                AddTextShadow(dl, font, fs, lp, IM_COL32(255, 255, 255, 255), label);
                below += ts.y + 2.f;
            }

            if (hasTimer && cfg.grenadeTimerBars) {
                const float barWidth = std::max(40.f, fs * 3.2f);
                const float barX = std::floor(screen.x - barWidth * 0.5f);
                const float barY = std::floor(below);
                const float progress = Clamp01(g.timeLeft / g.duration);
                dl->AddRectFilled(ImVec2(barX, barY), ImVec2(barX + barWidth, barY + 3.f),
                                  IM_COL32(0, 0, 0, 160), 1.5f);
                if (barWidth * progress > 0.5f) {
                    dl->AddRectFilled(ImVec2(barX, barY),
                                      ImVec2(barX + barWidth * progress, barY + 3.f),
                                      typeCol, 1.5f);
                }
            }
        }
    }
}

} // namespace WorldEsp
} // namespace Silenzio
