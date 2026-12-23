#pragma once
// Silenzio - EspLayout.h : shared, pure ESP element layout data and helpers.
//
// Every element stores an offset relative to the player's base box:
//   screen offset = nx * boxW + px   (horizontal)
//                   ny * boxH + py   (vertical)
// All zero = the original/default position. The helpers are pure (no ImGui,
// no Windows) so they can be unit-tested offline and reused by the combat
// overlay and the draggable 3D preview.

#include <algorithm>
#include <cmath>

namespace Silenzio {

enum EspElement : int {
    EspElemBox = 0,
    EspElemSkeleton,
    EspElemHead,
    EspElemHealth,
    EspElemName,
    EspElemWeapon,
    EspElemDistance,
    EspElemSnapline,
    EspElemCount
};

inline constexpr const char* kEspElementNames[EspElemCount] = {
    "box", "skeleton", "head", "health", "name", "weapon", "distance", "snapline"
};

struct EspElementOffset {
    float nx = 0.f; // normalized offset, fraction of player box width
    float ny = 0.f; // normalized offset, fraction of player box height
    float px = 0.f; // extra fixed pixel offset
    float py = 0.f;
};

inline bool EspOffsetFinite(const EspElementOffset& o) {
    return std::isfinite(o.nx) && std::isfinite(o.ny) &&
           std::isfinite(o.px) && std::isfinite(o.py);
}

inline bool EspOffsetIsZero(const EspElementOffset& o) {
    return o.nx == 0.f && o.ny == 0.f && o.px == 0.f && o.py == 0.f;
}

// Bounds keep elements editable without letting them fly off the preview.
inline constexpr float kEspMaxNormOffset = 1.5f;
inline constexpr float kEspMaxPixelOffset = 320.f;
inline constexpr float kEspSnapPx = 6.f;

inline void ClampEspOffset(EspElementOffset& o) {
    if (!EspOffsetFinite(o)) o = {};
    o.nx = std::clamp(o.nx, -kEspMaxNormOffset, kEspMaxNormOffset);
    o.ny = std::clamp(o.ny, -kEspMaxNormOffset, kEspMaxNormOffset);
    o.px = std::clamp(o.px, -kEspMaxPixelOffset, kEspMaxPixelOffset);
    o.py = std::clamp(o.py, -kEspMaxPixelOffset, kEspMaxPixelOffset);
}

inline float EspOffsetX(const EspElementOffset& o, float boxW) { return o.nx * boxW + o.px; }
inline float EspOffsetY(const EspElementOffset& o, float boxH) { return o.ny * boxH + o.py; }

struct EspLayout {
    EspElementOffset elem[EspElemCount];

    EspElementOffset& operator[](int i) {
        return elem[(i < 0 || i >= EspElemCount) ? 0 : i];
    }
    const EspElementOffset& operator[](int i) const {
        return elem[(i < 0 || i >= EspElemCount) ? 0 : i];
    }
    bool empty() const {
        for (const auto& e : elem)
            if (!EspOffsetIsZero(e)) return false;
        return true;
    }
};

struct WeaponEspLayout {
    EspElementOffset box;
    EspElementOffset name;
    EspElementOffset distance;

    EspElementOffset& operator[](int i) {
        return i == 0 ? box : (i == 1 ? name : distance);
    }
    const EspElementOffset& operator[](int i) const {
        return i == 0 ? box : (i == 1 ? name : distance);
    }
    bool empty() const {
        return EspOffsetIsZero(box) && EspOffsetIsZero(name) && EspOffsetIsZero(distance);
    }
};

inline void ResetEspLayout(EspLayout& layout) {
    for (auto& e : layout.elem) e = {};
}

// Item 5: the enemy box frame is fixed at its default anchor. The element stays
// in the layout array so older configs load, but its offset is always zeroed.
inline void LockEspEnemyBox(EspLayout& layout) {
    layout[EspElemBox] = {};
}

inline void ResetWeaponEspLayout(WeaponEspLayout& layout) {
    layout.box = {};
    layout.name = {};
    layout.distance = {};
}

inline void ClampEspLayout(EspLayout& layout) {
    for (auto& e : layout.elem) ClampEspOffset(e);
}

inline void ClampWeaponEspLayout(WeaponEspLayout& layout) {
    ClampEspOffset(layout.box);
    ClampEspOffset(layout.name);
    ClampEspOffset(layout.distance);
}

// Snap an axis back to the default box-relative anchor when it is dragged close.
inline void SnapEspOffset(EspElementOffset& o, float boxW, float boxH,
                          float snapPx = kEspSnapPx) {
    if (!(boxW > 0.001f) || !(boxH > 0.001f)) return;
    if (std::fabs(EspOffsetX(o, boxW)) <= snapPx) { o.nx = 0.f; o.px = 0.f; }
    if (std::fabs(EspOffsetY(o, boxH)) <= snapPx) { o.ny = 0.f; o.py = 0.f; }
}

// Applies a screen-pixel drag to the offset, snapping near the box anchor and
// clamping to the allowed range. Normalized units make the shift scale with the
// player box; the fixed pixel component remains available for fine offsets.
inline void NudgeEspOffset(EspElementOffset& o, float dxPx, float dyPx,
                           float boxW, float boxH) {
    if (!std::isfinite(dxPx) || !std::isfinite(dyPx)) return;
    if (!(boxW > 0.001f) || !(boxH > 0.001f)) return;
    o.nx += dxPx / boxW;
    o.ny += dyPx / boxH;
    SnapEspOffset(o, boxW, boxH);
    ClampEspOffset(o);
}

// Keeps an element's anchor inside [minX,maxX] x [minY,maxY]. Pixel offset absorbs
// the first correction; if that hits its cap the normalized component takes over.
inline void ClampEspOffsetToRect(EspElementOffset& o, float baseX, float baseY,
                                 float boxW, float boxH,
                                 float minX, float minY, float maxX, float maxY) {
    ClampEspOffset(o);
    if (!(boxW > 0.001f) || !(boxH > 0.001f)) return;

    auto fixAxis = [](float& n, float& p, float base, float dim, float lo, float hi) {
        const float pos = base + n * dim + p;
        float delta = 0.f;
        if (pos < lo) delta = lo - pos;
        else if (pos > hi) delta = hi - pos;
        if (delta == 0.f) return;
        const float wanted = p + delta;
        const float capped = std::clamp(wanted, -kEspMaxPixelOffset, kEspMaxPixelOffset);
        const float remaining = wanted - capped;
        p = capped;
        n = std::clamp(n + remaining / dim, -kEspMaxNormOffset, kEspMaxNormOffset);
        // One final pixel correction if normalized clamping limited the shift.
        const float pos2 = base + n * dim + p;
        if (pos2 < lo) p = std::clamp(p + (lo - pos2), -kEspMaxPixelOffset, kEspMaxPixelOffset);
        else if (pos2 > hi) p = std::clamp(p + (hi - pos2), -kEspMaxPixelOffset, kEspMaxPixelOffset);
    };
    fixAxis(o.nx, o.px, baseX, boxW, minX, maxX);
    fixAxis(o.ny, o.py, baseY, boxH, minY, maxY);
    ClampEspOffset(o);
}

} // namespace Silenzio
