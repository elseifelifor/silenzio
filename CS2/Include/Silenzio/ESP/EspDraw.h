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
    int   healthPlacement = 0; // EspHealthPlacement
    int   healthStyle = 0;     // EspHealthStyle
    const float* boneX = nullptr;
    const float* boneY = nullptr;
    const bool*  boneOk = nullptr;
    int   boneCount = 0;
    bool  hasBones = false;
    // ---- visual upgrades (appended; defaults keep the previous behavior) ----
    bool  visible = false;                  // selects visible vs occluded colors
    float tracerX = 0.f, tracerY = 0.f;     // tracer endpoint (origin/feet, screen coords)
    bool  tracerOk = false;
    int   armor = 0;
    bool  hasDefuser = false, hasKit = false;
    bool  scoped = false, defusing = false, reloading = false;
    bool  flashed = false, hasC4 = false;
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
    // ---- visual upgrades (appended; defaults keep the previous behavior) ----
    int   boxStyle = 0;       // 0 Full, 1 Corners, 2 Rounded, 3 Filled
    int   tracerStyle = 0;    // 0 legacy bottom snapline, 1 center tracer (clamped)
    bool  showTracers = false; // reference center tracer (independent of snapline)
    bool  trackerDot = true;  // small center dot inside the head tracker circle
    bool  showArmor = false;
    bool  showFlags = false;
    ImU32 colBoxOcc = 0;      // 0 = single color (use colBox)
    ImU32 colSkelOcc = 0;     // 0 = single color (use colSkel)
    ImU32 colTracker = 0;     // 0 = legacy blue
    ImU32 colTrackerOcc = 0;  // 0 = use colTracker
    ImU32 colTracer = 0;      // 0 = use colBox
    ImU32 colTracerOcc = 0;   // 0 = use colTracer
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
    // Reference head tracker sits on the head bone, or at the box top without bones.
    if (p.hasBones && BoneUsable(p, 0)) return ImVec2(p.boneX[0], p.boneY[0]);
    return ImVec2(p.hx, p.hy);
}

inline ImVec2 HealthBaseCenter(const PlayerView& p) {
    if (p.healthStyle == EspHealthTextPlaque) {
        char buf[8];
        std::snprintf(buf, sizeof(buf), "%d", p.health > 0 ? p.health : 100);
        const float fs = (std::max)(9.f, ImGui::GetFontSize() * 0.82f);
        const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.f, buf);
        const EspElementOffset zero{};
        const EspRect q = HealthPlaqueRect(EspHealthLeft, p.hx, p.hy, p.boxW, p.boxH,
                                           ts.x, ts.y, zero, 2.f, 1.f);
        return ImVec2(q.x + q.w * 0.5f, q.y + q.h * 0.5f);
    }
    float cx = 0.f, cy = 0.f;
    Silenzio::HealthBaseCenter(EspHealthLeft, p.hx, p.hy, p.boxW, p.boxH, cx, cy);
    return ImVec2(cx, cy);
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
    // Spine + head: pelvis (4) - spine (3) - chest (2) - neck (1) - head (0)
    { 4, 3 }, { 3, 2 }, { 2, 1 }, { 1, 0 },
    // Left arm: neck - clavicle - upper arm - forearm - hand
    { 1, 17 }, { 17, 5 }, { 5, 6 }, { 6, 7 },
    // Right arm: neck - clavicle - upper arm - forearm - hand
    { 1, 18 }, { 18, 8 }, { 8, 9 }, { 9, 10 },
    // Left leg: pelvis - thigh - calf - foot
    { 4, 11 }, { 11, 12 }, { 12, 13 },
    // Right leg: pelvis - thigh - calf - foot
    { 4, 14 }, { 14, 15 }, { 15, 16 },
};

inline ImU32 WithAlphaU32(ImU32 col, float mul) {
    const int a = static_cast<int>(((col >> IM_COL32_A_SHIFT) & 0xFF) * mul);
    return (col & ~IM_COL32_A_MASK) |
           (static_cast<ImU32>(std::clamp(a, 0, 255)) << IM_COL32_A_SHIFT);
}

inline ImU32 BoxShadow(ImU32 col, int alpha255) {
    const int a = static_cast<int>((col >> IM_COL32_A_SHIFT) & 0xFF);
    const int sa = (a * alpha255) / 255;
    return IM_COL32(0, 0, 0, sa);
}

inline void DrawBox(ImDrawList* dl, const PlayerView& p, const EspLayout& layout,
                    ImU32 col, int style = 0) {
    (void)layout; // EspElemBox is locked to the default anchor (never offset).
    const float x = p.hx;
    const float y = p.hy;
    const float w = p.boxW * 0.5f;
    const float h = p.boxH;
    const ImVec2 mn(x - w, y);
    const ImVec2 mx(x + w, y + h);

    if (style == 1) {
        // Corners: a quarter of the shorter side at each corner, shadow under each line.
        const ImU32 shadow = BoxShadow(col, 120);
        const float length = (std::max)(4.f, (std::min)(mx.x - mn.x, mx.y - mn.y) * 0.25f);
        auto corner = [&](ImVec2 at, float dx, float dy) {
            const ImVec2 hx(at.x + dx * length, at.y);
            const ImVec2 vy(at.x, at.y + dy * length);
            dl->AddLine(at, hx, shadow, 3.f);
            dl->AddLine(at, vy, shadow, 3.f);
            dl->AddLine(at, hx, col, 1.f);
            dl->AddLine(at, vy, col, 1.f);
        };
        corner(ImVec2(mn.x, mn.y), 1.f, 1.f);
        corner(ImVec2(mx.x, mn.y), -1.f, 1.f);
        corner(ImVec2(mn.x, mx.y), 1.f, -1.f);
        corner(ImVec2(mx.x, mx.y), -1.f, -1.f);
        return;
    }
    if (style == 2) {
        // Rounded corners.
        const ImU32 shadow = BoxShadow(col, 120);
        const float rounding = std::clamp((std::min)(mx.x - mn.x, mx.y - mn.y) * 0.12f, 2.f, 8.f);
        dl->AddRect(ImVec2(mn.x - 1.f, mn.y - 1.f), ImVec2(mx.x + 1.f, mx.y + 1.f),
                    shadow, rounding + 1.f);
        dl->AddRect(mn, mx, col, rounding);
        return;
    }
    if (style == 3) {
        // Translucent fill + outline.
        const ImU32 shadow = BoxShadow(col, 120);
        dl->AddRectFilled(mn, mx, WithAlphaU32(col, 0.16f));
        dl->AddRect(ImVec2(mn.x - 1.f, mn.y - 1.f), ImVec2(mx.x + 1.f, mx.y + 1.f), shadow);
        dl->AddRect(mn, mx, col);
        return;
    }

    // Full (default): original Silenzio look.
    dl->AddRect(ImVec2(x - w - 1.f, y - 1.f), ImVec2(x + w + 1.f, y + h + 1.f),
                IM_COL32(0, 0, 0, 200), 0.f, 0, 2.5f);
    dl->AddRect(mn, mx, col, 0.f, 0, 1.8f);
}

inline void DrawHealth(ImDrawList* dl, const PlayerView& p, const EspLayout& layout,
                       ImU32 textCol) {
    if (p.health <= 0) return;
    const EspElementOffset off = layout[EspElemHealth];
    const float ratio = std::clamp(static_cast<float>(p.health) / 100.f, 0.f, 1.f);
    const ImU8 r = static_cast<ImU8>((1.f - ratio) * 255.f);
    const ImU8 g = static_cast<ImU8>(ratio * 255.f);
    const ImU32 fillCol = IM_COL32(r, g, 0, 230);
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%d", p.health);

    if (p.healthStyle == EspHealthTextPlaque) {
        // Compact plaque: smaller number font, 2x1 px padding and 3 px rounding.
        ImFont* font = ImGui::GetFont();
        const float fontSize = (std::max)(9.f, ImGui::GetFontSize() * 0.82f);
        const ImVec2 ts = font->CalcTextSizeA(fontSize, FLT_MAX, 0.f, buf);
        constexpr float padX = 2.f, padY = 1.f, round = 3.f;
        const EspRect q = HealthPlaqueRect(EspHealthLeft, p.hx, p.hy, p.boxW, p.boxH,
                                           ts.x, ts.y, off, padX, padY);
        dl->AddRectFilled(ImVec2(q.x + 1.f, q.y + 1.f), ImVec2(q.x + q.w + 1.f, q.y + q.h + 1.f),
                          IM_COL32(0, 0, 0, 85), round);
        dl->AddRectFilled(ImVec2(q.x, q.y), ImVec2(q.x + q.w, q.y + q.h), IM_COL32(12, 14, 18, 205), round);
        dl->AddRect(ImVec2(q.x, q.y), ImVec2(q.x + q.w, q.y + q.h), IM_COL32(r, g, 0, 220), round, 1.0f, 0);
        const ImVec2 tp(q.x + padX, q.y + padY);
        dl->AddText(font, fontSize, ImVec2(tp.x + 1.f, tp.y + 1.f), IM_COL32(0, 0, 0, 170), buf);
        dl->AddText(font, fontSize, tp, IM_COL32(245, 247, 250, 255), buf);
        return;
    }

    const int placement = EspHealthLeft; // fixed base; position is dragged in the preview
    const EspRect b = HealthBarRect(placement, p.hx, p.hy, p.boxW, p.boxH, off);
    const bool vertical = (placement == EspHealthLeft || placement == EspHealthRight ||
                           b.h >= b.w);
    dl->AddRectFilled(ImVec2(b.x, b.y), ImVec2(b.x + b.w, b.y + b.h), IM_COL32(0, 0, 0, 160));
    if (vertical) {
        dl->AddRectFilled(ImVec2(b.x, b.y + b.h * (1.f - ratio)), ImVec2(b.x + b.w, b.y + b.h), fillCol);
    } else {
        dl->AddRectFilled(ImVec2(b.x, b.y), ImVec2(b.x + b.w * ratio, b.y + b.h), fillCol);
    }
    if (placement == EspHealthLeft || placement == EspHealthAbove) {
        const float tx = (placement == EspHealthLeft) ? b.x - ImGui::CalcTextSize(buf).x - 2.f
                                                      : b.x + b.w + 3.f;
        const float ty = (placement == EspHealthLeft) ? b.y + b.h * (1.f - ratio) - 12.f
                                                      : b.y - 14.f;
        TextClean(dl, ImVec2(tx, ty), textCol, buf);
    } else {
        const float tx = (p.healthPlacement == EspHealthRight) ? b.x + b.w + 3.f
                                                               : b.x + b.w + 3.f;
        const float ty = (p.healthPlacement == EspHealthRight) ? b.y + b.h * (1.f - ratio) - 12.f
                                                               : b.y + b.h + 1.f;
        TextClean(dl, ImVec2(tx, ty), textCol, buf);
    }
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

// Reference head tracker: circle centered on the head bone (box top fallback),
// radius = boxW / 6, 1.5 px outline, optional small center dot.
inline void DrawHeadDot(ImDrawList* dl, const PlayerView& p, const EspLayout& layout,
                        ImU32 col = 0, bool dot = true) {
    const ImVec2 c = ElementCenter(p, EspElemHead, layout);
    const ImU32 trackCol = col ? col : IM_COL32(80, 200, 255, 255);
    const float r = (p.boxW > 1.f) ? (std::max)(2.f, p.boxW / 6.f) : 6.f;
    dl->AddCircle(c, r, trackCol, 15, 1.5f);
    if (dot) dl->AddCircleFilled(c, (std::min)(2.5f, (std::max)(1.f, r * 0.3f)), trackCol, 10);
}

inline void DrawSkeleton(ImDrawList* dl, const PlayerView& p, const EspLayout& layout, ImU32 col) {
    const ImVec2 d = OffsetPx(layout[EspElemSkeleton], p.boxW, p.boxH);
    if (p.hasBones) {
        auto line = [&](int a, int b) {
            if (!BoneUsable(p, a) || !BoneUsable(p, b)) return;
            const ImVec2 pa(p.boneX[a] + d.x, p.boneY[a] + d.y);
            const ImVec2 pb(p.boneX[b] + d.x, p.boneY[b] + d.y);
            if (std::fabs(pa.x - pb.x) < 0.01f && std::fabs(pa.y - pb.y) < 0.01f) return;
            dl->AddLine(pa, pb, col, 1.5f);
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
    dl->AddCircle(ImVec2(cx, headY), p.boxW * 0.16f, col, 14, 1.5f);
    dl->AddLine(ImVec2(cx, neckY), ImVec2(cx, hipY), col, 1.5f);
    dl->AddLine(ImVec2(cx - shoulder, chestY), ImVec2(cx + shoulder, chestY), col, 1.5f);
    dl->AddLine(ImVec2(cx, hipY), ImVec2(cx - hipW, footY), col, 1.5f);
    dl->AddLine(ImVec2(cx, hipY), ImVec2(cx + hipW, footY), col, 1.5f);
}

inline void DrawSnapline(ImDrawList* dl, const PlayerView& p, const EspLayout& layout,
                         int W, int H, ImU32 col, const ImVec2& origin) {
    const ImVec2 c = ElementCenter(p, EspElemSnapline, layout);
    dl->AddLine(ImVec2(origin.x + static_cast<float>(W) * 0.5f, origin.y + static_cast<float>(H)),
                c, col, 1.f);
}

// Reference tracer: screen center to feet/origin, endpoint clamped to the viewport.
inline void DrawTracer(ImDrawList* dl, const PlayerView& p, int W, int H,
                       ImU32 col, const ImVec2& origin, float margin = 10.f) {
    const ImVec2 start(origin.x + static_cast<float>(W) * 0.5f,
                       origin.y + static_cast<float>(H) * 0.5f);
    float ex = p.tracerOk ? p.tracerX : p.sx;
    float ey = p.tracerOk ? p.tracerY : p.sy;
    const float maxX = (static_cast<float>(W) > margin * 2.f)
        ? (static_cast<float>(W) - margin) : static_cast<float>(W);
    const float maxY = (static_cast<float>(H) > margin * 2.f)
        ? (static_cast<float>(H) - margin) : static_cast<float>(H);
    ex = std::max(margin, std::min(ex, maxX));
    ey = std::max(margin, std::min(ey, maxY));
    dl->AddLine(start, ImVec2(origin.x + ex, origin.y + ey), col, 1.f);
}

inline void FlagText(ImDrawList* dl, ImVec2 pos, ImU32 col, const char* text) {
    if (!dl || !text || !text[0]) return;
    ImFont* font = ImGui::GetFont();
    const float fs = 10.f;
    const int a = static_cast<int>((col >> IM_COL32_A_SHIFT) & 0xFF);
    const ImU32 sh = IM_COL32(0, 0, 0, (a * 3) / 4);
    const ImVec2 p1(std::floor(pos.x) + 1.f, std::floor(pos.y) + 1.f);
    dl->AddText(font, fs, p1, sh, text);
    dl->AddText(font, fs, ImVec2(std::floor(pos.x), std::floor(pos.y)), col, text);
}

inline float FlagTextWidth(const char* text) {
    if (!text || !text[0]) return 0.f;
    return ImGui::GetFont()->CalcTextSizeA(10.f, FLT_MAX, 0.f, text).x;
}

// Compact armor bar/number and status flags around the box (off by default).
inline void DrawFlags(ImDrawList* dl, const PlayerView& p, const PlayerStyle& s) {
    const float right = p.hx + p.boxW * 0.5f;
    float sideGap = 4.f;

    if (s.showArmor && p.armor > 0) {
        const int armor = std::clamp(p.armor, 0, 100);
        const float ratio = static_cast<float>(armor) / 100.f;
        const float bx = right + 3.f;
        const float by = p.hy;
        const float bw = 3.f;
        const float bh = p.boxH;
        dl->AddRectFilled(ImVec2(bx - 1.f, by - 1.f), ImVec2(bx + bw + 1.f, by + bh + 1.f),
                          IM_COL32(0, 0, 0, 150));
        dl->AddRectFilled(ImVec2(bx, by + bh * (1.f - ratio)), ImVec2(bx + bw, by + bh),
                          IM_COL32(120, 150, 255, 255));
        char buf[12];
        std::snprintf(buf, sizeof(buf), "%d", armor);
        const ImU32 acol = IM_COL32(190, 205, 255, 235);
        dl->AddText(ImVec2(bx + bw + 3.f, by - 1.f), IM_COL32(0, 0, 0, 200), buf);
        dl->AddText(ImVec2(bx + bw + 2.f, by - 2.f), acol, buf);
        sideGap = 16.f + FlagTextWidth(buf);
    }

    if (s.showFlags) {
        struct FlagItem { const char* text; ImU32 col; };
        FlagItem items[6];
        int n = 0;
        if (p.flashed)   items[n++] = { "FLASHED",   IM_COL32(255, 242, 115, 255) };
        if (p.reloading) items[n++] = { "RELOADING", IM_COL32(255, 153, 51, 255) };
        if (p.scoped)    items[n++] = { "SCOPED",    IM_COL32(102, 204, 255, 255) };
        if (p.defusing)  items[n++] = { "DEFUSING",  IM_COL32(255, 77, 77, 255) };
        if (p.hasDefuser || p.hasKit) items[n++] = { "KIT", IM_COL32(140, 230, 120, 255) };
        if (p.hasC4)     items[n++] = { "C4",        IM_COL32(255, 214, 0, 255) };
        if (n > 0) {
            float x = right + sideGap;
            float y = p.hy;
            const float lineH = 12.f;
            for (int i = 0; i < n; ++i) {
                FlagText(dl, ImVec2(x, y), items[i].col, items[i].text);
                y += lineH;
            }
        }
    }
}

} // namespace detail

inline ImU32 PickColor(uint32_t colPrimary, uint32_t colOcc, bool visible) {
    if (visible || colOcc == 0) return colPrimary;
    return colOcc;
}

inline void DrawPlayer(ImDrawList* dl, const PlayerView& p, const PlayerStyle& s,
                       const EspLayout& layout, int W, int H,
                       const ImVec2& canvasOrigin = ImVec2(0.f, 0.f)) {
    if (!dl) return;

    const ImU32 colBox = PickColor(s.colBox, s.colBoxOcc, p.visible);
    const ImU32 colSkel = PickColor(s.colSkel, s.colSkelOcc, p.visible);
    const ImU32 colTracker = PickColor(s.colTracker, s.colTrackerOcc, p.visible);
    const ImU32 colTracer = PickColor(s.colTracer ? s.colTracer : s.colBox,
                                      s.colTracerOcc ? s.colTracerOcc : s.colBoxOcc,
                                      p.visible);

    if (s.showBox)      detail::DrawBox(dl, p, layout, colBox, s.boxStyle);
    if (s.showHealth)   detail::DrawHealth(dl, p, layout, s.colHealthText);
    if (s.showName)     detail::DrawName(dl, p, layout, s.colName);
    if (s.showSkeleton) detail::DrawSkeleton(dl, p, layout, colSkel);
    if (s.showHead)     detail::DrawHeadDot(dl, p, layout, colTracker, s.trackerDot);
    if (s.showDistance) detail::DrawDistance(dl, p, layout, s.colDistance);
    if (s.showWeapon)   detail::DrawWeaponTag(dl, p, layout, s.colWeapon);
    if (s.showArmor || s.showFlags) detail::DrawFlags(dl, p, s);
    if (s.showTracers) {
        detail::DrawTracer(dl, p, W, H, colTracer, canvasOrigin);
    } else if (s.showSnapline) {
        if (s.tracerStyle == 1)
            detail::DrawTracer(dl, p, W, H, colTracer, canvasOrigin);
        else
            detail::DrawSnapline(dl, p, layout, W, H, colBox, canvasOrigin);
    }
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
