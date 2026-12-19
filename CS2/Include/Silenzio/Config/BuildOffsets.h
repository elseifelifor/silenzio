#pragma once
// Silenzio — build-dependent values. ONE place: every feature reads offsets from here.
// ESP.h exposes them as `namespace off = bo;` so existing code keeps compiling.
//
// kUnset means "not known". A feature that needs an unset value gates itself off and
// never reads at address 0.
//
// Kinds:  RVA   = offset from the client.dll image base
//         FIELD = offset inside the named struct/class
//
// Sources (labels used below):
//   [DUMP] cs2-dumper output, header timestamp 2026-12-08.
//   [TY]   hand-written layout from tiansongyu/cs2_cheat.
//   [PL]   xsip/PureLiquid-CS2-External SDK dump (older build).
//   [MINE] assumption, not read from any artifact. Verify before trusting.

#include <cstdint>

namespace Silenzio {
namespace bo {

constexpr uintptr_t kUnset = ~static_cast<uintptr_t>(0);
constexpr bool IsSet(uintptr_t v) { return v != kUnset; }

// ---- client.dll globals (RVA) ---------------------------------------------------
// The entity-list global moves between builds and the pattern scanner can land on an
// unrelated global with the same shape, so the runtime validates every candidate by
// walking list -> chunk -> controller -> pawn and picking the first that resolves the
// local player (see ValidateEntityListRva in main.cpp). Both RVAs below were observed
// pointing at a usable list on build 2026-12-17; the order is only a hint.
constexpr uintptr_t dwEntityListCandidates[] = { 0x23B46C8, 0x2714590 };
constexpr uintptr_t dwEntityList      = dwEntityListCandidates[0]; // RVA, [LIVE]
constexpr uintptr_t dwViewMatrix      = 0x25643D0; // RVA, [DUMP] verified live
constexpr uintptr_t dwLocalPlayerPawn = 0x255EAB8; // RVA, [DUMP] verified live
constexpr uintptr_t dwGlobalVars      = 0x222AAD0; // RVA, [DUMP]
constexpr uintptr_t dwSensitivity     = 0x255BC48; // RVA, [DUMP]

// ---- CGlobalVarsBase ------------------------------------------------------------
constexpr uintptr_t globalVars_mapNamePtr = 0x188; // char*, [TY]

// ---- C_BaseEntity / C_BasePlayerPawn --------------------------------------------
constexpr uintptr_t m_iHealth            = 0x34C;  // int32, [DUMP]
constexpr uintptr_t m_iTeamNum           = 0x3E7;  // uint8, [DUMP]
constexpr uintptr_t m_lifeState          = 0x354;  // uint8, 0 = alive, [DUMP]
constexpr uintptr_t m_pGameSceneNode     = 0x330;  // CGameSceneNode*, [DUMP]
constexpr uintptr_t m_vOldOrigin         = 0x14A4; // Vector, [DUMP]
constexpr uintptr_t m_vecAbsOrigin       = 0xC8;   // inside CGameSceneNode, [DUMP]
constexpr uintptr_t m_iShotsFired        = 0x1EE8; // int32, [DUMP] verified live (0x270C was stale)
constexpr uintptr_t m_pAimPunchServices  = 0x1598; // CCSPlayer_AimPunchServices*, [DUMP] verified live
constexpr uintptr_t aimPunchPredictableBaseAngle = 0x50; // QAngle inside it, [DUMP] verified live (nonzero)
constexpr uintptr_t m_flFlashDuration    = 0x1510; // float, C_CSPlayerPawnBase, [DUMP] verified live
constexpr uintptr_t m_flFOVSensitivityAdjust = 0x149C; // float, [DUMP] verified live, scope FOV factor

// ---- entity spotted state -------------------------------------------------------
// Live check 2026-12-17: 0x1EB8+8 flag=1 and 0x1EB8+0xC mask=0x1 on spotted enemies
// (0x26E0 read back all zeros, stale). [DUMP] + [LIVE] verified.
constexpr uintptr_t m_entitySpottedState = 0x1EB8; // EntitySpottedState_t
constexpr uintptr_t m_bSpotted           = 0x8;    // bool inside it, [DUMP]
// uint32[2]: bit N set = entity was spotted by the 0-based controller slot N
// (controller loop index i = slot - 1). Verified live: local controller slot 1 -> bit 0.
constexpr uintptr_t m_bSpottedByMask     = 0xC;    // [DUMP]

// ---- crosshair target (triggerbot) ----------------------------------------------
// CEntityIndex of the pawn under the crosshair, on C_CSPlayerPawn. [DUMP] verified
// live (-1 when nothing is under the crosshair, real handle otherwise).
constexpr uintptr_t m_iIDEntIndex        = 0x370C;

// ---- CCSPlayerController --------------------------------------------------------
constexpr uintptr_t m_iszPlayerName   = 0x6FC; // char[128], [DUMP]
constexpr uintptr_t m_hPlayerPawn     = 0x92C; // CHandle<C_CSPlayerPawn>, [DUMP]
constexpr uintptr_t m_hPawn           = 0x6BC; // CHandle<C_BasePlayerPawn>, [DUMP]
constexpr uintptr_t m_hObserverPawn   = 0x930; // CHandle, [DUMP]

// ---- scene / skeleton -----------------------------------------------------------
// pawn + m_pGameSceneNode      -> CGameSceneNode*
// scene + m_modelState         -> CModelState
// modelState + m_boneArray     -> bone array (x,y,z + pad = 32 bytes/bone)
constexpr uintptr_t m_modelState  = 0x140;
constexpr uintptr_t m_boneArray   = 0x80;
constexpr uintptr_t m_nodeToWorld = 0x10;

// ---- glow (CGlowProperty on C_BaseModelEntity) ----------------------------------
constexpr uintptr_t m_Glow          = 0xDE8;
constexpr uintptr_t m_pGlowServices = 0x1588;
constexpr uintptr_t glow_m_fGlowColor    = 0x08; // Vector RGB 0..1
constexpr uintptr_t glow_m_iGlowType     = 0x30;
constexpr uintptr_t glow_m_iGlowTeam     = 0x34;
constexpr uintptr_t glow_m_nGlowRange    = 0x38;
constexpr uintptr_t glow_m_nGlowRangeMin = 0x3C;
constexpr uintptr_t glow_m_glowColorOverride = 0x40;
constexpr uintptr_t glow_m_bFlashing     = 0x44;
constexpr uintptr_t glow_m_flGlowTime    = 0x48;
constexpr uintptr_t glow_m_flGlowStartTime = 0x4C;
constexpr uintptr_t glow_m_bEligibleForScreenHighlight = 0x50;
constexpr uintptr_t glow_m_bActive       = 0x51;

// ---- entity list layout ---------------------------------------------------------
//   list  = *(client + dwEntityList)
//   chunk = *(list + 0x10 + 8 * (index >> 9))
//   entry = chunk + 0x70 * (index & 0x1FF)
//   entity = *(entry)
constexpr uintptr_t entityList_listOffset  = 0x10;
constexpr uintptr_t entityList_entryStride = 0x70;

// ---- services -------------------------------------------------------------------
constexpr uintptr_t C_BasePlayerPawn_m_pObserverServices      = 0x1308; // [DUMP]
constexpr uintptr_t CPlayer_ObserverServices_m_iObserverMode  = 0x48;   // uint8, [DUMP]
constexpr uintptr_t CPlayer_ObserverServices_m_hObserverTarget = 0x4C;  // uint32, [DUMP]

constexpr uintptr_t C_BasePlayerPawn_m_pWeaponServices        = 0x12F0; // [DUMP]
constexpr uintptr_t CPlayer_WeaponServices_m_hActiveWeapon    = 0x60;   // [DUMP]
constexpr uintptr_t C_EconEntity_m_AttributeManager           = 0x1290; // [DUMP]
constexpr uintptr_t C_AttributeContainer_m_Item               = 0x50;   // [DUMP]
constexpr uintptr_t C_EconItemView_m_iItemDefinitionIndex     = 0x1BA;  // uint16, [DUMP]

// ---- dropped-weapon scan (C_BaseEntity / CEntityInstance) ------------------------
// Owner handle candidates inside C_EconEntity: any non-zero, non-invalid handle means
// the weapon is still attached to a player. [TY] candidates; verify per build.
constexpr uintptr_t weaponOwnerHandleCandidates[] = { 0x4E0, 0x4F0, 0x508 };
// CEntityInstance -> CEntityIdentity*; designer name char* sits at one of these
// inside the identity (name pointer or inline string, depending on build).
constexpr uintptr_t CEntityInstance_m_pEntity     = 0x10; // CEntityIdentity*, [TY]
constexpr uintptr_t identityNameCandidates[]      = { 0x18, 0x20, 0x8 };

// ---- sensitivity ------------------------------------------------------------------
constexpr uintptr_t dwSensitivity_sensitivity = 0x58; // float, [DUMP]

// ---- enum values ------------------------------------------------------------------
constexpr uint8_t kObsModeInEye = 2; // [PL]
constexpr uint8_t kObsModeChase = 3; // [PL]

// ---- item definition indices ([MINE]: verify in game before relying on a profile) --
namespace defidx {
constexpr int kDeagle = 1, kElite = 2, kFiveSeven = 3, kGlock = 4, kAwp = 9,
              kFamas = 10, kGalil = 13, kM249 = 14, kM4A4 = 16, kAk47 = 7,
              kNegev = 28, kTec9 = 30, kP2000 = 32, kMp9 = 34, kNova = 35,
              kP250 = 36, kSsg08 = 40, kM4A1S = 60, kUspS = 61, kCz75 = 63, kR8 = 64;
} // namespace defidx

} // namespace bo
} // namespace Silenzio
