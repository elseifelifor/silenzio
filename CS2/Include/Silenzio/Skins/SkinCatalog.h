#pragma once
// Silenzio - Skins/SkinCatalog.h : pure local skin catalog loaded from
// Resources/Skins/catalog.json. No runtime network access.
//
// The catalog is generated from the verified CS2 item schema (items_game paint
// kits). Weapon ids are stable SkinWeaponId values persisted in configs; paint
// kit ids are CS2 paint kit indices (0 is reserved for "no skin / default").

#include <cstdint>
#include <string>
#include <vector>

namespace Silenzio {
namespace Skins {

// Stable SkinWeaponId space. Must match catalog.json weapon ids.
// 0..33 weapons, 34 knife, 35 gloves, 36 zeus.
constexpr int kWeaponCount = 37;

// Team encoding shared by catalog, config and preview.
// 0 = both teams, 1 = CT, 2 = T.
constexpr int kTeamBoth = 0;
constexpr int kTeamCT   = 1;
constexpr int kTeamT    = 2;

struct SkinInfo {
    std::string id;            // "<weaponKey>:<paintKit>"
    int         paintKit = 0;  // CS2 paint kit index (always > 0)
    std::string nameEn;
    std::string nameRu;
    std::string rarity;
    std::string rarityRu;
    std::string rarityColor;   // "#rrggbb"
    std::string collectionEn;
    std::string collectionRu;
    int         team = kTeamBoth;
    float       color[3] = { 0.5f, 0.5f, 0.5f };
    float       accent[3] = { 0.5f, 0.5f, 0.5f };
    float       metallic = 0.0f;
    float       roughness = 0.5f;
    int         pattern = 0;   // 0 solid, 1 accent pattern
};

struct WeaponInfo {
    int         id = -1;       // stable SkinWeaponId (0..kWeaponCount-1)
    int         defindex = 0;  // CS2 item definition index
    std::string key;           // stable slug ("glock", "ak47", ...)
    std::string nameEn;
    std::string nameRu;
    std::string icon;          // slug under Resources/weapons (<icon>.png)
    int         group = 0;     // 0 pistols 1 smg 2 lmg 3 rifle 4 sniper 5 shotgun
    int         team = kTeamBoth;
    std::string model;         // optional weapon model asset slug (may be empty)
    std::vector<SkinInfo> skins;
};

inline bool TeamCompatible(int itemTeam, int team) {
    if (itemTeam == kTeamBoth) return true;
    return itemTeam == team;
}

class Catalog {
public:
    bool LoadFromFile(const char* path);
    bool LoadFromJson(const std::string& json, std::string* error = nullptr);
    bool Loaded() const { return loaded_; }
    const std::string& Error() const { return error_; }
    void SetLoadError(const std::string& e) { error_ = e; }

    const std::vector<WeaponInfo>& Weapons() const { return weapons_; }
    const WeaponInfo* WeaponById(int id) const;
    const WeaponInfo* WeaponByDefIndex(int defindex) const;
    const WeaponInfo* WeaponByKey(const char* key) const;

    const SkinInfo* FindSkin(const WeaponInfo& weapon, int paintKit) const;
    const SkinInfo* FindSkinById(const char* id) const;
    const SkinInfo* FindSkinById(const std::string& id) const;

    // Returns 0 (default) for unknown weapon/skin/negative values.
    int SanitizePaintKit(int weaponId, int paintKit) const;
    bool IsValidSelection(int weaponId, int paintKit) const;

    // Returns the selected skin only when the weapon and skin exist and the
    // skin is compatible with `team` (1 CT / 2 T). Returns nullptr otherwise.
    const SkinInfo* ResolveForTeam(int weaponId, int paintKit, int team) const;

    // Selected paint kit after team check (0 when incompatible/unavailable).
    int ResolvePaintKitForTeam(int weaponId, int paintKit, int team) const;

private:
    bool loaded_ = false;
    std::string error_;
    std::vector<WeaponInfo> weapons_;
};

// Lazily loads the packaged catalog. Looks next to the executable first, then
// in the source/build resource folders, then at SILENZIO_SOURCE_DIR. Missing
// or invalid catalog leaves the object empty (all selections sanitize to 0).
const Catalog& Shared();
void ResetSharedForTests();

// Parses "#rrggbb" into linear-ish 0..1 RGB. Returns false on bad input.
bool ParseHexColor(const std::string& hex, float out[3]);

// Knife / glove model type helpers shared by the runtime, GUI and config
// sanitizer. Values are real CS2 item definition indices. 0 means automatic.
bool IsSupportedKnifeType(int defIndex);
bool IsSupportedGloveType(int defIndex);
// Returns the glove type defindex a synthetic glove finish (950..965) belongs
// to, or 0 when the id is not a synthetic glove finish.
int GloveTypeForSynthetic(int syntheticId);

} // namespace Skins
} // namespace Silenzio
