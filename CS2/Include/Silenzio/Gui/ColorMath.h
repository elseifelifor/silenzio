#pragma once
#include <algorithm>
#include <cmath>

namespace Silenzio {
struct RgbaColor { float r=0, g=0, b=0, a=1; };
inline RgbaColor ClampColor(RgbaColor c) {
    auto channel=[](float v) { return std::isfinite(v) ? std::clamp(v,0.f,1.f) : 0.f; };
    return {channel(c.r),channel(c.g),channel(c.b),channel(c.a)};
}
inline unsigned ColorToU32(RgbaColor input) {
    const RgbaColor c=ClampColor(input);
    const auto byte=[](float v) { return static_cast<unsigned>(v*255.f+0.5f); };
    return byte(c.r) | (byte(c.g)<<8) | (byte(c.b)<<16) | (byte(c.a)<<24);
}
}
