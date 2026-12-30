#pragma once
// Silenzio - Config/WeaponProfiles.h : stable weapon profile ids, display groups,
// per-weapon icon asset slugs and the defindex -> profile table shared by GUI/runtime.
//
// Profile ids are persisted in configs/codes. Never renumber existing ids;
// append new profiles before kProfileCount instead.

#include <cstddef>

namespace Silenzio {
namespace WeaponProfiles {

enum ProfileId : int {
    kPistols = 0,   // legacy hidden (generic pistols are no longer used)
    kAk47,
    kFamas,
    kGalil,
    kM249,
    kM4A4,
    kNegev,
    kM4A1S,
    kAwp,
    kSsg08,
    kScar20,
    kG3sg1,
    kMp9,
    kMac10,
    kMp7,
    kMp5sd,
    kUmp45,
    kP90,
    kPpbizon,
    kShotgun,       // legacy hidden shared shotgun profile (migrated to kNova..)
    kDeagle,
    kR8,
    kNova,
    kXm1014,
    kMag7,
    kSawedOff,
    kProfileCount
};

// Display groups, in the order shown in every weapon selector.
enum GroupId : int {
    kGrpHidden = -1,
    kGrpPistols = 0,
    kGrpSmgs,
    kGrpMachineGuns,
    kGrpRifles,
    kGrpSnipers,
    kGrpShotguns,
    kGrpCount
};

struct GroupInfo {
    const char* nameRU;
    const char* nameEN;
};

inline constexpr GroupInfo kGroups[kGrpCount] = {
    { "Пистолеты",           "Pistols"        },
    { "ПП",                  "SMGs"           },
    { "Пулемёты",            "Machine guns"   },
    { "Винтовки",            "Rifles"         },
    { "Снайперские винтовки","Sniper rifles"  },
    { "Дробовики",           "Shotguns"       },
};

struct Profile {
    int         id;
    const char* key;
    const char* nameRU;
    const char* nameEN;
    int         group;
    const char* icon;   // asset slug: Resources/weapons/<icon>.png
};

// Indexed by profile id: kProfiles[i].id == i always.
inline constexpr Profile kProfiles[kProfileCount] = {
    { kPistols, "pistols",  "Пистолеты",          "Pistols"         , kGrpPistols,     "glock" },
    { kAk47,    "ak47",     "AK-47",              "AK-47"           , kGrpRifles,      "ak47" },
    { kFamas,   "famas",    "FAMAS",              "FAMAS"           , kGrpRifles,      "famas" },
    { kGalil,   "galil",    "Galil AR",           "Galil AR"        , kGrpRifles,      "galilar" },
    { kM249,    "m249",     "M249",               "M249"            , kGrpMachineGuns, "m249" },
    { kM4A4,    "m4a4",     "M4A4",               "M4A4"            , kGrpRifles,      "m4a1" },
    { kNegev,   "negev",    "Negev",              "Negev"           , kGrpMachineGuns, "negev" },
    { kM4A1S,   "m4a1s",    "M4A1-S",             "M4A1-S"          , kGrpRifles,      "m4a1_silencer" },
    { kAwp,     "awp",      "AWP",                "AWP"             , kGrpSnipers,     "awp" },
    { kSsg08,   "ssg08",    "SSG 08",             "SSG 08"          , kGrpSnipers,     "ssg08" },
    { kScar20,  "scar20",   "SCAR-20",            "SCAR-20"         , kGrpSnipers,     "scar20" },
    { kG3sg1,   "g3sg1",    "G3SG1",              "G3SG1"           , kGrpSnipers,     "g3sg1" },
    { kMp9,     "mp9",      "MP9",                "MP9"             , kGrpSmgs,        "mp9" },
    { kMac10,   "mac10",    "MAC-10",             "MAC-10"          , kGrpSmgs,        "mac10" },
    { kMp7,     "mp7",      "MP7",                "MP7"             , kGrpSmgs,        "mp7" },
    { kMp5sd,   "mp5sd",    "MP5-SD",             "MP5-SD"          , kGrpSmgs,        "mp5sd" },
    { kUmp45,   "ump45",    "UMP-45",             "UMP-45"          , kGrpSmgs,        "ump45" },
    { kP90,     "p90",      "P90",                "P90"             , kGrpSmgs,        "p90" },
    { kPpbizon, "ppbizon",  "PP-Bizon",           "PP-Bizon"        , kGrpSmgs,        "bizon" },
    { kShotgun, "shotgun",  "Дробовики",          "Shotguns"        , kGrpHidden,      "xm1014" },
    { kDeagle,  "deagle",   "Desert Eagle",       "Desert Eagle"    , kGrpPistols,     "deagle" },
    { kR8,      "r8",       "R8 Revolver",        "R8 Revolver"     , kGrpPistols,     "revolver" },
    { kNova,    "nova",     "Nova",               "Nova"            , kGrpShotguns,    "nova" },
    { kXm1014,  "xm1014",   "XM1014",             "XM1014"          , kGrpShotguns,    "xm1014" },
    { kMag7,    "mag7",     "MAG-7",              "MAG-7"           , kGrpShotguns,    "mag7" },
    { kSawedOff,"sawedoff", "Sawed-Off",          "Sawed-Off"       , kGrpShotguns,    "sawedoff" },
};

// Horizontal icon selector order (aim / trigger / recoil configuration).
// Weapon-specific profiles stay individual; everything else is grouped into a
// category whose icon representatively shows the group and whose secondary row
// lets the user pick the exact weapon profile. The order matches the CS2 weapon
// strip: pistols (Glock), R8 Revolver, Desert Eagle, SMGs (MAC-10), Shotguns
// (MAG-7), Rifles (AK-47), Scout (SSG 08), auto snipers (SCAR-20), AWP, then
// machine guns (M249). Profile ids are untouched; this only defines UI order.
struct SelectorEntry {
    const char* tooltipRU;
    const char* tooltipEN;
    int         iconProfile;      // profile whose icon asset is drawn
    int         primaryProfile;   // profile selected when the entry is clicked
    int         profiles[8];      // profiles editable through this entry
    int         profileCount;
};

inline constexpr SelectorEntry kSelector[] = {
    { "Пистолеты",     "Pistols",       kPistols, kPistols, { kPistols }, 1 },
    { "R8 Revolver",   "R8 Revolver",   kR8,      kR8,      { kR8 }, 1 },
    { "Desert Eagle",  "Desert Eagle",  kDeagle,  kDeagle,  { kDeagle }, 1 },
    { "ПП",            "SMGs",          kMac10,   kMac10,
      { kMp9, kMac10, kMp7, kMp5sd, kUmp45, kP90, kPpbizon }, 7 },
    { "Дробовики",     "Shotguns",      kMag7,    kMag7,
      { kNova, kXm1014, kMag7, kSawedOff }, 4 },
    { "Винтовки",      "Rifles",        kAk47,    kAk47,
      { kAk47, kFamas, kGalil, kM4A4, kM4A1S }, 5 },
    { "Scout",         "Scout",         kSsg08,   kSsg08,   { kSsg08 }, 1 },
    { "Авто-снайперы", "Auto snipers",  kScar20,  kScar20,  { kScar20, kG3sg1 }, 2 },
    { "AWP",           "AWP",           kAwp,     kAwp,     { kAwp }, 1 },
    { "Пулемёты",      "Machine guns",  kM249,    kM249,    { kM249, kNegev }, 2 },
};

inline constexpr int kSelectorCount = static_cast<int>(
    sizeof(kSelector) / sizeof(kSelector[0]));

// Returns the selector entry containing the profile, or -1 when unknown.
inline int SelectorIndexOfProfile(int id) {
    for (int i = 0; i < kSelectorCount; ++i)
        for (int j = 0; j < kSelector[i].profileCount; ++j)
            if (kSelector[i].profiles[j] == id) return i;
    return -1;
}

// True when the profile is a category entry with several weapon profiles.
inline bool SelectorEntryIsCategory(const SelectorEntry& e) {
    return e.profileCount > 1;
}

inline bool SelectorEntryContains(const SelectorEntry& e, int id) {
    for (int j = 0; j < e.profileCount; ++j)
        if (e.profiles[j] == id) return true;
    return false;
}

struct DefIndexEntry {
    int         defindex;
    int         profile;   // -1 when the weapon intentionally has no profile
    const char* name;
};

inline constexpr DefIndexEntry kDefIndexTable[] = {
    // Pistols: generic pistol profile plus separate Desert Eagle / R8 Revolver.
    { 1,  kDeagle,  "Desert Eagle" },
    { 64, kR8,      "R8 Revolver" },
    { 4,  kPistols, "Glock-18" },
    { 3,  kPistols, "Five-SeveN" },
    { 32, kPistols, "P2000" },
    { 36, kPistols, "P250" },
    { 2,  kPistols, "Dual Berettas" },
    { 30, kPistols, "Tec-9" },
    { 61, kPistols, "USP-S" },
    { 63, kPistols, "CZ75-Auto" },
    // rifles / machine guns
    { 7,  kAk47,    "AK-47" },
    { 10, kFamas,   "FAMAS" },
    { 13, kGalil,   "Galil AR" },
    { 16, kM4A4,    "M4A4" },
    { 60, kM4A1S,   "M4A1-S" },
    { 8,  -1,       "AUG" },          // no profile: never falls into another rifle
    { 39, -1,       "SG 553" },       // no profile: never falls into another rifle
    { 14, kM249,    "M249" },
    { 28, kNegev,   "Negev" },
    // snipers: one profile each
    { 9,  kAwp,     "AWP" },
    { 40, kSsg08,   "SSG 08" },
    { 38, kScar20,  "SCAR-20" },
    { 11, kG3sg1,   "G3SG1" },
    // SMGs: one profile each
    { 34, kMp9,     "MP9" },
    { 17, kMac10,   "MAC-10" },
    { 33, kMp7,     "MP7" },
    { 23, kMp5sd,   "MP5-SD" },
    { 24, kUmp45,   "UMP-45" },
    { 19, kP90,     "P90" },
    { 26, kPpbizon, "PP-Bizon" },
    // shotguns: one profile each
    { 35, kNova,    "Nova" },
    { 25, kXm1014,  "XM1014" },
    { 27, kMag7,    "MAG-7" },
    { 29, kSawedOff,"Sawed-Off" },
};

inline constexpr int kDefIndexCount = static_cast<int>(
    sizeof(kDefIndexTable) / sizeof(kDefIndexTable[0]));

inline int ProfileForDefIndex(int defindex) {
    for (int i = 0; i < kDefIndexCount; ++i)
        if (kDefIndexTable[i].defindex == defindex) return kDefIndexTable[i].profile;
    return -1;
}

inline bool IsValidProfile(int id) {
    return id >= 0 && id < kProfileCount;
}

inline const Profile* ProfileById(int id) {
    if (!IsValidProfile(id)) return nullptr;
    return &kProfiles[id];
}

inline const char* NameRU(int id) {
    const Profile* p = ProfileById(id);
    return p ? p->nameRU : "?";
}

inline const char* NameEN(int id) {
    const Profile* p = ProfileById(id);
    return p ? p->nameEN : "?";
}

inline const char* Name(int id, bool ru) {
    return ru ? NameRU(id) : NameEN(id);
}

inline int GroupOf(int id) {
    const Profile* p = ProfileById(id);
    return p ? p->group : kGrpHidden;
}

inline const char* Icon(int id) {
    const Profile* p = ProfileById(id);
    return p ? p->icon : "";
}

inline const char* GroupName(int group, bool ru) {
    if (group < 0 || group >= kGrpCount) return "";
    return ru ? kGroups[group].nameRU : kGroups[group].nameEN;
}

// Hidden legacy profiles (generic pistols / shared shotguns) are not offered in
// the selector; only profiles assigned to a visible group can be edited.
inline bool IsSelectableProfile(int id) {
    const int g = GroupOf(id);
    return g >= 0 && g < kGrpCount;
}

inline int SanitizeSelectedProfile(int id) {
    if (IsSelectableProfile(id)) return id;
    if (id == kShotgun) return kNova;   // shared shotgun -> Nova
    return kAk47;
}

// Old schema v3 had 14 slots in this order:
// 0 pistols 1 ak 2 famas 3 galil 4 m249 5 m4a4 6 negev 7 m4a1s 8 awp
// 9 ssg 10 mp9 11 nova 12 deagle 13 r8
inline int MigrateLegacySlot(int oldSlot) {
    switch (oldSlot) {
    case 0:  return kPistols;
    case 1:  return kAk47;
    case 2:  return kFamas;
    case 3:  return kGalil;
    case 4:  return kM249;
    case 5:  return kM4A4;
    case 6:  return kNegev;
    case 7:  return kM4A1S;
    case 8:  return kAwp;
    case 9:  return kSsg08;
    case 10: return kMp9;
    case 11: return kShotgun;
    case 12: return kDeagle;
    case 13: return kR8;
    default: return -1;
    }
}

} // namespace WeaponProfiles
} // namespace Silenzio
