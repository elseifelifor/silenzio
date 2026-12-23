#pragma once
// Silenzio - EspDraw.h : shared ESP element drawing for the combat overlay and
// the draggable 3D preview. All element positions come from EspLayout offsets
// relative to the player box; a zero layout reproduces the original look.

#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "Silenzio/ESP/EspLayout.h"

namespace Silenzio {
namespace EspDraw {

struct PlayerView {
    float hx = 0.f, hy = 0.f, boxW = 0.f, boxH = 0.f; // hx = center, hy = top
    float sx = 0.f, sy = 0.f;                         // snapline / feet anchor
    int   health = 0;
    const char* name = nullptr;
    const char* weapon = nullptr;
    float distance = 0.f;
    const float* boneX = nullptr;
    const float* boneY = nullptr;
    const bool*  boneOk = nullptr;
    int   boneCount = 0;
    bool  hasBones = false;
};

struct PlayerStyle {
    bool showBox = false, showSkeleton = false, showHead = false, showHealth = false;
    bool showName = false, showWeapon = false, showDistance = false, showSnapline = false;
    ImU32 colBox = IM_COL32(242, 51, 56, 255);
    ImU32 colSkel = IM_COL32(255, 255, 255, 255);
    ImU32 colName = IM_COL32(255, 255, 255, 255);
    ImU32 colWeapon = IM_COL32(255, 255, 255, 255);
    ImU32 colDistance = IM_COL32(255, 255, 255, 255);
    ImU32 colHealthText = IM_COL32(255, 255, 255, 200);
};

struct WeaponView {
    const char* name = nullptr;
    float sx = 0.f, sy = 0.f;       // box center
    float boxW = 0.f, boxH = 0.f;
    float distanceM = 0.f;
    bool  showBox = false, showName = false, showDistance = false;
    ImU32 boxColor = IM_COL32(242, 191, 51, 255);
    ImU32 textColor = IM_COL32(255, 255, 255, 255);
};

inline void TextClean(ImDrawList* dl, ImVec2 pos, ImU32 col, const char* text) {
    if (!dl || !text || !text[0]) return;
    const ImU32 sh = IM_COL32(0, 0, 0, 200);
    dl->AddText(ImVec2(pos.x - 1.f, pos.y), sh, text);
    dl->AddText(ImVec2(pos.x + 1.f, pos.y), sh, text);
    dl->AddText(ImVec2(pos.x, pos.y - 1.f), sh, text);
    dl->AddText(ImVec2(pos.x, pos.y + 1.f), sh, text);
    dl->AddText(pos, col, text);
}

inline bool BoneUsable(const PlayerView& p, int i) {
    return p.boneOk && p.boneX && p.boneY && i >= 0 && i < p.boneCount &&
           p.boneOk[i] && std::isfinite(p.boneX[i]) && std::isfinite(p.boneY[i]);
}

inline ImVec2 OffsetPx(const EspElementOffset& o, float boxW, float boxH) {
    return ImVec2(EspOffsetX(o, boxW), EspOffsetY(o, boxH));
}

// Base anchors (zero layout) used by the renderer and by preview drag markers.
inline ImVec2 BoxBaseCenter(const PlayerView& p) {
    return ImVec2(p.hx, p.hy + p.boxH * 0.5f);
}

inline ImVec2 SkeletonBaseCenter(const PlayerView& p) {
    // Pelvis joint for a real skeleton, box center for the synthetic fallback.
    if (p.hasBones && BoneUsable(p, 4)) return ImVec2(p.boneX[4], p.boneY[4]);
    return BoxBaseCenter(p);
}

inline ImVec2 HeadBaseCenter(const PlayerView& p) {
    if (p.hasBones && BoneUsable(p, 0)) return ImVec2(p.boneX[0], p.boneY[0] - 8.f);
    return ImVec2(p.hx, p.hy + 6.f);
}

inline ImVec2 HealthBaseCenter(const PlayerView& p) {
    // The bar spans [hx - boxW/2 - 9, hx - boxW/2 - 6], top at hy.
    return ImVec2(p.hx - p.boxW * 0.5f - 7.5f, p.hy + p.boxH * 0.5f);
}

inline ImVec2 NameBaseCenter(const PlayerView& p) {
    const char* nm = p.name ? p.name : "";
    const ImVec2 ts = ImGui::CalcTextSize(nm);
    const float left = p.hx - ts.x * 0.5f;
    const float top = p.hy - ts.y - 4.f;
    return ImVec2(left + ts.x * 0.5f, top + ts.y * 0.5f);
}

inline ImVec2 WeaponTagBaseCenter(const PlayerView& p) {
    const char* wp = p.weapon ? p.weapon : "";
    const ImVec2 ts = ImGui::CalcTextSize(wp);
    const float left = p.hx - ts.x * 0.5f;
    const float top = p.hy + p.boxH + 2.f;
    return ImVec2(left + ts.x * 0.5f, top + ts.y * 0.5f);
}

inline ImVec2 DistanceBaseCenter(const PlayerView& p) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%.0fm", p.distance);
    const ImVec2 ts = ImGui::CalcTextSize(buf);
    const float left = p.hx + p.boxW * 0.5f + 4.f;
    return ImVec2(left + ts.x * 0.5f, p.hy + ts.y * 0.5f);
}

inline ImVec2 BaseCenter(const PlayerView& p, int elem) {
    switch (elem) {
    case EspElemBox:      return BoxBaseCenter(p);
    case EspElemSkeleton: return SkeletonBaseCenter(p);
    case EspElemHead:     return HeadBaseCenter(p);
    case EspElemHealth:   return HealthBaseCenter(p);
    case EspElemName:     return NameBaseCenter(p);
    case EspElemWeapon:   return WeaponTagBaseCenter(p);
    case EspElemDistance: return DistanceBaseCenter(p);
    case EspElemSnapline: return ImVec2(p.sx, p.sy);
    default:              return BoxBaseCenter(p);
    }
}

inline ImVec2 ElementCenter(const PlayerView& p, int elem, const EspLayout& layout) {
    const ImVec2 base = BaseCenter(p, elem);
    const ImVec2 d = OffsetPx(layout[elem], p.boxW, p.boxH);
    return ImVec2(base.x + d.x, base.y + d.y);
}

inline ImVec2 WeaponBaseCenter(const WeaponView& w, int elem) {
    switch (elem) {
    case 0: // box
        return ImVec2(w.sx, w.sy);
    case 1: { // name
        const char* nm = w.name ? w.name : "";
        const ImVec2 ts = ImGui::CalcTextSize(nm);
        const float top = w.sy + w.boxH * 0.5f + 2.f;
        return ImVec2(w.sx, top + ts.y * 0.5f);
    }
    case 2: { // distance
        char buf[24];
        std::snprintf(buf, sizeof(buf), "%.0fm", w.distanceM);
        const ImVec2 ts = ImGui::CalcTextSize(buf);
        const float left = w.sx + w.boxW * 0.5f + 4.f;
        const float top = w.sy - w.boxH * 0.5f;
        return ImVec2(left + ts.x * 0.5f, top + ts.y * 0.5f);
    }
    default:
        return ImVec2(w.sx, w.sy);
    }
}

inline ImVec2 WeaponCenter(const WeaponView& w, int elem, const WeaponEspLayout& layout) {
    const ImVec2 base = WeaponBaseCenter(w, elem);
    const ImVec2 d = OffsetPx(layout[elem], w.boxW, w.boxH);
    return ImVec2(base.x + d.x, base.y + d.y);
}

namespace detail {

inline constexpr int kSkelEdges[][2] = {
    { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 4 },
    { 1, 5 }, { 5, 6 }, { 6, 7 },
    { 1, 8 }, { 8, 9 }, { 9, 10 },
    { 4, 11 }, { 11, 12 }, { 12, 13 },
    { 4, 14 }, { 14, 15 },
};

inline void DrawBox(ImDrawList* dl, const PlayerView& p, const EspLayout& layout, ImU32 col) {
    (void)layout; // EspElemBox is locked to the default anchor (never offset).
    const float x = p.hx;
    const float y = p.hy;
    const float w = p.boxW * 0.5f;
    const float h = p.boxH;
    dl->AddRect(ImVec2(x - w - 1.f, y - 1.f), ImVec2(x + w + 1.f, y + h + 1.f),
                IM_COL32(0, 0, 0, 200), 0.f, 0, 2.5f);
    dl->AddRect(ImVec2(x - w, y), ImVec2(x + w, y + h), col, 0.f, 0, 1.8f);
}

inline void DrawHealth(ImDrawList* dl, const PlayerView& p, const EspLayout& layout,
                       ImU32 textCol) {
    const ImVec2 d = OffsetPx(layout[EspElemHealth], p.boxW, p.boxH);
    const float x = p.hx - p.boxW * 0.5f - 9.f + d.x; // bar left
    const float y = p.hy + d.y;
    const float h = p.boxH;
    const float ratio = std::clamp(static_cast<float>(p.health) / 100.f, 0.f, 1.f);
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + 3.f, y + h), IM_COL32(0, 0, 0, 160));
    const ImU8 r = static_cast<ImU8>((1.f - ratio) * 255.f);
    const ImU8 g = static_cast<ImU8>(ratio * 255.f);
    dl->AddRectFilled(ImVec2(x, y + h * (1.f - ratio)), ImVec2(x + 3.f, y + h),
                      IM_COL32(r, g, 0, 230));
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%d", p.health);
    TextClean(dl, ImVec2(x, y + h * (1.f - ratio) - 12.f), textCol, buf);
}

inline void DrawName(ImDrawList* dl, const PlayerView& p, const EspLayout& layout, ImU32 col) {
    if (!p.name || !p.name[0]) return;
    const ImVec2 c = ElementCenter(p, EspElemName, layout);
    const ImVec2 ts = ImGui::CalcTextSize(p.name);
    TextClean(dl, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), col, p.name);
}

inline void DrawWeaponTag(ImDrawList* dl, const PlayerView& p, const EspLayout& layout, ImU32 col) {
    if (!p.weapon || !p.weapon[0]) return;
    const ImVec2 c = ElementCenter(p, EspElemWeapon, layout);
    const ImVec2 ts = ImGui::CalcTextSize(p.weapon);
    TextClean(dl, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), col, p.weapon);
}

inline void DrawDistance(ImDrawList* dl, const PlayerView& p, const EspLayout& layout, ImU32 col) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%.0fm", p.distance);
    const ImVec2 c = ElementCenter(p, EspElemDistance, layout);
    const ImVec2 ts = ImGui::CalcTextSize(buf);
    TextClean(dl, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), col, buf);
}

inline void DrawHeadDot(ImDrawList* dl, const PlayerView& p, const EspLayout& layout) {
    const ImVec2 c = ElementCenter(p, EspElemHead, layout);
    const float r = 6.5f;
    dl->AddCircleFilled(c, r, IM_COL32(80, 200, 255, 255));
    dl->AddCircle(c, r, IM_COL32(0, 0, 0, 210), 0, 1.8f);
}

inline void DrawSkeleton(ImDrawList* dl, const PlayerView& p, const EspLayout& layout, ImU32 col) {
    const ImVec2 d = OffsetPx(layout[EspElemSkeleton], p.boxW, p.boxH);
    if (p.hasBones) {
        auto line = [&](int a, int b) {
            if (!BoneUsable(p, a) || !BoneUsable(p, b)) return;
            dl->AddLine(ImVec2(p.boneX[a] + d.x, p.boneY[a] + d.y),
                        ImVec2(p.boneX[b] + d.x, p.boneY[b] + d.y), col, 1.6f);
        };
        for (const auto& e : kSkelEdges) line(e[0], e[1]);
        if (BoneUsable(p, 0))
            dl->AddCircle(ImVec2(p.boneX[0] + d.x, p.boneY[0] + d.y), 3.5f, col, 12, 1.5f);
        return;
    }

    // Synthetic skeleton in the box (no bones available).
    const float cx = p.hx + d.x;
    const float top = p.hy + d.y;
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

inline void DrawSnapline(ImDrawList* dl, const PlayerView& p, const EspLayout& layout,
                         int W, int H, ImU32 col, const ImVec2& origin) {
    const ImVec2 c = ElementCenter(p, EspElemSnapline, layout);
    dl->AddLine(ImVec2(origin.x + static_cast<float>(W) * 0.5f, origin.y + static_cast<float>(H)),
                c, col, 1.f);
}

} // namespace detail

inline void DrawPlayer(ImDrawList* dl, const PlayerView& p, const PlayerStyle& s,
                       const EspLayout& layout, int W, int H,
                       const ImVec2& canvasOrigin = ImVec2(0.f, 0.f)) {
    if (!dl) return;
    if (s.showBox)      detail::DrawBox(dl, p, layout, s.colBox);
    if (s.showHealth)   detail::DrawHealth(dl, p, layout, s.colHealthText);
    if (s.showName)     detail::DrawName(dl, p, layout, s.colName);
    if (s.showSkeleton) detail::DrawSkeleton(dl, p, layout, s.colSkel);
    if (s.showHead)     detail::DrawHeadDot(dl, p, layout);
    if (s.showDistance) detail::DrawDistance(dl, p, layout, s.colDistance);
    if (s.showWeapon)   detail::DrawWeaponTag(dl, p, layout, s.colWeapon);
    if (s.showSnapline) detail::DrawSnapline(dl, p, layout, W, H, s.colBox, canvasOrigin);
}

inline void DrawWeapon(ImDrawList* dl, const WeaponView& w, const WeaponEspLayout& layout) {
    if (!dl) return;
    const float hw = w.boxW * 0.5f;
    const float hh = w.boxH * 0.5f;
    if (w.showBox) {
        const ImVec2 c = WeaponCenter(w, 0, layout);
        dl->AddRect(ImVec2(c.x - hw, c.y - hh), ImVec2(c.x + hw, c.y + hh),
                    IM_COL32(0, 0, 0, 200), 0.f, 0, 2.2f);
        dl->AddRect(ImVec2(c.x - hw, c.y - hh), ImVec2(c.x + hw, c.y + hh),
                    w.boxColor, 0.f, 0, 1.6f);
    }
    if (w.showName && w.name && w.name[0]) {
        const ImVec2 c = WeaponCenter(w, 1, layout);
        const ImVec2 ts = ImGui::CalcTextSize(w.name);
        TextClean(dl, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), w.textColor, w.name);
    }
    if (w.showDistance) {
        char buf[24];
        std::snprintf(buf, sizeof(buf), "%.0fm", w.distanceM);
        const ImVec2 c = WeaponCenter(w, 2, layout);
        const ImVec2 ts = ImGui::CalcTextSize(buf);
        TextClean(dl, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), w.boxColor, buf);
    }
}

} // namespace EspDraw
} // namespace Silenzio
