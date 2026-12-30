// Checks Skins fields in OverlayConfig/ConfigCodec: round-trip, migrations,
// old configs defaulting to off, and invalid weapon/skin ids sanitized to default.
#include <cstdio>
#include <string>

#include "Silenzio/Config/ConfigCodec.h"
#include "Silenzio/Gui/Gui.h"
#include "Silenzio/Skins/SkinCatalog.h"

using namespace Silenzio;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main() {
    const Skins::Catalog& cat = Skins::Shared();
    CHECK(cat.Loaded());
    if (!cat.Loaded()) {
        std::printf("skins_config_test: catalog not loaded: %s\n", cat.Error().c_str());
        return 1;
    }
    const Skins::WeaponInfo* glock = cat.WeaponByKey("glock");
    const Skins::WeaponInfo* fiveseven = cat.WeaponByKey("fiveseven");
    const Skins::WeaponInfo* ak47 = cat.WeaponByKey("ak47");
    const Skins::WeaponInfo* awp = cat.WeaponByKey("awp");
    CHECK(glock && fiveseven && ak47 && awp);
    if (!(glock && fiveseven && ak47 && awp)) return 1;

    // Defaults: skins off, CT preview, all selections default (0).
    {
        OverlayConfig d{};
        CHECK(!d.skinsEnabled);
        CHECK(d.skinPreviewTeam == Skins::kTeamCT);
        for (int w = 0; w < Skins::kWeaponCount; ++w) CHECK(d.skinSelections[w] == 0);
    }

    // Round-trip.
    OverlayConfig a{};
    a.skinsEnabled = true;
    a.skinPreviewTeam = Skins::kTeamT;
    const int glockPk = glock->skins[0].paintKit;
    const int akPk = ak47->skins[0].paintKit;
    const int awpPk = awp->skins[1].paintKit;
    a.skinSelections[glock->id] = glockPk;
    a.skinSelections[ak47->id] = akPk;
    a.skinSelections[awp->id] = awpPk;
    const std::string text = SerializeConfig(a);
    CHECK(text.find("cfgVersion 10") != std::string::npos);
    CHECK(text.find("skinsEnabled 1") != std::string::npos);
    CHECK(text.find("skinPreviewTeam 2") != std::string::npos);

    OverlayConfig b{};
    std::string err;
    CHECK(ParseConfigText(text, b, &err));
    CHECK(b.skinsEnabled);
    CHECK(b.skinPreviewTeam == Skins::kTeamT);
    CHECK(b.skinSelections[glock->id] == glockPk);
    CHECK(b.skinSelections[ak47->id] == akPk);
    CHECK(b.skinSelections[awp->id] == awpPk);
    CHECK(SerializeConfig(b) == text);

    // Share code round-trip keeps skins.
    const std::string code = EncodeConfigCode(a);
    OverlayConfig decoded{};
    CHECK(DecodeConfigCode(code, decoded, err) == CodecStatus::Ok);
    CHECK(decoded.skinsEnabled && decoded.skinPreviewTeam == Skins::kTeamT);
    CHECK(decoded.skinSelections[glock->id] == glockPk);
    CHECK(decoded.skinSelections[ak47->id] == akPk);
    CHECK(decoded.skinSelections[awp->id] == awpPk);
    CHECK(SerializeConfig(decoded) == text);

    // Old configs (pre-Skins) load with defaults.
    {
        OverlayConfig old{};
        CHECK(ParseConfigText("cfgVersion 8\naimbotEnabled 1\n", old, &err));
        CHECK(old.aimbotEnabled);
        CHECK(!old.skinsEnabled);
        CHECK(old.skinPreviewTeam == Skins::kTeamCT);
        for (int w = 0; w < Skins::kWeaponCount; ++w) CHECK(old.skinSelections[w] == 0);

        OverlayConfig v7{};
        CHECK(ParseConfigText("cfgVersion 7\nskinPreviewTeam 2\nskin_0 999\n", v7, &err));
        CHECK(!v7.skinsEnabled);
        CHECK(v7.skinPreviewTeam == Skins::kTeamT);
        CHECK(v7.skinSelections[glock->id] == 0); // invalid skin -> default
    }

    // Old saved activeTab 5 (was Settings) migrates to Settings (6), never Skins.
    {
        OverlayConfig v8{};
        CHECK(ParseConfigText("cfgVersion 8\nactiveTab 5\n", v8, &err));
        CHECK(v8.activeTab == 6);
        OverlayConfig v7{};
        CHECK(ParseConfigText("cfgVersion 7\nactiveTab 5\n", v7, &err));
        CHECK(v7.activeTab == 6);
        OverlayConfig v4{};
        CHECK(ParseConfigText("cfgVersion 4\nactiveTab 5\n", v4, &err));
        CHECK(v4.activeTab == 6);
        // In the current schema 5 is Skins.
        OverlayConfig cur{};
        CHECK(ParseConfigText("cfgVersion 9\nactiveTab 5\n", cur, &err));
        CHECK(cur.activeTab == 5);
        OverlayConfig settings{};
        CHECK(ParseConfigText("cfgVersion 9\nactiveTab 6\n", settings, &err));
        CHECK(settings.activeTab == 6);
        OverlayConfig badTab{};
        CHECK(ParseConfigText("cfgVersion 9\nactiveTab 99\n", badTab, &err));
        CHECK(badTab.activeTab == 0);
    }

    // Invalid ids / cross-weapon paint kits / bad preview team are discarded.
    {
        int otherPk = 0;
        for (const Skins::SkinInfo& s : glock->skins) {
            if (!cat.FindSkin(*fiveseven, s.paintKit)) { otherPk = s.paintKit; break; }
        }
        CHECK(otherPk > 0);
        char buf[1024];
        std::snprintf(buf, sizeof(buf),
            "cfgVersion 9\n"
            "skinsEnabled 1\n"
            "skinPreviewTeam 9\n"
            "skin_0 -5\n"
            "skin_1 %d\n"
            "skin_99 123\n",
            otherPk);
        OverlayConfig out{};
        CHECK(ParseConfigText(buf, out, &err));
        CHECK(out.skinsEnabled);
        CHECK(out.skinPreviewTeam == Skins::kTeamCT);
        CHECK(out.skinSelections[glock->id] == 0); // glock had -5
        CHECK(out.skinSelections[fiveseven->id] == 0); // cross-weapon paint kit rejected
    }

    // Glove/knife type helpers shared by runtime, GUI and config sanitizer.
    CHECK(Skins::IsSupportedKnifeType(0));
    CHECK(Skins::IsSupportedKnifeType(500));
    CHECK(Skins::IsSupportedKnifeType(526));
    CHECK(!Skins::IsSupportedKnifeType(42));
    CHECK(!Skins::IsSupportedKnifeType(501));
    CHECK(Skins::IsSupportedGloveType(0));
    for (int t = 5030; t <= 5035; ++t) CHECK(Skins::IsSupportedGloveType(t));
    CHECK(!Skins::IsSupportedGloveType(5027));
    CHECK(!Skins::IsSupportedGloveType(5028));
    CHECK(!Skins::IsSupportedGloveType(5036));
    CHECK(Skins::GloveTypeForSynthetic(950) == 5030);
    CHECK(Skins::GloveTypeForSynthetic(954) == 5034);
    CHECK(Skins::GloveTypeForSynthetic(959) == 5031);
    CHECK(Skins::GloveTypeForSynthetic(960) == 5033);
    CHECK(Skins::GloveTypeForSynthetic(963) == 5032);
    CHECK(Skins::GloveTypeForSynthetic(965) == 5035);
    CHECK(Skins::GloveTypeForSynthetic(966) == 0);
    CHECK(Skins::GloveTypeForSynthetic(0) == 0);

    // Glove type/finish consistency: invalid model types reset, a synthetic
    // finish infers its family, and a mismatched type clears the finish.
    {
        const Skins::WeaponInfo* gloves = cat.WeaponByKey("gloves");
        CHECK(gloves != nullptr);
        if (gloves) {
            OverlayConfig badType{};
            CHECK(ParseConfigText("cfgVersion 10\nskinGloveType 5028\n", badType, &err));
            CHECK(badType.skinGloveType == 0);

            char inferredBuf[128];
            std::snprintf(inferredBuf, sizeof(inferredBuf),
                          "cfgVersion 10\nskin_%d 950\n", gloves->id);
            OverlayConfig inferred{};
            CHECK(ParseConfigText(inferredBuf, inferred, &err));
            CHECK(inferred.skinSelections[gloves->id] == 950);
            CHECK(inferred.skinGloveType == 5030);

            char matchBuf[160], mismatchBuf[160];
            std::snprintf(matchBuf, sizeof(matchBuf),
                          "cfgVersion 10\nskinGloveType 5030\nskin_%d 950\n", gloves->id);
            std::snprintf(mismatchBuf, sizeof(mismatchBuf),
                          "cfgVersion 10\nskinGloveType 5034\nskin_%d 950\n", gloves->id);
            OverlayConfig match{};
            CHECK(ParseConfigText(matchBuf, match, &err));
            CHECK(match.skinGloveType == 5030 && match.skinSelections[gloves->id] == 950);
            OverlayConfig mismatch{};
            CHECK(ParseConfigText(mismatchBuf, mismatch, &err));
            CHECK(mismatch.skinGloveType == 5034 && mismatch.skinSelections[gloves->id] == 0);
        }
    }

    std::printf(g_fail ? "skins_config_test: %d FAILED\n" : "skins_config_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
