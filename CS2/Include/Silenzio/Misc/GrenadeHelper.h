#pragma once
// Silenzio — grenade lineup helper (adapted from external grenades.h + grenades.json)
// Stand positions + aim angles + throw type. External overlay only.

#include <windows.h>
#include <imgui.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <algorithm>
#include <fstream>
#include <sstream>

#include "Silenzio/ESP/ESP.h"
#include "Silenzio/Gui/Gui.h"

namespace Silenzio {
namespace GrenadeHelper {

enum class Type : int { Smoke = 0, Molotov, Frag, Flash };

inline const char* TypeName(Type t) {
    switch (t) {
    case Type::Smoke:   return "Smoke";
    case Type::Molotov: return "Molotov";
    case Type::Frag:    return "Frag";
    case Type::Flash:   return "Flash";
    }
    return "?";
}

inline ImU32 TypeColor(Type t) {
    switch (t) {
    case Type::Smoke:   return IM_COL32(180, 180, 180, 255);
    case Type::Molotov: return IM_COL32(255, 120,  30, 255);
    case Type::Frag:    return IM_COL32( 80, 220,  80, 255);
    case Type::Flash:   return IM_COL32(255, 255, 100, 255);
    }
    return IM_COL32(255, 255, 255, 255);
}

inline Type ParseType(const std::string& s) {
    if (s == "molotov") return Type::Molotov;
    if (s == "frag")    return Type::Frag;
    if (s == "flash")   return Type::Flash;
    return Type::Smoke;
}

struct AimPoint {
    std::string label;
    Type        type = Type::Smoke;
    float       pitch = 0.f;
    float       yaw   = 0.f;
    std::string throwType;
};

struct Spot {
    float x = 0, y = 0, z = 0;
    std::vector<AimPoint> aims;
};

struct MapSpots {
    std::string      map;
    std::vector<Spot> spots;
};

// ---- tiny JSON helpers (no nlohmann) ----
inline void SkipWs(const char*& p) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
}

inline bool Match(const char*& p, const char* lit) {
    SkipWs(p);
    size_t n = strlen(lit);
    if (strncmp(p, lit, n) != 0) return false;
    p += n;
    return true;
}

inline bool ParseString(const char*& p, std::string& out) {
    SkipWs(p);
    if (*p != '"') return false;
    ++p;
    out.clear();
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) { out.push_back(p[1]); p += 2; continue; }
        out.push_back(*p++);
    }
    if (*p == '"') ++p;
    return true;
}

inline bool ParseNumber(const char*& p, float& out) {
    SkipWs(p);
    char* end = nullptr;
    out = strtof(p, &end);
    if (end == p) return false;
    p = end;
    return true;
}

inline bool ParseAimPoint(const char*& p, AimPoint& ap) {
    if (!Match(p, "{")) return false;
    while (*p && *p != '}') {
        SkipWs(p);
        if (*p == '}') break;
        if (*p == ',') { ++p; continue; }
        std::string key;
        if (!ParseString(p, key) || !Match(p, ":")) return false;
        if (key == "label") {
            if (!ParseString(p, ap.label)) return false;
        } else if (key == "type") {
            std::string t;
            if (!ParseString(p, t)) return false;
            ap.type = ParseType(t);
        } else if (key == "pitch") {
            if (!ParseNumber(p, ap.pitch)) return false;
        } else if (key == "yaw") {
            if (!ParseNumber(p, ap.yaw)) return false;
        } else if (key == "throw_type") {
            if (!ParseString(p, ap.throwType)) return false;
        } else {
            // skip unknown value
            SkipWs(p);
            if (*p == '"') { std::string tmp; ParseString(p, tmp); }
            else if (*p == '{' || *p == '[') {
                int depth = 0;
                do {
                    if (*p == '{' || *p == '[') ++depth;
                    else if (*p == '}' || *p == ']') --depth;
                    ++p;
                } while (*p && depth > 0);
            } else {
                float dummy; ParseNumber(p, dummy);
            }
        }
    }
    if (*p == '}') ++p;
    return true;
}

inline bool ParseSpot(const char*& p, Spot& spot) {
    if (!Match(p, "{")) return false;
    while (*p && *p != '}') {
        SkipWs(p);
        if (*p == '}') break;
        if (*p == ',') { ++p; continue; }
        std::string key;
        if (!ParseString(p, key) || !Match(p, ":")) return false;
        if (key == "x") { if (!ParseNumber(p, spot.x)) return false; }
        else if (key == "y") { if (!ParseNumber(p, spot.y)) return false; }
        else if (key == "z") { if (!ParseNumber(p, spot.z)) return false; }
        else if (key == "aim_points") {
            if (!Match(p, "[")) return false;
            while (*p && *p != ']') {
                SkipWs(p);
                if (*p == ']') break;
                if (*p == ',') { ++p; continue; }
                AimPoint ap;
                if (!ParseAimPoint(p, ap)) return false;
                spot.aims.push_back(std::move(ap));
            }
            if (*p == ']') ++p;
        } else {
            SkipWs(p);
            if (*p == '"') { std::string tmp; ParseString(p, tmp); }
            else if (*p == '{' || *p == '[') {
                int depth = 0;
                do {
                    if (*p == '{' || *p == '[') ++depth;
                    else if (*p == '}' || *p == ']') --depth;
                    ++p;
                } while (*p && depth > 0);
            } else {
                float dummy; ParseNumber(p, dummy);
            }
        }
    }
    if (*p == '}') ++p;
    return true;
}

inline bool ParseMap(const char*& p, MapSpots& ms) {
    if (!Match(p, "{")) return false;
    while (*p && *p != '}') {
        SkipWs(p);
        if (*p == '}') break;
        if (*p == ',') { ++p; continue; }
        std::string key;
        if (!ParseString(p, key) || !Match(p, ":")) return false;
        if (key == "map") {
            if (!ParseString(p, ms.map)) return false;
        } else if (key == "spots") {
            if (!Match(p, "[")) return false;
            while (*p && *p != ']') {
                SkipWs(p);
                if (*p == ']') break;
                if (*p == ',') { ++p; continue; }
                Spot s;
                if (!ParseSpot(p, s)) return false;
                ms.spots.push_back(std::move(s));
            }
            if (*p == ']') ++p;
        } else {
            SkipWs(p);
            if (*p == '"') { std::string tmp; ParseString(p, tmp); }
            else if (*p == '{' || *p == '[') {
                int depth = 0;
                do {
                    if (*p == '{' || *p == '[') ++depth;
                    else if (*p == '}' || *p == ']') --depth;
                    ++p;
                } while (*p && depth > 0);
            } else {
                float dummy; ParseNumber(p, dummy);
            }
        }
    }
    if (*p == '}') ++p;
    return true;
}

inline std::vector<MapSpots> g_maps;
inline std::string           g_currentMap;
inline bool                  g_loaded = false;
inline float                 g_circleRadius = 48.f;

inline bool LoadFile(const char* path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    std::string data = ss.str();
    const char* p = data.c_str();
    g_maps.clear();
    if (!Match(p, "{")) return false;
    // expect "maps": [...]
    while (*p && *p != '}') {
        SkipWs(p);
        if (*p == '}') break;
        if (*p == ',') { ++p; continue; }
        std::string key;
        if (!ParseString(p, key) || !Match(p, ":")) return false;
        if (key == "maps") {
            if (!Match(p, "[")) return false;
            while (*p && *p != ']') {
                SkipWs(p);
                if (*p == ']') break;
                if (*p == ',') { ++p; continue; }
                MapSpots ms;
                if (!ParseMap(p, ms)) return false;
                g_maps.push_back(std::move(ms));
            }
            if (*p == ']') ++p;
        } else {
            // skip
            SkipWs(p);
            if (*p == '"' || *p == '{' || *p == '[') {
                if (*p == '"') { std::string t; ParseString(p, t); }
                else {
                    int depth = 0;
                    do {
                        if (*p == '{' || *p == '[') ++depth;
                        else if (*p == '}' || *p == ']') --depth;
                        ++p;
                    } while (*p && depth > 0);
                }
            } else {
                float d; ParseNumber(p, d);
            }
        }
    }
    g_loaded = true;
    int total = 0;
    for (auto& m : g_maps) total += (int)m.spots.size();
    printf("[Silenzio] grenade helper: %d maps, %d spots from %s\n",
           (int)g_maps.size(), total, path);
    return true;
}

inline void TryLoadDefault() {
    if (g_loaded) return;
    const char* candidates[] = {
        "Resources/grenades.json",
        "grenades.json",
        "../Resources/grenades.json",
        "CS2/Resources/grenades.json",
    };
    for (const char* c : candidates) {
        if (LoadFile(c)) return;
    }
    printf("[Silenzio] grenade helper: grenades.json not found\n");
}

inline MapSpots* FindMap(const std::string& name) {
    for (auto& m : g_maps)
        if (m.map == name) return &m;
    return nullptr;
}

inline bool Project(const Matrix4x4& vm, const Vec3& w, int sw, int sh, ImVec2& out) {
    const float* m = &vm.m[0][0];
    float ww = m[12]*w.x + m[13]*w.y + m[14]*w.z + m[15];
    if (ww < 0.001f) return false;
    float inv = 1.f / ww;
    float x = m[0]*w.x + m[1]*w.y + m[2]*w.z + m[3];
    float y = m[4]*w.x + m[5]*w.y + m[6]*w.z + m[7];
    out.x = sw * 0.5f + x * inv * sw * 0.5f;
    out.y = sh * 0.5f - y * inv * sh * 0.5f;
    return std::isfinite(out.x) && std::isfinite(out.y);
}

inline bool InSpot(const Spot& s, float px, float py, float pz, float r) {
    float dx = px - s.x, dy = py - s.y, dz = pz - s.z;
    return (dx*dx + dy*dy) <= r*r && fabsf(dz) < 128.f;
}

// Ground radius rings for live smoke / molotov entities (world units → screen ellipse)
inline void DrawGroundRadius(ImDrawList* dl, const Matrix4x4& vm, int sw, int sh,
                             float x, float y, float z, float radius, ImU32 col) {
    constexpr int SEGS = 32;
    ImVec2 pts[SEGS];
    int n = 0;
    for (int i = 0; i < SEGS; ++i) {
        float a = (float)i / SEGS * 6.2831853f;
        Vec3 wp{ x + radius * cosf(a), y + radius * sinf(a), z };
        ImVec2 sp;
        if (Project(vm, wp, sw, sh, sp)) pts[n++] = sp;
    }
    if (n < 3) return;
    for (int i = 0; i < n; ++i)
        dl->AddLine(pts[i], pts[(i + 1) % n], col, 2.0f);
    // fill soft
    ImU32 fill = (col & 0x00FFFFFF) | 0x28000000;
    for (int i = 1; i + 1 < n; ++i)
        dl->AddTriangleFilled(pts[0], pts[i], pts[i + 1], fill);
}

// Draw ground rings + active aim lines. Needs local origin + view matrix.
inline void Draw(ImDrawList* dl,
                 const Matrix4x4& vm,
                 float localX, float localY, float localZ,
                 int sw, int sh,
                 const OverlayConfig& cfg)
{
    if (!cfg.grenadeTrajectory) return;
    TryLoadDefault();
    if (g_maps.empty()) return;

    MapSpots* ms = FindMap(g_currentMap);
    if (!ms) {
        // nearest map by any spot distance to local player
        float best = 1e12f;
        for (auto& m : g_maps) {
            for (const auto& s : m.spots) {
                float dx = localX - s.x, dy = localY - s.y;
                float d2 = dx*dx + dy*dy;
                if (d2 < best) { best = d2; ms = &m; }
            }
        }
        if (!ms && !g_maps.empty()) ms = &g_maps[0];
        if (!ms) return;
        g_currentMap = ms->map;
    }

    ImFont* font = ImGui::GetFont();
    const float fs = 13.f;
    const float r = g_circleRadius;

    for (const auto& spot : ms->spots) {
        if (spot.aims.empty()) continue;
        bool active = InSpot(spot, localX, localY, localZ, r);

        // ground circle
        constexpr int SEGS = 28;
        ImVec2 pts[SEGS];
        int n = 0;
        for (int i = 0; i < SEGS; ++i) {
            float a = (float)i / SEGS * 6.2831853f;
            Vec3 wp{ spot.x + r * cosf(a), spot.y + r * sinf(a), spot.z };
            ImVec2 sp;
            if (Project(vm, wp, sw, sh, sp)) pts[n++] = sp;
        }
        if (n < 3) continue;

        ImU32 col = active ? IM_COL32(80, 220, 120, 220) : IM_COL32(200, 200, 200, 140);
        for (int i = 0; i < n; ++i)
            dl->AddLine(pts[i], pts[(i + 1) % n], col, active ? 2.2f : 1.2f);

        // labels stacked above spot when not standing in it
        Vec3 labelW{ spot.x, spot.y, spot.z + 36.f };
        ImVec2 labelS, groundS;
        if (!active && Project(vm, labelW, sw, sh, labelS) &&
            Project(vm, {spot.x, spot.y, spot.z}, sw, sh, groundS)) {
            dl->AddLine(groundS, labelS, IM_COL32(180, 180, 180, 100), 1.f);
            float ty = labelS.y;
            for (int i = (int)spot.aims.size() - 1; i >= 0; --i) {
                const auto& ap = spot.aims[i];
                ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0, ap.label.c_str());
                ty -= ts.y + 1.f;
                float tx = labelS.x - ts.x * 0.5f;
                dl->AddText(font, fs, {tx + 1, ty + 1}, IM_COL32(0, 0, 0, 160), ap.label.c_str());
                dl->AddText(font, fs, {tx, ty}, TypeColor(ap.type), ap.label.c_str());
            }
        }

        if (!active) continue;

        // active: aim rays from camera toward throw direction
        for (const auto& ap : spot.aims) {
            float pitch_r = ap.pitch * 3.14159265f / 180.f;
            float yaw_r   = ap.yaw   * 3.14159265f / 180.f;
            float cos_p = cosf(pitch_r);
            float dx = cos_p * cosf(yaw_r);
            float dy = cos_p * sinf(yaw_r);
            float dz = -sinf(pitch_r);
            Vec3 aimW{
                localX + dx * 6000.f,
                localY + dy * 6000.f,
                localZ + 64.f + dz * 6000.f
            };
            ImVec2 aimS;
            if (!Project(vm, aimW, sw, sh, aimS)) continue;
            aimS.x = std::clamp(aimS.x, 16.f, (float)sw - 16.f);
            aimS.y = std::clamp(aimS.y, 16.f, (float)sh - 16.f);

            ImVec2 center{ sw * 0.5f, sh * 0.5f };
            ImU32 lineCol = IM_COL32(255, 255, 255, 180);
            dl->AddLine(center, aimS, lineCol, 1.2f);
            dl->AddCircleFilled(aimS, 4.f, TypeColor(ap.type), 12);
            dl->AddCircle(aimS, 4.f, IM_COL32(0, 0, 0, 200), 12, 1.2f);

            float side = (aimS.x < sw * 0.5f) ? -1.f : 1.f;
            float vert = (aimS.y < sh * 0.5f) ? 1.f : -1.f;
            ImVec2 p1{ aimS.x + side * 14.f, aimS.y - vert * 14.f };
            ImVec2 p2{ p1.x + side * 56.f, p1.y };
            dl->AddLine(aimS, p1, lineCol, 1.3f);
            dl->AddLine(p1, p2, lineCol, 1.3f);

            const char* label = ap.label.c_str();
            ImVec2 lts = font->CalcTextSizeA(fs, FLT_MAX, 0, label);
            float tx = (side > 0) ? p2.x + 4.f : p2.x - 4.f - lts.x;
            float ty = p2.y - lts.y * 0.5f;
            dl->AddText(font, fs, {tx + 1, ty + 1}, IM_COL32(0, 0, 0, 180), label);
            dl->AddText(font, fs, {tx, ty}, IM_COL32(255, 255, 255, 255), label);
            if (!ap.throwType.empty()) {
                float ty2 = ty + lts.y + 2.f;
                dl->AddText(font, fs, {tx + 1, ty2 + 1}, IM_COL32(0, 0, 0, 160), ap.throwType.c_str());
                dl->AddText(font, fs, {tx, ty2}, IM_COL32(200, 200, 200, 220), ap.throwType.c_str());
            }
        }
    }
}

inline void SetMap(const std::string& map) { g_currentMap = map; }

// Live smoke / molotov ground radius (CS2 typical: smoke ~144u, molly ~100-120u)
// Scans high entity indices for scene nodes near ground; names via designer-ish heuristic.
inline void DrawLiveNades(ImDrawList* dl,
                          const Memory::Process& proc,
                          uintptr_t clientBase,
                          const Offsets& offs,
                          const Matrix4x4& vm,
                          int sw, int sh)
{
    if (!proc.IsAttached() || !clientBase) return;
    const uintptr_t entityList = proc.Read<uintptr_t>(clientBase + offs.dwEntityList);
    if (!entityList) return;

    auto entityByIndex = [&](int index) -> uintptr_t {
        const uintptr_t listEntry = proc.Read<uintptr_t>(entityList + 0x10 + 8 * (index >> 9));
        if (!listEntry) return 0;
        return proc.Read<uintptr_t>(listEntry + 0x70 * (index & 0x1FF));
    };

    // CS2: inferno / smokegrenade_projectile entities sit past player range
    for (int i = 64; i < 1024; ++i) {
        const uintptr_t ent = entityByIndex(i);
        if (!ent) continue;
        const uintptr_t scene = proc.Read<uintptr_t>(ent + off::m_pGameSceneNode);
        if (!scene) continue;
        const Vec3 o = proc.Read<Vec3>(scene + off::m_vecAbsOrigin);
        if (!(o.x > -16000.f && o.x < 16000.f && o.y > -16000.f && o.y < 16000.f))
            continue;
        // class name heuristic: read a small string near entity identity if present is unstable —
        // use bounding: smoke stays still, fire spreads — draw both candidate radii and
        // prefer by vertical (grounded)
        if (o.z < -500.f || o.z > 5000.f) continue;

        // cheap filter: entity with health field not a player
        const int hp = proc.Read<int>(ent + off::m_iHealth);
        if (hp > 0 && hp <= 100) continue;

        // draw dual rings: molly (orange) + smoke (gray-blue) — user sees correct one by gameplay
        // Prefer smoke radius if "tall" particle base is low
        DrawGroundRadius(dl, vm, sw, sh, o.x, o.y, o.z,
                         144.f, IM_COL32(120, 160, 200, 160)); // smoke
        DrawGroundRadius(dl, vm, sw, sh, o.x, o.y, o.z,
                         110.f, IM_COL32(255, 120, 40, 140));  // molotov
    }
}

} // namespace GrenadeHelper
} // namespace Silenzio
