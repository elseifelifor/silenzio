#pragma once
// Silenzio - Config/WeaponProfiles.h : stable weapon profile ids and the
// defindex -> profile table shared by the GUI and the runtime.
//
// Profile ids are persisted in configs/codes. Never renumber existing ids;
// append new profiles before kProfileCount instead.

#include <cstddef>

namespace Silenzio {
namespace WeaponProfiles {

enum ProfileId : int {
    kPistols = 0,   // all pistols except Deagle / R8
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
    kShotgun,       // Nova / XM1014 / MAG-7 / Sawed-Off share one profile
    kDeagle,
    kR8,
    kProfileCount
};

struct Profile {
    int         id;
    const char* key;
    const char* nameRU;
    const char* nameEN;
};

inline constexpr Profile kProfiles[kProfileCount] = {
    { kPistols, "pistols",  "Пистолеты",    "Pistols"       },
    { kAk47,    "ak47",     "AK-47",        "AK-47"         },
    { kFamas,   "famas",    "FAMAS",        "FAMAS"         },
    { kGalil,   "galil",    "Galil AR",     "Galil AR"      },
    { kM249,    "m249",     "M249",         "M249"          },
    { kM4A4,    "m4a4",     "M4A4",         "M4A4"          },
    { kNegev,   "negev",    "Negev",        "Negev"         },
    { kM4A1S,   "m4a1s",    "M4A1-S",       "M4A1-S"        },
    { kAwp,     "awp",      "AWP",          "AWP"           },
    { kSsg08,   "ssg08",    "SSG 08",       "SSG 08"        },
    { kScar20,  "scar20",   "SCAR-20",      "SCAR-20"       },
    { kG3sg1,   "g3sg1",    "G3SG1",        "G3SG1"         },
    { kMp9,     "mp9",      "MP9",          "MP9"           },
    { kMac10,   "mac10",    "MAC-10",       "MAC-10"        },
    { kMp7,     "mp7",      "MP7",          "MP7"           },
    { kMp5sd,   "mp5sd",    "MP5-SD",       "MP5-SD"        },
    { kUmp45,   "ump45",    "UMP-45",       "UMP-45"        },
    { kP90,     "p90",      "P90",          "P90"           },
    { kPpbizon, "ppbizon",  "PP-Bizon",     "PP-Bizon"      },
    { kShotgun, "shotgun",  "Дробовики",    "Shotguns"      },
    { kDeagle,  "deagle",   "Desert Eagle", "Desert Eagle"  },
    { kR8,      "r8",       "R8 Revolver",  "R8 Revolver"   },
};

struct DefIndexEntry {
    int         defindex;
    int         profile;   // -1 when the weapon intentionally has no profile
    const char* name;
};

inline constexpr DefIndexEntry kDefIndexTable[] = {
    // pistols
    { 4,  kPistols, "Glock-18" },
    { 3,  kPistols, "Five-SeveN" },
    { 32, kPistols, "P2000" },
    { 36, kPistols, "P250" },
    { 2,  kPistols, "Dual Berettas" },
    { 30, kPistols, "Tec-9" },
    { 61, kPistols, "USP-S" },
    { 63, kPistols, "CZ75-Auto" },
    { 1,  kDeagle,  "Desert Eagle" },
    { 64, kR8,      "R8 Revolver" },
    // rifles / machine guns
    { 7,  kAk47,    "AK-47" },
    { 10, kFamas,   "FAMAS" },
    { 13, kGalil,   "Galil AR" },
    { 16, kM4A4,    "M4A4" },
    { 60, kM4A1S,   "M4A1-S" },
    { 8,  -1,        "AUG" },          // no profile: never falls into another rifle
    { 39, -1,        "SG 553" },       // no profile: never falls into another rifle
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
    // shotguns share one profile
    { 35, kShotgun, "Nova" },
    { 25, kShotgun, "XM1014" },
    { 27, kShotgun, "MAG-7" },
    { 29, kShotgun, "Sawed-Off" },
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
