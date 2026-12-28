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
constexpr uintptr_t dwGlobalVars      = 0x222AAD0; // RVA, [DUMP] verified live
constexpr uintptr_t dwSensitivity     = 0x255BC48; // RVA, [DUMP]

// ---- CGlobalVarsBase ------------------------------------------------------------
constexpr uintptr_t globalVars_intervalPerTick = 0x1C;  // float, 0.015625 = 1/64 s [LIVE]
constexpr uintptr_t globalVars_tickFraction    = 0x38;  // float in [0,1), sub-tick fraction [LIVE]
constexpr uintptr_t globalVars_tickCount       = 0x44;  // int32, 64 Hz tick counter [LIVE]
constexpr uintptr_t globalVars_tickFractionAlt = 0x50;  // float, fallback fraction [LIVE]
constexpr uintptr_t globalVars_mapNamePtr      = 0x188; // char*, [TY]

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
constexpr uintptr_t aimPunchPredictableBaseTick = 0x48; // int32 GameTick_t, [DUMP] verified via PunchAt caller
constexpr uintptr_t aimPunchPredictableBaseTickInterpAmount = 0x4C; // float, [DUMP] verified via PunchAt caller
// QAngle velocity in deg/s. [DUMP] verified via the PunchAt caller (0x853ca0 passes +0x5C).
constexpr uintptr_t aimPunchPredictableBaseAngleVel = 0x5C;
// C_BaseEntity / pawn fields used by the game's time query (0x852aa0): predicted local
// pawns read the global tick + sub-tick fraction; others fall back to the next tick.
constexpr uintptr_t m_bPredictable       = 0x569;  // bool, [DUMP]
constexpr uintptr_t m_hController        = 0x14BC; // CHandle<CBasePlayerController>, [DUMP]
constexpr uintptr_t m_flFlashDuration    = 0x1510; // float, C_CSPlayerPawnBase, [DUMP] verified live
constexpr uintptr_t m_flFOVSensitivityAdjust = 0x149C; // float, [DUMP] verified live, scope FOV factor
// ---- local pawn motion (verified live 2026-12-24 against the running build) ----
constexpr uintptr_t m_vecVelocity       = 0x430;  // Vector, C_BaseEntity, [DUMP] verified live
constexpr uintptr_t m_fFlags            = 0x3F4;  // uint32, C_BaseEntity (bit 0 = on ground), [DUMP] verified live
constexpr uintptr_t m_angEyeAngles      = 0x3630; // QAngle (pitch, yaw, roll), C_CSPlayerPawn, [DUMP] verified live

// ---- smoke grenade projectile (C_SmokeGrenadeProjectile) -------------------------
// [DUMP], NOT verified live. A wrong offset simply yields no smoke spheres; the gate
// then falls back to visibility only.
constexpr uintptr_t m_bDidSmokeEffect     = 0x1364; // bool, effect active
constexpr uintptr_t m_vSmokeDetonationPos = 0x1378; // Vector, sphere centre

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
// [DUMP] cs2-dumper 2026-12-08: m_modelState=0x140, m_boneArray=0x80,
// m_nodeToWorld=0x10, bone entry stride 32 bytes (x,y,z + 5 floats).
constexpr uintptr_t m_modelState  = 0x140;
constexpr uintptr_t m_boneArray   = 0x80;
constexpr uintptr_t m_nodeToWorld = 0x10;
constexpr uintptr_t m_boneEntrySize = 32; // [DUMP]
constexpr int       m_boneArrayMax  = 128; // [DUMP] model skeleton capacity

// Full CS2 humanoid bone map. [DUMP] cs2-dumper 2026-12-08 skeleton bone list
// (weapon/finger bones sit between the limb bones; only body bones are listed).
namespace bone {
enum GameBone : int {
    Pelvis = 0, Spine0 = 1, Spine1 = 2, Spine2 = 3, Spine3 = 4,
    Neck = 5, Head = 6,
    ClavicleL = 7, UpperArmL = 8, LowerArmL = 9, HandL = 10,
    ClavicleR = 12, UpperArmR = 13, LowerArmR = 14, HandR = 15,
    ThighL = 22, CalfL = 23, FootL = 24,
    ThighR = 25, CalfR = 26, FootR = 27
};
} // namespace bone

// Client-side slot -> game bone leaf index. Slot order matches AimMath::Slot exactly.
// [DUMP] mapped from the bone map above; parents are described by AimMath::kSkeletonSegs.
constexpr int boneSlotToGame[] = {
    bone::Head,      // 0  Head
    bone::Neck,      // 1  Neck
    bone::Spine3,    // 2  Spine2 (upper chest)
    bone::Spine1,    // 3  Spine
    bone::Pelvis,    // 4  Pelvis
    bone::UpperArmL, // 5  LUpper
    bone::LowerArmL, // 6  LFore
    bone::HandL,     // 7  LHand
    bone::UpperArmR, // 8  RUpper
    bone::LowerArmR, // 9  RFore
    bone::HandR,     // 10 RHand
    bone::ThighL,    // 11 LThigh
    bone::CalfL,     // 12 LCalf
    bone::FootL,     // 13 LFoot
    bone::ThighR,    // 14 RThigh
    bone::CalfR,     // 15 RCalf
    bone::FootR,     // 16 RFoot
    bone::ClavicleL, // 17 LClav
    bone::ClavicleR  // 18 RClav
};
constexpr int boneSlotCount = static_cast<int>(sizeof(boneSlotToGame) / sizeof(boneSlotToGame[0]));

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

// ---- item definition indices (verified against CS2 items_game / public lists) ------
namespace defidx {
constexpr int kDeagle = 1, kElite = 2, kFiveSeven = 3, kGlock = 4, kAwp = 9,
              kFamas = 10, kGalil = 13, kM249 = 14, kM4A4 = 16, kAk47 = 7,
              kMac10 = 17, kP90 = 19, kMp5sd = 23, kUmp45 = 24, kXm1014 = 25,
              kBizon = 26, kMag7 = 27, kNegev = 28, kSawedOff = 29, kTec9 = 30,
              kP2000 = 32, kMp7 = 33, kMp9 = 34, kNova = 35, kP250 = 36,
              kScar20 = 38, kSg553 = 39, kSsg08 = 40, kM4A1S = 60, kUspS = 61,
              kCz75 = 63, kR8 = 64, kAug = 8, kG3sg1 = 11;
} // namespace defidx

// ---- planted C4 / bomb timer -------------------------------------------------------
// Layout from cs2-dumper (client.dll schema 2026-12-08, same dump as the other
// verified offsets in this file). If a future CS2 update moves these fields the
// reader fails closed (plausibility guards) and the HUD simply hides the timer.
constexpr uintptr_t dwPlantedC4                         = 0x24C4F68; // RVA, C_PlantedC4*
constexpr uintptr_t dwGlobalVars_curtime                = 0x30;      // float, inside CGlobalVarsBase
constexpr bool kPlantedC4LayoutVerified                 = true;
constexpr uintptr_t C_PlantedC4_m_bBombTicking          = 0x1288;    // bool
constexpr uintptr_t C_PlantedC4_m_nBombSite             = 0x128C;    // int32: 0 = A, 1 = B [DUMP cs2-dumper 2026-12-08]
constexpr uintptr_t C_PlantedC4_m_flC4Blow              = 0x12B8;    // GameTime_t (absolute)
constexpr uintptr_t C_PlantedC4_m_bHasExploded          = 0x12BD;    // bool
constexpr uintptr_t C_PlantedC4_m_bBeingDefused         = 0x12C4;    // bool
constexpr uintptr_t C_PlantedC4_m_flDefuseLength        = 0x12D4;    // float (10 / 5 s)
constexpr uintptr_t C_PlantedC4_m_flDefuseCountDown     = 0x12D8;    // GameTime_t (absolute)
constexpr uintptr_t C_PlantedC4_m_bBombDefused          = 0x12DC;    // bool
constexpr uintptr_t C_PlantedC4_m_hBombDefuser          = 0x12E0;    // CHandle<C_CSPlayerPawn>
constexpr uintptr_t C_BasePlayerPawn_m_pItemServices    = 0x12F8;    // CCSPlayer_ItemServices*
constexpr uintptr_t CCSPlayer_ItemServices_m_bHasDefuser= 0x48;      // bool

} // namespace bo
} // namespace Silenzio
