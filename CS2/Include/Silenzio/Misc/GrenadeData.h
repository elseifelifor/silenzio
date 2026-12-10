#pragma once
// Silenzio — GrenadeData.h : lineup data + JSON reader. No Windows, no ImGui, no nlohmann,
// so it compiles and runs in CS2/Tests/grenade_json_test.cpp without the game.

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace Silenzio {
namespace GrenadeHelper {

enum class Type : int { Smoke = 0, Molotov, Frag, Flash };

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

// ---- tiny JSON reader (no nlohmann) ------------------------------------------------
// Expected file (Resources/grenades.json):
// { "maps": [ { "map": "de_mirage",
//               "spots": [ { "x": 0.0, "y": 0.0, "z": 0.0,
//                            "aim_points": [ { "label": "...", "type": "smoke|molotov|frag|flash",
//                                              "pitch": 0.0, "yaw": 0.0, "throw_type": "..." } ] } ] } ] }
// Unknown keys of any JSON type are skipped. Every loop is bounded by the buffer end, so a
// malformed file fails the load instead of hanging the overlay.
struct Cur {
    const char* p;
    const char* e;
    int depth = 0;
    bool End() const { return p >= e; }
    char Peek() const { return p < e ? *p : '\0'; }
};

inline void Ws(Cur& c) {
    while (c.p < c.e && (*c.p == ' ' || *c.p == '\t' || *c.p == '\r' || *c.p == '\n')) ++c.p;
}

inline bool Eat(Cur& c, char ch) {
    Ws(c);
    if (c.p < c.e && *c.p == ch) { ++c.p; return true; }
    return false;
}

inline bool ParseString(Cur& c, std::string& out) {
    Ws(c);
    if (c.p >= c.e || *c.p != '"') return false;
    ++c.p;
    out.clear();
    while (c.p < c.e && *c.p != '"') {
        if (*c.p == '\\' && c.p + 1 < c.e) {
            const char n = c.p[1];
            out.push_back(n == 'n' ? '\n' : n == 't' ? '\t' : n);
            c.p += 2;
            continue;
        }
        out.push_back(*c.p++);
    }
    if (c.p >= c.e) return false; // unterminated
    ++c.p;
    return true;
}

inline bool ParseNumber(Cur& c, float& out) {
    Ws(c);
    char buf[48];
    size_t n = 0;
    const char* q = c.p;
    while (q < c.e && n < sizeof(buf) - 1 &&
           (std::isdigit(static_cast<unsigned char>(*q)) || *q == '-' || *q == '+' ||
            *q == '.' || *q == 'e' || *q == 'E'))
        buf[n++] = *q++;
    if (n == 0) return false;
    buf[n] = '\0';
    char* endp = nullptr;
    const float v = std::strtof(buf, &endp);
    if (endp == buf || !std::isfinite(v)) return false;
    out = v;
    c.p = q;
    return true;
}

inline bool SkipValue(Cur& c) {
    Ws(c);
    if (c.End() || c.depth > 32) return false;
    const char ch = *c.p;
    if (ch == '"') { std::string t; return ParseString(c, t); }
    if (ch == '{' || ch == '[') {
        const char close = (ch == '{') ? '}' : ']';
        ++c.p; ++c.depth;
        Ws(c);
        if (Eat(c, close)) { --c.depth; return true; }
        for (;;) {
            if (ch == '{') {
                std::string k;
                if (!ParseString(c, k) || !Eat(c, ':')) return false;
            }
            if (!SkipValue(c)) return false;
            if (Eat(c, ',')) continue;
            if (Eat(c, close)) { --c.depth; return true; }
            return false;
        }
    }
    // number / true / false / null
    const char* start = c.p;
    while (c.p < c.e && (std::isalnum(static_cast<unsigned char>(*c.p)) || *c.p == '-' ||
                         *c.p == '+' || *c.p == '.'))
        ++c.p;
    return c.p != start;
}

// Calls fn(key) with the cursor on the value; fn returns false on error. Unknown keys are
// skipped by fn via SkipValue.
template <typename Fn>
inline bool ParseObject(Cur& c, Fn fn) {
    if (!Eat(c, '{')) return false;
    ++c.depth;
    if (Eat(c, '}')) { --c.depth; return true; }
    for (;;) {
        std::string key;
        if (!ParseString(c, key) || !Eat(c, ':')) return false;
        if (!fn(key)) return false;
        if (Eat(c, ',')) continue;
        if (Eat(c, '}')) { --c.depth; return true; }
        return false;
    }
}

template <typename Fn>
inline bool ParseArray(Cur& c, Fn fn) {
    if (!Eat(c, '[')) return false;
    ++c.depth;
    if (Eat(c, ']')) { --c.depth; return true; }
    for (;;) {
        if (!fn()) return false;
        if (Eat(c, ',')) continue;
        if (Eat(c, ']')) { --c.depth; return true; }
        return false;
    }
}

inline bool ParseAimPoint(Cur& c, AimPoint& ap) {
    return ParseObject(c, [&](const std::string& key) {
        if (key == "label")      return ParseString(c, ap.label);
        if (key == "throw_type") return ParseString(c, ap.throwType);
        if (key == "pitch")      return ParseNumber(c, ap.pitch);
        if (key == "yaw")        return ParseNumber(c, ap.yaw);
        if (key == "type") { std::string t; if (!ParseString(c, t)) return false; ap.type = ParseType(t); return true; }
        return SkipValue(c);
    });
}

inline bool ParseSpot(Cur& c, Spot& spot) {
    return ParseObject(c, [&](const std::string& key) {
        if (key == "x") return ParseNumber(c, spot.x);
        if (key == "y") return ParseNumber(c, spot.y);
        if (key == "z") return ParseNumber(c, spot.z);
        if (key == "aim_points")
            return ParseArray(c, [&]() {
                AimPoint ap;
                if (!ParseAimPoint(c, ap)) return false;
                spot.aims.push_back(std::move(ap));
                return true;
            });
        return SkipValue(c);
    });
}

inline bool ParseMap(Cur& c, MapSpots& ms) {
    return ParseObject(c, [&](const std::string& key) {
        if (key == "map") return ParseString(c, ms.map);
        if (key == "spots")
            return ParseArray(c, [&]() {
                Spot s;
                if (!ParseSpot(c, s)) return false;
                ms.spots.push_back(std::move(s));
                return true;
            });
        return SkipValue(c);
    });
}

inline std::string LowerCopy(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}


// Parses a whole grenades.json document. On failure `out` is untouched and *errOffset
// (when given) receives the byte offset where parsing stopped.
inline bool ParseDocument(const std::string& data, std::vector<MapSpots>& out, size_t* errOffset = nullptr) {
    Cur c{ data.c_str(), data.c_str() + data.size() };
    std::vector<MapSpots> maps;
    const bool ok = ParseObject(c, [&](const std::string& key) {
        if (key == "maps")
            return ParseArray(c, [&]() {
                MapSpots ms;
                if (!ParseMap(c, ms)) return false;
                ms.map = LowerCopy(ms.map);
                maps.push_back(std::move(ms));
                return true;
            });
        return SkipValue(c);
    });
    if (!ok) {
        if (errOffset) *errOffset = static_cast<size_t>(c.p - data.c_str());
        return false;
    }
    out = std::move(maps);
    return true;
}

} // namespace GrenadeHelper
} // namespace Silenzio
