#pragma once
// Silenzio — build-dependent values added by the Aimbot / Triggerbot / Spectators /
// GrenadeHelper tickets. ONE place. Nothing here is hardcoded in feature code.
//
// kUnset (all bits set) means "not known". It is never confused with a real 0.
// A feature that needs an unset value gates itself off; it never reads at 0.
//
// Kinds:  RVA   = offset from the client.dll image base
//         FIELD = offset inside the named struct/class
//
// Sources (labels used in the comments below):
//   [DUMP]  cs2-dumper output committed in tiansongyu/cs2_cheat,
//           external-cheat-base/generated/{offsets,client_dll}.hpp,
//           header timestamp 2026-12-08 19:37 UTC.
//           Your ESP.h globals dwEntityList / dwViewMatrix / dwLocalPlayerPawn are
//           byte-identical to this dump, so it is the best traceable match for your
//           build. NOT verified against your running client.dll.
//   [TY]    tiansongyu/cs2_cheat src/core/memory/game_layout.hpp (hand-written layout,
//           the author states cs2-dumper does not emit it). Unverified for your build.
//   [PL]    xsip/PureLiquid-CS2-External SDK dump. Build unknown, older than [DUMP].
//   [MINE]  my own assumption, not read from any artifact. Verify before trusting.

#include <cstdint>

namespace Silenzio {
namespace bo {

constexpr uintptr_t kUnset = ~static_cast<uintptr_t>(0);
constexpr bool IsSet(uintptr_t v) { return v != kUnset; }

// ---- RVAs from client.dll base ------------------------------------------------
constexpr uintptr_t dwGlobalVars  = 0x222AAD0; // RVA, [DUMP]. *(client+rva) = CGlobalVarsBase*
constexpr uintptr_t dwSensitivity = 0x255BC48; // RVA, [DUMP]. *(client+rva) = object holding sensitivity

// ---- fields ---------------------------------------------------------------------
constexpr uintptr_t dwSensitivity_sensitivity = 0x58;  // FIELD of dwSensitivity object, float, [DUMP]
constexpr uintptr_t globalVars_mapNamePtr     = 0x188; // FIELD of CGlobalVarsBase: char* map name, [TY]

constexpr uintptr_t CBasePlayerController_m_hPawn            = 0x6BC;  // FIELD, uint32 handle, [DUMP]
constexpr uintptr_t CCSPlayerController_m_hObserverPawn      = 0x930;  // FIELD, uint32 handle, [DUMP]
constexpr uintptr_t C_BasePlayerPawn_m_pObserverServices     = 0x1308; // FIELD, ptr, [DUMP]
constexpr uintptr_t CPlayer_ObserverServices_m_iObserverMode = 0x48;   // FIELD, uint8, [DUMP]
constexpr uintptr_t CPlayer_ObserverServices_m_hObserverTarget = 0x4C; // FIELD, uint32 handle, [DUMP]

constexpr uintptr_t C_BasePlayerPawn_m_pWeaponServices   = 0x12F0; // FIELD, ptr, [DUMP]
constexpr uintptr_t CPlayer_WeaponServices_m_hActiveWeapon = 0x60; // FIELD, uint32 handle, [DUMP]
constexpr uintptr_t C_EconEntity_m_AttributeManager      = 0x1290; // FIELD, [DUMP]
constexpr uintptr_t C_AttributeContainer_m_Item          = 0x50;   // FIELD, [DUMP]
constexpr uintptr_t C_EconItemView_m_iItemDefinitionIndex = 0x1BA; // FIELD, uint16, [DUMP]

// ---- enum values ----------------------------------------------------------------
// ObserverMode_t, [PL] (older build than [DUMP]; the dump has no enum values).
constexpr uint8_t kObsModeInEye = 2;
constexpr uint8_t kObsModeChase = 3;

// ---- item definition indices ([MINE]: my memory of the CS2 item schema) -----------
// AK-47 = 7 and M4A4 = 16 agree with the WeaponID enum already in your RCS.h.
// Everything else is from memory, check them in-game before relying on a profile slot.
namespace defidx {
constexpr int kDeagle = 1, kElite = 2, kFiveSeven = 3, kGlock = 4, kAwp = 9,
              kFamas = 10, kGalil = 13, kM249 = 14, kM4A4 = 16, kAk47 = 7,
              kNegev = 28, kTec9 = 30, kP2000 = 32, kMp9 = 34, kNova = 35,
              kP250 = 36, kSsg08 = 40, kM4A1S = 60, kUspS = 61, kCz75 = 63, kR8 = 64;
} // namespace defidx

} // namespace bo
} // namespace Silenzio
