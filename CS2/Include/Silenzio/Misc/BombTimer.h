#pragma once
// Silenzio - Misc/BombTimer.h : pure planted-C4 timer logic. No offsets or
// Windows calls here, so every state is unit-testable offline.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstddef>

namespace Silenzio {
namespace BombTimer {

constexpr double kDefuseSecondsNoKit = 10.0;
constexpr double kDefuseSecondsKit   = 5.0;
constexpr double kLowTimeSeconds     = 5.0;
constexpr double kDefuseLengthTolerance = 0.25;

enum class State {
    Absent,
    Planted,
    Defusing,
    Defused,
    Exploded
};

struct Input {
    bool   planted        = false;
    double curtime        = 0.0;
    double blowTime       = 0.0;   // m_flC4Blow (absolute game time)
    bool   beingDefused   = false; // m_bBeingDefused
    double defuseCountDown = 0.0;  // m_flDefuseCountDown (absolute game time)
    double defuseLength   = 0.0;   // m_flDefuseLength (duration seconds)
    bool   hasDefuser     = false; // defuser kit of the defusing player
    bool   defused        = false; // optional end-of-round status
    bool   exploded       = false; // optional end-of-round status
    int    bombSite       = -1;    // 0 = A, 1 = B, -1 = unknown (m_nBombSite)
};

struct Status {
    State  state = State::Absent;
    double remaining = 0.0;        // seconds shown by the HUD
    bool   defuseWillFail = false; // defuse takes longer than the bomb timer
    bool   lowTime = false;        // red highlight when remaining <= 5s
    bool   valid = false;          // false for Absent
    int    bombSite = -1;          // 0 = A, 1 = B, -1 = unknown
};

inline const char* SiteLabel(int site, bool ru) {
    if (site == 0) return ru ? "ПЛЕНТ A" : "PLANT A";
    if (site == 1) return ru ? "ПЛЕНТ B" : "PLANT B";
    return "";
}

inline double EffectiveDefuseDuration(bool hasDefuser) {
    return hasDefuser ? kDefuseSecondsKit : kDefuseSecondsNoKit;
}

// Returns the duration that should be trusted: the reported value when it is
// consistent with the kit flag, otherwise the correct value for that flag.
inline double ConsistentDefuseLength(bool hasDefuser, double reported) {
    const double expected = EffectiveDefuseDuration(hasDefuser);
    if (std::isfinite(reported) && reported > 0.001 &&
        std::fabs(reported - expected) <= kDefuseLengthTolerance)
        return reported;
    return expected;
}

inline double RawDefuseRemaining(const Input& in) {
    if (!in.beingDefused) return -1.0;
    const double expected = EffectiveDefuseDuration(in.hasDefuser);
    const double countRem = in.defuseCountDown - in.curtime;
    const bool reportedOk = std::isfinite(in.defuseLength) && in.defuseLength > 0.001;
    const bool consistent = reportedOk && std::fabs(in.defuseLength - expected) <= kDefuseLengthTolerance;
    if (!reportedOk) {
        // Without m_flDefuseLength, clamp the countdown to the kit duration.
        if (!std::isfinite(countRem)) return expected;
        return std::clamp(countRem, 0.0, expected);
    }
    if (consistent) {
        if (!std::isfinite(countRem)) return expected;
        return std::clamp(countRem, 0.0, expected);
    }
    // Kit flag and length disagree: recover elapsed time from the reported
    // length/countdown pair and recompute with the duration required by the kit.
    double elapsed = 0.0;
    if (std::isfinite(countRem)) elapsed = std::clamp(in.defuseLength - countRem, 0.0, expected);
    return std::clamp(expected - elapsed, 0.0, expected);
}

inline Status Evaluate(const Input& in) {
    Status out;
    out.bombSite = (in.bombSite == 0 || in.bombSite == 1) ? in.bombSite : -1;
    if (!in.planted) {
        if (in.defused) {
            out.state = State::Defused;
            out.valid = true;
        } else if (in.exploded) {
            out.state = State::Exploded;
            out.valid = true;
        } else {
            out.state = State::Absent;
            out.valid = false;
        }
        return out;
    }

    const double blowRem = in.blowTime - in.curtime;
    if (!std::isfinite(blowRem) || blowRem <= 0.0) {
        out.state = State::Exploded;
        out.remaining = 0.0;
        out.valid = true;
        return out;
    }

    out.valid = true;
    if (in.beingDefused) {
        const double defRem = RawDefuseRemaining(in);
        if (defRem <= 0.0 && blowRem > 0.0) {
            out.state = State::Defused;
            out.remaining = 0.0;
            return out;
        }
        if (defRem > blowRem) {
            // Not enough time to finish the defuse: explosion timer wins.
            out.state = State::Defusing;
            out.remaining = blowRem;
            out.defuseWillFail = true;
        } else {
            out.state = State::Defusing;
            out.remaining = defRem;
        }
    } else {
        out.state = State::Planted;
        out.remaining = blowRem;
    }
    out.remaining = std::max(0.0, out.remaining);
    out.lowTime = out.remaining <= kLowTimeSeconds;
    return out;
}

// Formats remaining seconds as m:ss.t (e.g. 0:05.3).
inline void FormatTime(double seconds, char* out, std::size_t outSz) {
    if (!out || outSz == 0) return;
    if (!std::isfinite(seconds) || seconds < 0.0) seconds = 0.0;
    const double tenths = std::floor(seconds * 10.0 + 1e-6);
    const int totalTenths = static_cast<int>(tenths);
    const int mins = totalTenths / 600;
    const int secTenths = totalTenths % 600;
    std::snprintf(out, outSz, "%d:%04.1f", mins, static_cast<double>(secTenths) / 10.0);
}

inline const char* StatusLabel(State state, bool ru) {
    switch (state) {
    case State::Defusing: return ru ? "Разминирование" : "Defusing";
    case State::Defused:  return ru ? "Разминировано" : "Defused";
    case State::Exploded: return ru ? "Взрыв" : "Exploded";
    case State::Planted:  return ru ? "Бомба" : "Bomb";
    default:              return "";
    }
}

} // namespace BombTimer
} // namespace Silenzio
