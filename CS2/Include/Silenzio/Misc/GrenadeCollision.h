#pragma once
// Silenzio - Misc/GrenadeCollision.h : optional map collider provider for the
// grenade trajectory predictor. Pure text parser (no Windows / JSON library).
//
// File format (Resources/grenade_collision.json):
// {
//   "de_mirage": [
//     { "min": [-100, -50, 0], "max": [100, 50, 200] },
//     ...
//   ],
//   "de_dust2": [ ... ]
// }
// Boxes are world-space AABBs for walls/props; absent maps/files simply leave
// the trajectory predictor on its ground-plane fallback.

#include <cctype>
#include <cstdlib>
#include <string>
#include <vector>

#include "Silenzio/Misc/GrenadeTrajectory.h"

namespace Silenzio {
namespace GrenadeCollision {

namespace detail {

inline void SkipWs(const std::string& s, std::size_t& i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
}

inline bool ParseNumber(const std::string& s, std::size_t& i, float& out) {
    SkipWs(s, i);
    const char* start = s.c_str() + i;
    char* end = nullptr;
    float v = std::strtof(start, &end);
    if (end == start) return false;
    i += static_cast<std::size_t>(end - start);
    if (!std::isfinite(v)) return false;
    out = v;
    return true;
}

inline bool ParseVec3(const std::string& s, std::size_t& i, GrenadeTrajectory::Vec3& out) {
    SkipWs(s, i);
    if (i >= s.size() || s[i] != '[') return false;
    ++i;
    float a[3]{};
    for (int k = 0; k < 3; ++k) {
        if (!ParseNumber(s, i, a[k])) return false;
        SkipWs(s, i);
        if (k < 2) {
            if (i >= s.size() || s[i] != ',') return false;
            ++i;
        }
    }
    SkipWs(s, i);
    if (i >= s.size() || s[i] != ']') return false;
    ++i;
    out = { a[0], a[1], a[2] };
    return true;
}

inline bool ParseBoxObject(const std::string& s, std::size_t& i, GrenadeTrajectory::Box& out) {
    SkipWs(s, i);
    if (i >= s.size() || s[i] != '{') return false;
    ++i;
    bool haveMin = false, haveMax = false;
    GrenadeTrajectory::Box b{};
    while (i < s.size()) {
        SkipWs(s, i);
        if (i < s.size() && s[i] == '}') { ++i; break; }
        if (i >= s.size() || s[i] != '"') return false;
        ++i;
        const std::size_t ks = i;
        while (i < s.size() && s[i] != '"') ++i;
        const std::string key = s.substr(ks, i - ks);
        if (i >= s.size()) return false;
        ++i;
        SkipWs(s, i);
        if (i >= s.size() || s[i] != ':') return false;
        ++i;
        GrenadeTrajectory::Vec3 v{};
        if (!ParseVec3(s, i, v)) return false;
        if (key == "min") { b.min = v; haveMin = true; }
        else if (key == "max") { b.max = v; haveMax = true; }
        SkipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
    if (!haveMin || !haveMax) return false;
    // Normalize reversed min/max so the slab trace always works.
    if (b.min.x > b.max.x) std::swap(b.min.x, b.max.x);
    if (b.min.y > b.max.y) std::swap(b.min.y, b.max.y);
    if (b.min.z > b.max.z) std::swap(b.min.z, b.max.z);
    out = b;
    return true;
}

} // namespace detail

// Extracts the box list for `mapName` from JSON text. Returns false when the
// map key is missing or malformed; `out` is only updated on success.
inline int ParseBoxesForMap(const std::string& text, const std::string& mapName,
                            std::vector<GrenadeTrajectory::Box>& out) {
    if (mapName.empty()) return 0;
    const std::string key = "\"" + mapName + "\"";
    std::size_t pos = text.find(key);
    if (pos == std::string::npos) return 0;
    pos = text.find(':', pos + key.size());
    if (pos == std::string::npos) return 0;
    std::size_t i = pos + 1;
    detail::SkipWs(text, i);
    if (i >= text.size() || text[i] != '[') return 0;
    ++i;
    std::vector<GrenadeTrajectory::Box> boxes;
    while (i < text.size()) {
        detail::SkipWs(text, i);
        if (i < text.size() && text[i] == ']') { ++i; break; }
        GrenadeTrajectory::Box b{};
        if (!detail::ParseBoxObject(text, i, b)) return 0;
        boxes.push_back(b);
        detail::SkipWs(text, i);
        if (i < text.size() && text[i] == ',') ++i;
    }
    if (boxes.empty()) return 0;
    out = std::move(boxes);
    return static_cast<int>(out.size());
}

} // namespace GrenadeCollision
} // namespace Silenzio
