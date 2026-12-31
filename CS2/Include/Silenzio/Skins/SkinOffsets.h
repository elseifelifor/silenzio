#pragma once
// Silenzio - Skins/SkinOffsets.h : skin-changer-only field offsets, globals
// and code signatures resolved from the running client.dll.
//
// Common pawn/weapon/entity-list offsets stay in Config/BuildOffsets.h. The
// values here are the extra econ/glove/knife fields and the skin function
// signatures ported from the reference project (Keydak/cs2-external-esp).
// Everything fails closed: an unresolved signature stays 0 and the runtime
// disables only the feature that needs it.

#include <cstddef>
#include <cstdint>
#include <string>

#include "Silenzio/Memory/Memory.h"

namespace Silenzio {
namespace Skins {

namespace so {

// ---- C_EconItemView / CAttributeList / CAttributeContainer --------------------
constexpr uintptr_t m_hMyWeapons          = 0x48;   // CPlayer_WeaponServices
constexpr uintptr_t m_AttributeList       = 0x208;  // C_EconItemView
constexpr uintptr_t m_Attributes          = 0x8;    // CAttributeList -> CUtlVector
constexpr uintptr_t m_iItemIDHigh         = 0x1D0;  // uint32
constexpr uintptr_t m_iItemIDLow          = 0x1D4;  // uint32
constexpr uintptr_t m_iAccountID          = 0x1D8;  // uint32
constexpr uintptr_t m_iEntityQuality      = 0x1BC;  // int32
constexpr uintptr_t m_bInitialized        = 0x1E8;  // bool
constexpr uintptr_t m_nSubclassID         = 0x380;  // CUtlStringToken on C_BaseEntity

// ---- C_CSPlayerPawn glove / arms fields ---------------------------------------
// C_CSPlayerPawn glove layout from cs2-dumper 2026-11-24 (client_dll.hpp):
// m_bNeedToReApplyGloves=0x179D, m_EconGloves=0x17A0, m_hHudModelArms=0x1DD8.
// (The 2026-10-31 values 0x176D/0x1770/0x1DA8 were stale and made glove
// writes land in the wrong pawn memory.)
constexpr uintptr_t m_EconGloves          = 0x17A0; // C_EconItemView
constexpr uintptr_t m_bNeedToReApplyGloves= 0x179D; // bool
constexpr uintptr_t m_hHudModelArms       = 0x1DD8; // CHandle<C_CS2HudModelArms>
constexpr uintptr_t gloveHelper           = 0x1628; // fallback; signature overrides

// ---- scene node / model state -------------------------------------------------
constexpr uintptr_t m_MeshGroupMask       = 0x208;  // uint64 in CModelState
constexpr uintptr_t m_pChild              = 0x40;   // CGameSceneNode*
constexpr uintptr_t m_pNextSibling        = 0x48;   // CGameSceneNode*
constexpr uintptr_t m_pOwner              = 0x30;   // CEntityInstance*
constexpr uintptr_t m_hOwnerEntity        = 0x520;  // CHandle<C_BaseEntity>
constexpr uintptr_t m_fEffects            = 0x52C;  // uint32
constexpr uintptr_t m_ModelName           = 0xA8;   // CUtlSymbolLarge in CModelState

// ---- controllers / game rules -------------------------------------------------
constexpr uintptr_t m_steamID             = 0x788;  // uint64 on CCSPlayerController
constexpr uintptr_t m_hPawn               = 0x6BC;  // CHandle<C_BasePlayerPawn>
constexpr uintptr_t m_nRoundStartCount    = 0xF54;  // uint8 on C_CSGameRules
constexpr uintptr_t kFallbackGameRulesRva = 0x255D650;

// ---- composite owner (skin material tracker) ----------------------------------
constexpr uintptr_t compositeOwner         = 0x610; // C_BaseModelEntity
constexpr uintptr_t compositeMaterials     = 0x4A8; // count sits at -0x8
constexpr uintptr_t compositePending       = 0x4B8; // int32
constexpr uintptr_t kFallbackViewmodelBuilt= 0x1B20;

} // namespace so

struct SkinOffsets {
    // Globals, RVAs in client.dll
    uintptr_t dwEntityList            = 0;
    uintptr_t dwLocalPlayerController = 0;
    uintptr_t dwGameRules             = 0;
    uintptr_t dwCSGOInput             = 0;

    // Functions, RVAs in client.dll
    uintptr_t fnRegenerateWeaponSkins = 0;
    uintptr_t fnClearMaterials        = 0;
    uintptr_t fnUpdateWeaponSkin      = 0;
    uintptr_t fnUpdateViewmodelSkin   = 0;
    uintptr_t fnSetMeshGroupMask      = 0;
    uintptr_t fnSetModel              = 0;
    uintptr_t fnSubclassChanged       = 0;
    uintptr_t fnShowDefaultGloves     = 0;

    // Glove code sites / flag, RVAs in client.dll
    uintptr_t gloveRemoveJump         = 0;
    uintptr_t precacheGlovesFlag      = 0;

    // Field offsets discovered from signatures (fallbacks above)
    uintptr_t gloveHelper             = so::gloveHelper;
    uintptr_t viewmodelSkinBuilt      = so::kFallbackViewmodelBuilt;
    uintptr_t compositeOwner          = so::compositeOwner;
    uintptr_t compositeMaterials      = so::compositeMaterials;
    uintptr_t compositePending        = so::compositePending;

    // True when the minimum for weapon skins resolved. Optional features are
    // checked individually by the runtime (gloves / knives / agents).
    bool coreOk = false;

    bool HasGloveLoading() const { return precacheGlovesFlag != 0; }
    bool HasKnives() const { return fnSubclassChanged != 0 && fnSetModel != 0; }
    bool HasAgents() const { return fnSetModel != 0; }

    std::string Summary() const;
};

// Resolves globals and signatures from client.dll. Safe to call on a dead or
// non-CS2 process: every failure leaves the field zeroed.
bool ResolveSkinOffsets(const Memory::Process& proc,
                        uintptr_t clientBase,
                        size_t clientSize,
                        SkinOffsets& out);

} // namespace Skins
} // namespace Silenzio
