// Checks for Skins/SkinCatalog: local catalog completeness, lookups, validation
// and selection sanitization.
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_set>

#include "Silenzio/Skins/SkinCatalog.h"

using namespace Silenzio::Skins;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

static std::string WeaponJson(int id, const char* key, int defindex,
                              const char* skinId, int paintKit, const char* skinName) {
    char b[1024];
    std::snprintf(b, sizeof(b),
        "{\"id\":%d,\"defindex\":%d,\"key\":\"%s\",\"nameEn\":\"W\",\"nameRu\":\"W\","
        "\"icon\":\"%s\",\"group\":0,\"team\":0,\"model\":\"\",\"skins\":["
        "{\"id\":\"%s\",\"paintKit\":%d,\"nameEn\":\"%s\",\"nameRu\":\"%s\","
        "\"rarity\":\"R\",\"rarityRu\":\"R\",\"rarityColor\":\"#112233\","
        "\"collectionEn\":\"C\",\"collectionRu\":\"C\",\"team\":0,"
        "\"color\":\"#abcdef\",\"accent\":\"#123456\",\"metallic\":0.3,"
        "\"roughness\":0.6,\"pattern\":0}]}",
        id, defindex, key, key, skinId, paintKit, skinName, skinName);
    return b;
}

int main() {
    const Catalog& cat = Shared();
    CHECK(cat.Loaded());
    if (!cat.Loaded()) {
        std::printf("catalog error: %s\n", cat.Error().c_str());
        std::printf("skins_catalog_test: FAILED\n");
        return 1;
    }

    const auto& weapons = cat.Weapons();
    CHECK(static_cast<int>(weapons.size()) == kWeaponCount);
    CHECK(weapons.size() == 37);

    std::unordered_set<int> ids, defs;
    std::unordered_set<std::string> skinIdStrings;
    for (const WeaponInfo& w : weapons) {
        CHECK(w.id >= 0 && w.id < kWeaponCount);
        CHECK(ids.insert(w.id).second);
        CHECK(w.defindex > 0);
        CHECK(defs.insert(w.defindex).second);
        CHECK(!w.key.empty() && !w.nameEn.empty() && !w.nameRu.empty() && !w.icon.empty());
        CHECK(w.team >= 0 && w.team <= 2);
        CHECK(w.group >= 0 && w.group <= 8);
        CHECK(!w.skins.empty());
        CHECK(cat.WeaponById(w.id) == &w);
        CHECK(cat.WeaponByDefIndex(w.defindex) == &w);
        CHECK(cat.WeaponByKey(w.key.c_str()) == &w);

        std::unordered_set<int> weaponPaintKits;
        for (const SkinInfo& s : w.skins) {
            CHECK(s.paintKit > 0);
            CHECK(!s.nameEn.empty() && !s.nameRu.empty());
            CHECK(!s.rarity.empty() && !s.rarityRu.empty());
            CHECK(!s.rarityColor.empty());
            // Collection names are localized in pairs; a few removed/contraband
            // items have no collection in the schema snapshot.
            CHECK(s.collectionEn.empty() == s.collectionRu.empty());
            CHECK(s.team >= 0 && s.team <= 2);
            CHECK(s.id == w.key + ":" + std::to_string(s.paintKit));
            // Paint kits may repeat across weapons, but not within one weapon.
            CHECK(weaponPaintKits.insert(s.paintKit).second);
            CHECK(skinIdStrings.insert(s.id).second);
            const SkinInfo* found = cat.FindSkin(w, s.paintKit);
            CHECK(found == &s);
            const SkinInfo* byId = cat.FindSkinById(s.id);
            CHECK(byId == &s);
            CHECK(cat.SanitizePaintKit(w.id, s.paintKit) == s.paintKit);
            CHECK(cat.IsValidSelection(w.id, s.paintKit));
            if (w.team != kTeamBoth)
                CHECK(s.team == w.team);
        }
    }

    // Required weapon coverage (all pistols, AUG/SG 553, snipers, SMGs, LMGs, shotguns).
    const char* required[] = {
        "glock", "fiveseven", "p2000", "p250", "elite", "tec9", "cz75a",
        "usp_silencer", "deagle", "revolver",
        "mp9", "mac10", "mp7", "mp5sd", "ump45", "p90", "bizon",
        "m249", "negev", "ak47", "aug", "famas", "galilar", "m4a1",
        "m4a1_silencer", "sg556", "awp", "g3sg1", "scar20", "ssg08",
        "xm1014", "mag7", "sawedoff", "nova"
    };
    for (const char* key : required) {
        const WeaponInfo* w = cat.WeaponByKey(key);
        CHECK(w != nullptr);
        if (w) {
            CHECK(!w->skins.empty());
            CHECK(w->defindex > 0);
        }
    }
    // Accessories: knife, gloves and zeus must be selectable with their skins.
    for (const char* key : { "knife", "gloves", "zeus" }) {
        const WeaponInfo* w = cat.WeaponByKey(key);
        CHECK(w != nullptr);
        if (w) {
            CHECK(!w->skins.empty());
            CHECK(w->team == kTeamBoth);
            CHECK(cat.ResolveForTeam(w->id, w->skins[0].paintKit, kTeamCT) == &w->skins[0]);
            CHECK(cat.ResolveForTeam(w->id, w->skins[0].paintKit, kTeamT) == &w->skins[0]);
        }
    }
    CHECK(cat.WeaponByKey("not_a_weapon") == nullptr);
    CHECK(cat.WeaponByDefIndex(99999) == nullptr);

    // Sanitize unknown / negative / cross-weapon paint kit selections to default.
    const WeaponInfo* glock = cat.WeaponByKey("glock");
    const WeaponInfo* fiveseven = cat.WeaponByKey("fiveseven");
    const WeaponInfo* awp = cat.WeaponByKey("awp");
    CHECK(glock && fiveseven && awp);
    if (glock && fiveseven && awp) {
        CHECK(glock->skins.size() > 1);
        CHECK(cat.SanitizePaintKit(glock->id, 0) == 0);
        CHECK(cat.SanitizePaintKit(glock->id, -7) == 0);
        CHECK(cat.SanitizePaintKit(glock->id, 999999) == 0);
        CHECK(cat.SanitizePaintKit(-1, glock->skins[0].paintKit) == 0);
        CHECK(cat.SanitizePaintKit(glock->id, glock->skins[0].paintKit) == glock->skins[0].paintKit);
        // Find a glock paint kit not present on fiveseven -> rejected for fiveseven.
        for (const SkinInfo& gs : glock->skins) {
            if (!cat.FindSkin(*fiveseven, gs.paintKit)) {
                CHECK(cat.SanitizePaintKit(fiveseven->id, gs.paintKit) == 0);
                break;
            }
        }
    }

    // Team compatibility: T-only weapon rejects CT preview and vice versa.
    if (glock) {
        const SkinInfo& gs = glock->skins[0];
        if (glock->team == kTeamT) {
            CHECK(cat.ResolveForTeam(glock->id, gs.paintKit, kTeamT) == &gs);
            CHECK(cat.ResolveForTeam(glock->id, gs.paintKit, kTeamCT) == nullptr);
            CHECK(cat.ResolvePaintKitForTeam(glock->id, gs.paintKit, kTeamCT) == 0);
        }
        if (glock->team == kTeamCT) {
            CHECK(cat.ResolveForTeam(glock->id, gs.paintKit, kTeamCT) == &gs);
            CHECK(cat.ResolveForTeam(glock->id, gs.paintKit, kTeamT) == nullptr);
        }
    }
    if (awp) {
        const SkinInfo& as = awp->skins[0];
        CHECK(cat.ResolveForTeam(awp->id, as.paintKit, kTeamCT) == &as);
        CHECK(cat.ResolveForTeam(awp->id, as.paintKit, kTeamT) == &as);
    }

    // Color parser.
    float col[3] = { 0.f, 0.f, 0.f };
    CHECK(ParseHexColor("#ff8000", col));
    CHECK(col[0] > 0.99f && col[1] > 0.49f && col[1] < 0.51f && col[2] < 0.01f);
    CHECK(!ParseHexColor("#xyz", col));
    CHECK(!ParseHexColor("ff8000", col));

    // Small validation fixtures.
    {
        Catalog c;
        std::string err;
        const std::string emptySkins =
            "{\"schema\":1,\"weapons\":[{\"id\":0,\"defindex\":4,\"key\":\"glock\","
            "\"nameEn\":\"W\",\"nameRu\":\"W\",\"icon\":\"glock\",\"group\":0,"
            "\"team\":0,\"model\":\"\",\"skins\":[]}]}";
        CHECK(!c.LoadFromJson(emptySkins, &err));
        CHECK(!err.empty());

        const std::string ok = "{\"schema\":1,\"weapons\":[" +
            WeaponJson(0, "glock", 4, "glock:2", 2, "A") + "]}";
        CHECK(c.LoadFromJson(ok, &err));
        CHECK(c.Loaded());
        CHECK(c.Weapons().size() == 1);

        // Wrong skin<->weapon mapping is rejected.
        Catalog wrongMap;
        const std::string badMap = "{\"schema\":1,\"weapons\":[" +
            WeaponJson(0, "glock", 4, "ak47:2", 2, "A") + "]}";
        CHECK(!wrongMap.LoadFromJson(badMap, &err));

        // Duplicate skin ids across weapons are rejected.
        Catalog dup;
        const std::string dupJson = "{\"schema\":1,\"weapons\":[" +
            WeaponJson(0, "glock", 4, "glock:2", 2, "A") + "," +
            WeaponJson(1, "fiveseven", 3, "glock:2", 2, "A") + "]}";
        CHECK(!dup.LoadFromJson(dupJson, &err));
    }

    std::printf(g_fail ? "skins_catalog_test: %d FAILED\n" : "skins_catalog_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
