#pragma once
// Silenzio - Gui/HudLayout.h : pure normalized HUD layout helpers.
// Positions are stored as 0..1 of the screen so they survive resolution changes.
// Rendering converts them to pixels clamped inside the screen.

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace Silenzio {

enum HudElement : int {
    HudElemWatermark = 0,
    HudElemBinds,
    HudElemBombTimer,
    HudElemSpectators,
    HudElemNotifications,
    HudElemCount
};

inline constexpr const char* kHudElementNames[HudElemCount] = {
    "watermark", "binds", "bomb", "spectators", "notifications"
};

struct HudElementPos {
    float nx = 0.f; // 0..1 of screen width
    float ny = 0.f; // 0..1 of screen height
};

struct HudLayout {
    HudElementPos pos[HudElemCount];

    HudElementPos& operator[](int i) {
        return pos[(i < 0 || i >= HudElemCount) ? 0 : i];
    }
    const HudElementPos& operator[](int i) const {
        return pos[(i < 0 || i >= HudElemCount) ? 0 : i];
    }
};

inline HudLayout DefaultHudLayout() {
    HudLayout l;
    l[HudElemWatermark] = { 0.010f, 0.012f };
    l[HudElemBinds]     = { 0.010f, 0.105f };
    l[HudElemBombTimer] = { 0.455f, 0.022f };
    l[HudElemSpectators] = { 0.985f, 0.120f };
    l[HudElemNotifications] = { 0.98f, 0.025f };
    return l;
}

inline void ResetHudLayout(HudLayout& layout) {
    layout = DefaultHudLayout();
}

inline bool HudPosFinite(const HudElementPos& p) {
    return std::isfinite(p.nx) && std::isfinite(p.ny);
}

inline void ClampHudNorm(HudElementPos& p) {
    if (!HudPosFinite(p)) p = { 0.f, 0.f };
    p.nx = std::clamp(p.nx, 0.f, 1.f);
    p.ny = std::clamp(p.ny, 0.f, 1.f);
}

inline void ClampHudLayout(HudLayout& layout) {
    for (int i = 0; i < HudElemCount; ++i) {
        ClampHudNorm(layout.pos[i]);
        if (!HudPosFinite(layout.pos[i])) layout.pos[i] = { 0.f, 0.f };
    }
}

// Pixel top-left for a card of size (w,h) on a screen (screenW,screenH), clamped
// so the whole card stays inside the screen even near the right/bottom edge.
inline void HudPixelPos(const HudElementPos& p, float w, float h,
                        int screenW, int screenH, float& x, float& y) {
    const float sw = static_cast<float>(std::max(1, screenW));
    const float sh = static_cast<float>(std::max(1, screenH));
    if (screenW <= 0 || screenH <= 0) { x = 0.f; y = 0.f; return; }
    const float maxX = std::max(0.f, sw - std::max(0.f, w));
    const float maxY = std::max(0.f, sh - std::max(0.f, h));
    const float nx = std::isfinite(p.nx) ? std::clamp(p.nx, 0.f, 1.f) : 0.f;
    const float ny = std::isfinite(p.ny) ? std::clamp(p.ny, 0.f, 1.f) : 0.f;
    x = std::clamp(nx * sw, 0.f, maxX);
    y = std::clamp(ny * sh, 0.f, maxY);
}

// Inverse of HudPixelPos for dragging: pixel top-left -> clamped normalized pos.
inline void SetHudPosFromPixels(HudElementPos& p, float x, float y,
                                float w, float h, int screenW, int screenH) {
    const float sw = static_cast<float>(std::max(1, screenW));
    const float sh = static_cast<float>(std::max(1, screenH));
    const float maxX = std::max(0.f, sw - std::max(0.f, w));
    const float maxY = std::max(0.f, sh - std::max(0.f, h));
    x = std::isfinite(x) ? std::clamp(x, 0.f, maxX) : 0.f;
    y = std::isfinite(y) ? std::clamp(y, 0.f, maxY) : 0.f;
    p.nx = std::clamp(x / sw, 0.f, 1.f);
    p.ny = std::clamp(y / sh, 0.f, 1.f);
}

} // namespace Silenzio
