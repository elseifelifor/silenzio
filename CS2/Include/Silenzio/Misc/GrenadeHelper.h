#pragma once
// Silenzio — grenade lineup helper. Stand positions + aim angles + throw type.
// Data model and JSON reader live in GrenadeData.h (tested by CS2/Tests).
// External overlay only.

#include <windows.h>
#include <imgui.h>
#include <cfloat>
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
#include "Silenzio/Misc/GrenadeData.h"
#include "Silenzio/Misc/GameState.h"

namespace Silenzio {
namespace GrenadeHelper {

inline ImU32 TypeColor(Type t) {
    switch (t) {
    case Type::Smoke:   return IM_COL32(180, 180, 180, 255);
    case Type::Molotov: return IM_COL32(255, 120,  30, 255);
    case Type::Frag:    return IM_COL32( 80, 220,  80, 255);
    case Type::Flash:   return IM_COL32(255, 255, 100, 255);
    }
    return IM_COL32(255, 255, 255, 255);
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
    const std::string data = ss.str();
    std::vector<MapSpots> maps;
    if (!ParseDocument(data, maps)) return false;
    g_maps = std::move(maps);
    g_loaded = true;
    int total = 0;
    for (auto& m : g_maps) total += (int)m.spots.size();
    printf("[Silenzio] grenade helper: %d maps, %d spots from %s\n",
           (int)g_maps.size(), total, path);
    return true;
}

inline void TryLoadDefault() {
    if (g_loaded) return;
    g_loaded = true; // try once, even if nothing was found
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
    const float ww = m[12]*w.x + m[13]*w.y + m[14]*w.z + m[15];
    if (ww < 0.001f) return false;
    const float inv = 1.f / ww;
    const float x = m[0]*w.x + m[1]*w.y + m[2]*w.z + m[3];
    const float y = m[4]*w.x + m[5]*w.y + m[6]*w.z + m[7];
    out.x = sw * 0.5f + x * inv * sw * 0.5f;
    out.y = sh * 0.5f - y * inv * sh * 0.5f;
    return std::isfinite(out.x) && std::isfinite(out.y);
}

inline bool InSpot(const Spot& s, float px, float py, float pz, float r) {
    const float dx = px - s.x, dy = py - s.y, dz = pz - s.z;
    return (dx*dx + dy*dy) <= r*r && fabsf(dz) < 128.f;
}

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
        float best = 1e12f;
        for (auto& m : g_maps) {
            for (const auto& s : m.spots) {
                const float dx = localX - s.x, dy = localY - s.y;
                const float d2 = dx*dx + dy*dy;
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
        const bool active = InSpot(spot, localX, localY, localZ, r);

        constexpr int SEGS = 28;
        ImVec2 pts[SEGS];
        int n = 0;
        for (int i = 0; i < SEGS; ++i) {
            const float a = (float)i / SEGS * 6.2831853f;
            const Vec3 wp{ spot.x + r * cosf(a), spot.y + r * sinf(a), spot.z };
            ImVec2 sp;
            if (Project(vm, wp, sw, sh, sp)) pts[n++] = sp;
        }
        if (n < 3) continue;

        const ImU32 col = active ? IM_COL32(80, 220, 120, 220) : IM_COL32(200, 200, 200, 140);
        for (int i = 0; i < n; ++i)
            dl->AddLine(pts[i], pts[(i + 1) % n], col, active ? 2.2f : 1.2f);

        const Vec3 labelW{ spot.x, spot.y, spot.z + 36.f };
        ImVec2 labelS, groundS;
        if (!active && Project(vm, labelW, sw, sh, labelS) &&
            Project(vm, {spot.x, spot.y, spot.z}, sw, sh, groundS)) {
            dl->AddLine(groundS, labelS, IM_COL32(180, 180, 180, 100), 1.f);
            float ty = labelS.y;
            for (int i = (int)spot.aims.size() - 1; i >= 0; --i) {
                const auto& ap = spot.aims[i];
                const ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0, ap.label.c_str());
                ty -= ts.y + 1.f;
                const float tx = labelS.x - ts.x * 0.5f;
                dl->AddText(font, fs, {tx + 1, ty + 1}, IM_COL32(0, 0, 0, 160), ap.label.c_str());
                dl->AddText(font, fs, {tx, ty}, TypeColor(ap.type), ap.label.c_str());
            }
        }

        if (!active) continue;

        for (const auto& ap : spot.aims) {
            const float pitch_r = ap.pitch * 3.14159265f / 180.f;
            const float yaw_r   = ap.yaw   * 3.14159265f / 180.f;
            const float cos_p = cosf(pitch_r);
            const float dx = cos_p * cosf(yaw_r);
            const float dy = cos_p * sinf(yaw_r);
            const float dz = -sinf(pitch_r);
            const Vec3 aimW{
                localX + dx * 6000.f,
                localY + dy * 6000.f,
                localZ + 64.f + dz * 6000.f
            };
            ImVec2 aimS;
            if (!Project(vm, aimW, sw, sh, aimS)) continue;
            aimS.x = std::clamp(aimS.x, 16.f, (float)sw - 16.f);
            aimS.y = std::clamp(aimS.y, 16.f, (float)sh - 16.f);

            const ImVec2 center{ sw * 0.5f, sh * 0.5f };
            const ImU32 lineCol = IM_COL32(255, 255, 255, 180);
            dl->AddLine(center, aimS, lineCol, 1.2f);
            dl->AddCircleFilled(aimS, 4.f, TypeColor(ap.type), 12);
            dl->AddCircle(aimS, 4.f, IM_COL32(0, 0, 0, 200), 12, 1.2f);

            const float side = (aimS.x < sw * 0.5f) ? -1.f : 1.f;
            const float vert = (aimS.y < sh * 0.5f) ? 1.f : -1.f;
            const ImVec2 p1{ aimS.x + side * 14.f, aimS.y - vert * 14.f };
            const ImVec2 p2{ p1.x + side * 56.f, p1.y };
            dl->AddLine(aimS, p1, lineCol, 1.3f);
            dl->AddLine(p1, p2, lineCol, 1.3f);

            const char* label = ap.label.c_str();
            const ImVec2 lts = font->CalcTextSizeA(fs, FLT_MAX, 0, label);
            const float tx = (side > 0) ? p2.x + 4.f : p2.x - 4.f - lts.x;
            const float ty = p2.y - lts.y * 0.5f;
            dl->AddText(font, fs, {tx + 1, ty + 1}, IM_COL32(0, 0, 0, 180), label);
            dl->AddText(font, fs, {tx, ty}, IM_COL32(255, 255, 255, 255), label);
            if (!ap.throwType.empty()) {
                const float ty2 = ty + lts.y + 2.f;
                dl->AddText(font, fs, {tx + 1, ty2 + 1}, IM_COL32(0, 0, 0, 160), ap.throwType.c_str());
                dl->AddText(font, fs, {tx, ty2}, IM_COL32(200, 200, 200, 220), ap.throwType.c_str());
            }
        }
    }
}

inline void SetMap(const std::string& map) { g_currentMap = map; }

} // namespace GrenadeHelper
} // namespace Silenzio
