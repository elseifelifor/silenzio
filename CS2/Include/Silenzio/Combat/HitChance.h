#pragma once
// Silenzio - Combat/HitChance.h : pure weapon fire classes, verified weapon
// stats table and hit-chance math for the Triggerbot 100% mode.

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "Silenzio/Config/BuildOffsets.h"

namespace Silenzio {
namespace Combat {

enum class FireClass : int {
    SemiAuto = 0,
    Automatic,
    Shotgun,
    Sniper,
    Melee
};

struct WeaponStats {
    int       defindex = 0;
    const char* name = "";
    FireClass fireClass = FireClass::SemiAuto;
    bool      valid = false;
    float     baseSpreadDeg = 0.4f;
    float     moveSpreadDeg = 1.2f;
    float     jumpSpreadDeg = 2.0f;
    float     recoilSpreadDeg = 0.35f;
    int       pellets = 1;
};

inline WeaponStats UnknownStats() {
    return WeaponStats{};
}

inline WeaponStats StatsForDefIndex(int defindex) {
    using namespace bo::defidx;
    WeaponStats s{};
    s.defindex = defindex;
    s.valid = true;
    switch (defindex) {
    // automatic rifles
    case kAk47:   s.name = "AK-47";   s.fireClass = FireClass::Automatic; s.baseSpreadDeg = 0.35f; s.moveSpreadDeg = 2.4f; s.recoilSpreadDeg = 0.55f; break;
    case kM4A4:   s.name = "M4A4";    s.fireClass = FireClass::Automatic; s.baseSpreadDeg = 0.30f; s.moveSpreadDeg = 2.0f; s.recoilSpreadDeg = 0.45f; break;
    case kM4A1S:  s.name = "M4A1-S";  s.fireClass = FireClass::Automatic; s.baseSpreadDeg = 0.25f; s.moveSpreadDeg = 1.8f; s.recoilSpreadDeg = 0.40f; break;
    case kFamas:  s.name = "FAMAS";   s.fireClass = FireClass::Automatic; s.baseSpreadDeg = 0.42f; s.moveSpreadDeg = 2.2f; s.recoilSpreadDeg = 0.50f; break;
    case kGalil:  s.name = "Galil AR";s.fireClass = FireClass::Automatic; s.baseSpreadDeg = 0.42f; s.moveSpreadDeg = 2.3f; s.recoilSpreadDeg = 0.52f; break;
    case kAug:    s.name = "AUG";     s.fireClass = FireClass::Automatic; s.baseSpreadDeg = 0.34f; s.moveSpreadDeg = 2.0f; s.recoilSpreadDeg = 0.45f; break;
    case kSg553:  s.name = "SG 553";  s.fireClass = FireClass::Automatic; s.baseSpreadDeg = 0.38f; s.moveSpreadDeg = 2.2f; s.recoilSpreadDeg = 0.50f; break;
    // SMGs
    case kMp9:    s.name = "MP9";     s.fireClass = FireClass::Automatic; s.baseSpreadDeg = 0.55f; s.moveSpreadDeg = 2.0f; s.recoilSpreadDeg = 0.35f; break;
    case kMac10:  s.name = "MAC-10";  s.fireClass = FireClass::Automatic; s.baseSpreadDeg = 0.62f; s.moveSpreadDeg = 2.2f; s.recoilSpreadDeg = 0.38f; break;
    case kMp7:    s.name = "MP7";     s.fireClass = FireClass::Automatic; s.baseSpreadDeg = 0.55f; s.moveSpreadDeg = 2.0f; s.recoilSpreadDeg = 0.35f; break;
    case kMp5sd:  s.name = "MP5-SD";  s.fireClass = FireClass::Automatic; s.baseSpreadDeg = 0.50f; s.moveSpreadDeg = 1.9f; s.recoilSpreadDeg = 0.34f; break;
    case kUmp45:  s.name = "UMP-45";  s.fireClass = FireClass::Automatic; s.baseSpreadDeg = 0.52f; s.moveSpreadDeg = 2.0f; s.recoilSpreadDeg = 0.36f; break;
    case kP90:    s.name = "P90";     s.fireClass = FireClass::Automatic; s.baseSpreadDeg = 0.60f; s.moveSpreadDeg = 2.1f; s.recoilSpreadDeg = 0.36f; break;
    case kBizon:  s.name = "PP-Bizon";s.fireClass = FireClass::Automatic; s.baseSpreadDeg = 0.65f; s.moveSpreadDeg = 2.2f; s.recoilSpreadDeg = 0.30f; break;
    case kCz75:   s.name = "CZ75-Auto";s.fireClass = FireClass::Automatic; s.baseSpreadDeg = 0.65f; s.moveSpreadDeg = 2.2f; s.recoilSpreadDeg = 0.45f; break;
    // machine guns
    case kM249:   s.name = "M249";    s.fireClass = FireClass::Automatic; s.baseSpreadDeg = 0.60f; s.moveSpreadDeg = 2.4f; s.recoilSpreadDeg = 0.55f; break;
    case kNegev:  s.name = "Negev";   s.fireClass = FireClass::Automatic; s.baseSpreadDeg = 0.75f; s.moveSpreadDeg = 2.8f; s.recoilSpreadDeg = 0.60f; break;
    // shotguns
    case kNova:   s.name = "Nova";      s.fireClass = FireClass::Shotgun; s.baseSpreadDeg = 3.0f; s.moveSpreadDeg = 1.5f; s.pellets = 8; break;
    case kXm1014: s.name = "XM1014";    s.fireClass = FireClass::Shotgun; s.baseSpreadDeg = 3.2f; s.moveSpreadDeg = 1.6f; s.pellets = 6; break;
    case kMag7:   s.name = "MAG-7";     s.fireClass = FireClass::Shotgun; s.baseSpreadDeg = 3.4f; s.moveSpreadDeg = 1.6f; s.pellets = 8; break;
    case kSawedOff:s.name = "Sawed-Off";s.fireClass = FireClass::Shotgun; s.baseSpreadDeg = 4.0f; s.moveSpreadDeg = 1.8f; s.pellets = 8; break;
    // snipers
    case kAwp:    s.name = "AWP";     s.fireClass = FireClass::Sniper; s.baseSpreadDeg = 0.08f; s.moveSpreadDeg = 4.0f; s.recoilSpreadDeg = 0.2f; break;
    case kSsg08:  s.name = "SSG 08";  s.fireClass = FireClass::Sniper; s.baseSpreadDeg = 0.10f; s.moveSpreadDeg = 2.8f; s.recoilSpreadDeg = 0.2f; break;
    case kScar20: s.name = "SCAR-20"; s.fireClass = FireClass::Sniper; s.baseSpreadDeg = 0.15f; s.moveSpreadDeg = 2.2f; s.recoilSpreadDeg = 0.3f; break;
    case kG3sg1:  s.name = "G3SG1";   s.fireClass = FireClass::Sniper; s.baseSpreadDeg = 0.15f; s.moveSpreadDeg = 2.2f; s.recoilSpreadDeg = 0.3f; break;
    // common semi-auto pistols
    case kDeagle: s.name = "Desert Eagle"; s.fireClass = FireClass::SemiAuto; s.baseSpreadDeg = 0.35f; s.moveSpreadDeg = 2.5f; break;
    case kR8:     s.name = "R8 Revolver";  s.fireClass = FireClass::SemiAuto; s.baseSpreadDeg = 0.30f; s.moveSpreadDeg = 2.4f; break;
    case kP250:   s.name = "P250";         s.fireClass = FireClass::SemiAuto; s.baseSpreadDeg = 0.50f; s.moveSpreadDeg = 1.6f; break;
    case kGlock:  s.name = "Glock-18";     s.fireClass = FireClass::SemiAuto; s.baseSpreadDeg = 0.55f; s.moveSpreadDeg = 1.5f; break;
    case kP2000:  s.name = "P2000";        s.fireClass = FireClass::SemiAuto; s.baseSpreadDeg = 0.50f; s.moveSpreadDeg = 1.6f; break;
    case kUspS:   s.name = "USP-S";        s.fireClass = FireClass::SemiAuto; s.baseSpreadDeg = 0.45f; s.moveSpreadDeg = 1.7f; break;
    case kFiveSeven: s.name = "Five-SeveN";s.fireClass = FireClass::SemiAuto; s.baseSpreadDeg = 0.48f; s.moveSpreadDeg = 1.5f; break;
    case kElite:  s.name = "Dual Berettas";s.fireClass = FireClass::SemiAuto; s.baseSpreadDeg = 0.55f; s.moveSpreadDeg = 1.5f; break;
    case kTec9:   s.name = "Tec-9";        s.fireClass = FireClass::SemiAuto; s.baseSpreadDeg = 0.55f; s.moveSpreadDeg = 1.6f; break;
    default:
        s.valid = false;
        return UnknownStats();
    }
    return s;
}

inline bool IsAutomaticClass(FireClass c) { return c == FireClass::Automatic; }

struct HitChanceInput {
    float angularDistDeg = 0.f;   // crosshair to hitbox centre
    float hitRadiusDeg = 0.f;     // angular hitbox radius at distance
    float spreadDeg = 0.f;        // half-angle of the spread cone
    int   pellets = 1;
};

// Probability that at least one pellet lands inside the hitbox circle.
// 100% only when the whole spread cone is inside the hitbox (deterministic).
inline float HitChance(const HitChanceInput& in) {
    if (!std::isfinite(in.angularDistDeg) || !std::isfinite(in.hitRadiusDeg) ||
        !std::isfinite(in.spreadDeg) || in.hitRadiusDeg <= 0.f)
        return 0.f;
    const float d = std::max(0.f, in.angularDistDeg);
    const float r = in.hitRadiusDeg;
    const float s = std::max(0.f, in.spreadDeg);
    float p = 0.f;
    if (s <= 1e-5f) {
        p = (d <= r) ? 1.f : 0.f;
    } else if (d + s <= r) {
        p = 1.f; // full cone coverage -> deterministic 100%
    } else if (d >= r + s) {
        p = 0.f;
    } else {
        // Linear radial approximation of the overlap fraction near the edge.
        p = std::clamp((r + s - d) / (2.f * s), 0.f, 1.f);
        p *= p * (3.f - 2.f * p);
    }
    const int n = std::max(1, in.pellets);
    if (n == 1) return p;
    const float any = 1.f - std::pow(1.f - p, static_cast<float>(n));
    return (p >= 1.f) ? 1.f : std::clamp(any, 0.f, std::nextafter(1.f, 0.f));
}

inline bool GuaranteedHit(float chance) {
    return chance >= 1.f;
}

} // namespace Combat
} // namespace Silenzio
