#pragma once
// Silenzio — game-state reads shared by aimbot / triggerbot / spectators / grenade helper.
// One validated read layer: every build-dependent value comes from Config/BuildOffsets.h.

#include <windows.h>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

#include "Silenzio/Memory/Memory.h"
#include "Silenzio/Config/BuildOffsets.h"

namespace Silenzio {
namespace GameState {

inline bool PlausibleAddr(uintptr_t p) {
    return p >= 0x10000 && p < 0x00007FFFFFFFFFFFull;
}

// Pointers to objects are 8-byte aligned; character data is not.
inline bool PlausiblePtr(uintptr_t p) {
    return PlausibleAddr(p) && (p & 0x7) == 0;
}

// RVA must be set and inside the module we attached to.
inline bool RvaInside(uintptr_t base, size_t size, uintptr_t rva) {
    return bo::IsSet(rva) && base && size && rva < size;
}

// Partial read == failure. Never returns a half-filled value as success.
template <typename T>
inline bool ReadChecked(const Memory::Process& proc, uintptr_t addr, T& out) {
    if (!addr) return false;
    T tmp{};
    if (!proc.Read(addr, &tmp, sizeof(T))) return false;
    out = tmp;
    return true;
}

// Entity list layout comes from BuildOffsets.h:
//   chunk = list + 0x10 + 8 * (i >> 9)
//   entry = chunk + 0x70 * (i & 0x1FF)
//   entity = *entry
inline uintptr_t EntityByIndex(const Memory::Process& proc, uintptr_t entityList, uint32_t index) {
    if (!PlausiblePtr(entityList) || index >= 0x8000) return 0;
    uintptr_t chunk = 0;
    if (!ReadChecked(proc, entityList + bo::entityList_listOffset +
                          8 * static_cast<uintptr_t>(index >> 9), chunk) ||
        !PlausiblePtr(chunk))
        return 0;
    uintptr_t ent = 0;
    if (!ReadChecked(proc, chunk + bo::entityList_entryStride *
                                     static_cast<uintptr_t>(index & 0x1FF), ent) ||
        !PlausiblePtr(ent))
        return 0;
    return ent;
}

inline uintptr_t ResolveHandle(const Memory::Process& proc, uintptr_t entityList, uint32_t handle) {
    if (!handle || handle == 0xFFFFFFFFu) return 0;
    return EntityByIndex(proc, entityList, handle & 0x7FFF);
}

inline uintptr_t ReadEntityList(const Memory::Process& proc, uintptr_t clientBase, uintptr_t rva) {
    if (!clientBase || !bo::IsSet(rva)) return 0;
    uintptr_t list = 0;
    if (!ReadChecked(proc, clientBase + rva, list) || !PlausiblePtr(list)) return 0;
    return list;
}

// Strong sanity check for a candidate entity list: at least one controller in the
// chunk must resolve to a live pawn. When `localPawn` is given, that pawn must be
// reachable through the list, which rules out a pattern hit on unrelated memory.
inline bool ValidateEntityList(const Memory::Process& proc, uintptr_t entityList,
                               uintptr_t localPawn = 0) {
    if (!PlausiblePtr(entityList)) return false;
    int resolved = 0;
    bool localSeen = false;
    for (int i = 1; i < 64; ++i) {
        const uintptr_t controller = EntityByIndex(proc, entityList, static_cast<uint32_t>(i));
        if (!controller) continue;
        uint32_t h = 0;
        if (!ReadChecked(proc, controller + bo::m_hPlayerPawn, h)) continue;
        if (!h || h == 0xFFFFFFFFu) continue;
        const uintptr_t pawn = ResolveHandle(proc, entityList, h);
        if (!PlausiblePtr(pawn)) continue;
        int health = 0;
        if (!ReadChecked(proc, pawn + bo::m_iHealth, health)) continue;
        if (health < 0 || health > 100) continue;
        ++resolved;
        if (localPawn && pawn == localPawn) localSeen = true;
    }
    if (localPawn) return localSeen;
    return resolved > 0;
}

// ---- active weapon -------------------------------------------------------------------
// Returns the item definition index of the weapon the pawn is holding, or 0 on any
// failure (0 is never a valid defindex, so failure is distinguishable).
inline int ReadActiveWeaponDefIndex(const Memory::Process& proc, uintptr_t entityList, uintptr_t pawn) {
    if (!PlausiblePtr(pawn) || !PlausiblePtr(entityList)) return 0;
    uintptr_t wsvc = 0;
    if (!ReadChecked(proc, pawn + bo::C_BasePlayerPawn_m_pWeaponServices, wsvc) || !PlausiblePtr(wsvc))
        return 0;
    uint32_t hWeapon = 0;
    if (!ReadChecked(proc, wsvc + bo::CPlayer_WeaponServices_m_hActiveWeapon, hWeapon)) return 0;
    const uintptr_t weapon = ResolveHandle(proc, entityList, hWeapon);
    if (!weapon) return 0;
    uint16_t def = 0;
    const uintptr_t addr = weapon + bo::C_EconEntity_m_AttributeManager +
                           bo::C_AttributeContainer_m_Item + bo::C_EconItemView_m_iItemDefinitionIndex;
    if (!ReadChecked(proc, addr, def)) return 0;
    if (def == 0 || def > 5000) return 0;
    return def;
}

// Trigger profile slot (see OverlayConfig::triggerWeapons in Gui.h):
// 0 pistols (rest) 1 ak 2 famas 3 galil 4 m249 5 m4a4 6 negev 7 m4a1s 8 awp 9 ssg
// 10 mp9 11 nova 12 deagle 13 r8 revolver
// -1 = a weapon without a profile (knife, grenade, c4, ...).
inline int TriggerSlotForDefIndex(int def) {
    using namespace bo::defidx;
    switch (def) {
    case kDeagle: return 12;
    case kR8:     return 13;
    case kElite: case kFiveSeven: case kGlock: case kTec9:
    case kP2000: case kP250: case kUspS: case kCz75: return 0;
    case kAk47:  return 1;
    case kFamas: return 2;
    case kGalil: return 3;
    case kM249:  return 4;
    case kM4A4:  return 5;
    case kNegev: return 6;
    case kM4A1S: return 7;
    case kAwp:   return 8;
    case kSsg08: return 9;
    case kMp9:   return 10;
    case kNova:  return 11;
    default:     return -1;
    }
}

// ---- sensitivity ---------------------------------------------------------------------
// 0 when it cannot be read or is implausible; callers then use the 1 count/px fallback.
inline float ReadSensitivity(const Memory::Process& proc, uintptr_t clientBase) {
    if (!clientBase || !bo::IsSet(bo::dwSensitivity)) return 0.f;
    uintptr_t obj = 0;
    if (!ReadChecked(proc, clientBase + bo::dwSensitivity, obj) || !PlausiblePtr(obj)) return 0.f;
    float s = 0.f;
    if (!ReadChecked(proc, obj + bo::dwSensitivity_sensitivity, s)) return 0.f;
    if (!(s > 0.001f && s < 100.f)) return 0.f;
    return s;
}

// ---- local player --------------------------------------------------------------------
inline bool ReadLocalFlashed(const Memory::Process& proc, uintptr_t localPawn) {
    if (!PlausiblePtr(localPawn) || !bo::IsSet(bo::m_flFlashDuration)) return false;
    float d = 0.f;
    if (!ReadChecked(proc, localPawn + bo::m_flFlashDuration, d)) return false;
    return std::isfinite(d) && d > 0.5f && d < 60.f;
}

// Scope/FOV sensitivity factor (m_flFOVSensitivityAdjust). 1.0 when unavailable.
inline float ReadFovAdjust(const Memory::Process& proc, uintptr_t localPawn) {
    if (!PlausiblePtr(localPawn) || !bo::IsSet(bo::m_flFOVSensitivityAdjust)) return 1.f;
    float f = 0.f;
    if (!ReadChecked(proc, localPawn + bo::m_flFOVSensitivityAdjust, f)) return 1.f;
    if (!(f > 0.01f && f < 10.f)) return 1.f;
    return f;
}

// ---- map name ------------------------------------------------------------------------
// "de_mirage" or "" on any failure. Lower-cased; path and extension stripped; only
// [a-z0-9_-] accepted, 3..64 chars.
inline std::string NormalizeMapId(std::string v) {
    const size_t slash = v.find_last_of("/\\");
    if (slash != std::string::npos) v.erase(0, slash + 1);
    const size_t dot = v.find('.');
    if (dot != std::string::npos) v.erase(dot);
    if (v.size() < 3 || v.size() > 64) return {};
    for (char& c : v) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!std::isalnum(u) && c != '_' && c != '-') return {};
        c = static_cast<char>(std::tolower(u));
    }
    return v;
}

inline std::string ReadMapName(const Memory::Process& proc, uintptr_t clientBase) {
    if (!clientBase || !bo::IsSet(bo::dwGlobalVars)) return {};
    uintptr_t gv = 0;
    if (!ReadChecked(proc, clientBase + bo::dwGlobalVars, gv) || !PlausiblePtr(gv)) return {};
    uintptr_t strPtr = 0;
    if (!ReadChecked(proc, gv + bo::globalVars_mapNamePtr, strPtr) || !PlausibleAddr(strPtr)) return {};
    for (const size_t want : { size_t(95), size_t(48), size_t(24) }) {
        char buf[96]{};
        if (!proc.Read(strPtr, buf, want)) continue;
        buf[want] = '\0';
        return NormalizeMapId(std::string(buf, strnlen(buf, want)));
    }
    return {};
}

} // namespace GameState
} // namespace Silenzio
