#pragma once
// Silenzio - Gui/MiscGroups.h : pure mapping of "Misc" tab entries to the three
// fixed groups (section 11): 0 Movement, 1 Grenades, 2 Other.
//
// Shared by the Misc tab, the search index and the config sanitizer so every
// place agrees on which group an item belongs to.

#include <cstring>

namespace Silenzio {

enum class MiscGroup : int {
    Movement = 0,
    Grenades = 1,
    Other    = 2,
    Count    = 3
};

inline constexpr int kMiscGroupCount = static_cast<int>(MiscGroup::Count);

inline const char* MiscGroupKey(MiscGroup g) {
    switch (g) {
    case MiscGroup::Movement: return "movement";
    case MiscGroup::Grenades: return "grenades";
    case MiscGroup::Other:    return "other";
    default:                  return "other";
    }
}

// The three group labels used by the Misc sub-tab bar.
inline const char* MiscGroupNameRU(MiscGroup g) {
    switch (g) {
    case MiscGroup::Movement: return "Движение";
    case MiscGroup::Grenades: return "Гранаты";
    case MiscGroup::Other:    return "Прочее";
    default:                  return "Прочее";
    }
}

inline const char* MiscGroupNameEN(MiscGroup g) {
    switch (g) {
    case MiscGroup::Movement: return "Movement";
    case MiscGroup::Grenades: return "Grenades";
    case MiscGroup::Other:    return "Other";
    default:                  return "Other";
    }
}

inline const char* MiscGroupPathRU(MiscGroup g) {
    switch (g) {
    case MiscGroup::Movement: return "Разное \xe2\x86\x92 Движение";
    case MiscGroup::Grenades: return "Разное \xe2\x86\x92 Гранаты";
    case MiscGroup::Other:    return "Разное \xe2\x86\x92 Прочее";
    default:                  return "Разное \xe2\x86\x92 Прочее";
    }
}

inline const char* MiscGroupPathEN(MiscGroup g) {
    switch (g) {
    case MiscGroup::Movement: return "Misc \xe2\x86\x92 Movement";
    case MiscGroup::Grenades: return "Misc \xe2\x86\x92 Grenades";
    case MiscGroup::Other:    return "Misc \xe2\x86\x92 Other";
    default:                  return "Misc \xe2\x86\x92 Other";
    }
}

inline int SanitizeMiscSubTab(int v) {
    return (v >= 0 && v < kMiscGroupCount) ? v : 0;
}

// Maps a search-index / GUI anchor id to its Misc group. Anything that does
// not belong to Movement or Grenades deliberately falls into Other.
inline MiscGroup MiscGroupOf(const char* id) {
    if (!id) return MiscGroup::Other;
    if (std::strcmp(id, "misc_bhop") == 0 ||
        std::strcmp(id, "misc_strafe") == 0 ||
        std::strcmp(id, "misc_autostop") == 0 ||
        std::strcmp(id, "misc_jumpbug") == 0 ||
        std::strcmp(id, "misc_nullbinds") == 0)
        return MiscGroup::Movement;
    if (std::strcmp(id, "misc_grenade") == 0 ||
        std::strcmp(id, "misc_grenades") == 0 ||
        std::strcmp(id, "world_nades") == 0 ||
        std::strstr(id, "grenade") != nullptr)
        return MiscGroup::Grenades;
    return MiscGroup::Other;
}

} // namespace Silenzio
